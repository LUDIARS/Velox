// Domain: ai
// モデルに使わせる道具。プロジェクトの検索と読み取り、書き換えの提案。ディスクには何も書かない。
#pragma once
#include "velox/ai/client.h"
#include "velox/analysis/index.h"
#include "velox/project/files.h"
#include "velox/text/text.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace velox::ai {

/// 鍵や秘密を入れるのによく使う名前か。こういうファイルは、読ませず、送らない。
[[nodiscard]] bool is_private(std::string_view path);

/// 頼んだ時点のプロジェクト。
struct Workspace {
    std::shared_ptr<const project::FileList> files; // 無ければ、どのファイルも見せない
    analysis::IndexPtr index;                       // 無ければ、名前では探せない
    std::map<std::string, text::Text> unsaved; // 保存していない本文。path は FileList と同じ書き方
};

/// 提案された、1 つのファイルの書き換え。
struct FileEdit {
    std::string path;
    std::string before, after;
    bool created = false; // 今は無いファイル
};

/// Thread-safety: not-thread-safe (問い合わせのスレッドだけが使い、終わってから edits を渡す)
class Toolbox {
public:
    Toolbox(Workspace workspace, base::JobPool& pool);

    [[nodiscard]] static std::vector<Tool> tools();
    /// 1 つ動かす。引数の誤りも、モデルが直せるように結果として返す。
    [[nodiscard]] ToolResult run(const ToolCall& call, const base::CancelFlag& cancel);
    /// call を人に見せる短い文 (「"foo" を探す」など)。
    [[nodiscard]] static std::string describe(const ToolCall& call);
    /// これまでの提案。path の順。
    [[nodiscard]] std::vector<FileEdit> edits() const;

private:
    struct Draft {
        std::string before, after;
        bool created = false;
    };
    [[nodiscard]] bool listed(std::string_view path) const;
    /// 提案の途中のもの、保存していないもの、ディスクのものの順に探す。
    [[nodiscard]] std::optional<std::string> read(const std::string& path) const;

    Workspace workspace_; // files からは、読ませないものを除いてある
    base::JobPool* pool_; // null にしない
    std::map<std::string, Draft> drafts_;
};

} // namespace velox::ai
