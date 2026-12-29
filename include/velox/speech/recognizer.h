// Domain: speech
// whisper.cpp で、音をこのコンピューターの中だけで文字にする。
#pragma once
#include "velox/voice/listener.h"

#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

namespace velox::speech {

struct Config {
    std::filesystem::path model; // whisper.cpp の形式 (ggml) のファイル
    std::string language = "ja"; // "auto" なら聞き分ける
    std::string hint;            // 出てきそうな言葉を含む文
    bool operator==(const Config&) const = default;
};

/// Thread-safety: configure は thread-safe。ほかは 1 つのスレッドだけから呼ぶ。
class Recognizer {
public:
    Recognizer();
    ~Recognizer();
    Recognizer(const Recognizer&) = delete;
    Recognizer& operator=(const Recognizer&) = delete;

    void configure(Config config);
    /// 初めてか、モデルが替わっていれば、読み込んでから文字にする。失敗したら利用者に見せる理由。
    [[nodiscard]] std::expected<std::string, std::string> recognize(const voice::Speech& speech);
    /// モデルのメモリーを手放す。次に使うときに読み直す。
    void unload();

private:
    struct Model;
    [[nodiscard]] std::expected<void, std::string> load(const std::filesystem::path& path);

    std::mutex mutex_; // config_ を守る
    Config config_;
    std::filesystem::path loaded_;
    std::unique_ptr<Model> model_;
};

} // namespace velox::speech
