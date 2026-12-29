// Domain: tests
#include "velox/base/clock.h"
#include "velox/base/wide.h"
#include "velox/lsp/client.h"

#include <lapilli/test/check.hpp>

#include <optional>
#include <string>
#include <thread>

using namespace velox;
using namespace std::chrono_literals;
using lsp::Client;
using lsp::LspError;
using lsp::Question;

namespace {

const std::filesystem::path kFile = std::filesystem::temp_directory_path() / "velox lsp" / "a.cpp";

struct Fixture {
    base::Mailbox mailbox;
    std::optional<Client> client;

    explicit Fixture(std::vector<std::string> command, std::chrono::milliseconds patience = 10s) {
        client.emplace(mailbox, Client::Options{.command = std::move(command),
                                                .root = std::filesystem::temp_directory_path(),
                                                .patience = patience});
    }
    template <typename Condition>
    bool wait(const Condition& done) {
        const auto until = base::Clock::now() + 20s;
        while (!done()) {
            if (base::Clock::now() > until) return false;
            mailbox.drain();
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    bool ready() {
        return wait([this] { return client->state() != Client::State::Starting; }) &&
               client->state() == Client::State::Ready;
    }
    std::expected<lsp::Answer, LspError> ask(Question question, const std::string& text,
                                             std::size_t at) {
        std::optional<std::expected<lsp::Answer, LspError>> out;
        client->ask(question, {kFile, "cpp", text::Text::from_string(text)}, at,
                    [&out](auto answer) { out = std::move(answer); });
        LAPILLI_CHECK(wait([&out] { return out.has_value(); }));
        return out.value_or(std::unexpected(LspError::Late));
    }
};

const std::string kServer = VELOX_FAKE_SERVER;

} // namespace

LAPILLI_TEST("定義と使っている所を、バイトの位置で受け取る") {
    Fixture fixture({kServer});
    LAPILLI_CHECK(fixture.ready());
    const auto found = fixture.ask(Question::Definition, "x\r\naあ😀b\r\n", 0);
    LAPILLI_CHECK(found && found->places.size() == 1);
    LAPILLI_CHECK(found->places[0].path == kFile);
    LAPILLI_CHECK_EQ(found->places[0].line, std::size_t{1});
    LAPILLI_CHECK_EQ(found->places[0].column, std::size_t{4});
    LAPILLI_CHECK_EQ(found->places[0].length, std::size_t{4});
    LAPILLI_CHECK_EQ(found->places[0].text, std::string("aあ😀b"));
    // file: でないものは数えない。
    LAPILLI_CHECK_EQ(fixture.ask(Question::References, "x\nyyyyy", 0)->places.size(),
                     std::size_t{2});
}

LAPILLI_TEST("聞く前に、変わった本文を渡す") {
    Fixture fixture({kServer});
    LAPILLI_CHECK(fixture.ready());
    fixture.client->open({kFile, "cpp", text::Text::from_string("前")});
    LAPILLI_CHECK_EQ(fixture.ask(Question::Hover, "一\n😀後", 8)->hover,
                     std::string("1:2 一\n😀後"));
    LAPILLI_CHECK_EQ(fixture.ask(Question::Hover, "三", 3)->hover, std::string("0:1 三"));
}

LAPILLI_TEST("バイトで数える相手と、記号や空白の入った引数") {
    Fixture fixture({kServer, "utf 8\\"});
    LAPILLI_CHECK(fixture.ready());
    LAPILLI_CHECK_EQ(fixture.ask(Question::Hover, "あい", 6)->hover, std::string("0:6 あい"));
}

LAPILLI_TEST("断られたとき、黙っているとき、途中で終わったとき") {
    Fixture fixture({kServer}, 100ms);
    LAPILLI_CHECK(fixture.ready());
    LAPILLI_CHECK(fixture.ask(Question::Hover, "refuse", 0).error() == LspError::Refused);
    LAPILLI_CHECK(fixture.ask(Question::Hover, "silent", 0).error() == LspError::Late);
    LAPILLI_CHECK(fixture.ask(Question::Hover, std::string(lsp::kMostText + 1, 'x'), 0).error() ==
                  LspError::TooLarge);
    LAPILLI_CHECK(fixture.ask(Question::Hover, "quit", 0).error() == LspError::Stopped);
    LAPILLI_CHECK(fixture.client->state() == Client::State::Stopped);
    LAPILLI_CHECK(fixture.ask(Question::Hover, "後", 0).error() == LspError::Stopped);
}

LAPILLI_TEST("無い実行ファイルと、返事を待っている間の片付け") {
    Fixture missing({base::path_to_utf8(kFile) + "-none"});
    LAPILLI_CHECK(!missing.ready());
    for (int i = 0; i < 10; ++i) {
        Fixture fixture({kServer});
        if (i % 2 == 0) LAPILLI_CHECK(fixture.ready());
        fixture.client->ask(Question::Hover, {kFile, "cpp", text::Text::from_string("silent")}, 0,
                            [](const auto&) {});
        fixture.client.reset();
    }
}

LAPILLI_TEST("実行ファイルは PATH からだけ探す") {
#ifdef _WIN32
    LAPILLI_CHECK(!lsp::find_program("cmd").empty());
#else
    LAPILLI_CHECK(!lsp::find_program("sh").empty());
#endif
    LAPILLI_CHECK(lsp::find_program("velox-no-such-program").empty());
    LAPILLI_CHECK(lsp::find_program("./sh").empty());
    LAPILLI_CHECK(lsp::find_program(kServer) == base::path_from_utf8(kServer));
}
