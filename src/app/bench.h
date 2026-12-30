// Domain: application
// 時間の計測。記録の書式は tools/stats.py が読む。
#pragma once
#include "app.h"

#include <expected>
#include <filesystem>
#include <string>

namespace velox::app {

/// path を 21 回開き直し、開く操作から最初の表示までと、全行を数え終わるまでを書き出す。最初の 1
/// 回は慣らし。
[[nodiscard]] std::expected<void, std::string> bench_open(App& app,
                                                          const std::filesystem::path& path);
/// path
/// の中ほどで文字を打ち、消し、カーソルとページを動かして、入力から表示までの時間を書き出す。ファイルは変えない。
[[nodiscard]] std::expected<void, std::string> bench_keys(App& app,
                                                          const std::filesystem::path& path);

/// プロセスができてから最初の表示までと、path を開いて数え終わるまでに増えたメモリーを書き出す。
[[nodiscard]] std::expected<void, std::string> bench_start(App& app,
                                                           const std::filesystem::path& path);

/// スレッドの数、受け渡しの大きさ、読み方を変えて path の行を数え、それぞれの時間を書き出す。
[[nodiscard]] std::expected<void, std::string> bench_index(const std::filesystem::path& path);

} // namespace velox::app
