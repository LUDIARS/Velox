// Domain: lsp
// 書くスレッドが順番に送り、読むスレッドが返事を受ける。画面のスレッドは待たない。
#include "velox/lsp/client.h"

#include "child.h"
#include "velox/base/clock.h"
#include "velox/base/unicode.h"
#include "velox/base/wide.h"
#include "velox/lsp/protocol.h"
#include "velox/project/files.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace velox::lsp {
namespace {

using Json = nlohmann::json;

constexpr std::chrono::seconds kStartPatience{30};
constexpr std::size_t kMostPlaces = 20'000;
constexpr std::size_t kMostLine = 1000; // Place に入れる行の長さ

const Json& member(const Json& object, const char* name) {
    static const Json kNone;
    if (!object.is_object()) return kNone;
    const auto found = object.find(name);
    return found == object.end() ? kNone : *found;
}

std::string text_of(const Json& value) {
    return value.is_string() ? value.get<std::string>() : std::string();
}

std::size_t number_of(const Json& value) {
    return value.is_number_unsigned() ? value.get<std::size_t>() : 0;
}

/// 1 つのファイルの行を順に取り出す。編集中のものは渡した本文から、ほかはディスクから読む。
class Lines {
public:
    explicit Lines(std::string text) : text_(std::move(text)) {
        starts_.push_back(0);
        for (std::size_t at = text_.find('\n'); at != std::string::npos; at = text_.find('\n', at))
            starts_.push_back(++at);
    }
    [[nodiscard]] std::string_view line(std::size_t index) const {
        if (index >= starts_.size()) return {};
        const std::size_t begin = starts_[index];
        const std::size_t end = index + 1 < starts_.size() ? starts_[index + 1] - 1 : text_.size();
        std::string_view line = std::string_view(text_).substr(begin, end - begin);
        if (line.ends_with('\r')) line.remove_suffix(1);
        return line;
    }

private:
    std::string text_;
    std::vector<std::size_t> starts_;
};

/// Markdown か文字か、その並びで届く説明。
std::string hover_text(const Json& contents) {
    if (contents.is_string()) return contents.get<std::string>();
    if (contents.is_object()) return text_of(member(contents, "value"));
    std::string out;
    if (contents.is_array())
        for (const auto& part : contents) {
            const std::string text = hover_text(part);
            if (!out.empty() && !text.empty()) out += "\n\n";
            out += text;
        }
    return out;
}

Json initialize_request(const std::filesystem::path& root) {
    const std::string uri = to_uri(root);
    const Json document = {
        {"definition", {{"linkSupport", true}}},
        {"references", Json::object()},
        {"hover", {{"contentFormat", {"plaintext", "markdown"}}}},
        {"synchronization", Json::object()},
    };
    return {{"processId", nullptr},
            {"clientInfo", {{"name", "Velox"}}},
            {"rootUri", uri},
            {"workspaceFolders",
             Json::array({{{"uri", uri}, {"name", base::path_to_utf8(root.filename())}}})},
            {"capabilities",
             {{"general", {{"positionEncodings", {"utf-8", "utf-16"}}}},
              {"workspace", {{"workspaceFolders", true}, {"configuration", true}}},
              {"textDocument", document}}}};
}

} // namespace

std::string_view to_string(LspError error) noexcept {
    switch (error) {
        case LspError::NotReady: return "言語サーバーの用意がまだできていません";
        case LspError::Stopped: return "言語サーバーが止まっています";
        case LspError::TooLarge: return "ファイルが大きいので、言語サーバーには渡していません";
        case LspError::Late: return "言語サーバーの返事が時間までに来ませんでした";
        case LspError::Refused: return "言語サーバーが答えられませんでした";
    }
    return "";
}

/// Thread-safety: 書くスレッドと読むスレッドが分け合うものは mutex で守る
struct Client::Impl {
    struct Waiting {
        Question question = Question::Definition;
        Done done;
        base::Time deadline;
    };
    struct Sent {
        text::Text text;
        int version = 1;
    };

    base::Mailbox& mailbox;
    const Options options;
    std::atomic<State> state = State::Starting;

    std::mutex mutex; // 下の、columns までを守る
    std::condition_variable wake;
    std::deque<std::function<void()>> tasks; // 書くスレッドで、用意ができてから順に行う
    std::vector<std::string> replies;        // 相手からの問い合わせへの返事。いつでも送る
    std::map<std::int64_t, Waiting> waiting;
    std::map<std::string, Sent> sent; // URI ごとの、渡してある版
    std::unique_ptr<Child> child;
    bool stopping = false;
    bool finished = false; // 書くスレッドが、もう仕事を取り出さない
    Columns columns = Columns::Utf16;

    std::int64_t next_id = 1; // 書くスレッドだけが使う
    std::thread writer, reader;

    Impl(base::Mailbox& box, Options wanted) : mailbox(box), options(std::move(wanted)) {}

    // どちらのスレッドからも呼ぶもの

    void deliver(Done done, std::expected<Answer, LspError> answer) {
        mailbox.post([done = std::move(done), answer = std::move(answer)] { done(answer); });
    }

    void fail_all() {
        state = State::Stopped;
        std::map<std::int64_t, Waiting> left;
        std::deque<std::function<void()>> undone;
        {
            const std::scoped_lock lock(mutex);
            finished = true;
            left.swap(waiting);
            undone.swap(tasks);
        }
        for (auto& [id, one] : left)
            if (one.done) deliver(std::move(one.done), std::unexpected(LspError::Stopped));
        // 残りの仕事は、止まったことを見て、すぐに Stopped を返す。
        for (const auto& task : undone) task();
    }

    // 書くスレッド

    bool send(const Json& message) {
        return child->write(framed(message.dump(-1, ' ', false, Json::error_handler_t::replace)));
    }
    bool notify(const char* method, Json params) {
        return send({{"jsonrpc", "2.0"}, {"method", method}, {"params", std::move(params)}});
    }

    void write_all() {
        auto started = Child::start(options.command, options.root);
        if (!started) {
            fail_all();
            return;
        }
        {
            const std::scoped_lock lock(mutex);
            child = std::move(started);
            if (stopping) child->stop();
            waiting.emplace(0, Waiting{.question = Question::Definition,
                                       .done = {},
                                       .deadline = base::Clock::now() + kStartPatience});
        }
        reader = std::thread([this] { read_all(); });
        bool good = send({{"jsonrpc", "2.0"},
                          {"id", 0},
                          {"method", "initialize"},
                          {"params", initialize_request(options.root)}});
        while (good && step(good)) {}
        child->stop();
        reader.join();
        fail_all();
    }

    /// 1 回分の仕事。続けるなら true。
    bool step(bool& good) {
        std::vector<std::string> answers;
        std::function<void()> task;
        std::vector<std::pair<std::int64_t, Waiting>> late;
        {
            std::unique_lock lock(mutex);
            const auto ready = [this] {
                return stopping || !replies.empty() || state == State::Stopped ||
                       (state == State::Ready && !tasks.empty());
            };
            auto until = base::Time::max();
            for (const auto& [id, one] : waiting) until = std::min(until, one.deadline);
            if (until == base::Time::max())
                wake.wait(lock, ready);
            else
                wake.wait_until(lock, until, ready);
            if (stopping || state == State::Stopped) return false;
            answers.swap(replies);
            if (state == State::Ready && !tasks.empty()) {
                task = std::move(tasks.front());
                tasks.pop_front();
            }
            const auto now = base::Clock::now();
            for (auto at = waiting.begin(); at != waiting.end();) {
                if (at->second.deadline > now) {
                    ++at;
                    continue;
                }
                late.emplace_back(at->first, std::move(at->second));
                at = waiting.erase(at);
            }
        }
        for (const auto& answer : answers) good = good && child->write(framed(answer));
        for (auto& [id, one] : late) {
            if (id == 0) return false; // 起動の挨拶に返事が無い
            deliver(std::move(one.done), std::unexpected(LspError::Late));
            good = good && notify("$/cancelRequest", {{"id", id}});
        }
        if (task) task();
        return good;
    }

    /// 相手の持っている本文を、document の版に合わせる。
    bool sync(const Document& document, const std::string& uri) {
        int version = 1;
        {
            const std::scoped_lock lock(mutex);
            const auto [at, added] =
                sent.try_emplace(uri, Sent{.text = document.text, .version = 1});
            if (!added) {
                if (at->second.text.same_version(document.text)) return true;
                at->second.text = document.text;
                version = ++at->second.version;
            }
        }
        if (version == 1)
            return notify("textDocument/didOpen", {{"textDocument",
                                                    {{"uri", uri},
                                                     {"languageId", document.language},
                                                     {"version", version},
                                                     {"text", document.text.str()}}}});
        Json changes = Json::array();
        changes.push_back({{"text", document.text.str()}});
        return notify("textDocument/didChange",
                      {{"textDocument", {{"uri", uri}, {"version", version}}},
                       {"contentChanges", std::move(changes)}});
    }

    void question(Question kind, const Document& document, std::size_t at, Done done) {
        if (state != State::Ready) {
            deliver(std::move(done), std::unexpected(LspError::Stopped));
            return;
        }
        const std::string uri = to_uri(document.path);
        sync(document, uri);
        const text::Text text =
            document.text.counted() ? document.text : document.text.with_counts();
        at = std::min(at, text.size());
        const std::size_t line = text.line_of(at);
        const std::string before = text.slice(text.line_start(line), at);
        const std::int64_t id = next_id++;
        Json params = {{"textDocument", {{"uri", uri}}}};
        {
            const std::scoped_lock lock(mutex);
            params["position"] = {{"line", line},
                                  {"character", to_column(before, before.size(), columns)}};
            waiting.emplace(id, Waiting{.question = kind,
                                        .done = std::move(done),
                                        .deadline = base::Clock::now() + options.patience});
        }
        const char* method = "textDocument/definition";
        if (kind == Question::References) {
            method = "textDocument/references";
            params["context"] = {{"includeDeclaration", true}};
        } else if (kind == Question::Hover) {
            method = "textDocument/hover";
        }
        // 送れなければ相手は終わっている。読むスレッドが気づき、待っているものに知らせる。
        static_cast<void>(send(
            {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", std::move(params)}}));
    }

    // 読むスレッド

    void read_all() {
        Frames frames;
        std::array<char, 65536> buffer{};
        while (const auto length = child->read(buffer)) {
            frames.add(std::string_view(buffer.data(), *length));
            while (const auto body = frames.next()) receive(Json::parse(*body, nullptr, false));
            if (frames.broken()) break;
        }
        state = State::Stopped;
        const std::scoped_lock lock(mutex);
        wake.notify_all();
    }

    void receive(const Json& message) {
        const auto& id = member(message, "id");
        const std::string method = text_of(member(message, "method"));
        if (!method.empty()) {
            if (!id.is_null()) reply(id, method, member(message, "params"));
            return; // 知らせは使わない
        }
        if (!id.is_number_integer()) return;
        Waiting one;
        {
            const std::scoped_lock lock(mutex);
            const auto found = waiting.find(id.get<std::int64_t>());
            if (found == waiting.end()) return; // 時間切れにしたもの
            one = std::move(found->second);
            waiting.erase(found);
        }
        const auto& result = member(message, "result");
        const bool refused = !member(message, "error").is_null();
        if (id == 0) {
            greet(refused, result);
            return;
        }
        if (refused) {
            deliver(std::move(one.done), std::unexpected(LspError::Refused));
            return;
        }
        Answer answer;
        if (one.question == Question::Hover)
            answer.hover = hover_text(member(result, "contents"));
        else
            answer.places = places(result);
        deliver(std::move(one.done), std::move(answer));
    }

    /// 起動の挨拶への返事。
    void greet(bool refused, const Json& result) {
        const std::scoped_lock lock(mutex);
        if (refused) {
            state = State::Stopped;
        } else {
            if (text_of(member(member(result, "capabilities"), "positionEncoding")) == "utf-8")
                columns = Columns::Utf8;
            replies.emplace_back(R"({"jsonrpc":"2.0","method":"initialized","params":{}})");
            state = State::Ready;
        }
        wake.notify_all();
    }

    /// 相手からの問い合わせ。設定は持たず、書き換えは受けない。
    void reply(const Json& id, const std::string& method, const Json& params) {
        Json answer = {{"jsonrpc", "2.0"}, {"id", id}};
        if (method == "workspace/configuration") {
            const auto& items = member(params, "items");
            answer["result"] = Json(items.is_array() ? items.size() : 0, Json());
        } else if (method == "workspace/applyEdit") {
            answer["result"] = {{"applied", false}};
        } else if (method == "client/registerCapability" ||
                   method == "client/unregisterCapability" ||
                   method == "window/workDoneProgress/create" ||
                   method == "window/showMessageRequest") {
            answer["result"] = nullptr;
        } else {
            answer["error"] = {{"code", -32601}, {"message", "not supported"}};
        }
        const std::scoped_lock lock(mutex);
        replies.push_back(answer.dump(-1, ' ', false, Json::error_handler_t::replace));
        wake.notify_all();
    }

    /// Location 1 つか、Location か LocationLink の並び。
    std::vector<Place> places(const Json& result) {
        std::vector<Place> out;
        std::map<std::string, Lines> files;
        const auto add = [&](const Json& location) {
            const bool link = location.is_object() && location.contains("targetUri");
            const std::string uri = text_of(member(location, link ? "targetUri" : "uri"));
            const auto& range = member(location, link ? "targetSelectionRange" : "range");
            const auto path = from_uri(uri);
            if (!path || !range.is_object() || out.size() >= kMostPlaces) return;
            auto file = files.find(uri);
            if (file == files.end()) file = files.emplace(uri, Lines(contents(uri, *path))).first;
            const auto& start = member(range, "start");
            const auto& end = member(range, "end");
            const std::size_t line = number_of(member(start, "line"));
            const std::string_view text = file->second.line(line);
            const std::size_t from =
                from_column(text, number_of(member(start, "character")), columns);
            const std::size_t to =
                number_of(member(end, "line")) == line
                    ? from_column(text, number_of(member(end, "character")), columns)
                    : text.size();
            out.push_back(
                {.path = *path,
                 .line = line,
                 .column = from,
                 .length = std::max(from, to) - from,
                 .text = std::string(text.substr(0, base::floor_boundary(text, kMostLine)))});
        };
        if (result.is_array())
            std::ranges::for_each(result, add);
        else
            add(result);
        return out;
    }

    std::string contents(const std::string& uri, const std::filesystem::path& path) {
        std::optional<text::Text> edited;
        {
            const std::scoped_lock lock(mutex);
            if (const auto found = sent.find(uri); found != sent.end()) edited = found->second.text;
        }
        if (edited) return edited->str();
        return project::read_text(path, kMostBody).value_or(std::string());
    }

    void push(std::function<void()> task) {
        {
            const std::scoped_lock lock(mutex);
            if (!finished) {
                tasks.push_back(std::move(task));
                wake.notify_all();
                return;
            }
        }
        task(); // 止まったことを見て、すぐに Stopped を返す
    }
};

Client::Client(base::Mailbox& mailbox, Options options)
    : impl_(std::make_unique<Impl>(mailbox, std::move(options))) {
    impl_->writer = std::thread([impl = impl_.get()] { impl->write_all(); });
}

Client::~Client() {
    {
        const std::scoped_lock lock(impl_->mutex);
        impl_->stopping = true;
        if (impl_->child) impl_->child->stop();
        impl_->wake.notify_all();
    }
    impl_->writer.join();
}

Client::State Client::state() const noexcept { return impl_->state; }

void Client::open(Document document) {
    if (state() == State::Stopped || document.text.size() > kMostText) return;
    impl_->push([impl = impl_.get(), document = std::move(document)] {
        if (impl->state == State::Ready) impl->sync(document, to_uri(document.path));
    });
}

void Client::close(const std::filesystem::path& path) {
    if (state() == State::Stopped) return;
    impl_->push([impl = impl_.get(), uri = to_uri(path)] {
        if (impl->state != State::Ready) return;
        {
            const std::scoped_lock lock(impl->mutex);
            if (impl->sent.erase(uri) == 0) return;
        }
        impl->notify("textDocument/didClose", {{"textDocument", {{"uri", uri}}}});
    });
}

void Client::ask(Question question, Document document, std::size_t at, Done done) {
    std::optional<LspError> refused;
    if (state() == State::Starting) refused = LspError::NotReady;
    if (state() == State::Stopped) refused = LspError::Stopped;
    if (document.text.size() > kMostText) refused = LspError::TooLarge;
    if (refused) {
        impl_->deliver(std::move(done), std::unexpected(*refused));
        return;
    }
    impl_->push([impl = impl_.get(), question, document = std::move(document), at,
                 done = std::move(done)] { impl->question(question, document, at, done); });
}

} // namespace velox::lsp
