// 使い捨て: Windows でファイルを並列に読むときの、どこが詰まるかを調べる。main には入れない。
#include "velox/base/newline.h"
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <latch>
#include <string>
#include <thread>
#include <vector>
using Clock = std::chrono::steady_clock;
static const wchar_t* kFile = L"big.txt";
static constexpr size_t kSize = 102000000;
static HANDLE open(DWORD flags) {
    return CreateFileW(kFile, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, flags, nullptr);
}
static void read(HANDLE h, HANDLE event, size_t at, char* to, size_t length) {
    OVERLAPPED o{};
    o.Offset = (DWORD)at;
    o.hEvent = event;
    DWORD got = 0;
    if (!ReadFile(h, to, (DWORD)length, &got, &o) && GetLastError() == ERROR_IO_PENDING) GetOverlappedResult(h, &o, &got, TRUE);
    if (got != length) std::printf("short %lu\n", got);
}
// 起きているスレッドで始めから終わりまでを測る。body(worker, next) が part を取りながら進める。
static double run(int threads, const std::function<void(int, std::atomic<size_t>&)>& body) {
    std::atomic<size_t> next = 0;
    std::latch ready(threads), done(threads);
    std::atomic<bool> go = false;
    std::vector<std::thread> pool;
    for (int i = 0; i < threads; ++i) pool.emplace_back([&, i] { ready.count_down(); while (!go) YieldProcessor(); body(i, next); done.count_down(); });
    ready.wait();
    const auto begin = Clock::now();
    go = true;
    done.wait();
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
    for (auto& t : pool) t.join();
    return ms;
}
static std::atomic<size_t> sink = 0;
static void report(const char* name, int threads, size_t batch, const std::function<double()>& once) {
    std::vector<double> took;
    for (int i = 0; i < 12; ++i) took.push_back(once());
    took.erase(took.begin(), took.begin() + 2);
    std::ranges::sort(took);
    std::printf("%-22s threads=%d batch_kb=%-5zu median=%6.2f min=%6.2f\n", name, threads, batch / 1024, took[5], took[0]);
}
int main() {
    { std::string s; while (s.size() < kSize) s += "0123456789abcdef 0123456789abcdef\n"; s.resize(kSize);
      HANDLE h = CreateFileW(kFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD n; WriteFile(h, s.data(), (DWORD)s.size(), &n, nullptr); CloseHandle(h);
      // メモリーだけの速さ (上限)
      for (int t : {1, 2, 4}) for (size_t b : {size_t(262144), size_t(1048576)}) {
        std::vector<std::vector<char>> bufs(t, std::vector<char>(b));
        report("memcpy+count", t, b, [&] { return run(t, [&](int w, auto& next) { size_t n = 0; for (size_t p; (p = next++) * b < kSize;) { size_t len = std::min(b, kSize - p * b); memcpy(bufs[w].data(), s.data() + p * b, len); n += velox::base::count_newlines({bufs[w].data(), len}); } sink += n; }); });
      }
    }
    std::printf("cores=%u\n", std::thread::hardware_concurrency());
    for (int t : {1, 2, 4}) {
        for (size_t b : {size_t(262144), size_t(1048576), size_t(4194304)}) {
            std::vector<std::vector<char>> bufs(t, std::vector<char>(b));
            std::vector<HANDLE> events; for (int i = 0; i < t; ++i) events.push_back(CreateEventW(nullptr, TRUE, FALSE, nullptr));
            const auto variant = [&](const char* name, DWORD flags, bool own, bool count) {
                report(name, t, b, [&] {
                    std::vector<HANDLE> hs; for (int i = 0; i < (own ? t : 1); ++i) hs.push_back(open(flags));
                    const bool async = flags & FILE_FLAG_OVERLAPPED;
                    double ms = run(t, [&](int w, auto& next) { size_t n = 0; for (size_t p; (p = next++) * b < kSize;) { size_t len = std::min(b, kSize - p * b); read(hs[own ? w : 0], async ? events[w] : nullptr, p * b, bufs[w].data(), len); if (count) n += velox::base::count_newlines({bufs[w].data(), len}); } sink += n; });
                    for (HANDLE h : hs) CloseHandle(h);
                    return ms;
                });
            };
            variant("shared overlapped", FILE_FLAG_OVERLAPPED, false, true);
            variant("own overlapped", FILE_FLAG_OVERLAPPED, true, true);
            variant("own sync", 0, true, true);
            variant("own sync random", FILE_FLAG_RANDOM_ACCESS, true, true);
            variant("own sync sequential", FILE_FLAG_SEQUENTIAL_SCAN, true, true);
            variant("own sync, read only", 0, true, false);
            // ファイル全体を 1 つのビューで / 各自が自分の部分だけマップ
            const auto mapped = [&](const char* name, bool each, bool prefetch) {
                report(name, t, b, [&] {
                    HANDLE h = open(0); HANDLE m = CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
                    const char* all = each ? nullptr : (const char*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
                    double ms = run(t, [&](int, auto& next) { size_t n = 0; for (size_t p; (p = next++) * b < kSize;) { size_t len = std::min(b, kSize - p * b);
                        const char* at = each ? (const char*)MapViewOfFile(m, FILE_MAP_READ, 0, (DWORD)(p * b), len) : all + p * b;
                        if (prefetch) { WIN32_MEMORY_RANGE_ENTRY r{(void*)at, len}; PrefetchVirtualMemory(GetCurrentProcess(), 1, &r, 0); }
                        n += velox::base::count_newlines({at, len}); if (each) UnmapViewOfFile(at); } sink += n; });
                    if (all) UnmapViewOfFile(all); CloseHandle(m); CloseHandle(h); return ms;
                });
            };
            mapped("map whole", false, false);
            mapped("map whole prefetch", false, true);
            mapped("map each", true, false);
            mapped("map each prefetch", true, true);
            for (HANDLE e : events) CloseHandle(e);
        }
    }
}
