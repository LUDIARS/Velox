// Domain: application
// 起動のときの引数。
#pragma once
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace velox::app {

enum class Mode : std::uint8_t { Edit, BenchOpen, BenchKeys, BenchStart, BenchIndex };

struct Options {
    std::vector<std::filesystem::path> files;
    std::filesystem::path settings; // 空なら利用者の設定ファイル
    std::size_t line = 0;           // 0 でなければ、最初のファイルのその行へ
    int width = 1280;               // 論理ピクセル
    int height = 720;
    Mode mode = Mode::Edit;
    bool own_window = false; // 動いている Velox に渡さず、自分のウィンドウを開く
    bool validation = false; // Vulkan の検証レイヤーを使う
    bool vsync = false;
};

/// arguments に実行ファイルの名前は含めない。読めなければ、画面に出せる説明を返す。
[[nodiscard]] std::expected<Options, std::string> parse_options(
    const std::vector<std::filesystem::path>& arguments);

} // namespace velox::app
