#include "document.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <immintrin.h>
#include <lorica/byte_view.hpp>
#include <lorica/contracts.hpp>
#include <numeric>
#include <tracy/Tracy.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <iconv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace velox {
#ifdef _WIN32
constexpr DWORD share_all =
    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
#endif
// 数え上げのための順次読み取り。Windows ではマップしたページを 4 KiB ずつ
// 割り当てる手間が大きく、ReadFile で写して数える方が 1.6〜2.4 倍速い
// (CI の Windows Server 2025、100 MB、キャッシュ済み)。Linux はマップのまま読む。
class BlockReader {
#ifdef _WIN32
  HANDLE file;
  std::vector<char> buffer = std::vector<char>(BlockReader::block);

public:
  explicit BlockReader(const Document &d)
      : file(CreateFileW(d.path.c_str(), GENERIC_READ, share_all, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {}
  ~BlockReader() {
    if (file != INVALID_HANDLE_VALUE)
      CloseHandle(file);
  }
#else
public:
  explicit BlockReader(const Document &) {}
#endif
  BlockReader(const BlockReader &) = delete;
  static constexpr size_t block = 4 * chunk;
  // mapped は d.bytes の [pos, pos + mapped.size())。長さは block 以下。
  std::string_view read(size_t pos, std::string_view mapped) {
#ifdef _WIN32
    if (file != INVALID_HANDLE_VALUE) {
      OVERLAPPED at{};
      at.Offset = static_cast<DWORD>(pos);
      at.OffsetHigh = static_cast<DWORD>(static_cast<uint64_t>(pos) >> 32);
      DWORD got = 0;
      if (ReadFile(file, buffer.data(), static_cast<DWORD>(mapped.size()), &got,
                   &at) &&
          got == mapped.size())
        return {buffer.data(), got};
    }
#endif
    (void)pos;
    return mapped;
  }
};
Document::~Document() {
  if (bytes.empty())
    return;
#ifdef _WIN32
  UnmapViewOfFile(bytes.data());
#else
  munmap(const_cast<char *>(bytes.data()), bytes.size());
#endif
}
std::expected<File, std::string> open_file(const std::filesystem::path &path,
                                           Time start) {
  auto d = std::make_shared<Document>();
  d->start = start;
  d->path = path;
  {
    ZoneScopedN("mmap");
    auto t = Clock::now();
#ifdef _WIN32
    // 表示している間も、ほかのプログラムの保存・削除・改名を妨げない。
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, share_all, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
      return std::unexpected("CreateFile");
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 0 ||
        size.QuadPart > PTRDIFF_MAX) {
      CloseHandle(f);
      return std::unexpected("file size");
    }
    auto n = static_cast<size_t>(size.QuadPart);
    HANDLE mapping =
        n ? CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr)
          : nullptr;
    CloseHandle(f);
    auto p = mapping ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, n) : nullptr;
    if (mapping)
      CloseHandle(mapping);
    if (n && !p)
      return std::unexpected("MapViewOfFile");
#else
    int f = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (f < 0)
      return std::unexpected("open");
    struct stat st{};
    if (fstat(f, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        st.st_size > PTRDIFF_MAX) {
      close(f);
      return std::unexpected("regular file required");
    }
    auto n = static_cast<size_t>(st.st_size);
    void *p = n ? mmap(nullptr, n, PROT_READ, MAP_PRIVATE, f, 0) : nullptr;
    close(f);
    if (p == MAP_FAILED)
      return std::unexpected("mmap");
#endif
    if (n)
      d->bytes = {static_cast<const char *>(p), n};
    if (!lorica::byte_view::make(static_cast<const std::byte *>(p), n,
                                 PTRDIFF_MAX))
      return std::unexpected("invalid view");
    d->map_ms = ms(t);
  }
  {
    ZoneScopedN("encoding");
    auto t = Clock::now();
    d->sjis = is_sjis(d->bytes);
    d->detect_ms = ms(t);
  }
  d->estimate = estimate_lines(d->bytes);
  return d;
}

size_t count_lf(std::string_view s) {
  size_t total = 0;
  auto lf = _mm256_set1_epi8('\n');
  while (s.size() >= 32) {
    __m256i block;
    std::memcpy(&block, s.data(), 32);
    total += std::popcount(static_cast<unsigned>(
        _mm256_movemask_epi8(_mm256_cmpeq_epi8(block, lf))));
    s.remove_prefix(32);
  }
  return total + std::count(s.begin(), s.end(), '\n');
}
size_t estimate_lines(std::string_view s) {
  auto sample = s.substr(0, chunk);
  if (sample.empty())
    return 1;
  return 1 + static_cast<size_t>(double(count_lf(sample)) / sample.size() *
                                 s.size());
}
size_t Document::line_at(size_t pos) const {
  pos = std::min(pos, bytes.size());
  if (!ready.load())
    return bytes.empty()
               ? 1
               : 1 + size_t(double(pos) / bytes.size() * (estimate - 1));
  return 1 + prefix[pos / chunk] +
         count_lf(bytes.substr(pos - pos % chunk, pos % chunk));
}
void index(Document &d, const std::atomic<bool> &cancel) {
  ZoneScopedN("index");
  auto s = d.bytes;
  size_t chunks = s.size() / chunk + (s.size() % chunk != 0);
  d.prefix.resize(chunks + 1);
  auto view = lorica::byte_view::make(
      reinterpret_cast<const std::byte *>(s.data()), s.size(), PTRDIFF_MAX);
  std::atomic<size_t> next = 0;
  auto scan = [&] {
    BlockReader reader(d);
    while (!cancel.load()) {
      size_t pos = next++ * BlockReader::block;
      if (pos >= s.size())
        return;
      size_t n = std::min(BlockReader::block, s.size() - pos);
      LORICA_PRE(view && view->subview(pos, n));
      auto bytes = reader.read(pos, s.substr(pos, n));
      for (size_t at = 0; at < n; at += chunk)
        d.prefix[(pos + at) / chunk + 1] = count_lf(bytes.substr(at, chunk));
    }
  };
  {
    std::vector<std::thread> workers;
    const size_t threads = std::clamp(std::thread::hardware_concurrency(), 2u, 16u);
    for (size_t i = 1; i < std::min(threads, chunks / 4); ++i)
      workers.emplace_back(scan);
    scan();
    for (auto &w : workers)
      w.join();
  }
  if (cancel.load())
    return;
  std::partial_sum(d.prefix.begin(), d.prefix.end(), d.prefix.begin());
  d.index_ms = ms(d.start);
  d.ready.store(true);
}
Worker::~Worker() {
  {
    std::lock_guard lock(mutex);
    stop = true;
    cancel = true;
  }
  cv.notify_one();
  thread.join();
}
void Worker::submit(File f, File old) {
  {
    std::lock_guard lock(mutex);
    cancel = true;
    if (old)
      retired.push_back(std::move(old));
    pending = std::move(f);
  }
  cv.notify_one();
}
void Worker::run() {
  while (true) {
    File current;
    std::vector<File> release;
    {
      std::unique_lock lock(mutex);
      cv.wait(lock, [&] { return stop || pending; });
      if (stop)
        return;
      release.swap(retired);
      current = std::move(pending);
      cancel = false;
    }
    index(*current, cancel);
  }
}

struct Rune {
  char32_t value;
  size_t length;
};
static Rune utf8(std::string_view s) {
  unsigned char b = s[0];
  if (b < 128)
    return {b, 1};
  size_t n = b < 224 ? 2 : b < 240 ? 3 : 4;
  if (b < 194 || b > 244 || s.size() < n)
    return {};
  char32_t c = b & (127 >> n);
  for (size_t i = 1; i < n; ++i) {
    unsigned char trail = s[i];
    if ((trail & 192) != 128)
      return {};
    c = c * 64 + (trail & 63);
  }
  if ((n == 3 && c < 2048) || (n == 4 && c < 65536) ||
      (c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff)
    return {};
  return {c, n};
}
bool is_sjis(std::string_view s) {
  if (s.starts_with("\xef\xbb\xbf"))
    return false;
  for (size_t i = 0; i < std::min(chunk, s.size());) {
    auto r = utf8(s.substr(i));
    if (!r.length)
      return true;
    i += r.length;
  }
  return false;
}
static Rune japanese(std::string_view s) {
  unsigned char b = s[0];
  if (b < 128)
    return {b, 1};
  size_t n = (b >= 161 && b <= 223) ? 1 : 2;
  if (s.size() < n || s[n - 1] == '\n' || s[n - 1] == '\r')
    return {};
#ifdef _WIN32
  wchar_t w;
  if (MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, s.data(), int(n), &w, 1) ==
      1)
    return {char32_t(w), n};
#else
  struct Converter {
    iconv_t cd = iconv_open("UTF-32LE", "CP932");
    ~Converter() {
      if (cd != (iconv_t)-1)
        iconv_close(cd);
    }
  };
  thread_local Converter converter;
  char32_t c{};
  char *in = const_cast<char *>(s.data());
  char *out = reinterpret_cast<char *>(&c);
  size_t left = n, space = 4;
  if (converter.cd != (iconv_t)-1 &&
      iconv(converter.cd, &in, &left, &out, &space) != size_t(-1) && !space)
    return {c, n};
#endif
  return {};
}
std::expected<Row, std::string> read_row(std::string_view s, size_t pos,
                                         bool sjis) {
  if (!lorica::contains_range(s.size(), pos, 0))
    return std::unexpected("row offset");
  Row row;
  if (!pos && s.starts_with("\xef\xbb\xbf"))
    pos += 3;
  int cells = 0;
  while (pos < s.size()) {
    if (s[pos] == '\n' || s.substr(pos, 2) == "\r\n") {
      row.next = pos + (s[pos] == '\n' ? 1 : 2);
      break;
    }
    auto r = sjis ? japanese(s.substr(pos)) : utf8(s.substr(pos));
    if (!r.length)
      r = {U'\ufffd', 1};
    cells += r.value > 127 ? 2 : 1;
    if (cells > columns) {
      row.next = pos;
      break;
    }
    row.text.push_back(r.value < 32 ? ' ' : r.value);
    pos += r.length;
  }
  return row;
}
std::expected<void, std::string> View::layout(std::string_view s, bool sjis) {
  rows.clear();
  size_t pos = top;
  while (pos != s.npos && rows.size() < height) {
    auto row = read_row(s, pos, sjis);
    if (!row)
      return std::unexpected(row.error());
    pos = row->next;
    rows.push_back(std::move(*row));
  }
  return {};
}
void View::move(std::string_view s, bool sjis, int dy, int dx, bool scroll) {
  if (rows.empty())
    return;
  int desired = std::clamp(y + dy, 0, int(rows.size()) - 1);
  int shift = y + dy - desired;
  if (scroll || std::abs(dy) >= height) {
    shift = dy;
    desired = y;
  }
  auto before = number;
  if (shift > 0) {
    while (shift-- && rows.back().next != s.npos) {
      auto row = read_row(s, rows.back().next, sjis);
      if (!row)
        break;
      top = rows.front().next;
      rows.erase(rows.begin());
      rows.push_back(std::move(*row));
      if (++number % height == 0 && pages.size() == number / height)
        pages.push_back(top);
    }
  } else if (shift < 0) {
    number -= std::min(number, size_t(-shift));
    top = pages[number / height];
    for (size_t i = 0; i < number % height; ++i)
      top = read_row(s, top, sjis)->next;
    if (!layout(s, sjis))
      return;
  }
  if (!scroll && std::abs(dy) >= height) {
    auto distance = number > before ? number - before : before - number;
    desired = std::clamp(y + dy + (dy > 0 ? -1 : 1) * int(distance), 0,
                         int(rows.size()) - 1);
  }
  y = std::min(desired, int(rows.size()) - 1);
  x = std::clamp(x + dx, 0, int(rows[y].text.size()));
}
} // namespace velox
