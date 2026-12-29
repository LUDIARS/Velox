// Domain: application
// AI への問い合わせの係。鍵、送ってよいかの記録、専用のスレッドを持ち、結果を UI スレッドへ返す。
#pragma once
#include "velox/ai/agent.h"
#include "velox/session/file_session.h"
#include "velox/settings/settings.h"

#include <atomic>
#include <expected>
#include <filesystem>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only (スレッドには、頼みごとの写しだけを渡す)
class Assistant {
public:
    /// state は、AI についての選択を覚えておくファイル。鍵は入れない。
    Assistant(const session::Services& services, std::filesystem::path state);
    ~Assistant();
    Assistant(const Assistant&) = delete;
    Assistant& operator=(const Assistant&) = delete;

    void configure(const settings::Ai& settings);
    /// 鍵があるか、鍵の要らない相手か。
    [[nodiscard]] bool ready();
    /// 鍵を使い始め、保存する。保存できなかった理由を返すが、鍵はそのまま使える。
    std::expected<void, std::string> set_key(std::string key);
    void forget_key();

    /// root のプロジェクトを送ってよいか。
    [[nodiscard]] bool allowed(const std::filesystem::path& root) const;
    void allow(const std::filesystem::path& root, bool allowed);
    [[nodiscard]] bool completion() const noexcept { return completion_; }
    void set_completion(bool on);

    struct Chat {
        std::function<void(const std::string&)> text, step;
        std::function<void(const std::expected<ai::Stop, ai::Error>&, std::vector<ai::FileEdit>)>
            done;
    };
    /// 会話を続ける。前の答えの途中なら false。
    bool chat(const std::string& question, const std::string& context, ai::Workspace workspace,
              Chat events);
    [[nodiscard]] bool chatting() const noexcept { return chatting_; }
    void stop_chat();
    void new_chat();

    enum class Use : std::uint8_t { Work, Completion };
    using Done = std::function<void(const std::expected<ai::Reply, ai::Error>&)>;
    /// 1 回だけの問い合わせ。同じ use の前の問い合わせは取り消し、その done は呼ばない。
    void ask(Use use, ai::Prompt prompt, Done done);
    void cancel(Use use);
    [[nodiscard]] bool asking(Use use) const noexcept;

private:
    struct Worker {
        std::shared_ptr<std::atomic<bool>> finished; // スレッドが最後に立てる
        base::CancelFlag cancel;
        std::thread thread;
    };
    void launch(const base::CancelFlag& cancel, std::function<void()> work);
    void reap();
    [[nodiscard]] ai::Endpoint endpoint(Use use) const;
    void save_state() const;

    struct Slot {
        base::CancelFlag cancel;
        bool busy = false;
    };

    session::Services services_;
    std::filesystem::path state_;
    settings::Ai settings_;
    std::string key_;
    bool looked_ = false; // 保存してある鍵を探したか
    bool completion_ = false;
    std::vector<std::string> blocked_; // 送らないプロジェクトの根
    std::optional<ai::Prompt> prompt_; // 会話。問い合わせの間はスレッドが持つ
    bool chatting_ = false;
    bool dropped_ = false; // 今の答えが終わったら、その会話を捨てる
    Slot chat_;
    Slot slots_[2]; // Use の順
    std::list<Worker> workers_;
};

} // namespace velox::app
