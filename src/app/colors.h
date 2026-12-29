// Domain: application
// 開いているファイルごとの色付け。
#pragma once
#include "velox/session/file_session.h"
#include "velox/settings/settings.h"
#include "velox/syntax/highlighter.h"

#include <memory>
#include <utility>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only
class Colors {
public:
    explicit Colors(const session::Services& services) : services_(services) {}

    /// file の visible の色。
    [[nodiscard]] const std::vector<syntax::Span>& spans(
        const std::shared_ptr<session::FileSession>& file, const settings::Language& language,
        const syntax::Window& visible) {
        std::erase_if(files_, [](const auto& entry) { return entry.first.expired(); });
        for (auto& [known, highlighter] : files_)
            if (known.lock() == file) return color(*highlighter, *file, language, visible);
        files_.emplace_back(
            file, std::make_unique<syntax::Highlighter>(services_.pool, services_.mailbox));
        return color(*files_.back().second, *file, language, visible);
    }
    /// いま頼んである仕事が終わっているか。計測のため。
    [[nodiscard]] bool settled(const std::shared_ptr<session::FileSession>& file) const {
        for (const auto& [known, highlighter] : files_)
            if (known.lock() == file) return highlighter->settled(file->document());
        return true;
    }

private:
    static const std::vector<syntax::Span>& color(syntax::Highlighter& highlighter,
                                                  const session::FileSession& file,
                                                  const settings::Language& language,
                                                  const syntax::Window& visible) {
        highlighter.set_language(language.name, language.rules);
        return highlighter.spans(file.document(), visible);
    }

    session::Services services_;
    std::vector<
        std::pair<std::weak_ptr<session::FileSession>, std::unique_ptr<syntax::Highlighter>>>
        files_;
};

} // namespace velox::app
