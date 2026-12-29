// Domain: lsp
// 標準入出力でやり取りする子プロセス。
#pragma once
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace velox::lsp {

/// Thread-safety: read と write は別のスレッドから呼んでよい。stop はどこからでも呼べ、
/// 待っている read と write を終わらせる。
class Child {
public:
    /// command の先頭は、find_program で見つけた絶対パス。誤りの出力は捨てる。
    [[nodiscard]] static std::unique_ptr<Child> start(std::span<const std::string> command,
                                                      const std::filesystem::path& directory);
    ~Child();
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;

    /// 読めた長さ。相手が閉じたら nullopt。
    [[nodiscard]] std::optional<std::size_t> read(std::span<char> out);
    [[nodiscard]] bool write(std::string_view bytes);
    void stop() noexcept;

private:
    struct Impl;
    explicit Child(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace velox::lsp
