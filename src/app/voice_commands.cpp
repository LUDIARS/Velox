// Domain: application
// 声で文字を入れる操作と、声での指示。
#include "app.h"

#include <algorithm>
#include <utility>

namespace velox::app {
namespace {

using namespace std::chrono_literals;

constexpr auto kTap = 350ms; // これより短く押して離したら、もう一度押すまで聞き続ける
constexpr std::string_view kModelPage = "https://huggingface.co/ggerganov/whisper.cpp/tree/main";

bool starts_word(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
bool ends_word(char c) noexcept {
    return starts_word(c) || std::string_view(".,;:=?!").contains(c);
}

} // namespace

void App::on_voice_key(Voice::Mode mode, const platform::KeyPress& press) {
    if (press.repeated) return;
    if (voice_.recording()) {
        voice_.stop();
        voice_key_ = base::Key::None;
        return;
    }
    if (!start_voice(mode)) return;
    voice_key_ = press.key;
    voice_pressed_ = base::Clock::now();
}

void App::on_voice_release(platform::Key key) {
    if (voice_key_ == base::Key::None || key != voice_key_) return;
    voice_key_ = base::Key::None;
    if (base::Clock::now() - voice_pressed_ >= kTap) voice_.stop();
    dirty_ = true;
}

bool App::start_voice(Voice::Mode mode) {
    std::error_code error;
    const auto model = voice_.model();
    if (model.empty() || !std::filesystem::is_regular_file(model, error)) {
        show_notice(ui::Tone::Neutral,
                    "音声のモデルを選んでください (日本語は ggml-small.bin 以上)",
                    {answer("ファイルを選ぶ", [this] { choose_voice_model(); }),
                     answer("入手先を開く", [] { platform::open_external(kModelPage); }),
                     answer("やめる", [] {})});
        return false;
    }
    std::string hint;
    if (mode == Voice::Mode::Command)
        hint = "検索、AI、保存、取り消し、定義へ移動。";
    else if (dictating_code())
        hint = voice::code_hint();
    voice_.start(mode, std::move(hint));
    dirty_ = true;
    return true;
}

void App::choose_voice_model() {
    const auto path = window_.ask_open();
    if (!path) return;
    voice_.choose_model(*path);
    const auto chord = appearance_.settings().keys.chord_for(settings::Command::VoiceTalk);
    show_notice(ui::Tone::Good,
                (chord ? settings::to_string(*chord) + " を押している間、"
                       : std::string("「声で文字を入れる」の間、")) +
                    "話したことが文字になります。音はこのコンピューターの外へ出しません");
}

bool App::dictating_code() {
    if (!voice_.symbols() || panel_.has_focus() || side_.focused) return false;
    const auto& active = file();
    const auto& language = appearance_.language(active);
    if (language.extensions.empty() || language.name == "Markdown" || active.is_scratch())
        return false;
    // コメントと文字列の中では、言葉をそのまま入れる。
    const std::size_t at = active.document().selection().begin();
    const auto [begin, end] = view_.visible_range(active);
    for (const auto& span : colors_.spans(files_[active_], language, {begin, end}))
        if ((span.role == syntax::Role::Comment || span.role == syntax::Role::String) &&
            span.begin < at && at <= span.end)
            return span.role == syntax::Role::String && at == span.end; // 閉じた文字列の後ろ
    return true;
}

std::string App::spoken_text(const std::string& said) {
    if (panel_.has_focus() || side_.focused) return said;
    const std::string text =
        dictating_code()
            ? editor::with_line_breaks(voice::to_code(said, voice_.words()), file().line_break())
            : said;
    // 前に話した区切りと英字や記号がつながるときは、間を空ける。
    const auto& document = file().document();
    const std::size_t at = document.selection().begin();
    const std::string before = at == 0 ? std::string() : document.text().slice(at - 1, at);
    const bool joined =
        !before.empty() && !text.empty() && ends_word(before.front()) && starts_word(text.front());
    return joined ? " " + text : text;
}

void App::on_phrase(const std::string& said) {
    if (const auto order = voice::parse_order(said, false);
        order.kind != voice::Order::Kind::None) {
        run_order(order);
        return;
    }
    refresh_panel();
    const std::string text = spoken_text(said);
    if (panel_.has_focus() || side_.focused) {
        on_text(text);
        return;
    }
    if (!file().complete() || text.empty()) return;
    // 1 回の取り消しで、話した 1 区切りが消えるようにする。
    auto& document = file().document();
    const auto selection = document.selection();
    document.break_undo_group();
    document.edit(selection.begin(), selection.end(), text);
    document.break_undo_group();
    edited();
}

void App::run_order(const voice::Order& order) {
    using Kind = voice::Order::Kind;
    const auto search = [&] {
        change_query([&](search::Query& query) {
            query.text = order.rest;
            query.regex = false;
        });
    };
    dirty_ = true;
    switch (order.kind) {
        case Kind::None: break;
        case Kind::Find:
            open_find(false);
            if (!order.rest.empty()) search();
            break;
        case Kind::FindInProject:
            open_project_find();
            if (order.rest.empty()) break;
            search();
            run_project_find();
            break;
        case Kind::Ask:
            // 聞き間違いのまま送らないように、欄に入れるだけにして、Enter は利用者に任せる。
            side_.input = order.rest;
            open_chat();
            break;
        case Kind::GoToLine:
            remember_place();
            go_to(order.rest, true);
            break;
        case Kind::Other: {
            std::vector<std::string_view> titles;
            for (const auto& command : settings::commands()) titles.push_back(command.title);
            if (const auto found = voice::match_title(order.rest, titles)) {
                execute(settings::commands()[*found].command);
                return;
            }
            // 言い方が少し違うだけのことが多いので、操作の一覧で探した所まで進める。
            open_command_palette();
            panel_stale_ = true;
            refresh_panel();
            panel_.text(voice::named(order.rest));
            break;
        }
    }
}

} // namespace velox::app
