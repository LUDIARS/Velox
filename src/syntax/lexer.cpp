// Domain: syntax
#include "velox/syntax/lexer.h"

#include <algorithm>
#include <array>
#include <utility>

namespace velox::syntax {
namespace {

using Inside = LexState::Inside;
constexpr std::size_t npos = std::string_view::npos;

constexpr bool word_start(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}
constexpr bool digit(char c) noexcept { return c >= '0' && c <= '9'; }
constexpr bool word(char c) noexcept { return word_start(c) || digit(c); }

bool contains(const std::vector<std::string>& sorted, std::string_view value) {
    return std::ranges::binary_search(sorted, value, std::less<>{},
                                      [](const std::string& s) { return std::string_view(s); });
}

/// 1 バイトごとに見る前に、何かの始まりになり得るバイトかを引く表。
class Starts {
public:
    explicit Starts(const LexerRules& rules) {
        const auto mark = [&](std::string_view text) {
            if (!text.empty()) table_[static_cast<unsigned char>(text.front())] = true;
        };
        for (const auto& comment : rules.line_comments) mark(comment);
        for (const auto& [open, close] : rules.block_comments) mark(open);
        for (const auto& [open, close] : rules.long_strings) mark(open);
        for (const char quote : rules.quotes) table_[static_cast<unsigned char>(quote)] = true;
    }
    [[nodiscard]] bool operator()(char c) const noexcept {
        return table_[static_cast<unsigned char>(c)];
    }

private:
    std::array<bool, 256> table_{};
};

class ReaderView {
public:
    ReaderView(std::string_view bytes, const LexerRules& rules, LexState& state, std::size_t base,
               std::vector<Span>* out)
        : bytes_(bytes),
          rules_(rules),
          state_(state),
          base_(base),
          out_(out),
          starts_(rules),
          line_start_(state.inside == Inside::None || state.inside == Inside::Directive) {}

    void run() {
        while (at_ < bytes_.size()) {
            if (state_.inside == Inside::Quoted)
                continue_quoted();
            else if (state_.inside != Inside::None && state_.inside != Inside::Directive)
                continue_long();
            else
                step();
        }
    }

private:
    void emit(std::size_t begin, std::size_t end, Role role, bool guessed = false) {
        if (out_ == nullptr || begin >= end) return;
        // 指令の行では、文字列とコメントのほかを 1 色にする。
        if (state_.inside == Inside::Directive && role != Role::Comment && role != Role::String)
            role = Role::Preprocessor;
        if (!out_->empty() && out_->back().role == role && out_->back().end == base_ + begin)
            out_->back().end = base_ + end;
        else
            out_->push_back({base_ + begin, base_ + end, role, guessed});
    }
    [[nodiscard]] bool starts(std::string_view text) const noexcept {
        return bytes_.substr(at_).starts_with(text);
    }

    /// 複数行にまたがるものの終わりまで進む。
    void continue_long() {
        const Inside inside = state_.inside;
        const std::string_view close =
            inside == Inside::Raw     ? std::string_view(state_.delimiter)
            : inside == Inside::Block ? std::string_view(rules_.block_comments[state_.which].second)
                                      : std::string_view(rules_.long_strings[state_.which].second);
        const std::size_t found = bytes_.find(close, at_);
        const std::size_t end = found == npos ? bytes_.size() : found + close.size();
        state_.inside = Inside::None; // 色は指令の行のものにしない
        emit(at_, end, inside == Inside::Block ? Role::Comment : Role::String);
        at_ = end;
        if (found == npos)
            state_.inside = inside;
        else
            state_ = {};
    }

    bool try_comment() {
        for (const auto& comment : rules_.line_comments)
            if (starts(comment)) {
                const std::size_t end = std::min(bytes_.find('\n', at_), bytes_.size());
                emit(at_, end, Role::Comment);
                at_ = end;
                return true;
            }
        return try_open(rules_.block_comments, Inside::Block, Role::Comment) ||
               try_open(rules_.long_strings, Inside::Long, Role::String);
    }
    bool try_open(const std::vector<std::pair<std::string, std::string>>& pairs, Inside inside,
                  Role role) {
        for (std::size_t i = 0; i < pairs.size(); ++i)
            if (starts(pairs[i].first)) {
                emit(at_, at_ + pairs[i].first.size(), role);
                at_ += pairs[i].first.size();
                state_ = {.inside = inside,
                          .which = static_cast<std::uint8_t>(i),
                          .directive = false,
                          .delimiter = {}};
                return true;
            }
        return false;
    }

    /// 文字列。閉じていなければ行の終わりまで。行末の \ では次の行へ続く。
    void quoted(std::size_t begin) {
        const char quote = bytes_[at_++];
        rest_of_quoted(begin, quote);
    }
    void continue_quoted() {
        const char quote = static_cast<char>(state_.which);
        state_ = {.inside = state_.directive ? Inside::Directive : Inside::None,
                  .which = 0,
                  .directive = false,
                  .delimiter = {}};
        rest_of_quoted(at_, quote);
    }
    void rest_of_quoted(std::size_t begin, char quote) {
        while (at_ < bytes_.size() && bytes_[at_] != quote && bytes_[at_] != '\n') {
            if (bytes_[at_] != '\\') {
                ++at_;
                continue;
            }
            ++at_;
            const std::size_t line = starts("\r\n") ? at_ + 1 : at_;
            if (line >= bytes_.size() || bytes_[line] != '\n') {
                at_ = std::min(at_ + 1, bytes_.size());
                continue;
            }
            at_ = line + 1;
            emit(begin, at_, Role::String);
            state_ = {.inside = Inside::Quoted,
                      .which = static_cast<std::uint8_t>(quote),
                      .directive = state_.inside == Inside::Directive,
                      .delimiter = {}};
            return;
        }
        if (at_ < bytes_.size() && bytes_[at_] == quote) ++at_;
        emit(begin, at_, Role::String);
    }

    void number() {
        const std::size_t begin = at_;
        while (at_ < bytes_.size() &&
               (word(bytes_[at_]) || bytes_[at_] == '.' || bytes_[at_] == '\'' ||
                ((bytes_[at_] == '+' || bytes_[at_] == '-') &&
                 (bytes_[at_ - 1] == 'e' || bytes_[at_ - 1] == 'E') &&
                 !bytes_.substr(begin).starts_with("0x"))))
            ++at_;
        emit(begin, at_, Role::Number);
    }

    void identifier() {
        const std::size_t begin = at_;
        while (at_ < bytes_.size() && word(bytes_[at_])) ++at_;
        const std::string_view name = bytes_.substr(begin, at_ - begin);
        const char next = at_ < bytes_.size() ? bytes_[at_] : '\0';
        if (next == '"' && rules_.raw_strings && name.ends_with('R') && name.size() <= 3) {
            // 印は 16 文字までで、空白や改行は入らない。
            const std::size_t open = bytes_.find_first_of("( )\\\t\r\n", at_);
            if (open != npos && open - at_ <= 17 && bytes_[open] == '(') {
                std::string close =
                    ")" + std::string(bytes_.substr(at_ + 1, open - at_ - 1)) + "\"";
                emit(begin, open + 1, Role::String);
                at_ = open + 1;
                state_ = {.inside = Inside::Raw,
                          .which = 0,
                          .directive = false,
                          .delimiter = std::move(close)};
                return;
            }
        }
        // u8"..." や f"..." の、文字列の前に付く印。
        if (next != '\0' && name.size() <= 2 && rules_.quotes.contains(next) &&
            !contains(rules_.keywords, name) &&
            std::ranges::none_of(rules_.long_strings,
                                 [&](const auto& pair) { return starts(pair.first); })) {
            quoted(begin);
            return;
        }
        if (out_ == nullptr) return;
        if (contains(rules_.keywords, name))
            emit(begin, at_, Role::Keyword);
        else if (contains(rules_.types, name))
            emit(begin, at_, Role::Type);
        else if (contains(rules_.constants, name))
            emit(begin, at_, Role::Constant);
        else if (next == '(')
            emit(begin, at_, Role::Function, true);
        else if (rules_.uppercase_types && name[0] >= 'A' && name[0] <= 'Z' && name.size() > 1)
            emit(begin, at_, Role::Type, true);
        else if (state_.inside == Inside::Directive)
            emit(begin, at_, Role::Preprocessor);
    }

    void step() {
        const char c = bytes_[at_];
        if (c == '\n') {
            // 行末の \ で指令が次の行へ続く。
            const std::size_t before = at_ > 0 && bytes_[at_ - 1] == '\r' ? at_ - 1 : at_;
            if (state_.inside == Inside::Directive && !(before > 0 && bytes_[before - 1] == '\\'))
                state_ = {};
            line_start_ = true;
            ++at_;
            return;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            ++at_;
            return;
        }
        const bool first = std::exchange(line_start_, false);
        if (first && c == '#' && rules_.preprocessor && state_.inside == Inside::None) {
            state_.inside = Inside::Directive;
            emit(at_, at_ + 1, Role::Preprocessor);
            ++at_;
            return;
        }
        if (starts_(c)) {
            if (try_comment()) return;
            // C++ の 1'000 や文字の接頭辞は number と identifier が先に読むので、ここに来る '
            // は文字の始まり。
            if (rules_.quotes.contains(c)) {
                quoted(at_);
                return;
            }
        }
        if (digit(c)) {
            number();
            return;
        }
        if (word_start(c)) {
            identifier();
            return;
        }
        if (state_.inside == Inside::Directive) emit(at_, at_ + 1, Role::Preprocessor);
        ++at_;
    }

    std::string_view bytes_;
    const LexerRules& rules_;
    LexState& state_;
    std::size_t base_;
    std::vector<Span>* out_;
    Starts starts_;
    std::size_t at_ = 0;
    bool line_start_; // まだ空白しか読んでいない行か
};

} // namespace

LexerRules prepared(LexerRules rules) {
    for (auto* const words : {&rules.keywords, &rules.types, &rules.constants})
        std::ranges::sort(*words);
    // 長い書き方を先に試す ("/**" と "/*" など)。
    std::ranges::stable_sort(rules.line_comments, std::greater<>{}, &std::string::size);
    return rules;
}

void lex(std::string_view bytes, const LexerRules& rules, LexState& state, std::size_t base,
         std::vector<Span>* out) {
    ReaderView(bytes, rules, state, base, out).run();
}

} // namespace velox::syntax
