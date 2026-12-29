// Domain: ai
#include "../net/server.h"
#include "velox/ai/agent.h"
#include "velox/ai/sse.h"
#include "velox/base/unicode.h"

#include <lapilli/test/check.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

using namespace velox;
using namespace std::chrono_literals;
using Json = nlohmann::json;
using net::testing::Exchange;
using net::testing::Part;

namespace {

std::vector<Part> stream(const std::vector<Json>& events) {
    std::vector<Part> out{{"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\n", 0ms}};
    for (const auto& event : events)
        out.push_back(
            {"event: " + event.value("type", "x") + "\ndata: " + event.dump() + "\n\n", 0ms});
    return out;
}
std::vector<Part> failure(int status, const std::string& type, const std::string& message,
                          const std::string& headers = {}) {
    const std::string body =
        Json{{"type", "error"}, {"error", {{"type", type}, {"message", message}}}}.dump();
    return {{"HTTP/1.1 " + std::to_string(status) + " No\r\n" + headers +
                 "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body,
             0ms}};
}

/// blocks を 1 つずつ流す Claude の答え。
std::vector<Part> claude(const std::vector<Json>& blocks, const std::string& stop) {
    std::vector<Json> events{
        {{"type", "message_start"},
         {"message", {{"usage", {{"input_tokens", 5}, {"cache_read_input_tokens", 100}}}}}}};
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        Json start = blocks[i];
        std::vector<Json> deltas;
        if (start["type"] == "text") {
            const std::string text = start["text"];
            start["text"] = "";
            const std::size_t half = base::floor_boundary(text, text.size() / 2);
            deltas.push_back({{"type", "text_delta"}, {"text", text.substr(0, half)}});
            deltas.push_back({{"type", "text_delta"}, {"text", text.substr(half)}});
        } else if (start["type"] == "tool_use") {
            const std::string input = start["input"].dump();
            start["input"] = Json::object();
            deltas.push_back({{"type", "input_json_delta"}, {"partial_json", input.substr(0, 3)}});
            deltas.push_back({{"type", "input_json_delta"}, {"partial_json", input.substr(3)}});
        } else if (start["type"] == "thinking") {
            deltas.push_back({{"type", "signature_delta"}, {"signature", start["signature"]}});
            start["signature"] = "";
        }
        events.push_back({{"type", "content_block_start"}, {"index", i}, {"content_block", start}});
        for (const auto& delta : deltas)
            events.push_back({{"type", "content_block_delta"}, {"index", i}, {"delta", delta}});
        events.push_back({{"type", "content_block_stop"}, {"index", i}});
    }
    events.push_back({{"type", "message_delta"},
                      {"delta", {{"stop_reason", stop}}},
                      {"usage", {{"output_tokens", 9}}}});
    events.push_back({{"type", "message_stop"}});
    return stream(events);
}

ai::Prompt simple(const std::string& text) {
    ai::Prompt out;
    out.system = "sys";
    out.messages.push_back(ai::question(text, {}));
    return out;
}

struct Folder {
    std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("velox-ai-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    base::JobPool pool{2};
    Folder() {
        write("src/a.cpp", "int one() { return 1; }\nint two() { return 2; }\n");
        write("src/crlf.txt", "a\r\nb\r\nc\r\n");
        write(".env", "KEY=hidden one()\n");
    }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    void write(const std::string& path, std::string_view bytes) const {
        std::filesystem::create_directories((root / path).parent_path());
        std::ofstream(root / path, std::ios::binary) << bytes;
    }
    [[nodiscard]] ai::Toolbox toolbox() {
        return {{.files =
                     std::make_shared<const project::FileList>(project::list_files(root, pool, {})),
                 .index = nullptr,
                 .unsaved = {{"src/a.cpp", text::Text::from_string("int one() { return 1; }\n"
                                                                   "int two() { return 22; }\n")}}},
                pool};
    }
};
std::string call(ai::Toolbox& tools, const std::string& name, const Json& input,
                 bool* failed = nullptr) {
    const auto result = tools.run({.id = "t", .name = name, .input = input.dump()}, {});
    if (failed != nullptr) *failed = result.failed;
    return result.text;
}

} // namespace

LAPILLI_TEST("SSE は、どこで切れて届いても同じ出来事になる") {
    const std::string bytes =
        ": ping\r\nevent: a\r\ndata: 1\r\ndata: 2\r\n\r\n"
        "data:3\n\nid: x\n\ndata: 日本\r\r";
    const auto read = [&](std::size_t step) {
        ai::SseParser parser;
        std::string out;
        for (std::size_t at = 0; at < bytes.size(); at += step)
            parser.feed(std::string_view(bytes).substr(at, step),
                        [&](std::string_view name, std::string_view data) {
                            out += std::string(name) + "=" + std::string(data) + ";";
                        });
        return out;
    };
    LAPILLI_CHECK_EQ(read(bytes.size()), std::string("a=1\n2;=3;=日本;"));
    for (std::size_t step = 1; step < 8; ++step)
        LAPILLI_CHECK_EQ(read(step), std::string("a=1\n2;=3;=日本;"));
}

LAPILLI_TEST("Claude の答えを、届いた分から渡し、送る形も決まりどおりにする") {
    net::testing::Server server([](const Exchange&) {
        return claude({{{"type", "thinking"}, {"thinking", ""}, {"signature", "sig"}},
                       {{"type", "text"}, {"text", "はい、そうです"}}},
                      "end_turn");
    });
    std::string shown;
    const auto reply =
        ai::ask({.api = ai::Api::Claude, .url = server.url(), .model = "m", .key = "k"},
                simple("質問"), {}, [&](std::string_view text) { shown += text; });
    LAPILLI_CHECK(reply && reply->stop == ai::Stop::Done);
    LAPILLI_CHECK(reply->message.text == "はい、そうです" && shown == reply->message.text);
    LAPILLI_CHECK(reply->usage.input == 105 && reply->usage.cached == 100 &&
                  reply->usage.output == 9);
    const auto raw = Json::parse(reply->message.raw);
    LAPILLI_CHECK(raw.size() == 2 && raw[0]["signature"] == "sig");
    const auto seen = server.seen().at(0);
    const auto body = Json::parse(seen.body);
    LAPILLI_CHECK(seen.head.contains("POST /v1/messages") && seen.head.contains("x-api-key: k"));
    LAPILLI_CHECK(body["model"] == "m" && body["stream"] == true && body["system"] == "sys" &&
                  body["output_config"]["effort"] == "medium" && body["fallbacks"] == "default");
    LAPILLI_CHECK(!body.contains("temperature") && !body.contains("thinking"));
}

LAPILLI_TEST("誤りを人の読める文にし、混んでいるだけならやり直す") {
    int busy = 0;
    net::testing::Server server([&](const Exchange& exchange) {
        if (exchange.body.contains("\"key\""))
            return failure(401, "authentication_error", "invalid x-api-key");
        if (exchange.body.contains("\"cut\""))
            return stream({{{"type", "message_start"}, {"message", Json::object()}}});
        if (exchange.body.contains("\"inside\""))
            return stream(
                {{{"type", "error"}, {"error", {{"type", "api_error"}, {"message", "oops"}}}}});
        if (busy++ == 0) return failure(529, "overloaded_error", "busy", "Retry-After: 1\r\n");
        return claude({{{"type", "text"}, {"text", "ok"}}}, "end_turn");
    });
    const ai::Endpoint endpoint{
        .api = ai::Api::Claude, .url = server.url(), .model = "m", .key = "k-secret"};
    const auto ask = [&](const std::string& text) {
        return ai::ask(endpoint, simple(text), {}, [](std::string_view) {});
    };
    const auto key = ask("key");
    LAPILLI_CHECK(!key && key.error().kind == ai::ErrorKind::Key &&
                  key.error().text.contains("invalid x-api-key") &&
                  !key.error().text.contains("k-secret"));
    LAPILLI_CHECK(ask("cut").error().kind == ai::ErrorKind::Network);
    LAPILLI_CHECK(ask("inside").error().kind == ai::ErrorKind::Server);
    const auto again = ask("again");
    LAPILLI_CHECK(again && again->message.text == "ok" && busy == 2);
}

LAPILLI_TEST("道具の結果を返しながら続け、考えのブロックはそのまま送り返す") {
    Folder folder;
    net::testing::Server server([](const Exchange& exchange) {
        const auto messages = Json::parse(exchange.body)["messages"];
        if (messages.size() == 1)
            return claude({{{"type", "thinking"}, {"thinking", ""}, {"signature", "s1"}},
                           {{"type", "tool_use"},
                            {"id", "c1"},
                            {"name", "search_text"},
                            {"input", {{"pattern", "two()"}}}}},
                          "tool_use");
        return claude({{{"type", "text"}, {"text", "見つけました"}}}, "end_turn");
    });
    const ai::Endpoint endpoint{
        .api = ai::Api::Claude, .url = server.url(), .model = "m", .key = "k"};
    auto prompt = ai::chat_prompt("map");
    prompt.messages.push_back(ai::question("two はどこ", "ctx"));
    auto tools = folder.toolbox();
    std::vector<std::string> steps;
    const auto stop =
        ai::converse(endpoint, prompt, tools, {},
                     {.text = [](std::string_view) {},
                      .step = [&](const std::string& what) { steps.push_back(what); }});
    LAPILLI_CHECK(stop && *stop == ai::Stop::Done && prompt.messages.size() == 4);
    LAPILLI_CHECK(steps == (std::vector<std::string>{"「two()」を探しています"}));
    const auto second = Json::parse(server.seen().at(1).body);
    const auto first = Json::parse(server.seen().at(0).body);
    LAPILLI_CHECK(second["messages"][0] == first["messages"][0] &&
                  second["system"] == first["system"] && second["tools"] == first["tools"]);
    LAPILLI_CHECK(second["messages"][1]["content"][0]["signature"] == "s1");
    const auto result = second["messages"][2]["content"][0];
    LAPILLI_CHECK(result["tool_use_id"] == "c1" &&
                  result["content"].get<std::string>().contains("return 22"));
}

LAPILLI_TEST("失敗したら、次の頼みを送れる所まで戻す") {
    Folder folder;
    net::testing::Server server(
        [](const Exchange&) { return failure(400, "invalid_request_error", "bad"); });
    ai::Prompt prompt = simple("a");
    prompt.messages.push_back(
        {.role = ai::Role::Assistant, .text = "b", .calls = {}, .results = {}, .raw = {}});
    prompt.messages.push_back(ai::question("c", {}));
    auto tools = folder.toolbox();
    const auto stop = ai::converse(
        {.api = ai::Api::Claude, .url = server.url(), .model = "m", .key = "k"}, prompt, tools, {},
        {.text = [](std::string_view) {}, .step = [](const std::string&) {}});
    LAPILLI_CHECK(!stop && stop.error().kind == ai::ErrorKind::Request);
    LAPILLI_CHECK_EQ(prompt.messages.size(), 2U);
}

LAPILLI_TEST("OpenAI 互換の API でも、文字と道具を同じ形で受け取る") {
    net::testing::Server server([](const Exchange&) {
        std::vector<Part> out{{"HTTP/1.1 200 OK\r\n\r\n", 0ms}};
        const auto say = [&](const Json& delta, const Json& finish) {
            const Json event{
                {"choices",
                 Json::array({{{"index", 0}, {"delta", delta}, {"finish_reason", finish}}})}};
            out.push_back({"data: " + event.dump() + "\n\n", 0ms});
        };
        say({{"content", "調べ"}}, nullptr);
        say({{"content", "ます"}}, nullptr);
        say({{"tool_calls",
              Json::array({{{"index", 0},
                            {"id", "c1"},
                            {"function", {{"name", "read_file"}, {"arguments", "{\"path\""}}}}})}},
            nullptr);
        say({{"tool_calls",
              Json::array({{{"index", 0}, {"function", {{"arguments", ":\"a\"}"}}}}})}},
            nullptr);
        say(Json::object(), "tool_calls");
        out.push_back({"data: [DONE]\n\n", 0ms});
        return out;
    });
    auto prompt = simple("x");
    prompt.tools = ai::Toolbox::tools();
    const auto reply =
        ai::ask({.api = ai::Api::OpenAi, .url = server.url() + "/v1", .model = "local", .key = {}},
                prompt, {}, [](std::string_view) {});
    LAPILLI_CHECK(reply && reply->stop == ai::Stop::Tools && reply->message.text == "調べます");
    LAPILLI_CHECK(reply->message.calls.size() == 1 &&
                  reply->message.calls[0].input == "{\"path\":\"a\"}");
    const auto seen = server.seen().at(0);
    LAPILLI_CHECK(seen.head.contains("/v1/chat/completions") &&
                  !seen.head.contains("authorization"));
    LAPILLI_CHECK(Json::parse(seen.body)["messages"][0]["role"] == "system");
}

LAPILLI_TEST("道具は秘密のファイルとプロジェクトの外を見せず、書き換えは提案だけにする") {
    Folder folder;
    auto tools = folder.toolbox();
    LAPILLI_CHECK(!call(tools, "list_files", Json::object()).contains(".env"));
    LAPILLI_CHECK(!call(tools, "search_text", {{"pattern", "one()"}}).contains("hidden"));
    bool failed = false;
    for (const char* path : {".env", "../x", "/etc/passwd", "C:/x", "src/../.env"}) {
        call(tools, "read_file", {{"path", path}}, &failed);
        LAPILLI_CHECK(failed);
        call(tools, "propose_edit", {{"path", path}, {"old_text", ""}, {"new_text", "x"}}, &failed);
        LAPILLI_CHECK(failed);
    }
    LAPILLI_CHECK_EQ(call(tools, "read_file", {{"path", "src/a.cpp"}, {"first_line", 2}}),
                     std::string("2\tint two() { return 22; }\n"));
    call(tools, "propose_edit", {{"path", "src/a.cpp"}, {"old_text", "return"}, {"new_text", "x"}},
         &failed);
    LAPILLI_CHECK(failed); // 2 か所にある
    call(tools, "propose_edit",
         {{"path", "src/a.cpp"}, {"old_text", "return 22"}, {"new_text", "return 3"}}, &failed);
    LAPILLI_CHECK(!failed);
    call(tools, "propose_edit",
         {{"path", "src/crlf.txt"}, {"old_text", "a\nb\n"}, {"new_text", "x\ny\n"}}, &failed);
    LAPILLI_CHECK(!failed);
    call(tools, "propose_edit", {{"path", "new.txt"}, {"old_text", ""}, {"new_text", "n\n"}});
    const auto edits = tools.edits();
    LAPILLI_CHECK(edits.size() == 3 && edits[0].created && edits[0].path == "new.txt");
    LAPILLI_CHECK(edits[1].after.contains("return 3") && edits[1].before.contains("return 22"));
    LAPILLI_CHECK_EQ(edits[2].after, std::string("x\r\ny\r\nc\r\n"));
    LAPILLI_CHECK(!std::filesystem::exists(folder.root / "new.txt"));
    LAPILLI_CHECK(ai::is_private("a/.env.local") && ai::is_private("ID_RSA") &&
                  !ai::is_private(".env.example") && !ai::is_private("src/keyboard.cpp"));
}

LAPILLI_TEST("囲みを外し、正規表現の候補を読む") {
    LAPILLI_CHECK_EQ(ai::without_fence("```cpp\nint a;\n```"), std::string("int a;\n"));
    LAPILLI_CHECK_EQ(ai::without_fence("int a;"), std::string("int a;"));
    const auto ideas = ai::parse_patterns(
        "```json\n{\"patterns\":[{\"pattern\":\"a+\",\"meaning\":\"a の並び\"},{}]}\n```");
    LAPILLI_CHECK(ideas && ideas->size() == 1 && ideas->front().meaning == "a の並び");
    LAPILLI_CHECK(!ai::parse_patterns("すみません"));
}
