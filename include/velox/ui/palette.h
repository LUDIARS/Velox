// Domain: ui
// 上に出る小さな窓。打った文字で候補を絞り、キーボードだけで選ぶ。
#pragma once
#include "velox/base/key.h"
#include "velox/ui/chrome.h"

#include <tela/document.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace velox::ui {

/// Thread-safety: main-thread-only
class Palette {
public:
    static constexpr std::string_view kField = "palette.query";
    struct Choice {
        std::string title;
        std::string detail;  // 右端に出す説明 (ショートカットなど)
        std::string keyword; // 画面には出さないが、探すときに使う別名
    };
    struct Request {
        std::string placeholder;
        std::vector<Choice> choices;
        /// 選んだ候補の番号。候補を使わない窓では、Enter を押したときの文字だけが渡る。
        std::function<void(std::optional<std::size_t> choice, const std::string& query)> done;
        /// 文字が変わるたびに呼ぶ (行への移動の先読みなど)。
        std::function<void(const std::string& query)> changed;
        /// 候補は呼び出し側が絞る。changed のあとで show に渡したものを、そのままの順で出す。
        bool filtered = false;
        /// 打った文字を隠す。鍵を入れるとき。
        bool secret = false;
    };

    void open(Request request);
    void close();
    /// filtered の窓の候補を差し替える。
    void show(std::vector<Choice> choices);
    [[nodiscard]] bool is_open() const noexcept { return open_; }
    [[nodiscard]] const std::string& query() const noexcept { return query_; }
    void set_query(std::string query);
    /// 候補を選ぶキーなら使って true。
    bool key(base::Key key);
    /// preedit は変換中の文字。at の位置に挟んで見せる。
    void declare(tela::Document& document, const Extent& extent, std::string_view preedit,
                 std::size_t at);

private:
    void filter();
    void accept(std::optional<std::size_t> row);

    static constexpr std::size_t kRows = 12;
    Request request_;
    std::string query_;
    std::vector<std::size_t> shown_; // choices の番号。近い順
    std::size_t selected_ = 0;
    std::size_t first_ = 0;
    bool open_ = false;
};

} // namespace velox::ui
