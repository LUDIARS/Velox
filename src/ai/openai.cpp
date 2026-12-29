// Domain: ai
// OpenAI 互換の API (chat/completions) の書き方。ローカルで動かすモデルに使う。
#include "wire.h"

#include <utility>

namespace velox::ai::detail {

net::Request OpenAiWire::request(const Endpoint& endpoint, const Prompt& prompt) {
    Json messages = Json::array();
    std::string system = prompt.system;
    if (!prompt.schema.empty())
        system +=
            "\n答えは、次の JSON Schema に合う JSON "
            "だけにしてください。説明や囲みは付けません。\n" +
            prompt.schema;
    if (!system.empty()) messages.push_back({{"role", "system"}, {"content", system}});
    for (const auto& message : prompt.messages) {
        for (const auto& result : message.results)
            messages.push_back(
                {{"role", "tool"}, {"tool_call_id", result.id}, {"content", result.text}});
        if (message.text.empty() && message.calls.empty()) continue;
        Json one{{"role", message.role == Role::User ? "user" : "assistant"},
                 {"content", message.text}};
        for (const auto& call : message.calls)
            one["tool_calls"].push_back(
                {{"id", call.id},
                 {"type", "function"},
                 {"function", {{"name", call.name}, {"arguments", call.input}}}});
        messages.push_back(std::move(one));
    }
    Json body{{"model", endpoint.model},
              {"messages", std::move(messages)},
              {"max_tokens", prompt.max_tokens},
              {"stream", true}};
    for (const auto& tool : prompt.tools)
        body["tools"].push_back({{"type", "function"},
                                 {"function",
                                  {{"name", tool.name},
                                   {"description", tool.description},
                                   {"parameters", Json::parse(tool.schema, nullptr, false)}}}});
    net::Request request{.url = endpoint.url + "/chat/completions",
                         .headers = {{"content-type", "application/json"}},
                         .body = body.dump(-1, ' ', false, Json::error_handler_t::replace)};
    if (!endpoint.key.empty())
        request.headers.push_back({"authorization", "Bearer " + endpoint.key});
    return request;
}

Step OpenAiWire::read(const Json& event) {
    Step out;
    if (event.contains("error")) {
        const auto& error = event["error"];
        out.error = Error{ErrorKind::Server, std::string(to_string(ErrorKind::Server)) + ": " +
                                                 (error.is_string() ? error.get<std::string>()
                                                                    : string_at(error, "message"))};
        return out;
    }
    if (const auto usage = object_at(event, "usage"); !usage.empty()) {
        usage_.input = number_at(usage, "prompt_tokens");
        usage_.output = number_at(usage, "completion_tokens");
    }
    const auto choices = event.find("choices");
    if (choices == event.end() || !choices->is_array() || choices->empty()) return out;
    const auto& choice = (*choices)[0];
    if (std::string stop = string_at(choice, "finish_reason"); !stop.empty())
        stop_ = std::move(stop);
    const auto delta = object_at(choice, "delta");
    out.text = string_at(delta, "content");
    message_.text += out.text;
    const auto calls = delta.find("tool_calls");
    if (calls == delta.end() || !calls->is_array()) return out;
    for (const auto& part : *calls) {
        constexpr std::size_t kMostCalls = 1000;
        const auto index = static_cast<std::size_t>(number_at(part, "index"));
        if (index >= kMostCalls) continue;
        if (message_.calls.size() <= index) message_.calls.resize(index + 1);
        auto& call = message_.calls[index];
        if (std::string id = string_at(part, "id"); !id.empty()) call.id = std::move(id);
        const auto function = object_at(part, "function");
        call.name += string_at(function, "name");
        call.input += string_at(function, "arguments");
    }
    return out;
}

std::expected<Reply, Error> OpenAiWire::finish() {
    if (stop_.empty()) return std::unexpected(Error{ErrorKind::Network, "答えが途中で切れました"});
    Reply out{.message = std::move(message_),
              .stop = stop_ == "length"           ? Stop::Length
                      : stop_ == "content_filter" ? Stop::Refused
                                                  : Stop::Done,
              .usage = usage_};
    if (out.stop != Stop::Done) out.message.calls.clear();
    for (std::size_t i = 0; i < out.message.calls.size(); ++i) {
        auto& call = out.message.calls[i];
        if (call.input.empty()) call.input = "{}";
        if (call.id.empty()) call.id = "call_" + std::to_string(i); // 付けないサーバーがある
        if (call.name.empty() || !Json::parse(call.input, nullptr, false).is_object())
            return std::unexpected(Error{ErrorKind::Unreadable, "道具の引数を読めませんでした"});
    }
    if (!out.message.calls.empty()) out.stop = Stop::Tools;
    return out;
}

} // namespace velox::ai::detail
