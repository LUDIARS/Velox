// Domain: search
#include "velox/search/pattern.h"

#include <re2/prefilter.h>
#include <re2/re2.h>
#define PCRE2_CODE_UNIT_WIDTH 8
#include "literal.h"
#include "velox/base/unicode.h"

#include <pcre2.h>

#include <algorithm>
#include <array>
#include <bit>
#include <utility>
#include <variant>

namespace velox::search {
namespace {

constexpr int kMaxGroups = 10; // $0 から $9

struct CodeDelete {
    void operator()(pcre2_code* code) const noexcept { pcre2_code_free(code); }
};
struct DataDelete {
    void operator()(pcre2_match_data* data) const noexcept { pcre2_match_data_free(data); }
};
struct ContextDelete {
    void operator()(pcre2_match_context* context) const noexcept {
        pcre2_match_context_free(context);
    }
};
using Code = std::unique_ptr<pcre2_code, CodeDelete>;
using MatchData = std::unique_ptr<pcre2_match_data, DataDelete>;
using Context = std::unique_ptr<pcre2_match_context, ContextDelete>;

const unsigned char* units(std::string_view text) noexcept {
    return std::bit_cast<const unsigned char*>(text.data());
}

bool ascii(std::string_view text) noexcept {
    return std::ranges::all_of(text, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}

/// 前後が単語の途中でないか。日本語の文字は種類の変わり目を境目とみなす。
bool at_word_edges(std::string_view bytes, const Match& match) {
    const auto before_kind = [&](std::size_t at) {
        return base::classify(
            base::decode_utf8(bytes.substr(base::floor_boundary(bytes, at - 1))).value);
    };
    const auto kind = [&](std::size_t at) {
        return base::classify(base::decode_utf8(bytes.substr(at)).value);
    };
    const auto joined = [](base::CharClass a, base::CharClass b) {
        return a == b && a != base::CharClass::Space && a != base::CharClass::Punctuation;
    };
    if (match.begin > 0 && joined(before_kind(match.begin), kind(match.begin))) return false;
    return match.end >= bytes.size() || !joined(before_kind(match.end), kind(match.end));
}

/// 正規表現のどの一致にも必ず入っている、いちばん長い文字列 (小文字の ASCII)。無ければ空。
/// folded は、大文字と小文字を区別しない所があるとき。
std::string needed_in(re2::Prefilter& filter, bool folded) {
    std::string longest;
    if (filter.op() == re2::Prefilter::ATOM) {
        // K (ケルビン) と ſ は ASCII の k と s にも一致するので、その 2 文字では切る。
        std::string run;
        for (const char c : filter.atom() + '\0') {
            if (c >= ' ' && static_cast<unsigned char>(c) < 0x7F &&
                !(folded && (c == 'k' || c == 's'))) {
                run += c;
                continue;
            }
            if (run.size() > longest.size()) longest = run;
            run.clear();
        }
    } else if (filter.op() == re2::Prefilter::AND) {
        for (auto* const part : *filter.subs())
            if (std::string one = needed_in(*part, folded); one.size() > longest.size())
                longest = std::move(one);
    }
    return longest;
}

/// 先に探しておくと速くなる文字列。無ければ nullopt。
std::optional<Literal> needed(const re2::RE2& re, const std::string& source, bool match_case) {
    constexpr std::size_t kShortest = 3;
    // 数で書いた文字や ASCII のほかの文字は、小文字にすると別の文字になることがある。
    if (!ascii(source) || source.contains("\\x")) return std::nullopt;
    const std::unique_ptr<re2::Prefilter> filter(re2::Prefilter::FromRE2(&re));
    if (!filter) return std::nullopt;
    std::string text = needed_in(*filter, !match_case || source.contains("(?"));
    if (text.size() < kShortest) return std::nullopt;
    return Literal(std::move(text), false);
}

/// RE2 の誤りの文を日本語にする。
std::string describe(re2::RE2::ErrorCode code) {
    switch (code) {
        case re2::RE2::ErrorBadEscape: return "使えない \\ の書き方です";
        case re2::RE2::ErrorBadCharClass:
        case re2::RE2::ErrorBadCharRange: return "[ ] の中の書き方が違います";
        case re2::RE2::ErrorMissingBracket: return "[ に対応する ] がありません";
        case re2::RE2::ErrorMissingParen: return "( に対応する ) がありません";
        case re2::RE2::ErrorUnexpectedParen: return ") に対応する ( がありません";
        case re2::RE2::ErrorTrailingBackslash: return "\\ の後に何もありません";
        case re2::RE2::ErrorRepeatArgument: return "* + ? { } の前に、繰り返すものがありません";
        case re2::RE2::ErrorRepeatSize: return "繰り返しの回数が大きすぎます";
        case re2::RE2::ErrorRepeatOp: return "繰り返しの記号が続いています";
        case re2::RE2::ErrorPatternTooLarge: return "式が大きすぎます";
        default: return "正規表現の書き方が違います";
    }
}

} // namespace

struct Pattern::Impl {
    std::variant<Literal, std::unique_ptr<re2::RE2>, Code> engine;
    bool regex = false;
    bool whole_word = false;
    std::optional<Literal> hint; // RE2 の一致に必ず入っている文字列

    using Groups = std::array<std::optional<Match>, kMaxGroups>;
    [[nodiscard]] std::optional<Match> next(std::string_view bytes, std::size_t from,
                                            Groups* groups) const;
    /// hint のある行だけを照合する。
    [[nodiscard]] std::optional<Match> next_hinted(const re2::RE2& re, std::string_view bytes,
                                                   std::size_t from) const;
};

std::optional<Match> Pattern::Impl::next_hinted(const re2::RE2& re, std::string_view bytes,
                                                std::size_t from) const {
    constexpr std::size_t kTries = 16;
    constexpr std::size_t kSparse = 512; // 候補の間がこれより狭ければ、続けて照合したほうが速い
    const std::size_t start = from;
    std::size_t end = bytes.size();
    for (std::size_t tried = 0; from <= bytes.size(); ++tried) {
        if (tried >= kTries && (from - start) / tried < kSparse) break;
        const std::size_t at = hint->find(bytes, from);
        if (at == std::string_view::npos) return std::nullopt;
        const std::size_t before = bytes.substr(0, at).rfind('\n');
        const std::size_t line = before == std::string_view::npos ? 0 : before + 1;
        end = std::min(bytes.find('\n', at), bytes.size());
        re2::StringPiece found;
        // 前後を見る式のために、行の外も渡しておく。
        if (re.Match({bytes.data(), bytes.size()}, std::max(line, from), end, re2::RE2::UNANCHORED,
                     &found, 1)) {
            const auto begin = static_cast<std::size_t>(found.data() - bytes.data());
            return Match{begin, begin + found.size()};
        }
        from = end + 1;
    }
    if (from > bytes.size()) return std::nullopt;
    re2::StringPiece found;
    if (!re.Match({bytes.data(), bytes.size()}, from, bytes.size(), re2::RE2::UNANCHORED, &found,
                  1))
        return std::nullopt;
    const auto begin = static_cast<std::size_t>(found.data() - bytes.data());
    return Match{begin, begin + found.size()};
}

std::optional<Match> Pattern::Impl::next(std::string_view bytes, std::size_t from,
                                         Groups* groups) const {
    if (const auto* literal = std::get_if<Literal>(&engine)) {
        const std::size_t at = literal->find(bytes, from);
        if (at == std::string_view::npos) return std::nullopt;
        return Match{at, at + literal->needle().size()};
    }
    if (const auto* re = std::get_if<std::unique_ptr<re2::RE2>>(&engine)) {
        if (hint && groups == nullptr) return next_hinted(**re, bytes, from);
        std::array<re2::StringPiece, kMaxGroups> parts;
        const int wanted =
            groups != nullptr ? std::min(kMaxGroups, (*re)->NumberOfCapturingGroups() + 1) : 1;
        if (!(*re)->Match({bytes.data(), bytes.size()}, from, bytes.size(), re2::RE2::UNANCHORED,
                          parts.data(), wanted))
            return std::nullopt;
        const auto place = [&](const re2::StringPiece& part) {
            const auto begin = static_cast<std::size_t>(part.data() - bytes.data());
            return Match{begin, begin + part.size()};
        };
        if (groups != nullptr)
            for (std::size_t i = 0; i < static_cast<std::size_t>(wanted); ++i)
                if (parts[i].data() != nullptr) (*groups)[i] = place(parts[i]);
        return place(parts[0]);
    }
    const auto& code = std::get<Code>(engine);
    // 照合の作業領域はスレッドごとに使い回す。大きさはどの式でも足りる数にする。
    thread_local const MatchData data(pcre2_match_data_create(64, nullptr));
    thread_local const Context context = [] {
        Context limits(pcre2_match_context_create(nullptr));
        // 後戻りの多い式で止まらなくなるのを防ぐ。
        pcre2_set_match_limit(limits.get(), 1'000'000);
        return limits;
    }();
    // JIT は後戻りの上限を超えると誤りを返す。そのときは一致なしとして次の行へ進める。
    const int count = pcre2_match(code.get(), units(bytes), bytes.size(), from, PCRE2_NO_UTF_CHECK,
                                  data.get(), context.get());
    if (count <= 0) return std::nullopt;
    const PCRE2_SIZE* const offsets = pcre2_get_ovector_pointer(data.get());
    if (groups != nullptr)
        for (std::size_t i = 0;
             i < std::min<std::size_t>(static_cast<std::size_t>(count), kMaxGroups); ++i)
            if (offsets[2 * i] != PCRE2_UNSET)
                (*groups)[i] = Match{offsets[2 * i], offsets[2 * i + 1]};
    // \K で始まりが終わりより後になる一致は使わない。
    return offsets[0] <= offsets[1] ? std::optional(Match{offsets[0], offsets[1]}) : std::nullopt;
}

Pattern::Pattern(std::shared_ptr<const Impl> impl) : impl_(std::move(impl)) {}
Pattern::~Pattern() = default;
Pattern::Pattern(Pattern&&) noexcept = default;
Pattern& Pattern::operator=(Pattern&&) noexcept = default;
Pattern::Pattern(const Pattern&) = default;
Pattern& Pattern::operator=(const Pattern&) = default;

std::expected<Pattern, PatternError> Pattern::compile(const Query& query) {
    if (query.text.empty())
        return std::unexpected(PatternError{"探す文字がありません", std::nullopt});
    const auto make = [&](auto engine, std::optional<Literal> hint = {}) {
        return Pattern(std::make_shared<const Impl>(
            Impl{std::move(engine), query.regex, query.whole_word, std::move(hint)}));
    };
    // 大文字と小文字を区別しない検索で ASCII のほかの文字があれば、文字の対応を知っている RE2
    // に任せる。
    if (!query.regex && (query.match_case || ascii(query.text)))
        return make(Literal(query.text, query.match_case));

    re2::RE2::Options options(re2::RE2::Quiet);
    options.set_literal(!query.regex);
    options.set_case_sensitive(query.match_case);
    options.set_never_nl(query.regex); // 行ごとに照合する
    options.set_max_mem(64 << 20);
    const std::string source = query.regex ? "(?m)" + query.text : query.text;
    auto re = std::make_unique<re2::RE2>(source, options);
    if (re->ok()) {
        auto hint = query.regex ? needed(*re, query.text, query.match_case) : std::nullopt;
        return make(std::move(re), std::move(hint));
    }

    // 先読み、後読み、後方参照などは PCRE2 で照合する。
    int error = 0;
    PCRE2_SIZE offset = 0;
    const std::uint32_t flags = PCRE2_UTF | PCRE2_MULTILINE | PCRE2_MATCH_INVALID_UTF |
                                (query.match_case ? 0U : PCRE2_CASELESS);
    Code code(pcre2_compile(units(query.text), query.text.size(), flags, &error, &offset, nullptr));
    if (!code)
        return std::unexpected(PatternError{describe(re->error_code()),
                                            std::min<std::size_t>(offset, query.text.size())});
    pcre2_jit_compile(code.get(), PCRE2_JIT_COMPLETE); // JIT が使えなくても、遅いだけで結果は同じ
    return make(std::move(code));
}

std::optional<Match> Pattern::find(std::string_view bytes, std::size_t from) const {
    while (from <= bytes.size()) {
        auto match = impl_->next(bytes, from, nullptr);
        if (!match) return std::nullopt;
        // PCRE2 には「改行に一致しない」という設定が無いので、またいだ一致は行の終わりで切る。
        if (impl_->regex) {
            const std::size_t newline =
                bytes.substr(match->begin, match->end - match->begin).find('\n');
            if (newline != std::string_view::npos) match->end = match->begin + newline;
            if (match->end > match->begin && bytes[match->end - 1] == '\r' &&
                match->end < bytes.size() && bytes[match->end] == '\n')
                --match->end;
        }
        if (match->end > match->begin && (!impl_->whole_word || at_word_edges(bytes, *match)))
            return match;
        // 空の一致や単語の途中の一致は飛ばし、次の文字から探し直す。
        if (match->begin >= bytes.size()) return std::nullopt;
        from = match->begin + base::decode_utf8(bytes.substr(match->begin)).length;
    }
    return std::nullopt;
}

std::string Pattern::expand(std::string_view bytes, const Match& match,
                            std::string_view replacement) const {
    if (!impl_->regex) return std::string(replacement);
    Impl::Groups groups{};
    // 前後を見る式もあるので、切り出さずに同じ場所で照合し直す。
    if (const auto again = impl_->next(bytes, match.begin, &groups);
        !again || again->begin != match.begin)
        groups[0] = match;
    std::string out;
    for (std::size_t i = 0; i < replacement.size(); ++i) {
        const char c = replacement[i];
        const char next = i + 1 < replacement.size() ? replacement[i + 1] : '\0';
        if (c == '$' && next >= '0' && next <= '9') {
            if (const auto& group = groups[static_cast<std::size_t>(next - '0')])
                out += bytes.substr(group->begin, group->end - group->begin);
            ++i;
        } else if (c == '$' && next == '$') {
            out += '$';
            ++i;
        } else if (c == '\\' && (next == 'n' || next == 't' || next == '\\')) {
            out += next == 'n' ? '\n' : next == 't' ? '\t' : '\\';
            ++i;
        } else {
            out += c;
        }
    }
    return out;
}

std::size_t Pattern::spans_lines() const noexcept {
    const auto* const literal = std::get_if<Literal>(&impl_->engine);
    return literal != nullptr && literal->needle().contains('\n') ? literal->needle().size() : 0;
}

std::string_view Pattern::engine() const noexcept {
    constexpr std::array<std::string_view, 3> kNames{"literal", "RE2", "PCRE2"};
    return kNames[impl_->engine.index()];
}

} // namespace velox::search
