// Domain: syntax
#include "velox/syntax/highlighter.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

namespace velox::syntax {
namespace {

constexpr std::size_t kAtOnce = 2 * LexStates::kSpacing; // UI スレッドで読み進める長さ
constexpr std::size_t kSlice = 4 * 1024 * 1024;          // 裏の 1 回の仕事で読み進める長さ
constexpr std::size_t kMargin = 48 * 1024;               // 見えている所の前後に、先に調べておく長さ
constexpr std::size_t kMostVisible = 256 * 1024;         // 一度に色を付ける長さ

Window widened(const Window& window, std::size_t size) noexcept {
    return {window.begin > kMargin ? window.begin - kMargin : 0,
            std::min(size, window.end + kMargin)};
}

} // namespace

struct Highlighter::State : std::enable_shared_from_this<State> {
    State(base::JobPool& jobs, base::Mailbox& box) : pool(jobs), mailbox(box) {}

    base::JobPool& pool;
    base::Mailbox& mailbox;
    base::CancelFlag cancel;   // 本文が追えないほど変わったか、要らなくなった
    base::CancelFlag replaced; // 言語が変わったか、要らなくなった

    std::string language;
    std::shared_ptr<const LexerRules> rules = std::make_shared<LexerRules>();
    const Grammar* grammar = nullptr;
    bool preparing = false; // 文法を用意している

    std::uint64_t version = 0; // 追いついている版。0 ならまだ
    LexStates states;
    bool lexing = false;

    // 全体の構文木と、それを作った版
    Tree tree;
    text::Text tree_text;
    std::uint64_t tree_version = 0;
    std::optional<editor::Change> since_tree;    // tree_version からの変更
    std::optional<editor::Change> since_parsing; // いま解析している版からの変更
    bool parsing = false;

    // 名前の役割。window の中を調べてあり、編集のたびにずらす。
    std::vector<Span> names;
    Window window;
    std::uint64_t names_version = 0;
    std::optional<editor::Change> since_names; // 調べたあとの変更。この範囲は推測で補う
    bool from_whole = false;                   // 全体の木から調べた
    bool naming = false;
    Window wanted;

    std::vector<Span> out;
    Window out_window;
    bool stale = true;

    void restart() {
        cancel.cancel();
        cancel = {};
        version = 0;
        lexing = parsing = naming = false;
        forget();
    }
    void forget() {
        states.reset();
        tree.reset();
        tree_text = {};
        tree_version = 0;
        since_tree.reset();
        since_parsing.reset();
        names.clear();
        window = {};
        names_version = 0;
        since_names.reset();
        from_whole = false;
        stale = true;
    }

    void follow(const editor::Document& document);
    void lex_ahead(const editor::Document& document);
    void parse(const editor::Document& document);
    void find_names(const editor::Document& document);
    void compose(const text::Text& text, const Window& visible);
    /// この版の全体の木がある、または、これから作れる。
    [[nodiscard]] bool whole(const text::Text& text) const noexcept {
        return grammar != nullptr && text.size() <= kWholeTree;
    }

    /// work を裏で行い、結果を UI スレッドの apply へ渡す。その間に restart されたら捨てる。
    template <typename Work, typename Apply>
    void run(base::Priority priority, const base::CancelFlag& flag, Work work, Apply apply) {
        pool.submit(priority, [weak = weak_from_this(), &box = mailbox, flag,
                               work = std::move(work), apply = std::move(apply)]() mutable {
            if (flag.cancelled()) return;
            auto result = std::make_shared<decltype(work())>(work());
            box.post([weak = std::move(weak), flag, result, apply = std::move(apply)] {
                const auto self = weak.lock();
                if (self && !flag.cancelled()) apply(*self, std::move(*result));
            });
        });
    }
};

void Highlighter::State::follow(const editor::Document& document) {
    if (version == document.version()) return;
    const auto change = document.changes_since(version);
    if (!change) {
        // 追えないほど変わった。最初から。
        restart();
        version = document.version();
        return;
    }
    version = document.version();
    stale = true;
    states.apply(*change);
    std::erase_if(names, [&](const Span& span) {
        return span.begin >= change->begin && span.end <= change->old_end &&
               change->begin != change->old_end;
    });
    for (auto& span : names) {
        span.begin = editor::shifted(span.begin, *change);
        span.end = editor::shifted(span.end, *change);
    }
    window = {editor::shifted(window.begin, *change), editor::shifted(window.end, *change)};
    for (auto* const since : {&since_names, &since_tree, &since_parsing})
        *since = *since ? editor::merge(**since, *change) : *change;
}

void Highlighter::State::lex_ahead(const editor::Document& document) {
    const auto& text = document.text();
    if (lexing || states.advance(text, *rules, kAtOnce)) return;
    lexing = true;
    run(
        base::Priority::Normal, cancel,
        [text, rules = rules, states = states]() mutable {
            states.advance(text, *rules, kSlice);
            return std::move(states);
        },
        [version = version](State& self, LexStates&& result) {
            self.lexing = false;
            if (self.version != version) return; // 編集された。手元の状態から続ける
            self.states = std::move(result);
            self.stale = true;
        });
}

void Highlighter::State::parse(const editor::Document& document) {
    const auto& text = document.text();
    // 木に渡す行と桁のために、行の数え上げを待つ。
    if (parsing || !whole(text) || !text.counted() || (tree && tree_version == version)) return;
    parsing = true;
    since_parsing.reset();
    const auto change = tree ? since_tree : std::nullopt;
    run(
        base::Priority::Low, cancel,
        [text, change, flag = cancel, grammar = grammar, before = change ? tree : nullptr,
         old = tree_text] {
            return change ? grammar->update(before, old, text, *change, flag)
                          : grammar->parse(text, flag);
        },
        [text, version = version](State& self, Tree&& result) {
            self.parsing = false;
            if (!result) return;
            self.since_tree = std::exchange(self.since_parsing, std::nullopt);
            self.tree = std::move(result);
            self.tree_text = text;
            self.tree_version = version;
        });
}

void Highlighter::State::find_names(const editor::Document& document) {
    if (naming || grammar == nullptr) return;
    const auto& text = document.text();
    const bool current = names_version == version && window.covers(wanted);
    const bool ready = tree && tree_version == version;
    if (current && (from_whole || !ready)) return;
    // 全体の木がもうすぐ追いつくなら、それを待つ。
    if (whole(text) && tree && !ready) return;
    naming = true;
    const Window area = widened(wanted, text.size());
    run(
        base::Priority::High, cancel,
        [text, area, flag = cancel, grammar = grammar, tree = ready ? tree : nullptr] {
            return grammar->names(tree ? tree : grammar->parse_window(text, area, flag), text,
                                  area);
        },
        [area, ready, version = version](State& self, std::vector<Span>&& result) {
            self.naming = false;
            if (self.version != version) return;
            self.names = std::move(result);
            self.window = area;
            self.names_version = version;
            self.since_names.reset();
            self.from_whole = ready;
            self.stale = true;
        });
}

void Highlighter::State::compose(const text::Text& text, const Window& visible) {
    out.clear();
    out_window = visible;
    stale = false;
    std::string scratch;
    const auto mark = states.before(text, visible.begin);
    LexState state = mark.state;
    // 見えている行の始まりまでは、状態だけを進める。
    const std::size_t line =
        std::max(mark.at, visible.begin - std::min(visible.begin, LexStates::kSpacing));
    const std::size_t newline =
        visible.begin > line ? text.find_newline(line, visible.begin) : text::Text::npos;
    std::size_t begin = mark.at;
    if (newline != text::Text::npos && newline + 1 > begin) {
        lex(text.view(begin, newline + 1, scratch), *rules, state, begin, nullptr);
        begin = newline + 1;
    }
    std::vector<Span> lexed;
    lex(text.view(begin, visible.end, scratch), *rules, state, begin, &lexed);

    const auto edited = [&](const Span& span) {
        return since_names && span.end >= since_names->begin && span.begin <= since_names->new_end;
    };
    const auto covered = [&](const Span& span) {
        return names_version != 0 && window.covers({span.begin, span.end}) && !edited(span);
    };
    std::erase_if(lexed, [&](const Span& span) {
        return span.end <= visible.begin || (span.guessed && covered(span));
    });
    // 名前の役割を、文字列やコメントに重ならない所へ挟む。
    auto name = std::ranges::upper_bound(names, visible.begin, {}, &Span::end);
    for (const auto& span : lexed) {
        for (; name != names.end() && name->end <= span.begin; ++name)
            if (name->begin < name->end) out.push_back(*name);
        while (name != names.end() && name->begin < span.end) ++name;
        out.push_back(span);
    }
    for (; name != names.end() && name->begin < visible.end; ++name)
        if (name->begin < name->end) out.push_back(*name);
}

Highlighter::Highlighter(base::JobPool& pool, base::Mailbox& mailbox)
    : state_(std::make_shared<State>(pool, mailbox)) {}
Highlighter::~Highlighter() {
    state_->cancel.cancel();
    state_->replaced.cancel();
}

void Highlighter::set_language(const std::string& name, const LexerRules& rules) {
    if (state_->language == name && *state_->rules == rules) return;
    state_->restart();
    state_->language = name;
    state_->rules = std::make_shared<LexerRules>(rules);
    state_->replaced.cancel();
    state_->replaced = {};
    state_->grammar = nullptr;
    state_->preparing = true;
    // 問い合わせの用意に数十 ms かかるので、裏で行う。
    state_->run(
        base::Priority::Normal, state_->replaced, [name] { return Grammar::find(name); },
        [](State& self, const Grammar* found) {
            self.grammar = found;
            self.preparing = false;
        });
}

const std::vector<Span>& Highlighter::spans(const editor::Document& document,
                                            const Window& visible) {
    auto& state = *state_;
    const auto& text = document.text();
    state.follow(document);
    state.wanted = {std::min(visible.begin, text.size()),
                    std::min({visible.end, visible.begin + kMostVisible, text.size()})};
    if (!state.states.complete(text)) state.lex_ahead(document);
    state.parse(document);
    state.find_names(document);
    if (state.stale || state.out_window != state.wanted) state.compose(text, state.wanted);
    return state.out;
}

bool Highlighter::settled(const editor::Document& document) const {
    const auto& state = *state_;
    if (state.version != document.version() || !state.states.complete(document.text()))
        return false;
    if (state.preparing) return false;
    if (state.grammar == nullptr) return true;
    return state.names_version == state.version && state.window.covers(state.wanted) &&
           (state.from_whole || !state.whole(document.text()));
}

} // namespace velox::syntax
