// Domain: ai
// API ごとの、送る JSON の組み立てと、届く出来事の読み取り。
#pragma once
#include "velox/ai/client.h"
#include "velox/net/http.h"

#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace velox::ai::detail {

using Json = nlohmann::json;

/// 出来事を 1 つ読んだ結果。
struct Step {
    std::string text;           // 新しく届いた文字
    std::optional<Error> error; // 途中で伝えられた誤り
};

struct ClaudeWire {
    [[nodiscard]] static net::Request request(const Endpoint& endpoint, const Prompt& prompt);
    [[nodiscard]] Step read(const Json& event);
    /// 最後まで届いていれば、まとめた答え。
    [[nodiscard]] std::expected<Reply, Error> finish();

private:
    Json content_ = Json::array();
    std::map<std::size_t, std::string> inputs_; // 道具の引数。閉じるまでは文字のまま
    std::string stop_;
    Usage usage_;
    bool ended_ = false;
};

struct OpenAiWire {
    [[nodiscard]] static net::Request request(const Endpoint& endpoint, const Prompt& prompt);
    [[nodiscard]] Step read(const Json& event);
    [[nodiscard]] std::expected<Reply, Error> finish();

private:
    Message message_{.role = Role::Assistant, .text = {}, .calls = {}, .results = {}, .raw = {}};
    std::string stop_;
    Usage usage_;
};

/// 誤りの応答 (2xx でない) を、画面に出せる文に直す。
[[nodiscard]] Error error_of(const net::Response& response, std::string_view body);

/// 型が違うか無ければ、空の文字列。
[[nodiscard]] std::string string_at(const Json& object, const char* key);
[[nodiscard]] std::int64_t number_at(const Json& object, const char* key);
[[nodiscard]] Json object_at(const Json& object, const char* key);

} // namespace velox::ai::detail
