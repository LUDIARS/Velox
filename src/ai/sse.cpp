// Domain: ai
#include "velox/ai/sse.h"

namespace velox::ai {

void SseParser::feed(std::string_view bytes, const Sink& sink) {
    while (!bytes.empty()) {
        if (after_cr_) {
            after_cr_ = false;
            if (bytes.front() == '\n') {
                bytes.remove_prefix(1);
                continue;
            }
        }
        const std::size_t end = bytes.find_first_of("\r\n");
        if (end == std::string_view::npos) {
            rest_ += bytes;
            return;
        }
        after_cr_ = bytes[end] == '\r';
        if (rest_.empty()) {
            line(bytes.substr(0, end), sink);
        } else {
            rest_ += bytes.substr(0, end);
            line(rest_, sink);
            rest_.clear();
        }
        bytes.remove_prefix(end + 1);
    }
}

void SseParser::line(std::string_view text, const Sink& sink) {
    if (text.empty()) {
        if (has_data_) sink(name_, data_);
        name_.clear();
        data_.clear();
        has_data_ = false;
        return;
    }
    const std::size_t colon = text.find(':');
    if (colon == 0) return; // 注釈。つないだままにするために送られてくる
    const std::string_view field = text.substr(0, colon);
    std::string_view value =
        colon == std::string_view::npos ? std::string_view() : text.substr(colon + 1);
    if (value.starts_with(' ')) value.remove_prefix(1);
    if (field == "event") name_ = value;
    if (field == "data") {
        if (has_data_) data_ += '\n';
        data_ += value;
        has_data_ = true;
    }
}

} // namespace velox::ai
