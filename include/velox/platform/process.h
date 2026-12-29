// Domain: platform
// 自分のプロセスの計測。
#pragma once
#include <cstddef>

namespace velox::platform {

/// プロセスが作られてからの時間 (ミリ秒)。分からなければ 0。
[[nodiscard]] double process_age_ms();
/// このプロセスだけが使っているメモリー (バイト)。ファイルのマップは含めない。
[[nodiscard]] std::size_t private_bytes();

} // namespace velox::platform
