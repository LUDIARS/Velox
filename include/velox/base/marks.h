// Domain: foundation
// 起動の区切り。どこで時間がかかったかを --bench-start で見る。
#pragma once
#include "velox/base/clock.h"

#include <string_view>
#include <vector>

namespace velox::base {

struct Mark {
    std::string_view name;
    Time at;
};

/// 今の時刻を name で残す。name は文字列リテラルに限る。溜めるのは最初の 64 個だけ。
/// Thread-safety: thread-safe
void mark(std::string_view name);
/// 残した順の写し。
/// Thread-safety: thread-safe
[[nodiscard]] std::vector<Mark> marks();

} // namespace velox::base
