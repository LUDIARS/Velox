// Domain: project
// .gitignore の決まり。フォルダーごとの決まりを重ね、内側と後ろに書いたものを優先する。
#pragma once
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace velox::project {

/// glob の照合。* は / をまたがず、** はまたぐ。? と [ ] も使える。
[[nodiscard]] bool glob_match(std::string_view pattern, std::string_view path) noexcept;

/// 1 つの .gitignore。
class IgnoreRules {
public:
    [[nodiscard]] static IgnoreRules parse(std::string_view text);
    [[nodiscard]] bool empty() const noexcept { return rules_.empty(); }
    /// path はこの .gitignore のあるフォルダーからの相対で、区切りは /。
    /// 当てはまる決まりがあれば、無視するか (true)、戻すか (false)。
    [[nodiscard]] std::optional<bool> ignored(std::string_view path, bool directory) const noexcept;

private:
    struct Rule {
        std::string pattern;
        bool negated = false;
        bool directory_only = false;
        bool anchored = false; // / を含むので、このフォルダーからの位置で照合する
    };
    std::vector<Rule> rules_;
};

/// フォルダーをたどる間に重なっていく決まり。
struct IgnoreStack {
    std::shared_ptr<const IgnoreStack> parent;
    IgnoreRules rules;
    std::string base; // この決まりのフォルダー。根からの相対で、空でなければ / で終わる
};
/// path は根からの相対。
[[nodiscard]] bool is_ignored(const IgnoreStack* stack, std::string_view path,
                              bool directory) noexcept;

} // namespace velox::project
