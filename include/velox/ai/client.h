// Domain: ai
// モデルへの 1 回の問い合わせ。Claude API と、OpenAI 互換の API (llama.cpp、Ollama など)
// を同じ形で使う。
#pragma once
#include "velox/base/jobs.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace velox::ai {

enum class Api : std::uint8_t { Claude, OpenAi };

/// 問い合わせ先。
struct Endpoint {
    Api api = Api::Claude;
    std::string url; // 例: https://api.anthropic.com、http://localhost:11434/v1
    std::string model;
    std::string key; // 空なら付けない。ログや知らせには決して出さない
};

/// モデルが使える道具。
struct Tool {
    std::string name;
    std::string description;
    std::string schema; // 引数の形 (JSON Schema)
};
struct ToolCall {
    std::string id, name;
    std::string input; // JSON。モデルが書いたものなので、使う前に形を確かめる
};
struct ToolResult {
    std::string id;
    std::string text;
    bool failed = false;
};

enum class Role : std::uint8_t { User, Assistant };
/// やり取りの 1 つ分。一度送ったものは変えず、後ろに足すだけにする。
struct Message {
    Role role = Role::User;
    std::string text;
    std::vector<ToolCall> calls;     // Assistant だけ
    std::vector<ToolResult> results; // User だけ
    std::string raw; // Claude の応答の中身そのもの (JSON)。次に送るとき、そのまま戻す
};

enum class Effort : std::uint8_t { Low, Medium, High };
struct Prompt {
    std::string system;
    std::vector<Message> messages;
    std::vector<Tool> tools;
    std::string schema; // 空でなければ、答えをこの形の JSON にする
    Effort effort = Effort::Medium;
    int max_tokens = 32'000;
    bool think = true; // false なら、考えずにすぐ答えさせる (選べるモデルだけ)
};

enum class Stop : std::uint8_t {
    Done,
    Tools,   // 道具の結果を待っている
    Length,  // 長さの上限で切れた
    Refused, // モデルが答えを断った
};
struct Usage {
    std::int64_t input = 0, output = 0, cached = 0;
};
struct Reply {
    Message message;
    Stop stop = Stop::Done;
    Usage usage;
};

enum class ErrorKind : std::uint8_t {
    Network,
    Key,        // 鍵が無い、違う、権限が無い
    Busy,       // 混んでいる、使いすぎ
    Request,    // 頼み方の誤り。モデルの名前の間違いなど
    Server,     // 相手の側の不具合
    Unreadable, // 答えを読めない
    Cancelled,
};
struct Error {
    ErrorKind kind = ErrorKind::Network;
    std::string text; // 画面にそのまま出せる文
};
[[nodiscard]] std::string_view to_string(ErrorKind kind) noexcept;

/// 答えが終わるまで待つ。text は届いた分の文字で、呼び出し側のスレッドで呼ぶ。
/// 混んでいて何も届いていないときは、少し待って 2 回までやり直す。専用のスレッドから呼ぶこと。
[[nodiscard]] std::expected<Reply, Error> ask(const Endpoint& endpoint, const Prompt& prompt,
                                              const base::CancelFlag& cancel,
                                              const std::function<void(std::string_view)>& text);

} // namespace velox::ai
