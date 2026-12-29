// Domain: lsp
// 言語サーバー 1 つとのやり取り。編集中の本文を渡し、定義や使っている所や型を聞く。
#pragma once
#include "velox/base/jobs.h"
#include "velox/text/text.h"

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace velox::lsp {

enum class LspError : std::uint8_t {
    NotReady, ///< 起動の途中
    Stopped,  ///< 起動できなかったか、途中で終わった
    TooLarge, ///< 本文が大きすぎて渡さない
    Late,     ///< 時間までに返事が無い
    Refused,  ///< 相手が誤りを返した
};
[[nodiscard]] std::string_view to_string(LspError error) noexcept;

/// 相手に見せる本文。text は版をまたいで持ち続けてよい。
struct Document {
    std::filesystem::path path; // 絶対パス
    std::string language;       // LSP の言語の名前 ("cpp" など)
    text::Text text;
};

struct Place {
    std::filesystem::path path;
    std::size_t line = 0;   // 0 始まり
    std::size_t column = 0; // 行の始まりからのバイト数
    std::size_t length = 0; // 同じ行の中でのバイト数
    std::string text;       // 行の中身 (改行を除く)。長い行は途中まで。ファイルが読めなければ空
};

enum class Question : std::uint8_t { Definition, References, Hover };

struct Answer {
    std::vector<Place> places; // Definition と References
    std::string hover;         // Hover。Markdown か、ただの文字
};

/// これより長い本文は渡さない。
inline constexpr std::size_t kMostText = std::size_t{8} << 20;

/// Thread-safety: 作ったスレッドだけで使う (中のスレッドの結果は Mailbox を通して届く)
class Client {
public:
    struct Options {
        std::vector<std::string> command; // 先頭は実行ファイルの名前か絶対パス
        std::filesystem::path root;
        std::chrono::milliseconds patience{1000}; // 返事を待つ時間
    };
    Client(base::Mailbox& mailbox, Options options);
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    enum class State : std::uint8_t { Starting, Ready, Stopped };
    [[nodiscard]] State state() const noexcept;

    /// 開いたことを知らせ、相手に先に読んでおいてもらう。
    void open(Document document);
    void close(const std::filesystem::path& path);
    using Done = std::function<void(std::expected<Answer, LspError>)>;
    /// at (バイトの位置) について聞く。変わった本文は、先に渡しておく。done は必ず 1 回呼ぶ。
    /// 起動の途中なら、待たずに NotReady を返す。
    void ask(Question question, Document document, std::size_t at, Done done);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// PATH の中の実行ファイル。今のフォルダーは探さない。絶対パスなら、あるかだけを見る。
[[nodiscard]] std::filesystem::path find_program(const std::string& name);

} // namespace velox::lsp
