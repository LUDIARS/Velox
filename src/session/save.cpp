// Domain: session
#include "velox/session/save.h"

#include "velox/text/mapped_file.h"

#include <system_error>

namespace velox::session {

Stamp stamp_of(const std::filesystem::path& path) {
    std::error_code error;
    Stamp stamp;
    stamp.modified = std::filesystem::last_write_time(path, error);
    if (error) return {};
    stamp.size = std::filesystem::file_size(path, error);
    if (error) return {};
    stamp.exists = true;
    return stamp;
}

std::expected<Stamp, std::string> save(const std::filesystem::path& path, const text::Text& text,
                                       text::Encoding encoding) {
    const auto explain = [](auto error) { return std::unexpected(std::string(to_string(error))); };
    // 変換先に無い文字があるときに、ファイルに触る前に止める。
    std::string converted;
    if (!text::is_utf8(encoding)) {
        auto encoded = text::encode(text.str(), encoding);
        if (!encoded) return explain(encoded.error());
        converted = std::move(*encoded);
    }
    auto file = text::AtomicFile::create(path);
    if (!file) return explain(file.error());
    std::expected<void, text::FileError> written;
    if (text::is_utf8(encoding)) {
        if (encoding == text::Encoding::Utf8Bom) written = file->write("\xEF\xBB\xBF");
        if (written)
            text.for_each_chunk(0, text.size(), [&](std::string_view chunk) {
                written = file->write(chunk);
                return written.has_value();
            });
    } else {
        written = file->write(converted);
    }
    if (written) written = file->commit();
    if (!written) return explain(written.error());
    return stamp_of(path);
}

} // namespace velox::session
