// Domain: platform
#include "velox/platform/process.h"

// clang-format off: psapi.h は windows.h の後に置く
#include <windows.h>
#include <psapi.h>
// clang-format on

#include <cstdint>

namespace velox::platform {
namespace {

std::uint64_t ticks(const FILETIME& time) noexcept {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

} // namespace

double process_age_ms() {
    FILETIME created{};
    FILETIME ignored{};
    FILETIME now{};
    if (::GetProcessTimes(::GetCurrentProcess(), &created, &ignored, &ignored, &ignored) == 0)
        return 0;
    ::GetSystemTimePreciseAsFileTime(&now);
    return static_cast<double>(ticks(now) - ticks(created)) / 10'000;
}

std::size_t private_bytes() {
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    if (::K32GetProcessMemoryInfo(::GetCurrentProcess(), &counters, sizeof(counters)) == 0)
        return 0;
    return counters.PagefileUsage;
}

} // namespace velox::platform
