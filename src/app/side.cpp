// Domain: application
#include "side.h"

#include <algorithm>
#include <charconv>

namespace velox::app {

Side::Side(const session::Services& services)
    : log_(session::FileSession::scratch(services, "AI との会話")) {
    log_->start_output({});
}

void Side::append(std::string_view text, syntax::Role role) {
    if (text.empty()) return;
    auto& document = log_->document();
    const std::size_t begin = document.text().size();
    // 末尾を見ているときだけ、増えた分について行く。
    std::vector<layout::Row> rows;
    log_->viewport().visible(document.text(), rows);
    const bool following = rows.empty() || rows.back().end >= begin;
    log_->append_output(text);
    const std::size_t end = document.text().size();
    if (role != syntax::Role::Plain) colors_.push_back({begin, end, role});
    if (following) log_->viewport().reveal(document.text(), end);
}

void Side::clear() {
    log_->start_output({});
    colors_.clear();
    links_.clear();
    answer_ = 0;
}

void Side::add_question(std::string_view text, std::string_view with) {
    const bool first = log_->document().text().empty();
    append((first ? "› " : "\n› ") + std::string(text) + "\n", syntax::Role::Function);
    if (!with.empty()) append("  渡したもの: " + std::string(with) + "\n", syntax::Role::Comment);
    append("\n", syntax::Role::Plain);
    answer_ = log_->document().text().size();
}

void Side::add_answer(std::string_view part) { append(part, syntax::Role::Plain); }

void Side::add_note(std::string_view text) {
    const auto& log = log_->document().text();
    const bool fresh = log.empty() || log.slice(log.size() - 1, log.size()) == "\n";
    append((fresh ? "· " : "\n· ") + std::string(text) + "\n", syntax::Role::Comment);
}

void Side::finish(const project::FileList* files) {
    append("\n", syntax::Role::Plain);
    if (files == nullptr) return;
    const auto& log = log_->document().text();
    const std::string answer = log.slice(answer_, log.size());
    const auto in_path = [](char c) {
        return c == '/' || c == '.' || c == '_' || c == '-' || c == '+' || (c >= '0' && c <= '9') ||
               (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               static_cast<unsigned char>(c) >= 0x80;
    };
    for (std::size_t colon = answer.find(':'); colon != std::string::npos;
         colon = answer.find(':', colon + 1)) {
        std::size_t line = 0;
        const char* const first = answer.data() + colon + 1;
        const auto [end, error] = std::from_chars(first, answer.data() + answer.size(), line);
        if (error != std::errc{} || line == 0) continue;
        std::size_t begin = colon;
        while (begin > 0 && in_path(answer[begin - 1])) --begin;
        // 前に日本語がくっついていることがあるので、知っている名前になるまで縮める。
        for (; begin < colon; ++begin) {
            std::string path = answer.substr(begin, colon - begin);
            if (!std::ranges::binary_search(files->paths, path)) continue;
            const std::size_t stop = answer_ + static_cast<std::size_t>(end - answer.data());
            links_.push_back({answer_ + begin, stop, std::move(path), line});
            colors_.push_back({answer_ + begin, stop, syntax::Role::Constant});
            break;
        }
    }
    std::ranges::sort(colors_, {}, &syntax::Span::begin);
    answer_ = log.size();
}

std::optional<std::pair<std::string, std::size_t>> Side::link_at(std::size_t at) const {
    for (const auto& link : links_)
        if (at >= link.begin && at < link.end) return std::pair{link.path, link.line};
    return std::nullopt;
}

} // namespace velox::app
