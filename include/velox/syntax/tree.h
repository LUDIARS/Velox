// Domain: syntax
// tree-sitter による正確な構文木。木は裏で作り、色は見えている範囲だけを取り出す。
#pragma once
#include "velox/base/jobs.h"
#include "velox/editor/document.h"
#include "velox/syntax/token.h"
#include "velox/text/text.h"

#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

struct TSTree;

namespace velox::syntax {

/// 本文の [begin, end)。
struct Window {
    std::size_t begin = 0;
    std::size_t end = 0;
    [[nodiscard]] bool covers(const Window& other) const noexcept {
        return begin <= other.begin && end >= other.end;
    }
    bool operator==(const Window&) const = default;
};

/// 1 つの版の構文木。
/// Thread-safety: thread-safe (変えずに、コピーしてから使う)
using Tree = std::shared_ptr<const TSTree>;

/// 言語の文法と、色を取り出す問い合わせ。
/// Thread-safety: thread-safe
class Grammar {
public:
    /// name の言語の文法。無ければ null。寿命はプログラムの終わりまで。
    /// 初めて呼んだときは用意に数十 ms かかるので、UI スレッドでは呼ばない。
    [[nodiscard]] static const Grammar* find(std::string_view name);
    /// 文法のある言語か。すぐに返る。
    [[nodiscard]] static bool known(std::string_view name) noexcept { return name == "C++"; }

    /// 全体を解析する。before があれば、それを作った版 old からの変更だけを読み直す。
    /// 本文は行の数え上げが済んでいること。打ち切ったときと、大きすぎるときは null。
    [[nodiscard]] Tree parse(const text::Text& text, const base::CancelFlag& cancel) const;
    [[nodiscard]] Tree update(const Tree& before, const text::Text& old, const text::Text& text,
                              const editor::Change& change, const base::CancelFlag& cancel) const;
    /// window だけを読んで作る、不正確なところのある木。巨大なファイルと、全体の木を待つ間に使う。
    [[nodiscard]] Tree parse_window(const text::Text& text, const Window& window,
                                    const base::CancelFlag& cancel) const;

    /// window にある名前の役割。位置の順で、重ならない。
    [[nodiscard]] std::vector<Span> names(const Tree& tree, const text::Text& text,
                                          const Window& window) const;

    struct Impl;
    explicit Grammar(std::unique_ptr<Impl> impl);
    ~Grammar();

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace velox::syntax
