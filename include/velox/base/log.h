// Domain: foundation
// 共有ロガー。ライブラリのコードはここだけを通して書き出す。
#pragma once
#include <string_view>

namespace velox::base {

/// 標準エラーへ 1 行書く。どのスレッドから呼んでもよい。
void log_error(std::string_view message) noexcept;

} // namespace velox::base
