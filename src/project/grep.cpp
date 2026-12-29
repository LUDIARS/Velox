// Domain: project
#include "velox/project/grep.h"

#include "velox/base/newline.h"
#include "velox/base/unicode.h"
#include "velox/base/wide.h"
#include "velox/project/ignore.h"
#include "velox/text/encoding.h"
#include "velox/text/mapped_file.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <mutex>
#include <optional>
#include <ranges>
#include <utility>

namespace velox::project {
namespace {

constexpr std::size_t kMaxFileSize = std::size_t{256} << 20;
constexpr std::size_t kMaxLine = 500; // 一覧に出す 1 行の長さ

std::string_view without_return(std::string_view line) noexcept {
    return line.ends_with('\r') ? line.substr(0, line.size() - 1) : line;
}

/// 一致した行を集める。
std::vector<Hit> search_text(std::string_view bytes, const search::Pattern& pattern,
                             std::size_t limit) {
    std::vector<Hit> out;
    std::size_t counted = 0; // ここまでの改行は数えた
    std::size_t line = 1;
    for (std::size_t at = 0; out.size() < limit;) {
        const auto match = pattern.find(bytes, at);
        if (!match) break;
        at = match->end;
        const std::size_t before = base::find_last_newline(bytes.substr(0, match->begin));
        const std::size_t begin = before == base::kNotFound ? 0 : before + 1;
        if (begin > counted || out.empty()) {
            line += base::count_newlines(bytes.substr(counted, begin - counted));
            counted = begin;
            const std::size_t length = base::find_newline(bytes.substr(begin));
            const std::string_view full = without_return(bytes.substr(begin, length));
            // 長い行では、最初の一致の少し前から出す。
            Hit hit{.line = line, .text = {}, .shortened = full.size() > kMaxLine, .matches = {}};
            hit.text =
                full.substr(0, hit.shortened ? base::floor_boundary(full, kMaxLine) : full.size());
            out.push_back(std::move(hit));
        }
        auto& hit = out.back();
        if (match->begin - begin < hit.text.size())
            hit.matches.push_back(
                {match->begin - begin, std::min(match->end - begin, hit.text.size())});
    }
    return out;
}

} // namespace

bool included(std::string_view include, std::string_view path) {
    const std::size_t slash = path.rfind('/');
    const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    bool any = false;
    bool chosen = false;
    while (!include.empty()) {
        const std::size_t length = std::min(include.find_first_of(" ,"), include.size());
        std::string_view glob = include.substr(0, length);
        include.remove_prefix(std::min(length + 1, include.size()));
        if (glob.empty()) continue;
        const bool excluded = glob.starts_with('!');
        if (excluded) glob.remove_prefix(1);
        if (glob.starts_with("./")) glob.remove_prefix(2);
        // フォルダーの名前だけを書いたら、その中のすべて。
        const bool hit =
            glob_match(glob, glob.contains('/') ? path : name) ||
            (path.starts_with(glob) &&
             (glob.ends_with('/') || (path.size() > glob.size() && path[glob.size()] == '/')));
        if (excluded && hit) return false;
        if (excluded) continue;
        any = true;
        chosen = chosen || hit;
    }
    return !any || chosen;
}

GrepSummary grep(const FileList& files, const search::Pattern& pattern, const GrepOptions& options,
                 const std::map<std::string, text::Text>& unsaved, base::JobPool& pool,
                 const base::CancelFlag& cancel, const std::function<void(FileHits)>& sink) {
    std::vector<const std::string*> targets;
    for (const auto& path : files.paths)
        if (included(options.include, path)) targets.push_back(&path);
    GrepSummary summary;
    std::mutex mutex; // sink の呼び出しと summary を守る
    std::atomic<std::size_t> lines = 0;
    std::atomic<std::size_t> searched = 0;
    // 小さなファイルをまとめて 1 つの仕事にする。
    constexpr std::size_t kBatch = 16;
    pool.parallel_for(
        (targets.size() + kBatch - 1) / kBatch, base::Priority::Normal, [&](std::size_t batch) {
            std::string buffer;
            for (std::size_t i = batch * kBatch; i < std::min(targets.size(), (batch + 1) * kBatch);
                 ++i) {
                if (cancel.cancelled() || lines.load(std::memory_order_relaxed) >= options.limit)
                    return;
                const auto& path = *targets[i];
                if (const auto edited = unsaved.find(path); edited != unsaved.end()) {
                    buffer = edited->second.str();
                } else {
                    auto read =
                        text::read_file(files.root / base::path_from_utf8(path), kMaxFileSize);
                    if (!read) continue;
                    buffer = std::move(*read);
                    const auto encoding = text::detect_encoding(buffer);
                    const bool wide =
                        encoding == text::Encoding::Utf16Le || encoding == text::Encoding::Utf16Be;
                    // NUL を含むものは文字のファイルではない。
                    if (!wide && std::string_view(buffer).substr(0, 8192).contains('\0')) continue;
                    if (!text::is_utf8(encoding))
                        buffer = text::decode(buffer, encoding);
                    else if (encoding == text::Encoding::Utf8Bom)
                        buffer.erase(0, 3);
                }
                searched.fetch_add(1, std::memory_order_relaxed);
                auto hits = search_text(buffer, pattern, options.limit);
                if (hits.empty() || cancel.cancelled()) continue;
                const std::size_t before = lines.fetch_add(hits.size());
                if (before >= options.limit) return;
                hits.resize(std::min(hits.size(), options.limit - before));
                const std::scoped_lock lock(mutex);
                ++summary.files;
                summary.lines += hits.size();
                sink({path, std::move(hits)});
            }
        });
    summary.searched = searched.load();
    summary.truncated = lines.load() >= options.limit;
    return summary;
}

std::string format_hits(const FileHits& hits) {
    std::string out = hits.path + "\n";
    std::size_t width = 4;
    if (!hits.hits.empty()) width = std::max(width, std::to_string(hits.hits.back().line).size());
    for (const auto& hit : hits.hits) {
        const std::string number = std::to_string(hit.line);
        // 途中までしか出していない行は区切りを変え、書き戻しの対象にしない。
        out += std::string(width + 2 - number.size(), ' ') + number +
               (hit.shortened ? "… " : ": ") + hit.text + "\n";
    }
    return out + "\n";
}

namespace {

/// "  12: 中身" を読む。結果の行でなければ nullopt。
std::optional<std::pair<std::size_t, std::string_view>> parse_hit(std::string_view line) {
    if (!line.starts_with("  ")) return std::nullopt;
    const std::size_t digits = line.find_first_not_of(' ');
    std::size_t number = 0;
    if (digits == std::string_view::npos) return std::nullopt;
    const auto [end, error] =
        std::from_chars(line.data() + digits, line.data() + line.size(), number);
    std::string_view rest = line.substr(static_cast<std::size_t>(end - line.data()));
    if (error != std::errc{} || number == 0) return std::nullopt;
    if (rest.starts_with(": ")) return std::pair{number, rest.substr(2)};
    if (rest == ":") return std::pair{number, std::string_view()};
    if (rest.starts_with("… "))
        return std::pair{number, std::string_view("\0", 1)}; // 書き戻さない印
    return std::nullopt;
}

} // namespace

std::vector<Location> parse_results(std::string_view listing) {
    std::vector<Location> out;
    std::string path;
    for (const auto part : listing | std::views::split('\n')) {
        const std::string_view line = without_return({part.begin(), part.end()});
        if (const auto hit = parse_hit(line)) {
            if (!path.empty() && hit->second != std::string_view("\0", 1))
                out.push_back({path, hit->first, std::string(hit->second)});
        } else if (!line.empty()) {
            path = line.starts_with(' ') ? std::string() : std::string(line);
        }
    }
    return out;
}

std::expected<Location, std::string> location_at(const text::Text& listing, std::size_t at) {
    std::size_t begin = listing.line_begin(at);
    const auto line_text = [&](std::size_t from) {
        return listing.slice(from, std::min(listing.line_end(from), from + 4096));
    };
    const std::string line = line_text(begin);
    const auto hit = parse_hit(without_return(line));
    if (!hit && (line.empty() || line.starts_with(' ') || line.starts_with('#')))
        return std::unexpected("この行は検索の結果ではありません");
    if (!hit) return Location{std::string(without_return(line)), 0, {}};
    // 上へたどって、ファイル名の行を探す。
    while (begin > 0) {
        begin = listing.line_begin(begin - 1);
        const std::string above = line_text(begin);
        if (!parse_hit(without_return(above)))
            return Location{std::string(without_return(above)), hit->first,
                            std::string(hit->second)};
    }
    return std::unexpected("ファイル名の行が見つかりません");
}

ApplySummary apply_edits(const std::filesystem::path& root, const std::vector<Location>& original,
                         const std::vector<Location>& edited) {
    using Key = std::pair<std::string, std::size_t>;
    std::map<Key, const std::string*> before;
    for (const auto& location : original)
        before.emplace(Key{location.path, location.line}, &location.text);
    struct Change {
        std::size_t line;
        const std::string* from;
        const std::string* to;
    };
    std::map<std::string, std::vector<Change>> changes;
    for (const auto& location : edited)
        if (const auto known = before.find({location.path, location.line});
            known != before.end() && *known->second != location.text)
            changes[location.path].push_back({location.line, known->second, &location.text});
    ApplySummary summary;
    for (auto& [path, lines] : changes) {
        const auto file = root / base::path_from_utf8(path);
        const auto fail = [&](std::string_view reason) {
            summary.conflicts.push_back(path + ": " + std::string(reason));
        };
        auto read = text::read_file(file, kMaxFileSize);
        if (!read) {
            fail(text::to_string(read.error()));
            continue;
        }
        const auto encoding = text::detect_encoding(*read);
        std::string content =
            text::is_utf8(encoding) ? std::move(*read) : text::decode(*read, encoding);
        std::ranges::sort(lines, {}, &Change::line);
        std::string out;
        std::size_t at = 0;
        std::size_t line = 1;
        std::size_t written = 0;
        for (const auto& change : lines) {
            const std::size_t skip = change.line - line;
            const std::size_t newline =
                skip == 0 ? at
                          : base::find_nth_newline(std::string_view(content).substr(at), skip - 1);
            if (newline == base::kNotFound) break;
            const std::size_t begin = skip == 0 ? at : at + newline + 1;
            out.append(content, at, begin - at);
            const std::size_t length = base::find_newline(std::string_view(content).substr(begin));
            const std::string_view current =
                without_return(std::string_view(content).substr(begin, length));
            const std::size_t bom = begin == 0 && current.starts_with("\xEF\xBB\xBF") ? 3 : 0;
            if (current.substr(bom) == *change.from) {
                out.append(current.substr(0, bom)).append(*change.to);
                ++written;
            } else {
                out += current;
                fail(std::to_string(change.line) + " 行目が、検索した後に変わっています");
            }
            at = begin + current.size();
            line = change.line;
        }
        if (written == 0) continue;
        out.append(content, at);
        const auto encoded = text::is_utf8(encoding)
                                 ? std::expected<std::string, text::EncodingError>(std::move(out))
                                 : text::encode(out, encoding);
        if (!encoded) {
            fail(text::to_string(encoded.error()));
            continue;
        }
        if (const auto saved = text::write_file(file, *encoded); !saved) {
            fail(text::to_string(saved.error()));
            continue;
        }
        ++summary.files;
        summary.lines += written;
    }
    return summary;
}

} // namespace velox::project
