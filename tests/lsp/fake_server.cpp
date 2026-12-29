// Domain: tests
// 試験用の言語サーバー。本文の中の合図の言葉で、ふるまいを変える。
#include "velox/lsp/protocol.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

using Json = nlohmann::json;

void send(const Json& message) {
    const std::string out = velox::lsp::framed(message.dump());
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::fflush(stdout);
}

Json range(std::size_t line, std::size_t from, std::size_t to) {
    return {{"start", {{"line", line}, {"character", from}}},
            {"end", {{"line", line}, {"character", to}}}};
}

/// 1 通に答える。続けるなら true。
bool answer(const Json& message, std::map<std::string, std::string>& texts, bool utf8) {
    const std::string method = message.value("method", "");
    const Json params = message.value("params", Json::object());
    const Json id = message.value("id", Json());
    const auto reply = [&](const Json& result) {
        send({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
    };
    if (method == "initialize") {
        Json capabilities = Json::object();
        if (utf8) capabilities["positionEncoding"] = "utf-8";
        reply({{"capabilities", capabilities}});
        // 返事をしないと先へ進まないサーバーもあるので、こちらからも聞く。
        send({{"jsonrpc", "2.0"},
              {"id", "config"},
              {"method", "workspace/configuration"},
              {"params", {{"items", {Json::object(), Json::object()}}}}});
        return true;
    }
    if (method == "textDocument/didOpen") {
        texts[params["textDocument"]["uri"]] = params["textDocument"]["text"];
        return true;
    }
    if (method == "textDocument/didChange") {
        texts[params["textDocument"]["uri"]] = params["contentChanges"][0]["text"];
        return true;
    }
    if (id.is_null() || method.empty()) return true;
    const std::string uri = params["textDocument"]["uri"];
    const std::string& text = texts[uri];
    if (text.starts_with("quit")) return false;
    if (text.starts_with("silent")) return true;
    if (text.starts_with("refuse")) {
        send({{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", -1}, {"message", "no"}}}});
        return true;
    }
    const auto& position = params["position"];
    if (method == "textDocument/hover") {
        // 渡された位置と版を、そのまま返す。
        reply({{"contents",
                {{"kind", "plaintext"},
                 {"value", std::to_string(position["line"].get<int>()) + ":" +
                               std::to_string(position["character"].get<int>()) + " " + text}}}});
    } else if (method == "textDocument/definition") {
        reply(Json::array({{{"targetUri", uri},
                            {"targetRange", range(1, 0, 9)},
                            {"targetSelectionRange", range(1, 2, 4)}}}));
    } else {
        reply(Json::array({{{"uri", uri}, {"range", range(0, 0, 1)}},
                           {{"uri", uri}, {"range", range(1, 2, 4)}},
                           {{"uri", "untitled:x"}, {"range", range(0, 0, 1)}}}));
    }
    return true;
}

} // namespace

// NOLINTNEXTLINE(cpp-rules-C3.2): テストが起動する、相手役のプログラム (§C3.2)
int main(int count, char** arguments) {
#ifdef _WIN32
    ::_setmode(::_fileno(stdin), _O_BINARY);
    ::_setmode(::_fileno(stdout), _O_BINARY);
#endif
    const bool utf8 = count > 1 && std::string_view(arguments[1]) == "utf 8\\";
    velox::lsp::Frames frames;
    std::map<std::string, std::string> texts;
    std::array<char, 1> byte{};
    while (std::fread(byte.data(), 1, 1, stdin) == 1) {
        frames.add({byte.data(), 1});
        while (const auto body = frames.next())
            if (!answer(Json::parse(*body), texts, utf8)) return 0;
    }
    return 0;
}
