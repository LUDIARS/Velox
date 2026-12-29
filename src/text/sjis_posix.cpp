// Domain: text-buffer
#include "sjis.h"
#include "velox/base/unicode.h"

#include <iconv.h>

#include <cerrno>

namespace velox::text::detail {
namespace {

class Converter {
public:
    Converter(const char* to, const char* from) noexcept : handle_(::iconv_open(to, from)) {}
    ~Converter() {
        if (valid()) ::iconv_close(handle_);
    }
    Converter(const Converter&) = delete;
    Converter& operator=(const Converter&) = delete;
    [[nodiscard]] bool valid() const noexcept {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): iconv の API の境界 (§C2.5)
        return handle_ != reinterpret_cast<iconv_t>(-1);
    }
    /// 読めた分だけ out に足し、読めなかったバイトの位置 (全部読めたら npos) を返す。
    [[nodiscard]] std::size_t convert(std::string_view bytes, std::string& out) const {
        char* in = const_cast<char*>(bytes.data());
        std::size_t left = bytes.size();
        while (left > 0) {
            char buffer[4096];
            char* at = buffer;
            std::size_t space = sizeof(buffer);
            const std::size_t result = ::iconv(handle_, &in, &left, &at, &space);
            out.append(buffer, at);
            if (result == static_cast<std::size_t>(-1) && errno != E2BIG)
                return bytes.size() - left;
        }
        return std::string_view::npos;
    }

private:
    iconv_t handle_;
};

} // namespace

void decode_sjis(std::string_view bytes, std::string& out) {
    const Converter converter("UTF-8", "CP932");
    while (!bytes.empty()) {
        const std::size_t stopped = converter.valid() ? converter.convert(bytes, out) : 0;
        if (stopped == std::string_view::npos) return;
        base::append_utf8(out, base::kReplacement);
        bytes.remove_prefix(stopped + 1);
    }
}

std::optional<std::string> encode_sjis(std::string_view utf8) {
    const Converter converter("CP932", "UTF-8");
    std::string out;
    if (!converter.valid() || converter.convert(utf8, out) != std::string_view::npos)
        return std::nullopt;
    return out;
}

} // namespace velox::text::detail
