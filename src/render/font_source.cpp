// Domain: rendering
#include "velox/base/log.h"
#include "velox/base/wide.h"
#include "velox/render/font.h"

namespace velox::render {

const std::optional<FontFile>& FontSource::file() const {
    std::call_once(searched_, [this] { file_ = find_font(name_); });
    return file_;
}

const FontFace* FontSource::face() const {
    std::call_once(loaded_, [this] {
        const auto& found = file();
        if (!found) return;
        if (auto opened = FontFace::load(found->path))
            face_ = std::move(*opened);
        else
            base::log_error(base::path_to_utf8(found->path) + ": " +
                            std::string(to_string(opened.error())));
    });
    return face_.get();
}

const FontFace* FontSource::face_for(char32_t codepoint) const {
    const auto& found = file();
    if (!found || !found->covers(codepoint)) return nullptr;
    const auto* loaded = face();
    return loaded != nullptr && loaded->has(codepoint) ? loaded : nullptr;
}

} // namespace velox::render
