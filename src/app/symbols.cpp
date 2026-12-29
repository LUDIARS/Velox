// Domain: application
#include "symbols.h"

#include "velox/base/log.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace velox::app {
namespace {

analysis::GrammarFor grammar_for(std::vector<std::string> extensions) {
    return [extensions = std::move(extensions)](std::string_view path) -> const syntax::Grammar* {
        const std::size_t dot = path.rfind('.');
        if (dot == std::string_view::npos) return nullptr;
        const auto same = [&](const std::string& known) {
            return std::ranges::equal(path.substr(dot + 1), known, {}, [](char c) {
                return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            });
        };
        return std::ranges::any_of(extensions, same) ? syntax::Grammar::find("C++") : nullptr;
    };
}

} // namespace

void Symbols::update(const std::shared_ptr<const project::FileList>& files) {
    if (!files) return;
    if (files->root != root_) {
        cancel_.cancel();
        cancel_ = {};
        root_ = files->root;
        index_.reset();
        next_.reset();
        running_ = false;
    }
    if (std::exchange(running_, true)) {
        next_ = files;
        return;
    }
    services_.pool.submit(
        base::Priority::Low, [this, files, before = index_, cancel = cancel_,
                              grammar = grammar_for(extensions_), services = services_] {
            const auto folder = analysis::cache_folder(files->root);
            // 初めてなら、前に残したものから続ける。
            const auto known = before ? before : analysis::load(folder, services.pool);
            const auto index = analysis::build(*files, known, grammar, services.pool, cancel);
            if (index && index != known)
                if (const auto saved = analysis::save(*index, folder, services.pool); !saved)
                    base::log_error("索引を残せません: " + saved.error());
            services.mailbox.post([this, index, cancel] {
                if (cancel.cancelled()) return;
                running_ = false;
                if (index) index_ = index;
                if (const auto next = std::exchange(next_, nullptr)) update(next);
            });
        });
}

void Symbols::search(const std::string& query, std::size_t limit,
                     std::function<void(std::vector<analysis::Place>)> done) {
    search_cancel_.cancel();
    search_cancel_ = {};
    if (!index_) {
        done({});
        return;
    }
    services_.pool.submit(base::Priority::High,
                          [index = index_, query, limit, cancel = search_cancel_,
                           services = services_, done = std::move(done)] {
                              if (cancel.cancelled()) return;
                              auto places = analysis::search(*index, query, limit, services.pool);
                              services.mailbox.post([places = std::move(places), cancel, done] {
                                  if (!cancel.cancelled()) done(places);
                              });
                          });
}

void History::push(Spot spot) {
    ahead_.clear();
    // 同じ所を続けて覚えない。
    if (!back_.empty() && back_.back().file.lock() == spot.file.lock() &&
        back_.back().at == spot.at)
        return;
    if (back_.size() == kMost) back_.erase(back_.begin());
    back_.push_back(std::move(spot));
}

std::optional<History::Spot> History::move(bool forward, Spot here) {
    auto& from = forward ? ahead_ : back_;
    auto& to = forward ? back_ : ahead_;
    if (from.empty()) return std::nullopt;
    Spot spot = std::move(from.back());
    from.pop_back();
    to.push_back(std::move(here));
    return spot;
}

} // namespace velox::app
