// Domain: application
// 設定から決まる見た目。フォント、文字の升目、テーマを持ち、設定ファイルの変更を反映する。
#pragma once
#include "velox/render/font.h"
#include "velox/session/file_session.h"
#include "velox/settings/settings.h"
#include "velox/ui/panel.h"
#include "velox/view/editor_view.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only
class Appearance {
public:
    explicit Appearance(std::filesystem::path settings_file);

    /// 設定ファイルを読む。無ければ既定値。使えなかった所の説明を返す。
    std::vector<std::string> load();
    /// 設定ファイルが前に読んだときと違うか。ディスクに触るのでワーカーから呼んでもよいように、必要な値だけを渡す。
    [[nodiscard]] const session::Stamp& stamp() const noexcept { return stamp_; }
    void set_stamp(session::Stamp stamp) { stamp_ = std::move(stamp); }
    [[nodiscard]] const std::filesystem::path& file() const noexcept { return file_; }

    [[nodiscard]] const settings::Settings& settings() const noexcept { return settings_; }
    [[nodiscard]] settings::Settings& settings() noexcept { return settings_; }
    [[nodiscard]] const settings::Theme& theme() const noexcept {
        return settings_.theme(system_dark_);
    }
    [[nodiscard]] bool dark() const noexcept { return settings_.dark(system_dark_); }
    void set_system_dark(bool dark) noexcept { system_dark_ = dark; }
    void set_scale(float scale);
    /// steps が 0 なら設定の大きさに戻す。
    void zoom(int steps);

    /// 設定のフォントを探して読む。前と同じなら false。
    bool load_fonts();
    [[nodiscard]] const std::vector<std::shared_ptr<const render::FontFace>>& faces()
        const noexcept {
        return faces_;
    }

    [[nodiscard]] view::Style style(const session::FileSession& file) const;
    [[nodiscard]] ui::Look look() const;
    [[nodiscard]] const settings::Language& language(const session::FileSession& file) const;

private:
    void measure();

    std::filesystem::path file_;
    session::Stamp stamp_;
    settings::Settings settings_;
    std::map<std::filesystem::path, std::shared_ptr<const render::FontFace>> loaded_;
    std::vector<std::filesystem::path> font_files_;
    std::vector<std::shared_ptr<const render::FontFace>> faces_;
    view::Metrics metrics_;
    ui::FontShape shape_;
    float scale_ = 1;
    int zoom_ = 0;
    bool system_dark_ = false;
};

} // namespace velox::app
