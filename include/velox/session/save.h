// Domain: session
// 本文をディスクへ書く仕事と、ディスクの側で変わったかどうかの見分け。どちらもワーカーで動かす。
#pragma once
#include "velox/text/encoding.h"
#include "velox/text/text.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>

namespace velox::session {

/// ディスク上のファイルの見分け。どちらかが違えば、外で書き換えられたとみなす。
struct Stamp {
    std::filesystem::file_time_type modified;
    std::uintmax_t size = 0;
    bool exists = false;
    bool operator==(const Stamp&) const = default;
};
[[nodiscard]] Stamp stamp_of(const std::filesystem::path& path);

/// text を encoding で path へ書き、書いた後の Stamp
/// を返す。失敗したら、元のファイルは変わらない。error は画面に出せる文。
[[nodiscard]] std::expected<Stamp, std::string> save(const std::filesystem::path& path,
                                                     const text::Text& text,
                                                     text::Encoding encoding);

} // namespace velox::session
