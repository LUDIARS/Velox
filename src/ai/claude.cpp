// Domain: ai
// Claude API (Messages) の書き方。
#include "wire.h"

#include <utility>

namespace velox::ai::detail {
namespace {

const char* name_of(Effort effort) noexcept {
    switch (effort) {
        case Effort::Low: return "low";
        case Effort::Medium: return "medium";
        case Effort::High: return "high";
    }
    return "medium";
}

Json parsed(const std::string& text) { return Json::parse(text, nullptr, false); }

Json content_of(const Message& message) {
    // 考えの途中のブロックなどは、変えると受け取ってもらえないので、届いたまま戻す。
    if (!message.raw.empty())
        if (auto raw = parsed(message.raw); raw.is_array()) return raw;
    Json out = Json::array();
    for (const auto& result : message.results) {
        Json block{{"type", "tool_result"}, {"tool_use_id", result.id}, {"content", result.text}};
        if (result.failed) block["is_error"] = true;
        out.push_back(std::move(block));
    }
    if (!message.text.empty()) out.push_back({{"type", "text"}, {"text", message.text}});
    for (const auto& call : message.calls) {
        auto input = parsed(call.input);
        out.push_back({{"type", "tool_use"},
                       {"id", call.id},
                       {"name", call.name},
                       {"input", input.is_object() ? std::move(input) : Json::object()}});
    }
    return out;
}

} // namespace

net::Request ClaudeWire::request(const Endpoint& endpoint, const Prompt& prompt) {
    Json body{{"model", endpoint.model},
              {"max_tokens", prompt.max_tokens},
              {"stream", true},
              // 変わらない先頭の部分を、相手の側に覚えておいてもらう。
              {"cache_control", {{"type", "ephemeral"}}},
              {"output_config", {{"effort", name_of(prompt.effort)}}},
              {"messages", Json::array()}};
    if (!prompt.system.empty()) body["system"] = prompt.system;
    if (!prompt.think) body["thinking"] = {{"type", "disabled"}};
    if (!prompt.schema.empty())
        body["output_config"]["format"] = {{"type", "json_schema"},
                                           {"schema", parsed(prompt.schema)}};
    for (const auto& message : prompt.messages)
        body["messages"].push_back({{"role", message.role == Role::User ? "user" : "assistant"},
                                    {"content", content_of(message)}});
    for (const auto& tool : prompt.tools)
        body["tools"].push_back({{"name", tool.name},
                                 {"description", tool.description},
                                 {"input_schema", parsed(tool.schema)},
                                 {"eager_input_streaming", true}});
    net::Request request{.url = endpoint.url + "/v1/messages",
                         .headers = {{"content-type", "application/json"},
                                     {"anthropic-version", "2026-10-21"},
                                     {"x-api-key", endpoint.key}},
                         .body = {}};
    // 安全の判定で断られたとき、相手の側で別のモデルに回してもらう。Haiku には無い。
    if (!endpoint.model.contains("haiku")) {
        body["fallbacks"] = "default";
        request.headers.push_back({"anthropic-beta", "server-side-fallback-2026-07-01"});
    }
    request.body = body.dump(-1, ' ', false, Json::error_handler_t::replace);
    return request;
}

Step ClaudeWire::read(const Json& event) {
    Step out;
    const std::string type = string_at(event, "type");
    const auto index = static_cast<std::size_t>(number_at(event, "index"));
    constexpr std::size_t kMostBlocks = 10'000;
    if (type == "error") {
        const auto detail = object_at(event, "error");
        const std::string kind = string_at(detail, "type");
        const bool busy = kind == "overloaded_error" || kind == "rate_limit_error";
        out.error = Error{busy ? ErrorKind::Busy : ErrorKind::Server,
                          std::string(to_string(busy ? ErrorKind::Busy : ErrorKind::Server)) +
                              ": " + string_at(detail, "message")};
    } else if (type == "message_start") {
        const auto usage = object_at(object_at(event, "message"), "usage");
        usage_.cached = number_at(usage, "cache_read_input_tokens");
        usage_.input = number_at(usage, "input_tokens") + usage_.cached +
                       number_at(usage, "cache_creation_input_tokens");
    } else if (type == "content_block_start" && index < kMostBlocks) {
        while (content_.size() <= index) content_.push_back(Json::object());
        content_[index] = object_at(event, "content_block");
        out.text = string_at(content_[index], "text");
    } else if (type == "content_block_delta" && index < content_.size()) {
        const auto delta = object_at(event, "delta");
        auto& block = content_[index];
        const auto append = [&](const char* key) {
            block[key] = string_at(block, key) + string_at(delta, key);
        };
        const std::string kind = string_at(delta, "type");
        if (kind == "text_delta") {
            out.text = string_at(delta, "text");
            append("text");
        } else if (kind == "thinking_delta") {
            append("thinking");
        } else if (kind == "signature_delta") {
            append("signature");
        } else if (kind == "input_json_delta") {
            inputs_[index] += string_at(delta, "partial_json");
        }
    } else if (type == "message_delta") {
        const auto delta = object_at(event, "delta");
        if (const std::string stop = string_at(delta, "stop_reason"); !stop.empty()) stop_ = stop;
        usage_.output = number_at(object_at(event, "usage"), "output_tokens");
    } else if (type == "message_stop") {
        ended_ = true;
    }
    return out;
}

std::expected<Reply, Error> ClaudeWire::finish() {
    if (!ended_) return std::unexpected(Error{ErrorKind::Network, "答えが途中で切れました"});
    if (stop_ == "schema_enforcement_failed")
        return std::unexpected(Error{ErrorKind::Unreadable,
                                     "決めた形の答えになりませんでした。もう一度試してください"});
    Reply out;
    out.message.role = Role::Assistant;
    out.usage = usage_;
    out.stop = stop_ == "tool_use"     ? Stop::Tools
               : stop_ == "max_tokens" ? Stop::Length
               : stop_ == "refusal"    ? Stop::Refused
                                       : Stop::Done;
    for (std::size_t i = 0; i < content_.size(); ++i) {
        auto& block = content_[i];
        const std::string type = string_at(block, "type");
        if (type == "text") out.message.text += string_at(block, "text");
        if (type != "tool_use") continue;
        if (const auto input = inputs_.find(i); input != inputs_.end()) {
            auto value = parsed(input->second);
            if (!value.is_object()) {
                // 途中で切れた引数で道具を動かさない。
                if (out.stop == Stop::Tools)
                    return std::unexpected(
                        Error{ErrorKind::Unreadable, "道具の引数を読めませんでした"});
                value = Json::object();
            }
            block["input"] = std::move(value);
        }
        if (out.stop == Stop::Tools)
            out.message.calls.push_back({string_at(block, "id"), string_at(block, "name"),
                                         object_at(block, "input").dump()});
    }
    out.message.raw = content_.dump(-1, ' ', false, Json::error_handler_t::replace);
    return out;
}

} // namespace velox::ai::detail
