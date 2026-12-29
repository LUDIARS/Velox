// Domain: application
#include "assistant.h"

#include "velox/analysis/overview.h"
#include "velox/base/log.h"
#include "velox/base/wide.h"
#include "velox/platform/secret.h"
#include "velox/text/mapped_file.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <utility>

namespace velox::app {
namespace {

std::string_view secret_name(settings::Ai::Provider provider) noexcept {
    return provider == settings::Ai::Provider::Claude ? "claude" : "openai";
}

/// 保存する仕組みの無い OS のために、環境変数からも受け取る。
std::string key_from_environment(settings::Ai::Provider provider) {
    // NOLINTNEXTLINE(concurrency-mt-unsafe): 環境変数は書き換えない (§C3)
    const char* const value = std::getenv(
        provider == settings::Ai::Provider::Claude ? "ANTHROPIC_API_KEY" : "VELOX_AI_KEY");
    return value == nullptr ? std::string() : std::string(value);
}

std::string root_name(const std::filesystem::path& root) {
    std::error_code ignored;
    const auto known = std::filesystem::weakly_canonical(root, ignored);
    return base::path_to_utf8(ignored ? root : known);
}

} // namespace

Assistant::Assistant(const session::Services& services, std::filesystem::path state)
    : services_(services), state_(std::move(state)) {
    std::ifstream file(state_, std::ios::binary);
    for (std::string line; std::getline(file, line);) {
        if (line == "completion on") completion_ = true;
        if (line.starts_with("block ")) blocked_.push_back(line.substr(6));
    }
}

Assistant::~Assistant() {
    for (auto& worker : workers_) worker.cancel.cancel();
    for (auto& worker : workers_) worker.thread.join();
}

void Assistant::save_state() const {
    std::string out = completion_ ? "completion on\n" : "";
    for (const auto& root : blocked_) out += "block " + root + "\n";
    std::error_code ignored;
    std::filesystem::create_directories(state_.parent_path(), ignored);
    if (const auto written = text::write_file(state_, out); !written)
        base::log_error("AI の設定を残せません: " + std::string(text::to_string(written.error())));
}

void Assistant::configure(const settings::Ai& settings) {
    if (settings.provider != settings_.provider) {
        key_.clear();
        looked_ = false;
    }
    settings_ = settings;
}

bool Assistant::ready() {
    if (!std::exchange(looked_, true)) {
        key_ = platform::load_secret(secret_name(settings_.provider)).value_or(std::string());
        if (key_.empty()) key_ = key_from_environment(settings_.provider);
    }
    return !key_.empty() || settings_.provider == settings::Ai::Provider::OpenAi;
}

std::expected<void, std::string> Assistant::set_key(std::string key) {
    key_ = std::move(key);
    looked_ = true;
    return platform::store_secret(secret_name(settings_.provider), key_);
}

void Assistant::forget_key() {
    key_.clear();
    looked_ = true;
    platform::forget_secret(secret_name(settings_.provider));
}

bool Assistant::allowed(const std::filesystem::path& root) const {
    return root.empty() || !std::ranges::contains(blocked_, root_name(root));
}

void Assistant::allow(const std::filesystem::path& root, bool allowed) {
    const std::string name = root_name(root);
    std::erase(blocked_, name);
    if (!allowed) blocked_.push_back(name);
    save_state();
}

void Assistant::set_completion(bool on) {
    completion_ = on;
    if (!on) cancel(Use::Completion);
    save_state();
}

ai::Endpoint Assistant::endpoint(Use use) const {
    const bool claude = settings_.provider == settings::Ai::Provider::Claude;
    ai::Endpoint out{.api = claude ? ai::Api::Claude : ai::Api::OpenAi,
                     .url = settings_.url,
                     .model = settings_.model,
                     .key = key_};
    if (out.url.empty())
        out.url = claude ? "https://api.anthropic.com" : "http://localhost:11434/v1";
    if (out.model.empty() && claude) out.model = "claude-opus-5-6";
    if (use == Use::Completion) {
        if (!settings_.completion_model.empty())
            out.model = settings_.completion_model;
        else if (claude)
            out.model = "claude-haiku-5-5";
    }
    return out;
}

void Assistant::reap() {
    std::erase_if(workers_, [](Worker& worker) {
        if (!worker.finished->load()) return false;
        worker.thread.join();
        return true;
    });
}

void Assistant::launch(const base::CancelFlag& cancel, std::function<void()> work) {
    reap();
    const auto finished = std::make_shared<std::atomic<bool>>(false);
    workers_.push_back({finished, cancel, std::thread([finished, work = std::move(work)] {
                            work();
                            finished->store(true);
                        })});
}

bool Assistant::chat(const std::string& question, const std::string& context,
                     ai::Workspace workspace, Chat events) {
    if (chatting_) return false;
    chatting_ = true;
    chat_.cancel = {};
    auto prompt = std::make_shared<std::optional<ai::Prompt>>(std::exchange(prompt_, std::nullopt));
    const auto effort = static_cast<ai::Effort>(settings_.effort);
    launch(chat_.cancel, [this, prompt, question, context, workspace = std::move(workspace),
                          events = std::move(events), endpoint = endpoint(Use::Work),
                          cancel = chat_.cancel, services = services_, effort]() mutable {
        if (!*prompt) {
            std::string map;
            if (workspace.files && workspace.index)
                map =
                    analysis::to_markdown(analysis::overview(*workspace.files, *workspace.index),
                                          base::path_to_utf8(workspace.files->root.filename()), 60);
            *prompt = ai::chat_prompt(map);
        }
        (*prompt)->effort = effort;
        (*prompt)->messages.push_back(ai::question(question, context));
        ai::Toolbox tools(std::move(workspace), services.pool);
        const auto send = [&](const std::function<void(const std::string&)>& to, std::string text) {
            services.mailbox.post([to, cancel, text = std::move(text)] {
                if (!cancel.cancelled()) to(text);
            });
        };
        auto result = ai::converse(
            endpoint, **prompt, tools, cancel,
            {.text = [&](std::string_view part) { send(events.text, std::string(part)); },
             .step = [&](const std::string& what) { send(events.step, what); }});
        services.mailbox.post(
            [this, prompt, result, edits = tools.edits(), done = events.done, cancel] {
                chatting_ = false;
                // 途中で新しい会話を始めていたら、前のやり取りは引き継がない。
                if (!prompt_ && !std::exchange(dropped_, false)) prompt_ = std::move(*prompt);
                done(result, edits);
            });
    });
    return true;
}

void Assistant::stop_chat() { chat_.cancel.cancel(); }

void Assistant::new_chat() {
    prompt_.reset();
    if (!chatting_) return;
    dropped_ = true;
    stop_chat();
}

void Assistant::ask(Use use, ai::Prompt prompt, Done done) {
    cancel(use);
    auto& slot = slots_[static_cast<std::size_t>(use)];
    slot.cancel = {};
    slot.busy = true;
    if (use == Use::Work && prompt.schema.empty())
        prompt.effort = std::max(prompt.effort, static_cast<ai::Effort>(settings_.effort));
    launch(slot.cancel, [this, use, prompt = std::move(prompt), done = std::move(done),
                         endpoint = endpoint(use), cancel = slot.cancel, services = services_] {
        auto reply = ai::ask(endpoint, prompt, cancel, [](std::string_view) {});
        services.mailbox.post([this, use, cancel, done, reply = std::move(reply)] {
            if (cancel.cancelled()) return;
            slots_[static_cast<std::size_t>(use)].busy = false;
            done(reply);
        });
    });
}

void Assistant::cancel(Use use) {
    auto& slot = slots_[static_cast<std::size_t>(use)];
    slot.cancel.cancel();
    slot.busy = false;
}

bool Assistant::asking(Use use) const noexcept {
    return slots_[static_cast<std::size_t>(use)].busy;
}

} // namespace velox::app
