// Domain: application
// プロジェクトの言語サーバー。設定にあり、このコンピューターに入っているものだけを起こす。
#pragma once
#include "velox/base/clock.h"
#include "velox/lsp/client.h"
#include "velox/session/file_session.h"
#include "velox/settings/settings.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace velox::app {

/// 起動のしかた。使えない (入っていない、clangd に要るコンパイルの記録が無い) なら空。
[[nodiscard]] std::vector<std::string> server_command(std::vector<std::string> command,
                                                      const std::filesystem::path& root);

/// Thread-safety: main-thread-only (裏の仕事の結果は Mailbox を通して届く)
class Servers {
public:
    explicit Servers(const session::Services& services) : services_(services) {}
    ~Servers() { cancel_.cancel(); }
    Servers(const Servers&) = delete;
    Servers& operator=(const Servers&) = delete;

    /// 言語ごとの起動のしかたが変わっていたら、起こし直す。
    void configure(const std::vector<settings::Language>& languages);
    /// 見ているファイルを追い、書く手が止まったら渡しておく。要る言語サーバーもここで起こす。
    void follow(base::Time now, const std::filesystem::path& root,
                const std::shared_ptr<session::FileSession>& file,
                const settings::Language& language);
    /// 次に follow を呼んでほしい時刻。
    [[nodiscard]] std::optional<base::Time> due() const noexcept { return due_; }
    void closed(const std::filesystem::path& path);

    /// language のサーバーが答えられるか。
    [[nodiscard]] bool ready(const session::FileSession& file,
                             const settings::Language& language) const;
    /// 画面に出す、language のサーバーの名前。
    [[nodiscard]] static std::string name(const settings::Language& language);
    /// file の at について聞く。ready のときだけ呼ぶ。
    void ask(lsp::Question question, const session::FileSession& file,
             const settings::Language& language, std::size_t at, lsp::Client::Done done);

private:
    [[nodiscard]] bool inside(const session::FileSession& file) const;
    void start(const settings::Language& language);
    void stop_all();

    session::Services services_;
    std::filesystem::path root_;
    std::map<std::string, std::vector<std::string>> commands_;    // 言語の名前ごと
    std::map<std::string, std::unique_ptr<lsp::Client>> clients_; // 使えないものは null
    std::map<std::string, int> restarts_;
    base::CancelFlag cancel_; // 起動の支度
    std::weak_ptr<session::FileSession> seen_;
    text::Text seen_text_;
    std::optional<base::Time> due_;
};

} // namespace velox::app
