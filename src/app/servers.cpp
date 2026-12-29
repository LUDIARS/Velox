// Domain: application
#include "servers.h"

#include "velox/base/wide.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace velox::app {
namespace {

using namespace std::chrono_literals;
constexpr auto kPause = 300ms; // 書く手が止まったとみなすまで
constexpr int kMostRestarts = 3;

/// clangd が自分で見つけられる場所の、コンパイルの記録か設定。
bool found_by_clangd(const std::filesystem::path& root) {
    std::error_code error;
    return std::ranges::any_of(
        std::vector<std::filesystem::path>{"compile_commands.json", "compile_flags.txt", ".clangd",
                                           "build/compile_commands.json"},
        [&](const auto& name) { return std::filesystem::exists(root / name, error); });
}

/// build/<構成>/ と out/build/<構成>/ の中の、いちばん新しいコンパイルの記録のフォルダー。
std::filesystem::path newest_build(const std::filesystem::path& root) {
    std::filesystem::path newest;
    std::filesystem::file_time_type written = std::filesystem::file_time_type::min();
    for (const char* const parent : {"build", "out/build"}) {
        std::error_code error;
        for (std::filesystem::directory_iterator at(root / parent, error), end; !error && at != end;
             at.increment(error)) {
            std::error_code none;
            const auto time =
                std::filesystem::last_write_time(at->path() / "compile_commands.json", none);
            if (none || time <= written) continue;
            written = time;
            newest = at->path();
        }
    }
    return newest;
}

std::string language_id(const settings::Language& language, const std::filesystem::path& path) {
    const std::string extension = base::path_to_utf8(path.extension());
    if (language.name == "C++") return extension == ".c" ? "c" : "cpp";
    if (language.name == "TypeScript") {
        if (extension == ".tsx") return "typescriptreact";
        if (extension == ".jsx") return "javascriptreact";
        return extension == ".ts" ? "typescript" : "javascript";
    }
    std::string id = language.name;
    std::ranges::transform(id, id.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    });
    return id;
}

} // namespace

std::vector<std::string> server_command(std::vector<std::string> command,
                                        const std::filesystem::path& root) {
    if (command.empty()) return {};
    const auto program = lsp::find_program(command[0]);
    if (program.empty()) return {};
    const bool told = std::ranges::any_of(command, [](const std::string& word) {
        return word.starts_with("--compile-commands-dir");
    });
    if (program.stem() == "clangd" && !told && !found_by_clangd(root)) {
        // 記録が無いと、当てずっぽうの答えになる。自前の索引のほうがよい。
        const auto build = newest_build(root);
        if (build.empty()) return {};
        command.push_back("--compile-commands-dir=" + base::path_to_utf8(build));
    }
    command[0] = base::path_to_utf8(program);
    return command;
}

void Servers::configure(const std::vector<settings::Language>& languages) {
    std::map<std::string, std::vector<std::string>> commands;
    for (const auto& language : languages)
        if (!language.server.empty()) commands.try_emplace(language.name, language.server);
    if (commands == commands_) return;
    stop_all();
    commands_ = std::move(commands);
}

void Servers::stop_all() {
    cancel_.cancel();
    cancel_ = {};
    clients_.clear();
    restarts_.clear();
    seen_.reset();
}

bool Servers::inside(const session::FileSession& file) const {
    if (root_.empty() || file.path().empty()) return false;
    const auto path = file.path().lexically_relative(root_);
    return !path.empty() && *path.begin() != "..";
}

void Servers::start(const settings::Language& language) {
    const auto command = commands_.find(language.name);
    if (command == commands_.end() || clients_.contains(language.name)) return;
    clients_.emplace(language.name, nullptr);
    services_.pool.submit(
        base::Priority::Low, [this, name = language.name, command = command->second, root = root_,
                              cancel = cancel_, &services = services_] {
            auto words = server_command(command, root);
            if (words.empty()) return;
            services.mailbox.post([this, name, words = std::move(words), root, cancel] {
                if (cancel.cancelled()) return;
                clients_[name] = std::make_unique<lsp::Client>(
                    services_.mailbox, lsp::Client::Options{.command = words, .root = root});
                seen_.reset(); // 起きたサーバーに、今のファイルを渡す
            });
        });
}

void Servers::follow(base::Time now, const std::filesystem::path& root,
                     const std::shared_ptr<session::FileSession>& file,
                     const settings::Language& language) {
    if (root != root_) {
        stop_all();
        root_ = root;
    }
    if (!commands_.contains(language.name) || !inside(*file)) {
        due_.reset();
        return;
    }
    const auto& text = file->document().text();
    if (seen_.lock() != file || !seen_text_.same_version(text)) {
        const bool same = seen_.lock() == file;
        seen_ = file;
        seen_text_ = text;
        due_ = same ? now + kPause : now;
    }
    if (!due_ || now < *due_) return;
    due_.reset();
    // 途中で終わったものは、何度か起こし直す。いつも落ちるものを起こし続けはしない。
    if (const auto stopped = clients_.find(language.name);
        stopped != clients_.end() && stopped->second &&
        stopped->second->state() == lsp::Client::State::Stopped &&
        restarts_[language.name]++ < kMostRestarts)
        clients_.erase(stopped);
    start(language);
    if (const auto& client = clients_[language.name])
        client->open({file->path(), language_id(language, file->path()), text});
}

void Servers::closed(const std::filesystem::path& path) {
    for (const auto& [name, client] : clients_)
        if (client) client->close(path);
}

std::string Servers::name(const settings::Language& language) {
    return base::path_to_utf8(base::path_from_utf8(language.server[0]).stem());
}

bool Servers::ready(const session::FileSession& file, const settings::Language& language) const {
    const auto found = clients_.find(language.name);
    return found != clients_.end() && found->second &&
           found->second->state() == lsp::Client::State::Ready && inside(file);
}

void Servers::ask(lsp::Question question, const session::FileSession& file,
                  const settings::Language& language, std::size_t at, lsp::Client::Done done) {
    clients_.at(language.name)
        ->ask(question, {file.path(), language_id(language, file.path()), file.document().text()},
              at, std::move(done));
}

} // namespace velox::app
