// Domain: ui
#include "velox/ui/palette.h"

#include <algorithm>
#include <utility>

namespace velox::ui {
namespace {

char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool same(char a, char b) noexcept { return lower(a) == lower(b); }
bool boundary(std::string_view text, std::size_t at) noexcept {
    if (at == 0) return true;
    const char before = text[at - 1];
    return before == ' ' || before == '/' || before == '\\' || before == '.' || before == '_' ||
           before == '-' || (text[at] >= 'A' && text[at] <= 'Z' && before >= 'a' && before <= 'z');
}

} // namespace

std::optional<int> match_score(std::string_view query, std::string_view candidate) {
    if (query.empty()) return 0;
    // そのままの並びで含むものを、とびとびに合うものより上に置く。
    const auto whole = std::ranges::search(candidate, query, same);
    if (!whole.empty()) {
        const auto at = static_cast<std::size_t>(whole.begin() - candidate.begin());
        return 10'000 + (boundary(candidate, at) ? 1000 : 0) -
               static_cast<int>(std::min<std::size_t>(at, 500)) -
               static_cast<int>(std::min<std::size_t>(candidate.size(), 400));
    }
    int score = 0;
    std::size_t at = 0;
    bool joined = false;
    for (const char wanted : query) {
        if (wanted == ' ') {
            joined = false;
            continue;
        }
        const std::size_t from = at;
        while (at < candidate.size() && !same(candidate[at], wanted)) ++at;
        if (at == candidate.size()) return std::nullopt;
        if (joined && at == from) score += 8;
        if (boundary(candidate, at)) score += 6;
        joined = true;
        ++at;
    }
    return score * 10 - static_cast<int>(std::min<std::size_t>(candidate.size(), 400)) / 4;
}

void Palette::open(Request request) {
    request_ = std::move(request);
    query_.clear();
    open_ = true;
    filter();
}

void Palette::close() {
    open_ = false;
    request_ = {};
    query_.clear();
    shown_.clear();
}

void Palette::set_query(std::string query) {
    query_ = std::move(query);
    filter();
    if (const auto changed = request_.changed) changed(query_);
}

void Palette::filter() {
    std::vector<std::pair<int, std::size_t>> scored;
    for (std::size_t i = 0; i < request_.choices.size(); ++i) {
        const auto& choice = request_.choices[i];
        const auto by_title = match_score(query_, choice.title);
        const auto by_keyword =
            choice.keyword.empty() ? std::nullopt : match_score(query_, choice.keyword);
        if (by_title || by_keyword)
            scored.emplace_back(
                std::max(by_title.value_or(-1'000'000), by_keyword.value_or(-1'000'000)), i);
    }
    std::ranges::stable_sort(scored, std::greater<>{}, &std::pair<int, std::size_t>::first);
    shown_.clear();
    for (const auto& [score, index] : scored) shown_.push_back(index);
    selected_ = first_ = 0;
}

void Palette::accept(std::optional<std::size_t> row) {
    const auto choice = row && *row < shown_.size() ? std::optional(shown_[*row]) : std::nullopt;
    if (!request_.choices.empty() && !choice) return;
    const auto done = std::move(request_.done);
    const std::string query = std::move(query_);
    close();
    if (done) done(choice, query);
}

bool Palette::key(base::Key key) {
    const std::size_t count = shown_.size();
    const auto move = [&](std::size_t to) {
        selected_ = to;
        if (selected_ < first_) first_ = selected_;
        if (selected_ >= first_ + kRows) first_ = selected_ - kRows + 1;
    };
    switch (key) {
        case base::Key::Escape: close(); return true;
        case base::Key::Enter: accept(selected_); return true;
        case base::Key::Up:
            if (count > 0) move((selected_ + count - 1) % count);
            return true;
        case base::Key::Down:
            if (count > 0) move((selected_ + 1) % count);
            return true;
        case base::Key::PageUp: move(selected_ > kRows ? selected_ - kRows : 0); return true;
        case base::Key::PageDown:
            if (count > 0) move(std::min(selected_ + kRows, count - 1));
            return true;
        case base::Key::Tab: return true;
        default: return false;
    }
}

void Palette::declare(tela::Document& document, const Extent& extent, std::string_view preedit,
                      std::size_t at) {
    if (!open_) return;
    const float width = std::min(extent.cell * 80, extent.width - extent.cell * 4);
    const float x = (extent.width - width) / 2;
    const float pad = extent.line * 0.3F;
    const float row = extent.line * 1.3F;
    const std::size_t rows = std::min(shown_.size(), kRows);
    const float field = extent.line + 2 * pad;
    const float height = field + 2 * pad + static_cast<float>(rows) * row;
    const auto place = [&](float left, float top, float w, float h, float padding) {
        tela::Layout layout;
        layout.positioned = true;
        layout.x = left;
        layout.y = top;
        layout.width = w;
        layout.height = h;
        layout.padding = padding;
        return layout;
    };
    const float y = extent.line * 1.6F;
    // 外側を 1px 濃い色で敷いて、枠に見せる。
    tela::Drawing frame;
    frame.rectangle({0, 0, width + 2, height + 2},
                    {extent.border.r, extent.border.g, extent.border.b, extent.border.a});
    document.canvas("palette.frame", std::move(frame),
                    place(x - 1, y - 1, width + 2, height + 2, 0));
    document.panel("palette", [] {}, place(x, y, width, height, 0));
    std::string value = query_;
    value.insert(std::min(at, value.size()), preedit);
    document.text_field(std::string(kField), value,
                        {.placeholder = request_.placeholder,
                         .secret = false,
                         .on_change = [this](const std::string& text) { set_query(text); },
                         .on_submit = [this] { accept(selected_); }},
                        place(x + pad, y + pad, width - 2 * pad, field, pad));
    for (std::size_t i = 0; i < rows; ++i) {
        const std::size_t index = first_ + i;
        const auto& choice = request_.choices[shown_[index]];
        document.list_item(
            "palette.row." + std::to_string(i), " " + choice.title, choice.detail + " ",
            index == selected_, [this, index] { accept(index); },
            place(x, y + field + 2 * pad + static_cast<float>(i) * row, width, row,
                  (row - extent.line) / 2));
    }
}

} // namespace velox::ui
