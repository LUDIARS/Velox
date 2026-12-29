// Domain: speech
#include "velox/speech/recognizer.h"

#include "velox/base/wide.h"

#include <whisper.h>

#include <algorithm>
#include <cstddef>
#include <system_error>
#include <thread>
#include <utility>

namespace velox::speech {
namespace {

constexpr std::size_t kShortest =
    voice::kRate * 11 / 10;         // 短い音は、静かな音を足してこの長さにする
constexpr int kWholeContext = 1500; // 30 秒分
constexpr int kLeastContext = 768;  // これより短いと、同じ言葉を繰り返しやすい
constexpr int kLeastPartialContext = 512;

struct FreeModel {
    void operator()(whisper_context* context) const noexcept { whisper_free(context); }
};

/// 失敗は戻り値から知らせる。取り消しただけでも誤りと書くので、記録は残さない。
void on_log(ggml_log_level, const char*, void*) {}

int thread_count() {
    // 物理コアの数を超えても速くならない。描画と入力の分は残す。
    const int logical = static_cast<int>(std::thread::hardware_concurrency());
    return std::clamp(logical / 2, 1, 8);
}

} // namespace

struct Recognizer::Model {
    std::unique_ptr<whisper_context, FreeModel> context;
};

Recognizer::Recognizer() = default;
Recognizer::~Recognizer() = default;

void Recognizer::configure(Config config) {
    const std::scoped_lock lock(mutex_);
    config_ = std::move(config);
}

void Recognizer::unload() {
    model_.reset();
    loaded_.clear();
}

std::expected<void, std::string> Recognizer::load(const std::filesystem::path& path) {
    if (model_ && loaded_ == path) return {};
    unload();
    std::error_code error;
    const std::string name = base::path_to_utf8(path);
    if (!std::filesystem::is_regular_file(path, error))
        return std::unexpected("音声のモデルがありません: " + name);
    whisper_log_set(on_log, nullptr);
    auto parameters = whisper_context_default_params();
    parameters.use_gpu = false; // GPU は画面の描画に使う
    auto model = std::make_unique<Model>();
    model->context.reset(whisper_init_from_file_with_params(name.c_str(), parameters));
    if (!model->context) return std::unexpected("音声のモデルとして読めません: " + name);
    model_ = std::move(model);
    loaded_ = path;
    return {};
}

std::expected<std::string, std::string> Recognizer::recognize(const voice::Speech& speech) {
    Config config;
    {
        const std::scoped_lock lock(mutex_);
        config = config_;
    }
    if (const auto ready = load(config.model); !ready) return std::unexpected(ready.error());
    if (speech.samples.empty()) return std::string(); // 読み込んでおくだけ
    auto* const context = model_->context.get();
    auto samples = speech.samples;
    samples.resize(std::max(samples.size(), kShortest));
    const std::string prompt = config.hint + speech.before;
    const bool multilingual = whisper_is_multilingual(context) != 0;

    auto parameters = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    parameters.n_threads = thread_count();
    parameters.print_progress = false;
    parameters.print_realtime = false;
    parameters.print_timestamps = false;
    parameters.no_context = true; // 前の結果は prompt で渡す
    parameters.no_timestamps = true;
    parameters.suppress_nst = true;
    parameters.language = multilingual ? config.language.c_str() : "en";
    parameters.initial_prompt = prompt.c_str();
    parameters.abort_callback = [](void* flag) {
        return static_cast<const base::CancelFlag*>(flag)->cancelled();
    };
    auto cancel = speech.cancel;
    parameters.abort_callback_user_data = &cancel;
    // 既定では短い話でも 30 秒分を調べるので、話した長さに余裕を足した分だけにする。
    const auto length = static_cast<int>(std::min(samples.size() / 320, std::size_t{1500}));
    parameters.audio_ctx = std::clamp(length + length / 4 + 256, kLeastContext, kWholeContext);
    if (speech.partial) {
        // 途中の表示は速さを優先し、やり直しもしない。
        parameters.single_segment = true;
        parameters.temperature_inc = 0;
        parameters.audio_ctx = std::clamp(length + 128, kLeastPartialContext, kWholeContext);
        parameters.max_tokens = 16 + length / 4;
    }
    const int result =
        whisper_full(context, parameters, samples.data(), static_cast<int>(samples.size()));
    if (speech.cancel.cancelled()) return std::string();
    if (result != 0) return std::unexpected(std::string("音声を文字にできませんでした"));
    std::string out;
    for (int i = 0; i < whisper_full_n_segments(context); ++i)
        out += whisper_full_get_segment_text(context, i);
    return out;
}

} // namespace velox::speech
