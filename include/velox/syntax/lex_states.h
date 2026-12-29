// Domain: syntax
// 本文の途中から読み始めるための、所々の字句の状態。編集されたら、変わり得る所だけを読み直す。
#pragma once
#include "velox/editor/document.h"
#include "velox/syntax/lexer.h"
#include "velox/text/text.h"

#include <cstddef>
#include <vector>

namespace velox::syntax {

/// Thread-safety: 値として扱う。コピーを裏で進めて、結果を UI スレッドへ返す。
class LexStates {
public:
    static constexpr std::size_t kSpacing = 64 * 1024;

    /// 最初から数え直す。
    void reset();
    void apply(const editor::Change& change);
    /// 約 budget バイトだけ読み進める。本文の終わりまで正しくなったら true。
    bool advance(const text::Text& text, const LexerRules& rules, std::size_t budget);
    [[nodiscard]] bool complete(const text::Text& text) const noexcept {
        return marks_[clean_].at == text.size();
    }

    struct Mark {
        std::size_t at = 0; // 行の始まり。とても長い行では途中のこともある
        LexState state;
        bool operator==(const Mark&) const = default;
    };
    /// at より前の、読み始められる所。近くに無ければ、何の途中でもないとみなす。
    [[nodiscard]] Mark before(const text::Text& text, std::size_t at) const;

private:
    std::vector<Mark> marks_{Mark{}}; // 位置の順
    std::size_t clean_ = 0;           // marks_ のうち、確かに正しい最後の番号
    std::size_t dirty_end_ = 0;       // これより後ろの字句は、始まりの状態が同じなら変わらない
};

} // namespace velox::syntax
