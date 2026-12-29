// Domain: application
// AI を使う操作。会話、選んだ所の書き換え、正規表現の候補、入力中の候補。
#include "app.h"
#include "text_format.h"
#include "velox/base/wide.h"
#include "velox/search/finder.h"
#include "velox/text/mapped_file.h"

#include <algorithm>
#include <utility>

namespace velox::app {
namespace {

constexpr std::size_t kMostContext = 60'000;          // 頼みと一緒に渡す長さ (バイト)
constexpr std::size_t kMostSelection = 40'000;        // 書き換えさせる長さ
constexpr std::size_t kLargestFile = 8 * 1024 * 1024; // 差分を作るファイルの大きさ
constexpr std::size_t kNearLines = 2;                 // 検索の結果の前後に付ける行

/// at から前へ、または後ろへ、およそ length バイト分の行。
std::string lines_before(const text::Text& text, std::size_t at, std::size_t length) {
    const std::size_t far = at - std::min(at, length);
    const std::size_t begin = far == 0 ? 0 : std::min(at, text.line_end(far) + 1);
    return text.slice(begin, at);
}
std::string lines_after(const text::Text& text, std::size_t at, std::size_t length) {
    const std::size_t far = std::min(text.size(), at + length);
    const std::size_t end = far == text.size() ? far : std::max(at, text.line_begin(far));
    return text.slice(at, end);
}

} // namespace

bool App::ai_ready(std::function<void()> then) {
    if (!assistant_.allowed(project_.root())) {
        show_notice(ui::Tone::Warning, "このプロジェクトは、AI に送らない設定です",
                    {answer("送ってよい",
                            [this, then] {
                                assistant_.allow(project_.root(), true);
                                then();
                            }),
                     answer("やめる", [] {})});
        return false;
    }
    if (assistant_.ready()) return true;
    ask_key(std::move(then));
    return false;
}

void App::ask_key(std::function<void()> then) {
    ui::Palette::Request request{
        .placeholder = "Claude の API キーを貼り付けて Enter (Esc でやめる)",
        .choices = {},
        .done = {},
        .changed = {}};
    if (appearance_.settings().ai.provider == settings::Ai::Provider::OpenAi)
        request.placeholder = "接続先の API キーを貼り付けて Enter (要らなければ空のまま)";
    request.secret = true;
    request.done = [this, then = std::move(then)](std::optional<std::size_t>,
                                                  const std::string& typed) {
        std::string key = typed;
        std::erase_if(key, [](char c) { return c <= ' ' || c >= 0x7F; });
        if (key.empty()) return;
        const auto stored = assistant_.set_key(std::move(key));
        if (!stored)
            show_notice(ui::Tone::Warning, stored.error());
        else if (!assistant_.completion())
            show_notice(ui::Tone::Good,
                        "鍵を Windows の資格情報マネージャーに入れました。入力が止まるたびに続きの"
                        "候補を出しますか。出すたびに、カーソルの前後のコードを送ります",
                        {answer("出す", [this] { assistant_.set_completion(true); }),
                         answer("出さない", [] {})});
        if (then) deferred_.emplace_back(then);
    };
    palette_.open(std::move(request));
    dirty_ = true;
}

ai::Workspace App::workspace() const {
    ai::Workspace out{.files = project_.files(), .index = symbols_.index(), .unsaved = {}};
    for (const auto& open : files_)
        if (open->modified() && !open->is_scratch())
            if (std::string path = project_.relative(open->path()); !path.empty())
                out.unsaved.emplace(std::move(path), open->document().text());
    return out;
}

void App::attach_selection() {
    const auto& active = file();
    const auto& text = active.document().text();
    const auto selection = active.document().selection();
    side_.context.clear();
    side_.context_name.clear();
    if (project_.is_results(active)) {
        attach_results();
        return;
    }
    if (selection.empty() || active.is_scratch()) return;
    const std::string path = project_.relative(active.path());
    if (ai::is_private(base::path_to_utf8(active.path().filename()))) {
        side_.context_name = "秘密を入れるファイルなので、選択は渡しません";
        return;
    }
    const std::size_t length = std::min(selection.end() - selection.begin(), kMostContext);
    const std::string lines =
        text.counted() ? ":" + std::to_string(text.line_of(selection.begin()) + 1) : std::string();
    side_.context_name = active.name() + lines + " から選んだ " + grouped(length) + " バイト";
    side_.context = "利用者が " + (path.empty() ? active.name() : path) + lines +
                    " から選んだ所:\n" + text.slice(selection.begin(), selection.begin() + length);
}

void App::attach_results() {
    const auto& document = file().document();
    const auto selection = document.selection();
    const auto& text = document.text();
    std::size_t lines = 0;
    std::size_t dropped = 0;
    std::map<std::string, std::vector<std::size_t>> places;
    if (selection.empty()) {
        for (const auto& one : project::parse_results(text.str()))
            if (one.line > 0) places[one.path].push_back(one.line);
    } else {
        for (std::size_t at = text.line_begin(selection.begin()); at <= selection.end();) {
            if (const auto one = project::location_at(text, at); one && one->line > 0)
                places[one->path].push_back(one->line);
            const std::size_t end = text.line_end(at);
            if (end >= text.size()) break;
            at = end + 1;
        }
    }
    side_.context = "プロジェクト全体の検索の結果 (前後の行も付けた):\n";
    for (const auto& [path, numbers] : places) {
        if (ai::is_private(path)) continue;
        const auto content =
            project::read_text(project_.root() / base::path_from_utf8(path), kLargestFile);
        if (!content) continue;
        const auto source = editor::split_lines(*content);
        std::string part = path + "\n";
        std::size_t shown = 0; // ここまでの行は、もう付けた
        for (const std::size_t number : numbers) {
            const std::size_t first =
                std::max(shown + 1, number - std::min(number - 1, kNearLines));
            for (std::size_t i = first; i <= std::min(number + kNearLines, source.size()); ++i) {
                part += std::to_string(i) + "\t" + std::string(source[i - 1]);
                if (!part.ends_with('\n')) part += '\n';
                shown = i;
            }
        }
        if (side_.context.size() + part.size() > kMostContext) {
            dropped += numbers.size();
            continue;
        }
        side_.context += part + "\n";
        lines += numbers.size();
    }
    side_.context_name = "検索の結果 " + grouped(lines) + " 行";
    if (dropped > 0) {
        side_.context += "(ほかに " + std::to_string(dropped) + " 行あるが、長いので省いた)\n";
        side_.context_name += " (長いので " + grouped(dropped) + " 行を省きました)";
    }
    if (lines == 0) {
        side_.context.clear();
        side_.context_name.clear();
    }
}

void App::open_chat() {
    if (!ai_ready([this] { open_chat(); })) return;
    attach_selection();
    side_.open = true;
    side_.focused = false;
    wanted_focus_ = ui::SideBar::kInput;
    dirty_ = true;
}

void App::send_chat() {
    if (side_.input.find_first_not_of(" \t") == std::string::npos || assistant_.chatting()) return;
    if (!ai_ready([this] { send_chat(); })) return;
    const std::string question = std::exchange(side_.input, {});
    std::string context = std::exchange(side_.context, {});
    const std::string with = std::exchange(side_.context_name, {});
    // 今見ている所は、いつも短く伝える。
    const auto& active = file();
    if (const std::string path = project_.relative(active.path()); !path.empty()) {
        const auto& text = active.document().text();
        context = "利用者が開いているファイル: " + path +
                  (text.counted()
                       ? " (カーソルは " +
                             std::to_string(text.line_of(active.document().selection().head) + 1) +
                             " 行目)"
                       : std::string()) +
                  "\n" + context;
    }
    side_.add_question(question, context.empty() ? std::string() : with);
    side_.status = "考えています";
    dirty_ = true;
    assistant_.chat(
        question, context, workspace(),
        {.text =
             [this](const std::string& part) {
                 side_.status = "答えています";
                 side_.add_answer(part);
             },
         .step =
             [this](const std::string& what) {
                 side_.status = what;
                 side_.add_note(what);
             },
         .done =
             [this, question](const std::expected<ai::Stop, ai::Error>& result,
                              const std::vector<ai::FileEdit>& edits) {
                 side_.status.clear();
                 if (!result)
                     side_.add_note(result.error().text);
                 else if (*result == ai::Stop::Refused)
                     side_.add_note("AI が答えを控えました。言い方を変えると答えることがあります");
                 else if (*result == ai::Stop::Length)
                     side_.add_note("長さの上限で切れました。「続けて」と頼めます");
                 side_.finish(project_.files().get());
                 if (result && !edits.empty()) {
                     side_.add_note(grouped(edits.size()) +
                                    " ファイルの書き換えを「AI の提案」に出しました");
                     std::vector<Proposal> proposals;
                     for (const auto& edit : edits)
                         proposals.push_back({.path = edit.path,
                                              .target = {},
                                              .before = edit.before,
                                              .after = edit.after,
                                              .created = edit.created});
                     show_review(question, std::move(proposals));
                 }
                 dirty_ = true;
             }});
}

ui::SideBar App::side_bar() {
    const auto later = [this](auto action) {
        return [this, action] { deferred_.emplace_back(action); };
    };
    ui::SideBar bar;
    bar.input = side_.input;
    bar.busy = assistant_.chatting();
    bar.note = bar.busy                     ? side_.status + "…"
               : side_.context_name.empty() ? std::string()
                                            : "渡すもの: " + side_.context_name;
    bar.on_input = [this](const std::string& text) { side_.input = text; };
    bar.send = later([this] { send_chat(); });
    bar.stop = later([this] { assistant_.stop_chat(); });
    bar.restart = later([this] { execute(settings::Command::AiNewChat); });
    bar.close = later([this] {
        side_.open = false;
        side_.focused = false;
    });
    bar.drop_note = later([this] {
        side_.context.clear();
        side_.context_name.clear();
    });
    return bar;
}

void App::show_review(std::string title, std::vector<Proposal> proposals) {
    // 開いている本文は、保存していない分も含めてそこへ当てる。
    for (auto& proposal : proposals)
        if (proposal.target.expired() && !proposal.created)
            for (const auto& open : files_)
                if (!open->is_scratch() && project_.relative(open->path()) == proposal.path)
                    proposal.target = open;
    const auto page = review_.show(std::move(title), std::move(proposals));
    const auto found = std::ranges::find(files_, page);
    remember_place();
    if (found == files_.end())
        add(page);
    else
        activate(static_cast<std::size_t>(found - files_.begin()));
    // すぐに採用のキーを使えるように、書きかけでなければ焦点を本文に移す。
    if (side_.input.empty()) panel_.blur();
}

std::shared_ptr<session::FileSession> App::open_for_review(const Proposal& proposal) {
    const auto review = files_[active_];
    const auto path = project_.root() / base::path_from_utf8(proposal.path);
    if (proposal.created) {
        std::error_code error;
        if (std::filesystem::exists(path, error)) return nullptr;
        std::filesystem::create_directories(path.parent_path(), error);
        if (!text::write_file(path, proposal.after)) return nullptr;
        project_.refresh();
    }
    std::shared_ptr<session::FileSession> opened;
    if (open(path)) opened = files_[active_];
    // 続けて採用できるように、提案のタブに戻る。
    if (const auto back = std::ranges::find(files_, review); back != files_.end())
        activate(static_cast<std::size_t>(back - files_.begin()));
    return opened;
}

void App::adopt_review(bool all) {
    if (!review_.is_review(file())) return;
    const auto open = [this](const Proposal& proposal) { return open_for_review(proposal); };
    const std::string problem = all ? review_.adopt_all(open) : review_.adopt_at_caret(open);
    if (!problem.empty())
        show_notice(ui::Tone::Warning, problem);
    else if (review_.waiting() == 0)
        show_notice(ui::Tone::Good,
                    "すべて採用しました。それぞれのタブで確かめて、保存してください");
    dirty_ = true;
}

void App::step_review(bool forward) {
    review_.step(forward);
    dirty_ = true;
}

ai::Selected App::around(std::size_t begin, std::size_t end, std::size_t reach) const {
    const auto& active = *files_[active_];
    const auto& text = active.document().text();
    const std::string path = project_.relative(active.path());
    return {.path = path.empty() ? active.name() : path,
            .language = appearance_.language(active).name,
            .before = lines_before(text, begin, reach),
            .selected = text.slice(begin, end),
            .after = lines_after(text, end, reach)};
}

void App::rewrite_selection() {
    const auto target = files_[active_];
    if (!target->complete() || review_.is_review(*target)) return;
    if (project_.is_results(*target)) {
        open_chat();
        return;
    }
    if (ai::is_private(base::path_to_utf8(target->path().filename()))) {
        show_notice(ui::Tone::Warning, "秘密を入れるファイルなので、AI には送りません");
        return;
    }
    if (!ai_ready([this] { rewrite_selection(); })) return;
    const auto& document = target->document();
    if (document.text().size() > kLargestFile) {
        show_notice(ui::Tone::Warning, "大きすぎるファイルなので、AI には書き換えさせられません");
        return;
    }
    // 差分は行ごとに見せるので、行の全体を渡す。選択が無ければカーソルの行。
    const auto selection = document.selection();
    const std::size_t begin = document.text().line_begin(selection.begin());
    std::size_t end = selection.end();
    if (selection.empty() || end != document.text().line_begin(end) || end == begin)
        end = std::min(document.text().line_end(end) + 1, document.text().size());
    if (end - begin > kMostSelection) {
        show_notice(ui::Tone::Warning, "選んだ所が長すぎます。" + grouped(kMostSelection) +
                                           " バイトまでにしてください");
        return;
    }
    palette_.open(
        {.placeholder = "どう書き換えるか (例: 早く抜ける形にして)",
         .choices = {},
         .done =
             [this, weak = std::weak_ptr(target), begin, end, before = document.text(),
              selected = around(begin, end, 4000)](std::optional<std::size_t>,
                                                   const std::string& instruction) {
                 if (instruction.empty()) return;
                 show_notice(
                     ui::Tone::Neutral, "AI が書き換えを考えています",
                     {answer("やめる", [this] { assistant_.cancel(Assistant::Use::Work); })});
                 assistant_.ask(
                     Assistant::Use::Work, ai::rewrite_prompt(selected, instruction),
                     [this, weak, begin, end, before, instruction,
                      path = selected.path](const std::expected<ai::Reply, ai::Error>& reply) {
                         const auto origin = weak.lock();
                         if (!origin) return;
                         notice_.reset();
                         if (!reply || reply->stop != ai::Stop::Done) {
                             show_notice(ui::Tone::Bad, reply ? "AI が最後まで答えませんでした"
                                                              : reply.error().text);
                             return;
                         }
                         std::string text = ai::without_fence(reply->message.text);
                         const bool ended = end > begin && before.slice(end - 1, end) == "\n";
                         if (ended && !text.empty() && !text.ends_with('\n')) text += '\n';
                         text = editor::with_line_breaks(text, origin->line_break());
                         show_review(instruction,
                                     {{.path = path,
                                       .target = origin,
                                       .before = before.str(),
                                       .after = before.replace(begin, end, text).str()}});
                     });
             },
         .changed = {}});
    dirty_ = true;
}

void App::suggest_patterns() {
    if (!ai_ready([this] { suggest_patterns(); })) return;
    palette_.open(
        {.placeholder = "探したいもの (例: テクスチャを読んでいる所)",
         .choices = {},
         .done =
             [this](std::optional<std::size_t>, const std::string& wanted) {
                 if (wanted.empty()) return;
                 const auto& active = file();
                 const bool secret = ai::is_private(base::path_to_utf8(active.path().filename()));
                 const auto& text = active.document().text();
                 const std::size_t at = active.document().selection().head;
                 const std::string sample =
                     secret ? std::string()
                            : lines_before(text, at, 1500) + lines_after(text, at, 1500);
                 show_notice(
                     ui::Tone::Neutral, "AI が正規表現を考えています",
                     {answer("やめる", [this] { assistant_.cancel(Assistant::Use::Work); })});
                 assistant_.ask(
                     Assistant::Use::Work,
                     ai::pattern_prompt(wanted, appearance_.language(active).name, sample),
                     [this](const std::expected<ai::Reply, ai::Error>& reply) {
                         notice_.reset();
                         const auto ideas =
                             reply ? ai::parse_patterns(reply->message.text)
                                   : std::expected<std::vector<ai::PatternIdea>, ai::Error>(
                                         std::unexpected(reply.error()));
                         if (!ideas) {
                             show_notice(ui::Tone::Bad, ideas.error().text);
                             return;
                         }
                         try_patterns(*ideas);
                     });
             },
         .changed = {}});
    dirty_ = true;
}

void App::try_patterns(const std::vector<ai::PatternIdea>& ideas) {
    // 見せる前に手元で試し、使えない式は出さない。
    pool_.submit(base::Priority::High, [this, ideas, text = file().document().text()] {
        struct Tried {
            search::Query query;
            std::string meaning, result;
        };
        auto tried = std::make_shared<std::vector<Tried>>();
        for (const auto& idea : ideas) {
            const search::Query query{.text = idea.pattern, .regex = true, .match_case = true};
            const auto pattern = search::Pattern::compile(query);
            if (!pattern) continue;
            const auto found = search::find_all(text, *pattern, pool_, {}).matches;
            std::string result = grouped(found.size()) + " 件";
            if (!found.empty()) {
                std::string example = text.slice(
                    found.front().begin, std::min(found.front().end, found.front().begin + 40));
                std::ranges::replace(example, '\n', ' ');
                result += "、例: " + example;
            }
            tried->push_back({query, idea.meaning, std::move(result)});
        }
        mailbox_.post([this, tried] {
            if (tried->empty()) {
                show_notice(ui::Tone::Warning, "使える正規表現を作れませんでした");
                return;
            }
            ui::Palette::Request request{.placeholder = "使う正規表現 (件数はこのファイルの中)",
                                         .choices = {},
                                         .done = {},
                                         .changed = {}};
            for (const auto& one : *tried)
                request.choices.push_back(
                    {one.query.text, one.meaning + "  " + one.result, one.meaning});
            request.done = [this, tried](std::optional<std::size_t> choice, const std::string&) {
                if (!choice) return;
                find_.set_query((*tried)[*choice].query);
                find_.open();
                wanted_focus_ = ui::FindBar::kQuery;
                dirty_ = true;
            };
            palette_.open(std::move(request));
            dirty_ = true;
        });
    });
}

void App::explain_pattern() {
    const auto& query = find_.query();
    if (!query.regex || query.text.empty()) {
        show_notice(ui::Tone::Neutral, "検索の欄に正規表現を入れてから使ってください");
        return;
    }
    if (!ai_ready([this] { explain_pattern(); })) return;
    show_notice(ui::Tone::Neutral, "AI が " + query.text + " の意味を調べています");
    assistant_.ask(Assistant::Use::Work, ai::explain_prompt(query.text),
                   [this, text = query.text](const std::expected<ai::Reply, ai::Error>& reply) {
                       if (!reply) {
                           show_notice(ui::Tone::Bad, reply.error().text);
                           return;
                       }
                       std::string meaning = reply->message.text;
                       std::ranges::replace(meaning, '\n', ' ');
                       show_notice(ui::Tone::Neutral, text + " : " + meaning);
                   });
}

void App::request_completion(bool asked) {
    const auto target = files_[active_];
    const auto& document = target->document();
    const auto selection = document.selection();
    if (!target->complete() || target->is_scratch() || !selection.empty() ||
        ai::is_private(base::path_to_utf8(target->path().filename())))
        return;
    if (asked && !ai_ready([this] { request_completion(true); })) return;
    if (!asked && (!assistant_.ready() || !assistant_.allowed(project_.root()))) return;
    const auto& text = document.text();
    const std::size_t at = selection.head;
    // 行の途中では、閉じるかっこなどだけが続くときに出す。
    const std::string rest = text.slice(at, std::min(text.line_end(at), at + 40));
    if (rest.find_first_not_of(" \t\r)]};,\"'") != std::string::npos) return;
    auto prompt = ai::completion_prompt(around(at, at, 3000));
    ghost_ = {.file = target, .version = document.version(), .at = at, .text = {}};
    assistant_.ask(Assistant::Use::Completion, std::move(prompt),
                   [this, asked, version = document.version(), weak = std::weak_ptr(target)](
                       const std::expected<ai::Reply, ai::Error>& reply) {
                       const auto origin = weak.lock();
                       if (!origin || origin != files_[active_] || !ghost_fresh()) return;
                       if (!reply) {
                           // 自動のときは、入力の邪魔をしない。鍵の誤りだけは伝え、自動の候補をやめる。
                           if (asked || reply.error().kind == ai::ErrorKind::Key)
                               show_notice(ui::Tone::Warning, reply.error().text);
                           if (reply.error().kind == ai::ErrorKind::Key)
                               assistant_.set_completion(false);
                           return;
                       }
                       std::string text = ai::without_fence(reply->message.text);
                       while (text.ends_with('\n') || text.ends_with(' ')) text.pop_back();
                       ghost_.text = editor::with_line_breaks(text, origin->line_break());
                       dirty_ = true;
                   });
}

bool App::ghost_fresh() const {
    const auto shown = ghost_.file.lock();
    if (!shown || shown != files_[active_]) return false;
    const auto& document = shown->document();
    return document.version() == ghost_.version &&
           document.selection() == editor::Selection::caret(ghost_.at);
}

bool App::accept_ghost() {
    if (ghost_.text.empty() || !ghost_fresh()) return false;
    auto& document = file().document();
    document.break_undo_group();
    document.edit(ghost_.at, ghost_.at, std::exchange(ghost_.text, {}));
    document.break_undo_group();
    edited();
    return true;
}

void App::update_completion(base::Time now) {
    if (!assistant_.completion() || panel_.has_focus() || !preedit_.text.empty()) return;
    const auto& active = file();
    const auto version = active.document().version();
    if (completion_seen_.file.lock() != files_[active_]) {
        completion_seen_ = {.file = files_[active_], .version = version};
        completion_due_.reset();
        return;
    }
    if (version != completion_seen_.version) {
        completion_seen_.version = version;
        completion_due_ = now + kCompletionDelay;
        assistant_.cancel(Assistant::Use::Completion);
    }
    if (completion_due_ && now >= *completion_due_) {
        completion_due_.reset();
        request_completion(false);
    }
}

} // namespace velox::app
