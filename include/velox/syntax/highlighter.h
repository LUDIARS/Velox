// Domain: syntax
// 1 つの本文の色付け。簡易レキサーの色をその場で返し、裏で作った構文木の結果で名前の色を直す。
#pragma once
#include "velox/base/jobs.h"
#include "velox/editor/document.h"
#include "velox/syntax/lex_states.h"
#include "velox/syntax/tree.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace velox::syntax {

/// Thread-safety: main-thread-only (裏の仕事の結果は Mailbox を通して届く)
class Highlighter {
public:
    /// これより大きなファイルでは、見えている所の周りだけを解析する。
    static constexpr std::size_t kWholeTree = 10 * 1024 * 1024;

    Highlighter(base::JobPool& pool, base::Mailbox& mailbox);
    ~Highlighter();
    Highlighter(const Highlighter&) = delete;
    Highlighter& operator=(const Highlighter&) = delete;

    /// 言語の決まり。変わったら最初から作り直す。
    void set_language(const std::string& name, const LexerRules& rules);
    /// document の今の版の visible
    /// の色。位置の順で、重ならない。待たずに返し、足りない所は裏で進める。
    [[nodiscard]] const std::vector<Span>& spans(const editor::Document& document,
                                                 const Window& visible);
    /// 今の版の全体を読み終え、直近の visible の名前も調べ終えた。
    [[nodiscard]] bool settled(const editor::Document& document) const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace velox::syntax
