// Domain: application
#include "preview.h"

#include "velox/base/wide.h"
#include "velox/text/mapped_file.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <utility>

namespace velox::app {
namespace {

using namespace std::chrono_literals;

constexpr auto kDelay = 50ms;                     // 入力が止まってから作り直すまで
constexpr std::size_t kLargest = 8 * 1024 * 1024; // これより大きな本文は見せない

std::string hex(scene::Color color) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string out = "#";
    for (const int value : {color.r, color.g, color.b, color.a}) {
        out += kDigits[static_cast<std::size_t>(value) / 16];
        out += kDigits[static_cast<std::size_t>(value) % 16];
    }
    return out;
}

markdown::Colors colors_of(const settings::Theme& theme) {
    markdown::Colors out;
    for (const auto& entry : settings::theme_entries())
        out.emplace_back(std::string(entry.name), hex(theme.*entry.color));
    return out;
}

/// URL の道筋に使えるようにする。
std::string encoded(std::string_view path) {
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    std::string out;
    for (const char c : path) {
        const auto byte = static_cast<unsigned char>(c);
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            std::string_view("/-_.~:").contains(c)) {
            out += c;
        } else {
            out += '%';
            out += kDigits[byte / 16];
            out += kDigits[byte % 16];
        }
    }
    return out;
}

std::string decoded(std::string_view path) {
    std::string out;
    for (std::size_t i = 0; i < path.size(); ++i) {
        unsigned value = 0;
        const char* const first = path.data() + i + 1;
        if (path[i] == '%' && i + 2 < path.size() &&
            std::from_chars(first, first + 2, value, 16).ptr == first + 2) {
            out += static_cast<char>(value);
            i += 2;
        } else {
            out += path[i];
        }
    }
    return out;
}

std::string generic(const std::filesystem::path& path) {
    std::string out = base::path_to_utf8(path);
    std::ranges::replace(out, '\\', '/');
    return out;
}

markdown::RulesFor rules_for(const Preview::Languages& languages) {
    return [languages](std::string_view name) -> const syntax::LexerRules* {
        if (!languages) return nullptr;
        const auto lower = [](char c) {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        };
        const auto same = [&](std::string_view known) {
            return std::ranges::equal(known, name, {}, lower, lower);
        };
        for (const auto& language : *languages)
            if (same(language.name) || std::ranges::any_of(language.extensions, same))
                return &language.rules;
        return nullptr;
    };
}

struct Made {
    std::vector<markdown::Block> blocks;
    std::vector<std::size_t> lines;
};
Made make(const text::Text& text, const Preview::Languages& languages) {
    const std::string source = text.str();
    Made out{markdown::render(source, rules_for(languages)), {}};
    std::size_t line = 0;
    std::size_t at = 0;
    for (const auto& block : out.blocks) {
        for (; at < block.begin && at < source.size(); ++at)
            if (source[at] == '\n') ++line;
        out.lines.push_back(line);
    }
    return out;
}

} // namespace

std::filesystem::path linked_file(std::string_view target, const std::filesystem::path& from,
                                  const std::filesystem::path& root) {
    const std::string path = decoded(target.substr(0, target.find_first_of("?#")));
    if (path.empty() || path.contains(':') || path.starts_with("//") || path.contains('\0'))
        return {};
    const auto file = path.starts_with('/')
                          ? root / base::path_from_utf8(std::string_view(path).substr(1))
                          : from.parent_path() / base::path_from_utf8(path);
    std::error_code error;
    return std::filesystem::is_regular_file(file, error) ? file.lexically_normal()
                                                         : std::filesystem::path{};
}

void Preview::open(const platform::Window& window,
                   const std::shared_ptr<session::FileSession>& file, const settings::Theme& theme,
                   const std::filesystem::path& root) {
    colors_ = colors_of(theme);
    ready_ = false;
    sent_.clear();
    // 呼び戻しは window の出来事を読んでいる間に来るので、受信箱を通して、ほかの操作と順に行う。
    // この画面を閉じたあとに届いたものは、番号で見分けて捨てる。
    const auto later = [this, &mailbox = services_.mailbox, opened = ++opened_](auto action) {
        mailbox.post([this, opened, action] {
            if (view_ && opened == opened_) action();
        });
    };
    view_ = std::make_unique<platform::WebView>(
        window,
        markdown::live_page("Velox", colors_,
                            "https://" + std::string(platform::WebView::kHost) + "/"),
        platform::WebView::Events{
            .ready =
                [this, later] {
                    later([this] {
                        ready_ = true;
                        send_look();
                        send_blocks();
                    });
                },
            .message = [this, later](
                           const std::string& json) { later([this, json] { on_message(json); }); },
            .failed =
                [this, later](const std::string& reason) {
                    later([this, reason] {
                        close();
                        events_.failed(reason);
                    });
                }});
    file_.reset();
    follow(file, root);
}

void Preview::close() {
    rendering_.cancel();
    view_.reset();
    due_.reset();
    ready_ = false;
}

void Preview::follow(const std::shared_ptr<session::FileSession>& file,
                     const std::filesystem::path& root) {
    if (!view_ || file_.lock() == file) return;
    file_ = file;
    version_ = 0;
    line_.reset();
    due_ = base::Clock::now();
    const auto folder = file->path().parent_path();
    const auto inside = folder.lexically_relative(root);
    const bool in_project = !root.empty() && !inside.empty() && *inside.begin() != "..";
    base_ = "https://" + std::string(platform::WebView::kHost) + "/";
    if (in_project && inside != ".") base_ += encoded(generic(inside)) + "/";
    view_->map_folder(in_project ? root : folder);
    if (ready_) send_look();
}

void Preview::set_theme(const settings::Theme& theme) {
    auto colors = colors_of(theme);
    if (colors == colors_) return;
    colors_ = std::move(colors);
    if (ready_) send_look();
}

void Preview::set_languages(Languages languages) {
    languages_ = std::move(languages);
    version_ = 0;
    if (view_) due_ = base::Clock::now();
}

void Preview::place(const platform::TextArea& area, bool visible) {
    if (view_) view_->place(area, visible);
}

void Preview::update(base::Time now) {
    const auto file = file_.lock();
    if (!view_ || !file) return;
    const auto& document = file->document();
    if (document.version() != version_) {
        if (version_ != 0) due_ = now + kDelay;
        version_ = document.version();
    }
    if (due_ && now >= *due_) {
        due_.reset();
        render();
    }
    if (!ready_ || !document.text().counted()) return;
    const std::size_t line = document.text().line_of(file->viewport().top());
    if (line_ == line) return;
    line_ = line;
    view_->post(markdown::scroll_message(static_cast<double>(line)));
}

void Preview::render() {
    const auto file = file_.lock();
    if (!file) return;
    rendering_.cancel();
    rendering_ = {};
    if (file->document().text().size() > kLargest) {
        events_.failed("大きすぎるので、プレビューを出せません");
        return;
    }
    services_.pool.submit(base::Priority::High,
                          [this, services = services_, text = file->document().text(),
                           languages = languages_, cancel = rendering_] {
                              if (cancel.cancelled()) return;
                              auto made = make(text, languages);
                              services.mailbox.post([this, cancel, made = std::move(made)] {
                                  if (cancel.cancelled()) return;
                                  blocks_ = made.blocks;
                                  lines_ = made.lines;
                                  if (ready_) send_blocks();
                              });
                          });
}

void Preview::send_blocks() {
    const auto patch = markdown::difference(sent_, blocks_);
    view_->post(markdown::patch_message(patch, blocks_, lines_));
    sent_ = blocks_;
    if (line_) view_->post(markdown::scroll_message(static_cast<double>(*line_)));
}

void Preview::send_look() { view_->post(markdown::look_message(colors_, base_)); }

void Preview::on_message(const std::string& json) {
    const auto event = markdown::parse_event(json);
    if (!event.open.empty()) events_.open(event.open);
    const auto file = file_.lock();
    if (!event.line || !file || !file->document().text().counted()) return;
    const auto& text = file->document().text();
    const auto wanted = static_cast<std::size_t>(std::max(*event.line, 0.0));
    const std::size_t line = std::min(wanted, text.line_count() - 1);
    line_ = line; // ページの側が動いたので、送り返さない
    file->viewport().settle(text, text.line_start(line));
    events_.scrolled();
}

void Preview::export_page(const std::shared_ptr<session::FileSession>& file,
                          const settings::Theme& theme, Languages languages) {
    services_.pool.submit(
        base::Priority::High, [this, services = services_, text = file->document().text(),
                               name = file->name(), folder = file->path().parent_path(),
                               colors = colors_of(theme), languages = std::move(languages)] {
            const auto made = make(text, languages);
            const auto page = markdown::still_page(
                name, colors, "file://" + encoded(generic(folder)) + "/", made.blocks);
            std::error_code error;
            const auto out = std::filesystem::temp_directory_path(error) / "velox-preview.html";
            const bool written = !error && text::write_file(out, page).has_value();
            services.mailbox.post([this, out, written] {
                if (!written || !platform::open_page(out))
                    events_.failed("プレビューをブラウザーで開けません");
            });
        });
}

} // namespace velox::app
