// Domain: application
// キー、文字、マウスを操作に直す。
#include "app.h"
#include "velox/editor/commands.h"
#include "velox/editor/motion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace velox::app {
namespace {

using base::Key;
using session::Motion;

bool inside(const scene::Rect& rect, float x, float y) noexcept {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width && y < rect.y + rect.height;
}

std::optional<Motion> motion_of(Key key, bool control) noexcept {
    switch (key) {
        case Key::Left: return control ? Motion::WordLeft : Motion::Left;
        case Key::Right: return control ? Motion::WordRight : Motion::Right;
        case Key::Up: return Motion::Up;
        case Key::Down: return Motion::Down;
        case Key::Home: return control ? Motion::TextStart : Motion::LineStart;
        case Key::End: return control ? Motion::TextEnd : Motion::LineEnd;
        case Key::PageUp: return Motion::PageUp;
        case Key::PageDown: return Motion::PageDown;
        default: return std::nullopt;
    }
}

/// クリックした所の単語、または行 (改行を含む)。
editor::Selection unit_at(const text::Text& text, std::size_t at, int clicks) {
    if (clicks <= 1) return editor::Selection::caret(at);
    if (clicks % 2 == 0) return editor::word_at(text, at);
    const std::size_t end = text.line_end(at);
    return {text.line_begin(at), std::min(end + 1, text.size())};
}

} // namespace

void App::finish_composition() {
    if (preedit_.text.empty()) return;
    preedit_ = {};
    std::vector<platform::Event> events;
    window_.finish_composition(events);
    for (const auto& event : events)
        if (const auto* text = std::get_if<platform::TextInput>(&event.what)) on_text(text->utf8);
    preedit_ = {};
}

bool App::on_field_key(const platform::KeyPress& press) {
    const bool palette = palette_.is_open();
    const bool plain = !press.modifiers.control && !press.modifiers.alt;
    if (!palette && plain && panel_.focused() == ui::SideBar::kInput) {
        if (press.key == Key::Enter) {
            send_chat();
            return true;
        }
        if (press.key == Key::Escape) {
            panel_.blur(); // 欄は残したまま、本文に戻る
            return true;
        }
    }
    if (palette && plain && palette_.key(press.key)) return true;
    if (!palette && plain && press.key == Key::Enter) {
        step_find(!press.modifiers.shift);
        return true;
    }
    if (!palette && plain && press.key == Key::Escape) {
        find_.close();
        return true;
    }
    // クリップボードは Tela の外にあるので、ここで行う。
    if (press.modifiers.control && !press.modifiers.alt) {
        if (press.key == Key::V) {
            panel_.text(window_.clipboard());
            return true;
        }
        if (press.key == Key::C || press.key == Key::X) {
            const std::string selected = panel_.selected_text();
            if (!selected.empty()) window_.set_clipboard(selected);
            if (press.key == Key::X && !selected.empty()) panel_.key(Key::Delete, {});
            return true;
        }
    }
    if (panel_.key(press.key, press.modifiers) || plain)
        return !(plain && press.key >= Key::F1 && press.key <= Key::F12);
    // 取り消しなど、本文を書き換える操作は入力欄からは行わない。
    const auto command = appearance_.settings().keys.find({press.key, press.modifiers});
    return command && settings::info(*command).id.starts_with("edit.");
}

void App::on_key(const platform::KeyPress& press) {
    if (press.key == Key::Escape && voice_.active()) {
        voice_.cancel();
        return;
    }
    if (menu_.key(press.key)) return;
    // 欄で文字を探している間は、Alt と文字のキーを検索の切り替えに使う。
    if (screen().menu && press.modifiers == base::Modifiers{.alt = true} && !panel_.has_focus())
        if (const auto heading = menu_.heading_of(press.key)) {
            menu_.open(*heading);
            menu_.key(Key::Down);
            return;
        }
    if (panel_.has_focus() && on_field_key(press)) return;
    if (side_.focused && on_side_key(press)) return;
    if (press.key == Key::Tab && !press.modifiers.shift && !press.modifiers.control &&
        accept_ghost())
        return;
    if (const auto command = appearance_.settings().keys.find({press.key, press.modifiers})) {
        if (*command == settings::Command::VoiceTalk || *command == settings::Command::VoiceOrder) {
            on_voice_key(*command == settings::Command::VoiceTalk ? Voice::Mode::Dictate
                                                                  : Voice::Mode::Command,
                         press);
            return;
        }
        if (palette_.is_open()) palette_.close();
        execute(*command);
        return;
    }
    if (panel_.has_focus()) return;
    auto& active = file();
    if (press.modifiers.alt) return;
    if (const auto motion = motion_of(press.key, press.modifiers.control)) {
        // Ctrl+↑↓ はカーソルを残したまま、画面だけを動かす。
        if (press.modifiers.control && (*motion == Motion::Up || *motion == Motion::Down)) {
            active.viewport().scroll(active.document().text(), *motion == Motion::Up ? -1 : 1);
            return;
        }
        finish_composition();
        cursor_.move(active, *motion, press.modifiers.shift);
        blink_from_ = base::Clock::now();
        caret_shown_ = true;
        return;
    }
    if (press.key == Key::Escape && !ghost_.text.empty() && ghost_fresh()) {
        ghost_.text.clear();
        return;
    }
    if (press.key == Key::Escape) {
        const auto head = active.document().selection().head;
        active.document().select(editor::Selection::caret(head));
        if (notice_ && (notice_brief_ || notice_->buttons.size() == 1))
            notice_.reset();
        else
            find_.close();
        return;
    }
    if (!active.complete()) return;
    auto& document = active.document();
    const auto style = typing_style();
    switch (press.key) {
        case Key::Enter: editor::break_line(document, style); break;
        case Key::Tab:
            if (press.modifiers.shift)
                editor::outdent(document, style);
            else
                editor::insert_tab(document, style);
            break;
        case Key::Backspace: editor::erase(document, false, press.modifiers.control); break;
        case Key::Delete: editor::erase(document, true, press.modifiers.control); break;
        default: return;
    }
    edited();
}

void App::on_text(const std::string& text) {
    if (!preedit_.text.empty()) {
        // 欄に挟んで見せていた変換中の文字を抜いてから、確定した文字を入れる。
        preedit_ = {};
        panel_stale_ = true;
        refresh_panel();
    }
    if (panel_.has_focus()) {
        panel_.text(text);
        return;
    }
    if (side_.focused) {
        // 会話の文字は書き換えられないので、打った文字は入力欄に続ける。
        side_.focused = false;
        side_.input += text;
        wanted_focus_ = ui::SideBar::kInput;
        return;
    }
    if (!file().complete()) return;
    editor::type_text(file().document(), text);
    edited();
}

void App::on_composition(const platform::Composition& composition) {
    if (preedit_.text.empty() && !composition.text.empty() && !panel_.has_focus()) {
        auto& active = file();
        if (!active.complete()) return;
        // 変換を始めたら、選んでいた文字は置き換えられる。
        if (!active.document().selection().empty()) editor::type_text(active.document(), {});
        active.viewport().reveal(active.document().text(), active.document().selection().head);
    }
    preedit_.text = composition.text;
    preedit_.caret = std::min(composition.caret, composition.text.size());
    preedit_.clauses.clear();
    for (const auto& clause : composition.clauses)
        preedit_.clauses.push_back({clause.begin, clause.end, clause.selected});
    caret_shown_ = true;
    blink_from_ = base::Clock::now();
}

void App::on_pointer(const platform::PointerButton& event) {
    const float scale = appearance_.look().scale;
    if (event.pressed && menu_.is_open() && !menu_.contains(event.x / scale, event.y / scale)) {
        // メニューの外を押したら、閉じるだけにする。右クリックは、その場所で開き直す。
        menu_.close();
        dirty_ = true;
        if (event.button != platform::Button::Right) return;
    }
    if (event.button == platform::Button::Right && event.pressed) {
        on_context(event);
        return;
    }
    if (event.button != platform::Button::Left) {
        if (event.button == platform::Button::Middle && event.pressed)
            for (std::size_t i = 0; i < files_.size(); ++i)
                if (inside(panel_.bounds("tab." + std::to_string(i)), event.x, event.y)) {
                    request_close(i);
                    return;
                }
        return;
    }
    drag_x_ = event.x;
    drag_y_ = event.y;
    if (!event.pressed) {
        const Drag ended = std::exchange(drag_, Drag::None);
        if (ended == Drag::Side && side_.log().document().selection().empty())
            if (const auto link = side_.link_at(side_.log().document().selection().head)) {
                side_.focused = false;
                remember_place();
                jump(link->first, link->second - 1, 0);
            }
        if (ended == Drag::Panel) panel_.pointer(ui::Panel::Pointer::Up, event.x, event.y);
        return;
    }
    finish_composition();
    if (panel_.pointer(ui::Panel::Pointer::Down, event.x, event.y)) {
        drag_ = Drag::Panel;
        return;
    }
    if (palette_.is_open()) palette_.close();
    if (on_side_pointer(event)) return;
    side_.focused = false;
    auto& active = file();
    auto& document = active.document();
    const auto& text = document.text();
    if (inside(view_.scrollbar_area(), event.x, event.y)) {
        const auto thumb = view_.thumb(active);
        drag_ = Drag::Scrollbar;
        // つまみの外を押したら、そこにつまみの中央を持ってくる。
        grip_offset_ = inside(thumb, event.x, event.y) ? event.y - thumb.y : thumb.height / 2;
        drag_to(event.x, event.y);
        return;
    }
    const auto style = appearance_.style(active);
    const bool gutter = inside(view_.gutter_area(), event.x, event.y);
    if (!gutter && !inside(view_.text_area(), event.x, event.y)) return;
    const std::size_t at = view_.hit(style, active, event.x, event.y);
    drag_ = Drag::Text;
    if (event.modifiers.control && event.clicks == 1 && !gutter) {
        document.select(editor::Selection::caret(at));
        drag_ = Drag::None;
        execute(settings::Command::GoToDefinition);
        return;
    }
    if (event.clicks == 2 && project_.is_results(active)) {
        document.select(editor::Selection::caret(at));
        open_result();
        return;
    }
    drag_clicks_ = gutter ? 3 : event.clicks;
    drag_origin_ = unit_at(text, at, drag_clicks_);
    if (event.modifiers.shift) {
        drag_origin_ = editor::Selection::caret(document.selection().anchor);
        drag_clicks_ = 1;
        document.select({document.selection().anchor, at});
    } else {
        document.select(drag_origin_);
    }
    cursor_.forget_column();
    blink_from_ = base::Clock::now();
    caret_shown_ = true;
}

void App::on_context(const platform::PointerButton& event) {
    if (menu_.is_open() || palette_.is_open()) return;
    if (side_.open && event.x >= side_left_) return;
    if (!inside(view_.text_area(), event.x, event.y) &&
        !inside(view_.gutter_area(), event.x, event.y))
        return;
    finish_composition();
    panel_.blur();
    side_.focused = false;
    auto& active = file();
    // 選んだ範囲の外なら、そこへカーソルを移してから開く。
    const std::size_t at = view_.hit(appearance_.style(active), active, event.x, event.y);
    const auto selection = active.document().selection();
    if (selection.empty() || at < selection.begin() || at >= selection.end())
        active.document().select(editor::Selection::caret(at));
    open_context_menu(event.x, event.y);
}

bool App::on_side_pointer(const platform::PointerButton& event) {
    if (!side_.open || event.x < side_left_) return false;
    side_.focused = true;
    auto& log = side_.log();
    if (inside(side_.view.scrollbar_area(), event.x, event.y)) {
        log.viewport().jump(
            log.document().text(),
            side_.view.fraction_at(log, event.y - side_.view.thumb(log).height / 2));
        return true;
    }
    if (!inside(side_.view.text_area(), event.x, event.y)) return true;
    const std::size_t at = side_.view.hit(appearance_.style(log), log, event.x, event.y);
    drag_ = Drag::Side;
    drag_clicks_ = event.clicks;
    drag_origin_ = unit_at(log.document().text(), at, event.clicks);
    log.document().select(drag_origin_);
    return true;
}

bool App::on_side_key(const platform::KeyPress& press) {
    auto& document = side_.log().document();
    const bool control = press.modifiers.control && !press.modifiers.alt;
    if (control && press.key == Key::C) {
        const auto selection = document.selection();
        if (!selection.empty())
            window_.set_clipboard(document.text().slice(selection.begin(), selection.end()));
        return true;
    }
    if (control && press.key == Key::A) {
        document.select({0, document.text().size()});
        return true;
    }
    if (press.key == Key::Escape) {
        side_.focused = false;
        return true;
    }
    if (press.key == Key::PageUp || press.key == Key::PageDown || press.key == Key::Up ||
        press.key == Key::Down) {
        const bool page = press.key == Key::PageUp || press.key == Key::PageDown;
        const bool up = press.key == Key::PageUp || press.key == Key::Up;
        auto& viewport = side_.log().viewport();
        const int rows = page ? std::max(viewport.row_count() - 2, 1) : 1;
        viewport.scroll(document.text(), up ? -rows : rows);
        return true;
    }
    return false;
}

void App::drag_to(float x, float y) {
    if (drag_ == Drag::Side) {
        auto& log = side_.log();
        const auto& area = side_.view.text_area();
        const auto line = appearance_.style(log).metrics.line;
        if (y < area.y) log.viewport().scroll(log.document().text(), -1);
        if (y > area.y + area.height) log.viewport().scroll(log.document().text(), 1);
        const float inner = std::clamp(y, area.y, area.y + std::max(0.0F, area.height - line / 2));
        const std::size_t at = side_.view.hit(appearance_.style(log), log, x, inner);
        const auto unit = unit_at(log.document().text(), at, drag_clicks_);
        log.document().select(unit.begin() < drag_origin_.begin()
                                  ? editor::Selection{drag_origin_.end(), unit.begin()}
                                  : editor::Selection{drag_origin_.begin(),
                                                      std::max(unit.end(), drag_origin_.end())});
        dirty_ = true;
        return;
    }
    auto& active = file();
    if (drag_ == Drag::Scrollbar) {
        active.viewport().jump(active.document().text(),
                               view_.fraction_at(active, y - grip_offset_));
        dirty_ = true;
        return;
    }
    if (drag_ != Drag::Text) return;
    // 範囲の外へ引っ張っている間は、その向きへ少しずつ動かす。
    const auto& area = view_.text_area();
    const auto style = appearance_.style(active);
    const auto& text = active.document().text();
    if (y < area.y) active.viewport().scroll(text, -std::ceil((area.y - y) / style.metrics.line));
    if (y > area.y + area.height)
        active.viewport().scroll(text, std::ceil((y - area.y - area.height) / style.metrics.line));
    if (x > area.x + area.width) active.viewport().scroll_columns(4);
    if (x < area.x && active.viewport().left() > 0) active.viewport().scroll_columns(-4);
    const float inner_y = std::clamp(y, area.y, area.y + std::max(0.0F, area.height - 1));
    const std::size_t at = view_.hit(style, active, x, inner_y);
    const auto unit = unit_at(text, at, drag_clicks_);
    // 最初につかんだ単位は、どちらへ引っ張っても選んだままにする。
    const auto selection =
        unit.begin() < drag_origin_.begin()
            ? editor::Selection{drag_origin_.end(), unit.begin()}
            : editor::Selection{drag_origin_.begin(), std::max(unit.end(), drag_origin_.end())};
    if (selection == active.document().selection()) return;
    active.document().select(selection);
    dirty_ = true;
}

void App::on_move(const platform::PointerMove& event) {
    drag_x_ = event.x;
    drag_y_ = event.y;
    if (drag_ == Drag::Text || drag_ == Drag::Scrollbar || drag_ == Drag::Side) {
        if (!input_at_) input_at_ = base::Clock::now();
        drag_to(event.x, event.y);
        return;
    }
    if (const float scale = appearance_.look().scale; menu_.hover(event.x / scale, event.y / scale))
        dirty_ = true;
    const bool on_panel = panel_.pointer(ui::Panel::Pointer::Move, event.x, event.y);
    point_at_tool(event.x, event.y);
    if (drag_ == Drag::Panel) dirty_ = true;
    const bool on_text = inside(view_.text_area(), event.x, event.y) ||
                         (side_.open && inside(side_.view.text_area(), event.x, event.y));
    window_.set_cursor(!on_panel && on_text ? platform::Cursor::Text : platform::Cursor::Arrow);
}

void App::on_wheel(const platform::Wheel& event) {
    if (event.modifiers.control) {
        appearance_.zoom(event.y > 0 ? 1 : -1);
        return;
    }
    if (menu_.is_open()) {
        menu_.key(event.y > 0 ? Key::Up : Key::Down);
        return;
    }
    if (palette_.is_open()) {
        palette_.key(event.y > 0 ? Key::Up : Key::Down);
        return;
    }
    auto& active = side_.open && drag_x_ >= side_left_ ? side_.log() : file();
    const auto lines = static_cast<float>(appearance_.settings().scroll_lines);
    const float sideways = event.modifiers.shift ? event.y : -event.x;
    if (sideways != 0) active.viewport().scroll_columns(static_cast<int>(-sideways * lines * 2));
    if (!event.modifiers.shift && event.y != 0)
        active.viewport().scroll(active.document().text(), static_cast<double>(-event.y * lines));
}

} // namespace velox::app
