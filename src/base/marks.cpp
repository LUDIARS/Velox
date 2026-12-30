// Domain: foundation
#include "velox/base/marks.h"

#include <mutex>

namespace velox::base {
namespace {

constexpr std::size_t kMost = 64;

struct Kept {
    std::mutex mutex; // marks を守る
    std::vector<Mark> marks;
};

Kept& kept() {
    static Kept instance; // VELOX_ALLOW_GLOBAL: 起動は 1 つのプロセスに 1 回だけ
    return instance;
}

} // namespace

void mark(std::string_view name) {
    auto& all = kept();
    const std::lock_guard lock(all.mutex);
    if (all.marks.size() < kMost) all.marks.push_back({std::string(name), Clock::now()});
}

std::vector<Mark> marks() {
    auto& all = kept();
    const std::lock_guard lock(all.mutex);
    return all.marks;
}

} // namespace velox::base
