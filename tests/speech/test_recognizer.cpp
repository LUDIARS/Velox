// Domain: speech
// 本物のモデルの場所を VELOX_WHISPER_MODEL、英語の録音 (16kHz モノラル 16bit の WAV) を
// VELOX_WHISPER_SAMPLE で渡すと、認識まで確かめる。渡さなければ、重みの無い小さなモデルで
// 呼び出しだけを確かめる。
#include "velox/base/wide.h"
#include "velox/speech/recognizer.h"
#include "velox/voice/spoken.h"

#include <lapilli/test/check.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

using velox::speech::Recognizer;
using velox::voice::Speech;

namespace {

std::string environment(const std::string& name) {
    const auto value = velox::base::environment_path(name);
    return value ? velox::base::path_to_utf8(*value) : std::string();
}

std::vector<float> read_wav(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(file)), {});
    const std::size_t data = bytes.find("data");
    std::vector<float> out;
    if (data == std::string::npos) return out;
    for (std::size_t at = data + 8; at + 1 < bytes.size(); at += 2) {
        std::int16_t sample = 0;
        std::memcpy(&sample, bytes.data() + at, sizeof(sample));
        out.push_back(static_cast<float>(sample) / 32768.0F);
    }
    return out;
}

} // namespace

LAPILLI_TEST("モデルが無い、または違うファイルなら、理由を返す") {
    Recognizer recognizer;
    recognizer.configure({.model = "/no/such/model.bin", .language = "ja", .hint = {}});
    const Speech speech{
        .samples = std::vector<float>(16000), .before = {}, .partial = false, .cancel = {}};
    const auto missing = recognizer.recognize(speech);
    LAPILLI_CHECK(!missing && missing.error().contains("model.bin"));
    recognizer.configure({.model = VELOX_SOURCE_FILE, .language = "ja", .hint = {}});
    LAPILLI_CHECK(!recognizer.recognize(speech).has_value());
}

LAPILLI_TEST("モデルを読み、取り消せて、手放したあとも使える") {
    Recognizer recognizer;
    recognizer.configure({.model = VELOX_EMPTY_MODEL, .language = "ja", .hint = "こんにちは。"});
    Speech speech{
        .samples = std::vector<float>(8000), .before = "前", .partial = true, .cancel = {}};
    speech.cancel.cancel();
    LAPILLI_CHECK(recognizer.recognize(speech) == std::string());
    recognizer.unload();
    LAPILLI_CHECK(recognizer.recognize(speech) == std::string());
}

LAPILLI_TEST("録音を文字にする") {
    const std::string model = environment("VELOX_WHISPER_MODEL");
    const std::string sample = environment("VELOX_WHISPER_SAMPLE");
    if (model.empty() || sample.empty()) return;
    Recognizer recognizer;
    recognizer.configure({.model = model, .language = "en", .hint = {}});
    Speech speech{.samples = read_wav(sample), .before = {}, .partial = false, .cancel = {}};
    LAPILLI_CHECK(speech.samples.size() > 16000);
    for (const bool partial : {true, false}) {
        speech.partial = partial;
        const auto from = std::chrono::steady_clock::now();
        const auto text = recognizer.recognize(speech);
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - from;
        LAPILLI_CHECK(text && velox::voice::folded(*text).contains("country"));
        std::cout << "# " << (partial ? "途中" : "確定") << " " << took.count()
                  << " 秒: " << text.value_or("失敗") << '\n';
    }
}
