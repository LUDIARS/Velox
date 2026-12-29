// Domain: foundation
#include "velox/base/jobs.h"

#include <lapilli/test/check.hpp>

#include <numeric>

using namespace velox::base;

LAPILLI_TEST("parallel_for は全部を 1 回ずつ実行し、入れ子でも終わる") {
    JobPool pool(3);
    std::vector<std::atomic<int>> hits(1000);
    pool.parallel_for(hits.size(), Priority::High, [&](std::size_t i) { ++hits[i]; });
    for (const auto& hit : hits) LAPILLI_CHECK_EQ(hit.load(), 1);
    std::atomic<int> total = 0;
    pool.parallel_for(8, Priority::Normal, [&](std::size_t) {
        pool.parallel_for(8, Priority::Normal, [&](std::size_t) { ++total; });
    });
    LAPILLI_CHECK_EQ(total.load(), 64);
}

LAPILLI_TEST("仕事が例外を投げてもワーカーは動き続け、結果は受信箱に届く") {
    std::atomic<int> wakes = 0;
    Mailbox mailbox([&] { ++wakes; });
    JobPool pool(1);
    pool.submit(Priority::High, [] { throw std::runtime_error("わざと失敗させる"); });
    pool.submit(Priority::Low, [&] { mailbox.post([] {}); });
    while (wakes.load() == 0) std::this_thread::yield();
    LAPILLI_CHECK_EQ(mailbox.drain(), std::size_t{1});
    LAPILLI_CHECK_EQ(mailbox.drain(), std::size_t{0});
}
