// Domain: voice
#include "velox/voice/spoken.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <utility>

namespace velox::voice {
namespace {

/// 1 文字の長さ (バイト)。
std::size_t length_at(std::string_view text, std::size_t at) {
    const auto lead = static_cast<unsigned char>(text[at]);
    const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    return std::min(length, text.size() - at);
}

/// 長さを変えずに、カタカナをひらがなに、英字を小文字にする。
std::string loosened(std::string_view text) {
    std::string out(text);
    for (std::size_t at = 0; at < out.size(); at += length_at(out, at)) {
        const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(out[at + i]); };
        if (out[at] >= 'A' && out[at] <= 'Z') out[at] = static_cast<char>(out[at] + 32);
        if (length_at(out, at) != 3 || byte(0) != 0xE3) continue;
        const int code = 0x3000 | ((byte(1) & 0x3F) << 6) | (byte(2) & 0x3F);
        if (code < 0x30A1 || code > 0x30F6) continue;
        const int hiragana = code - 0x60;
        out[at + 1] = static_cast<char>(0x80 | ((hiragana >> 6) & 0x3F));
        out[at + 2] = static_cast<char>(0x80 | (hiragana & 0x3F));
    }
    return out;
}

constexpr std::array<std::string_view, 6> kPauses{"、", "。", "，", "．", "　", "・"};

std::optional<std::string_view> pause_at(std::string_view text) {
    for (const auto pause : kPauses)
        if (text.starts_with(pause)) return pause;
    return std::nullopt;
}

/// 全角の英数字と記号を半角にする。
std::string narrowed(std::string_view text) {
    std::string out;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t length = length_at(text, at);
        const auto part = text.substr(at, length);
        at += length;
        if (length == 3 && part.starts_with("\xEF")) {
            const int code = 0xF000 | ((static_cast<unsigned char>(part[1]) & 0x3F) << 6) |
                             (static_cast<unsigned char>(part[2]) & 0x3F);
            if (code >= 0xFF01 && code <= 0xFF5E) {
                out += static_cast<char>(code - 0xFF01 + '!');
                continue;
            }
        }
        out += part;
    }
    return out;
}

/// 文字をつなぎながら、間の空白を整える。
class Joiner {
public:
    /// 話した言葉そのもの。
    void text(std::string_view part) {
        settle(space_);
        out_ += part;
        tight_ = false;
    }
    void gap() { space_ = space_ || !tight_; }
    void word(std::string_view typed) {
        if (typed == " ") {
            space_ = wanted_ = true;
            return;
        }
        if (typed == "\n") {
            space_ = wanted_ = false;
            tight_ = true;
            out_ += typed;
            return;
        }
        const bool before = typed.starts_with(' ');
        const bool after = typed.ends_with(' ');
        while (typed.starts_with(' ')) typed.remove_prefix(1);
        while (typed.ends_with(' ')) typed.remove_suffix(1);
        settle(before || wanted_);
        if (typed.empty()) return;
        out_ += typed;
        space_ = wanted_ = after;
        // 閉じる記号の後ろは、話した言葉の切れ目に任せる。
        tight_ = !after && !(typed.size() == 1 && std::string_view(")]}>").contains(typed.front()));
    }
    [[nodiscard]] std::string finish() && { return std::move(out_); }

private:
    void settle(bool space) {
        if (space && !out_.empty() && !out_.ends_with('\n')) out_ += ' ';
        space_ = wanted_ = false;
    }
    std::string out_;
    bool space_ = false;  // 話した言葉の切れ目
    bool wanted_ = false; // 記号が求めた空白
    bool tight_ = false;  // 直前が、後ろを空けない記号
};

bool starts_with_any(std::string_view& text, std::span<const std::string_view> heads) {
    for (const auto head : heads)
        if (text.starts_with(head)) {
            text.remove_prefix(head.size());
            return true;
        }
    return false;
}

/// 先頭の区切りを飛ばす。区切りがあったか、文字が尽きていれば true。
bool skip_pause(std::string_view& text) {
    const std::size_t before = text.size();
    while (!text.empty()) {
        if (const auto pause = pause_at(text))
            text.remove_prefix(pause->size());
        else if (std::string_view(" ,.:").contains(text.front()))
            text.remove_prefix(1);
        else
            break;
    }
    return text.size() < before || text.empty();
}

std::string without_ending(std::string_view text) {
    while (!text.empty()) {
        const auto ending = std::ranges::find_if(
            kPauses, [&](std::string_view pause) { return text.ends_with(pause); });
        if (ending != kPauses.end())
            text.remove_suffix(ending->size());
        else if (std::string_view(" .,").contains(text.back()))
            text.remove_suffix(1);
        else
            break;
    }
    return std::string(text);
}

std::string digits_of(std::string_view text) {
    const std::string plain = narrowed(text);
    std::string out;
    for (const char c : plain)
        if (c >= '0' && c <= '9') out += c;
    return out;
}

} // namespace

std::span<const Word> known_words() {
    static const std::vector<Word> kWords{
        {"かっこ", "("},
        {"括弧", "("},
        {"かっこ閉じ", ")"},
        {"かっことじ", ")"},
        {"かっこ閉じる", ")"},
        {"括弧閉じ", ")"},
        {"括弧閉じる", ")"},
        {"閉じかっこ", ")"},
        {"とじかっこ", ")"},
        {"閉じ括弧", ")"},
        {"波かっこ", " {"},
        {"波括弧", " {"},
        {"中かっこ", " {"},
        {"中括弧", " {"},
        {"波かっこ閉じ", "}"},
        {"波括弧閉じ", "}"},
        {"中かっこ閉じ", "}"},
        {"中括弧閉じ", "}"},
        {"角かっこ", "["},
        {"角括弧", "["},
        {"角かっこ閉じ", "]"},
        {"角括弧閉じ", "]"},
        {"山かっこ", "<"},
        {"山括弧", "<"},
        {"山かっこ閉じ", ">"},
        {"山括弧閉じ", ">"},
        {"セミコロン", "; "},
        {"コロン", ": "},
        {"コロンコロン", "::"},
        {"カンマ", ", "},
        {"コンマ", ", "},
        {"ドット", "."},
        {"ピリオド", "."},
        {"アロー", "->"},
        {"矢印", "->"},
        {"イコール", " = "},
        {"イコールイコール", " == "},
        {"ノットイコール", " != "},
        {"小なりイコール", " <= "},
        {"大なりイコール", " >= "},
        {"小なり", " < "},
        {"大なり", " > "},
        {"プラス", " + "},
        {"プラスプラス", "++"},
        {"プラスイコール", " += "},
        {"マイナス", " - "},
        {"マイナスマイナス", "--"},
        {"マイナスイコール", " -= "},
        {"アスタリスク", " * "},
        {"スラッシュ", "/"},
        {"スラッシュスラッシュ", "// "},
        {"バックスラッシュ", "\\"},
        {"パーセント", " % "},
        {"アンパサンド", "&"},
        {"アンドアンド", " && "},
        {"オアオア", " || "},
        {"パイプ", " | "},
        {"ハット", " ^ "},
        {"チルダ", "~"},
        {"エクスクラメーション", "!"},
        {"びっくりマーク", "!"},
        {"クエスチョン", " ? "},
        {"はてな", " ? "},
        {"シャープ", "#"},
        {"アットマーク", "@"},
        {"ドルマーク", "$"},
        {"アンダースコア", "_"},
        {"アンダーバー", "_"},
        {"ハイフン", "-"},
        {"ダブルクォート", "\""},
        {"ダブルクォーテーション", "\""},
        {"シングルクォート", "'"},
        {"シングルクォーテーション", "'"},
        {"バッククォート", "`"},
        {"改行", "\n"},
        {"タブ", "\t"},
        {"スペース", " "},
    };
    return kWords;
}

std::string cleaned(std::string_view heard) {
    constexpr std::array<std::pair<std::string_view, std::string_view>, 4> kNotes{
        {{"[", "]"}, {"(", ")"}, {"（", "）"}, {"【", "】"}}};
    const auto trim = [](std::string_view text) {
        while (!text.empty() && static_cast<unsigned char>(text.front()) <= ' ')
            text.remove_prefix(1);
        while (!text.empty() && static_cast<unsigned char>(text.back()) <= ' ')
            text.remove_suffix(1);
        return text;
    };
    heard = trim(heard);
    if (heard.starts_with("♪")) return {};
    // 声が無いときに、全体が [音楽] や (拍手) のような説明だけになる。
    for (const auto& [open, close] : kNotes)
        if (heard.starts_with(open) && heard.ends_with(close) &&
            heard.find(close) == heard.size() - close.size())
            return {};
    return std::string(heard);
}

std::string to_code(std::string_view said, std::span<const Word> words) {
    const std::string plain = narrowed(said);
    const std::string loose = loosened(plain);
    std::vector<std::pair<std::string, const Word*>> table;
    for (const auto& list : {words, known_words()})
        for (const auto& word : list) table.emplace_back(loosened(word.said), &word);
    Joiner out;
    for (std::size_t at = 0; at < plain.size();) {
        const std::string_view rest = std::string_view(loose).substr(at);
        const Word* found = nullptr;
        std::size_t longest = 0;
        for (const auto& [key, word] : table)
            if (key.size() > longest && rest.starts_with(key)) {
                longest = key.size();
                found = word;
            }
        if (found != nullptr) {
            out.word(found->typed);
            at += longest;
        } else if (plain[at] == ' ') {
            out.gap();
            ++at;
        } else if (const auto pause = pause_at(rest)) {
            out.gap();
            at += pause->size();
        } else {
            const std::size_t length = length_at(plain, at);
            out.text(std::string_view(plain).substr(at, length));
            at += length;
        }
    }
    return std::move(out).finish();
}

std::string code_hint() {
    return "int count イコール 0 セミコロン。if かっこ x 小なり 10 かっこ閉じ 波かっこ 改行。";
}

std::string folded(std::string_view text) {
    const std::string loose = loosened(narrowed(text));
    std::string out;
    for (std::size_t at = 0; at < loose.size();) {
        if (const auto pause = pause_at(std::string_view(loose).substr(at))) {
            at += pause->size();
            continue;
        }
        const std::size_t length = length_at(loose, at);
        if (length > 1 || !std::string_view(" ,.:;!?()/").contains(loose[at]))
            out += loose.substr(at, length);
        at += length;
    }
    return out;
}

std::string named(std::string_view said) {
    constexpr std::array<std::string_view, 12> kEndings{
        "を開いて", "を開く", "を出して",     "を出す", "を表示して", "を表示",
        "をして",   "をする", "してください", "して",   "する",       "を"};
    std::string out = without_ending(said);
    for (const auto ending : kEndings)
        if (out.size() > ending.size() && out.ends_with(ending)) {
            out.resize(out.size() - ending.size());
            break;
        }
    return out;
}

std::optional<std::size_t> match_title(std::string_view said,
                                       std::span<const std::string_view> titles) {
    const std::array<std::string, 2> names{folded(without_ending(said)), folded(named(said))};
    std::vector<std::string> known;
    for (const auto title : titles) known.push_back(folded(title.substr(0, title.find(" ("))));
    for (const auto& name : names)
        if (const auto same = std::ranges::find(known, name); same != known.end())
            return static_cast<std::size_t>(same - known.begin());
    if (names[1].size() < 6) return std::nullopt; // 1 文字では、たまたま含むことが多い
    const auto holds = [&](const std::string& title) { return title.contains(names[1]); };
    const auto first = std::ranges::find_if(known, holds);
    if (first == known.end() || std::find_if(std::next(first), known.end(), holds) != known.end())
        return std::nullopt;
    return static_cast<std::size_t>(first - known.begin());
}

Order parse_order(std::string_view said, bool asked) {
    using Kind = Order::Kind;
    struct HeadsView {
        Kind kind;
        std::span<const std::string_view> heads; // 長いものから
    };
    static constexpr std::array<std::string_view, 5> kProject{
        "プロジェクト検索", "プロジェクトを検索", "プロジェクト全体から検索", "全体検索",
        "全体から検索"};
    static constexpr std::array<std::string_view, 2> kFind{"検索", "けんさく"};
    static constexpr std::array<std::string_view, 6> kAsk{"AI",   "ai",       "Ai",
                                                          "ＡＩ", "エーアイ", "えーあい"};
    for (const auto& [kind, heads] : {HeadsView{Kind::FindInProject, kProject},
                                      HeadsView{Kind::Find, kFind}, HeadsView{Kind::Ask, kAsk}}) {
        std::string_view rest = said;
        if (!starts_with_any(rest, heads)) continue;
        const bool paused = skip_pause(rest);
        if (!asked && (!paused || rest.empty())) return {};
        // 「AIRPLANE」のように、英字が続くものは別の言葉。
        if (kind == Kind::Ask && !paused && !rest.empty() &&
            static_cast<unsigned char>(rest.front()) < 0x80)
            continue;
        if (asked && !paused) {
            constexpr std::array<std::string_view, 3> kParticles{"して", "に", "で"};
            starts_with_any(rest, kParticles);
            skip_pause(rest);
        }
        return {kind, kind == Kind::Ask ? std::string(rest) : without_ending(rest)};
    }
    if (!asked) return {};
    const std::string name = without_ending(said);
    if (name.empty()) return {};
    const std::string number = digits_of(name);
    const std::string loose = folded(name);
    if (!number.empty() && number.size() < 10 &&
        (loose == number + "行" || loose == number + "行目" || loose == "行" + number ||
         loose == number + "行へ" || loose == number + "行目へ" || loose == number + "行目に移動" ||
         loose == number + "行目へ移動"))
        return {Kind::GoToLine, number};
    return {Kind::Other, name};
}

} // namespace velox::voice
