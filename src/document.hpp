#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace velox {
using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
inline double ms(Time start, Time end = Clock::now()) {
  return std::chrono::duration<double, std::milli>(end - start).count();
}
constexpr size_t chunk = 65536;
struct Document {
  std::string_view bytes;
  std::filesystem::path path;
  bool sjis = false;
  size_t estimate = 1;
  double map_ms = 0, detect_ms = 0, index_ms = 0;
  Time start;
  std::vector<size_t> prefix;
  std::atomic<bool> ready = false;
  Document() = default;
  Document(const Document &) = delete;
  ~Document();
  size_t lines() const { return ready.load() ? prefix.back() + 1 : estimate; }
  size_t line_at(size_t pos) const;
};
using File = std::shared_ptr<Document>;
std::expected<File, std::string> open_file(const std::filesystem::path &, Time);
size_t estimate_lines(std::string_view);
size_t count_lf(std::string_view);
bool is_sjis(std::string_view);
void index(Document &, const std::atomic<bool> &cancel);
class Worker {
  std::mutex mutex;
  std::condition_variable cv;
  File pending;
  std::vector<File> retired;
  std::atomic<bool> cancel = false;
  bool stop = false;
  void run();
  std::thread thread{[this] { run(); }};

public:
  ~Worker();
  void submit(File, File old);
};

constexpr int columns = 96, height = 32;
struct Row {
  std::u32string text;
  size_t next = std::string_view::npos;
};
std::expected<Row, std::string> read_row(std::string_view, size_t, bool);
struct View {
  size_t top = 0;
  int y = 0, x = 0;
  std::vector<Row> rows;
  // One checkpoint per visited screen, including virtual rows in giant lines.
  std::vector<size_t> pages{0};
  size_t number = 0;
  std::expected<void, std::string> layout(std::string_view, bool);
  void move(std::string_view, bool, int dy, int dx, bool scroll = false);
};
} // namespace velox
