#include "document.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
using namespace velox;
#define CHECK(expr)                                                            \
  do {                                                                         \
    if (!(expr)) {                                                             \
      std::fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr);           \
      std::exit(1);                                                            \
    }                                                                          \
  } while (false)
int main() {
  const auto path = std::filesystem::path(
      "velox-test-" + std::to_string(Clock::now().time_since_epoch().count()) +
      ".bin");
  auto make = [&](const std::string &s) {
    {
      std::ofstream out(path, std::ios::binary);
      out << s;
      CHECK(out.good());
    }
    auto result = open_file(path, Clock::now());
    CHECK(result && (*result)->bytes == s);
    return *result;
  };
  for (auto s :
       {std::string(), std::string("no newline"), std::string("a\r\nb\r\n"),
        std::string(chunk, '\n'), std::string(chunk - 1, 'x') + "\r\ny\n",
        std::string(chunk + 4, 'a') + "\nz"}) {
    auto d = make(s);
    CHECK(!d->ready);
    CHECK(count_lf(s) == size_t(std::count(s.begin(), s.end(), '\n')));
    index(*d, false);
    CHECK(d->ready && d->lines() == 1 + count_lf(s));
    for (size_t p : {size_t(0), chunk - 1, chunk, chunk + 1, s.size()})
      CHECK(d->line_at(p) == 1 + count_lf(std::string_view(s).substr(0, p)));
  }
  {
    auto d = make(std::string(chunk, 'x') + std::string(chunk, '\n'));
    CHECK(d->lines() == 1);
    index(*d, false);
    CHECK(d->lines() == chunk + 1);
  }
  {
    View v;
    CHECK(v.layout("one\ntwo", false));
    v.move("one\ntwo", false, height, 0);
    CHECK(v.y == 1 && v.top == 0);
    v.move("one\ntwo", false, -height, 0);
    CHECK(v.y == 0);
  }
  CHECK(estimate_lines("a\nb\n") == 3);
  CHECK(read_row("a\r\nb", 0, false)->text == U"a");
  CHECK(read_row("a\r\nb", 0, false)->next == 3);
  CHECK(!read_row("", 1, false));
  CHECK(!is_sjis("日本語"));
  CHECK(is_sjis("\x93\xfa\x96\x7b"));
  CHECK(read_row("\x93\xfa\x96\x7b", 0, true)->text == U"日本");
  CHECK(read_row("\xef\xbb\xbf日本語", 0, false)->text == U"日本語");
  CHECK(read_row("\xf0", 0, false)->text == U"\ufffd");
  CHECK(!is_sjis(std::string(chunk - 1, 'a') + "日"));
  CHECK(read_row(std::string(columns, 'x') + "\r\n", 0, false)->next ==
        columns + 2);
  {
    auto d = make(std::string(40'000'000, 'x'));
    View v;
    CHECK(v.layout(d->bytes, false));
    CHECK(v.rows.size() == height && v.rows.back().next == height * columns);
    v.move(d->bytes, false, height, 0);
    CHECK(v.top == height * columns);
    v.move(d->bytes, false, -height, 0);
    CHECK(v.top == 0);
    v.move(d->bytes, false, 3, 0, true);
    CHECK(v.top == 3 * columns && v.y == 0);
    Worker worker;
    worker.submit(d, {});
    auto empty = std::make_shared<Document>();
    worker.submit(empty, std::move(d));
    for (int i = 0; i < 1000 && !empty->ready; ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(empty->ready && empty->lines() == 1);
  }
  std::error_code error;
  std::filesystem::remove(path, error);
  CHECK(!error && !open_file(path, Clock::now()));
}
