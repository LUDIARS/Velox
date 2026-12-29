// Domain: ai
// 道具を使いながら答えを作るやり取りと、それぞれの機能で使う頼み方。
#pragma once
#include "velox/ai/client.h"
#include "velox/ai/toolbox.h"

#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace velox::ai {

/// 途中の様子。どちらも呼び出し側のスレッドで呼ぶ。
struct Progress {
    std::function<void(std::string_view)> text;
    std::function<void(const std::string& what)> step; // 道具を動かし始めた
};

/// prompt の最後の頼みに答えが出るまで、道具の結果を返しながら続ける。やり取りは prompt.messages
/// に足していく。失敗したら、足した分を頼みごと取り除き、次の頼みを送れる形に戻す。
[[nodiscard]] std::expected<Stop, Error> converse(const Endpoint& endpoint, Prompt& prompt,
                                                  Toolbox& tools, const base::CancelFlag& cancel,
                                                  const Progress& progress);

/// プロジェクトについての会話。map はフォルダーごとの役割をまとめたもの。
[[nodiscard]] Prompt chat_prompt(std::string_view map);
/// 会話に足す 1 つの頼み。context は開いている所や検索の結果。無ければ空。
[[nodiscard]] Message question(std::string_view text, std::string_view context);

/// 選択した範囲の書き換え。答えは、範囲を置き換える中身だけ。
struct Selected {
    std::string path, language;
    std::string before, selected, after; // before と after は前後の何行か
};
[[nodiscard]] Prompt rewrite_prompt(const Selected& selected, std::string_view instruction);
/// カーソルの所に続ける文字。
[[nodiscard]] Prompt completion_prompt(const Selected& around);
/// モデルが付けた囲み (```) を外す。付いていなければそのまま。
[[nodiscard]] std::string without_fence(std::string_view text);

/// 言葉から作った正規表現の候補。
struct PatternIdea {
    std::string pattern, meaning;
};
[[nodiscard]] Prompt pattern_prompt(std::string_view wanted, std::string_view language,
                                    std::string_view sample);
[[nodiscard]] std::expected<std::vector<PatternIdea>, Error> parse_patterns(std::string_view reply);
[[nodiscard]] Prompt explain_prompt(std::string_view pattern);

} // namespace velox::ai
