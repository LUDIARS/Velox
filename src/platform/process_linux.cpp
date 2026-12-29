// Domain: platform
#include "velox/platform/process.h"

#include <unistd.h>

#include <cstdint>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>

namespace velox::platform {

double process_age_ms() {
    std::ifstream file("/proc/self/stat");
    std::string all;
    std::getline(file, all);
    // 名前には空白やかっこが入るので、最後のかっこの後ろから数える。始まりの時刻は 22 番目。
    const std::size_t close = all.rfind(')');
    if (close == std::string::npos) return 0;
    std::istringstream rest(all.substr(close + 1));
    std::string skipped;
    for (int i = 3; i < 22; ++i) rest >> skipped;
    std::uint64_t ticks = 0;
    rest >> ticks;
    const double started = static_cast<double>(ticks) / static_cast<double>(::sysconf(_SC_CLK_TCK));
    std::timespec now{};
    ::clock_gettime(CLOCK_BOOTTIME, &now);
    return (static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) / 1e9 - started) *
           1000;
}

std::size_t private_bytes() {
    std::ifstream file("/proc/self/smaps_rollup");
    for (std::string line; std::getline(file, line);)
        if (line.starts_with("Private_Dirty:")) {
            std::istringstream value(line.substr(14));
            std::size_t kilobytes = 0;
            value >> kilobytes;
            return kilobytes * 1024;
        }
    return 0;
}

} // namespace velox::platform
