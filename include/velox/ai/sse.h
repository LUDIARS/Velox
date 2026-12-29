// Domain: ai
// Server-Sent Events。少しずつ届くバイト列を、出来事の並びに直す。
#pragma once
#include <functional>
#include <string>
#include <string_view>

namespace velox::ai {

/// Thread-safety: not-thread-safe
class SseParser {
public:
    /// name は event の行。無ければ空。data は複数行なら改行でつないだもの。
    using Sink = std::function<void(std::string_view name, std::string_view data)>;
    /// 届いた bytes を読み、終わった出来事ごとに sink を呼ぶ。
    void feed(std::string_view bytes, const Sink& sink);

private:
    void line(std::string_view text, const Sink& sink);

    std::string rest_; // まだ終わっていない行
    std::string name_, data_;
    bool has_data_ = false;
    bool after_cr_ = false; // 前の行が CR で終わった。続く LF は同じ改行の残り
};

} // namespace velox::ai
