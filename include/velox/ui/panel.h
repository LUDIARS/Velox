// Domain: ui
// 本文以外の画面部品。Tela の Runtime に組み立てと操作を任せ、描く内容を Scene に写す。
#pragma once
#include "velox/base/key.h"
#include "velox/scene/scene.h"
#include "velox/settings/theme.h"

#include <tela/document.hpp>

#include <memory>
#include <string>
#include <string_view>

namespace velox::ui {

/// 部品の文字の寸法。どれも文字の大きさ 1 に対する割合。
struct FontShape {
    float advance = 0.6F; // 半角 1 桁の幅
    float ascent = 0.9F;
    float descent = 0.25F;
};
struct Look {
    const settings::Theme* theme = nullptr; // null にしない
    FontShape font;
    float font_size = 13; // 論理ピクセル
    float scale = 1;
};

/// Thread-safety: main-thread-only
class Panel {
public:
    Panel();
    ~Panel();
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;

    void arrange(std::uint32_t width, std::uint32_t height, const Look& look);
    void declare(tela::Document document);
    void draw(scene::Scene& scene) const;

    enum class Pointer : std::uint8_t { Move, Down, Up, Wheel };
    /// 部品の上の操作なら true。本文には渡さない。
    bool pointer(Pointer phase, float x, float y, float wheel = 0);
    /// 入力欄に焦点があるとき、その欄が使ったら true。
    bool key(base::Key key, base::Modifiers modifiers);
    bool text(std::string_view utf8);
    void focus(const std::string& id);
    void blur();
    [[nodiscard]] bool has_focus() const noexcept;
    [[nodiscard]] const std::string& focused() const noexcept;
    /// 焦点のある入力欄で選んでいる文字。
    [[nodiscard]] std::string selected_text() const;
    /// 焦点のある入力欄の、カーソルのバイト位置。
    [[nodiscard]] std::size_t field_caret() const;
    /// 焦点のある入力欄のカーソルの場所 (物理ピクセル)。
    [[nodiscard]] scene::Rect caret() const;
    /// 部品の場所 (物理ピクセル)。無ければ大きさ 0。
    [[nodiscard]] scene::Rect bounds(std::string_view id) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace velox::ui
