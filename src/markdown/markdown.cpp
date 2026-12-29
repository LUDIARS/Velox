// Domain: markdown
#include "velox/markdown/markdown.h"

#include "velox/base/unicode.h"

#include <md4c.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <span>
#include <utility>

namespace velox::markdown {
namespace {

void escape(std::string& out, std::string_view text) {
    for (const char c : text) switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
}

/// 色の役割ごとの CSS のクラス。付けないものは空。
std::string_view class_of(syntax::Role role) noexcept {
    switch (role) {
        case syntax::Role::Plain: return {};
        case syntax::Role::Comment: return "comment";
        case syntax::Role::Keyword: return "keyword";
        case syntax::Role::Type: return "type";
        case syntax::Role::Function: return "function";
        case syntax::Role::String: return "string";
        case syntax::Role::Number: return "number";
        case syntax::Role::Constant: return "constant";
        case syntax::Role::Preprocessor: return "preprocessor";
        case syntax::Role::Property: return "property";
        case syntax::Role::Namespace: return "namespace";
    }
    return {};
}

/// 開いてよい行き先か。相対の書き方とページの中への # はよい。
bool safe_target(std::string_view target) {
    const std::size_t stop = target.find_first_of(":/?#");
    if (stop == std::string_view::npos || target[stop] != ':') return true;
    std::string scheme;
    for (const char c : target.substr(0, stop)) {
        // 途中に空白や制御文字を挟んで見分けにくくしたものは、知らないものとして断る。
        if (c <= ' ') return false;
        scheme += c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    static constexpr std::array<std::string_view, 3> kSafe{"http", "https", "mailto"};
    return std::ranges::contains(kSafe, scheme);
}

/// &amp; か &#65; か &#x41; を文字に直す。ほかの名前はそのまま。
std::string entity(std::string_view text) {
    if (text == "&amp;") return "&";
    if (!text.starts_with("&#")) return std::string(text);
    std::string_view digits = text.substr(2, text.size() - 3);
    const bool hex = digits.starts_with('x') || digits.starts_with('X');
    if (hex) digits.remove_prefix(1);
    std::uint32_t value = 0;
    std::from_chars(digits.data(), digits.data() + digits.size(), value, hex ? 16 : 10);
    const bool valid = value > 0 && value < 0x110000 && !(value >= 0xD800 && value < 0xE000);
    std::string out;
    base::append_utf8(out, valid ? static_cast<char32_t>(value) : base::kReplacement);
    return out;
}

/// 見出しの行き先の名前。GitHub と同じように、小文字にして空白を - にする。
std::string anchor(std::string_view heading) {
    std::string out;
    for (const char c : heading) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == ' ')
            out += '-';
        else if (c >= 'A' && c <= 'Z')
            out += static_cast<char>(c + 32);
        else if (byte >= 0x80 || c == '-' || c == '_' || (c >= 'a' && c <= 'z') ||
                 (c >= '0' && c <= '9'))
            out += c;
    }
    return out;
}

class WriterView {
public:
    WriterView(std::string_view source, const RulesFor& rules) : source_(source), rules_(rules) {}

    std::vector<Block> run() {
        MD_PARSER parser{};
        parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML;
        parser.enter_block = [](MD_BLOCKTYPE type, void* detail, void* to) {
            static_cast<WriterView*>(to)->enter(type, detail);
            return 0;
        };
        parser.leave_block = [](MD_BLOCKTYPE type, void* detail, void* to) {
            static_cast<WriterView*>(to)->leave(type, detail);
            return 0;
        };
        parser.enter_span = [](MD_SPANTYPE type, void* detail, void* to) {
            static_cast<WriterView*>(to)->enter(type, detail);
            return 0;
        };
        parser.leave_span = [](MD_SPANTYPE type, void*, void* to) {
            static_cast<WriterView*>(to)->leave(type);
            return 0;
        };
        parser.text = [](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* to) {
            static_cast<WriterView*>(to)->text(type, {text, size});
            return 0;
        };
        // 長さは 32 ビットなので、収まる分だけを渡す。
        constexpr std::size_t kMost = std::size_t{1} << 30;
        const auto size = static_cast<MD_SIZE>(std::min(source_.size(), kMost));
        md_parse(source_.data(), size, &parser, this);
        return std::move(blocks_);
    }

private:
    std::string& out() { return blocks_.back().html; }

    void enter(MD_BLOCKTYPE type, const void* detail) {
        if (type == MD_BLOCK_DOC) return;
        if (depth_++ == 0) {
            blocks_.push_back({blocks_.empty() ? 0 : last_, {}});
            placed_ = false;
        }
        switch (type) {
            case MD_BLOCK_QUOTE: out() += "<blockquote>"; break;
            case MD_BLOCK_UL: out() += "<ul>"; break;
            case MD_BLOCK_OL: {
                const auto start = static_cast<const MD_BLOCK_OL_DETAIL*>(detail)->start;
                out() += start == 1 ? "<ol>" : "<ol start=\"" + std::to_string(start) + "\">";
                break;
            }
            case MD_BLOCK_LI: {
                const auto& item = *static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
                if (item.is_task)
                    out() += std::string("<li class=\"task\"><input type=\"checkbox\" disabled") +
                             (item.task_mark == ' ' ? "" : " checked") + ">";
                else
                    out() += "<li>";
                break;
            }
            case MD_BLOCK_HR: out() += "<hr>"; break;
            case MD_BLOCK_H:
                heading_ = out().size();
                heading_text_.clear();
                in_heading_ = true;
                break;
            case MD_BLOCK_CODE: {
                const auto& language = static_cast<const MD_BLOCK_CODE_DETAIL*>(detail)->lang;
                language_ = language.text == nullptr ? std::string()
                                                     : std::string(language.text, language.size);
                code_.clear();
                in_code_ = true;
                break;
            }
            case MD_BLOCK_P: out() += "<p>"; break;
            case MD_BLOCK_TABLE: out() += "<table>"; break;
            case MD_BLOCK_THEAD: out() += "<thead>"; break;
            case MD_BLOCK_TBODY: out() += "<tbody>"; break;
            case MD_BLOCK_TR: out() += "<tr>"; break;
            case MD_BLOCK_TH:
            case MD_BLOCK_TD: {
                const auto align = static_cast<const MD_BLOCK_TD_DETAIL*>(detail)->align;
                out() += type == MD_BLOCK_TH ? "<th" : "<td";
                if (align == MD_ALIGN_LEFT) out() += " class=\"left\"";
                if (align == MD_ALIGN_CENTER) out() += " class=\"center\"";
                if (align == MD_ALIGN_RIGHT) out() += " class=\"right\"";
                out() += ">";
                break;
            }
            default: break;
        }
    }

    void leave(MD_BLOCKTYPE type, const void* detail) {
        if (type == MD_BLOCK_DOC) return;
        switch (type) {
            case MD_BLOCK_QUOTE: out() += "</blockquote>"; break;
            case MD_BLOCK_UL: out() += "</ul>"; break;
            case MD_BLOCK_OL: out() += "</ol>"; break;
            case MD_BLOCK_LI: out() += "</li>"; break;
            case MD_BLOCK_H: {
                const std::string level =
                    std::to_string(static_cast<const MD_BLOCK_H_DETAIL*>(detail)->level);
                std::string open = "<h" + level + " id=\"";
                escape(open, anchor(heading_text_));
                out().insert(heading_, open + "\">");
                out() += "</h" + level + ">";
                in_heading_ = false;
                break;
            }
            case MD_BLOCK_CODE:
                in_code_ = false;
                code();
                break;
            case MD_BLOCK_P: out() += "</p>"; break;
            case MD_BLOCK_TABLE: out() += "</table>"; break;
            case MD_BLOCK_THEAD: out() += "</thead>"; break;
            case MD_BLOCK_TBODY: out() += "</tbody>"; break;
            case MD_BLOCK_TR: out() += "</tr>"; break;
            case MD_BLOCK_TH: out() += "</th>"; break;
            case MD_BLOCK_TD: out() += "</td>"; break;
            default: break;
        }
        --depth_;
    }

    void enter(MD_SPANTYPE type, const void* detail) {
        if (images_ > 0) {
            if (type == MD_SPAN_IMG) ++images_;
            return; // 画像の説明の中では、文字だけを使う
        }
        switch (type) {
            case MD_SPAN_EM: out() += "<em>"; break;
            case MD_SPAN_STRONG: out() += "<strong>"; break;
            case MD_SPAN_DEL: out() += "<del>"; break;
            case MD_SPAN_CODE: out() += "<code>"; break;
            case MD_SPAN_A: {
                const auto& link = *static_cast<const MD_SPAN_A_DETAIL*>(detail);
                const std::string target = plain(link.href);
                out() += "<a";
                if (safe_target(target)) {
                    out() += " href=\"";
                    escape(out(), target);
                    out() += '"';
                }
                title(link.title);
                out() += ">";
                break;
            }
            case MD_SPAN_IMG: {
                const auto& image = *static_cast<const MD_SPAN_IMG_DETAIL*>(detail);
                const std::string source = plain(image.src);
                image_title_ = plain(image.title);
                out() += "<img";
                if (safe_target(source)) {
                    out() += " src=\"";
                    escape(out(), source);
                    out() += '"';
                }
                out() += " alt=\"";
                images_ = 1;
                break;
            }
            default: break;
        }
    }

    void leave(MD_SPANTYPE type) {
        if (images_ > 0) {
            if (type != MD_SPAN_IMG || --images_ > 0) return;
            out() += '"';
            if (!image_title_.empty()) {
                out() += " title=\"";
                escape(out(), image_title_);
                out() += '"';
            }
            out() += ">";
            return;
        }
        switch (type) {
            case MD_SPAN_EM: out() += "</em>"; break;
            case MD_SPAN_STRONG: out() += "</strong>"; break;
            case MD_SPAN_DEL: out() += "</del>"; break;
            case MD_SPAN_CODE: out() += "</code>"; break;
            case MD_SPAN_A: out() += "</a>"; break;
            default: break;
        }
    }

    void text(MD_TEXTTYPE type, std::string_view text) {
        // 渡されるのは、たいてい元の本文の中を指すビュー。まとまりの始まりの位置に使う。
        if (text.data() >= source_.data() && text.data() < source_.data() + source_.size()) {
            const auto at = static_cast<std::size_t>(text.data() - source_.data());
            if (!placed_) blocks_.back().begin = std::max(at, blocks_.back().begin);
            placed_ = true;
            last_ = std::max(last_, at + text.size());
        }
        if (in_code_) {
            code_ += text;
            return;
        }
        if (in_heading_ && type != MD_TEXT_BR && type != MD_TEXT_SOFTBR) heading_text_ += text;
        switch (type) {
            case MD_TEXT_NULLCHAR: out() += "\uFFFD"; break;
            case MD_TEXT_BR: out() += images_ > 0 ? " " : "<br>"; break;
            case MD_TEXT_SOFTBR: out() += images_ > 0 ? ' ' : '\n'; break;
            case MD_TEXT_ENTITY: out() += text; break; // &copy; のような書き方だけが来る
            default: escape(out(), text);
        }
    }

    void code() {
        out() += "<pre><code>";
        const std::size_t end = language_.find_first_of(" \t{,");
        const auto* const rules = rules_ ? rules_(language_.substr(0, end)) : nullptr;
        if (rules == nullptr) {
            escape(out(), code_);
        } else {
            std::vector<syntax::Span> spans;
            syntax::LexState state;
            syntax::lex(code_, *rules, state, 0, &spans);
            std::size_t at = 0;
            for (const auto& span : spans) {
                const auto name = class_of(span.role);
                if (name.empty() || span.begin < at || span.end > code_.size()) continue;
                escape(out(), std::string_view(code_).substr(at, span.begin - at));
                out() += "<span class=\"" + std::string(name) + "\">";
                escape(out(), std::string_view(code_).substr(span.begin, span.end - span.begin));
                out() += "</span>";
                at = span.end;
            }
            escape(out(), std::string_view(code_).substr(at));
        }
        out() += "</code></pre>";
    }

    void title(const MD_ATTRIBUTE& value) {
        if (value.size == 0) return;
        out() += " title=\"";
        escape(out(), plain(value));
        out() += '"';
    }

    /// 属性の中身。&amp; と番号の書き方は文字に直す。行き先を見分けるときに要る。
    static std::string plain(const MD_ATTRIBUTE& value) {
        std::string out;
        for (std::size_t i = 0; value.size > 0 && value.substr_offsets[i] < value.size; ++i) {
            const auto begin = value.substr_offsets[i];
            const std::string_view part{value.text + begin, value.substr_offsets[i + 1] - begin};
            if (value.substr_types[i] == MD_TEXT_ENTITY)
                out += entity(part);
            else if (value.substr_types[i] != MD_TEXT_NULLCHAR)
                out += part;
        }
        return out;
    }

    std::string_view source_;
    const RulesFor& rules_; // render の間だけ使う
    std::vector<Block> blocks_;
    std::size_t last_ = 0; // ここまで読んだ
    bool placed_ = false;  // いまのまとまりの始まりが分かったか
    int depth_ = 0;
    int images_ = 0;
    bool in_heading_ = false, in_code_ = false;
    std::size_t heading_ = 0; // 見出しの開始タグを入れる所
    std::string heading_text_, language_, code_, image_title_;
};

} // namespace

std::vector<Block> render(std::string_view source, const RulesFor& rules) {
    if (source.starts_with("\xEF\xBB\xBF")) source.remove_prefix(3);
    return WriterView(source, rules).run();
}

Patch difference(std::span<const Block> before, std::span<const Block> after) {
    const auto same = [&](std::size_t i, std::size_t j) { return before[i].html == after[j].html; };
    const std::size_t shorter = std::min(before.size(), after.size());
    Patch out;
    while (out.at < shorter && same(out.at, out.at)) ++out.at;
    std::size_t tail = 0;
    while (tail < shorter - out.at && same(before.size() - 1 - tail, after.size() - 1 - tail))
        ++tail;
    out.removed = before.size() - out.at - tail;
    out.added = after.size() - out.at - tail;
    return out;
}

} // namespace velox::markdown
