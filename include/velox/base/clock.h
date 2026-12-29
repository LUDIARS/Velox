// Domain: foundation
// 計測の時刻。操作の受付から Present までを同じ時計で測る。
#pragma once
#include <chrono>

namespace velox::base {

using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;

[[nodiscard]] inline double elapsed_ms(Time start, Time end = Clock::now()) {
    return std::chrono::duration<double, std::milli>(end - start).count();
}

} // namespace velox::base
