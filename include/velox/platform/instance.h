// Domain: platform
// 動いている Velox に、開くファイルを渡す。2 回目からの起動を待たせないため。
#pragma once
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace velox::platform {

/// 開いてほしいもの。
struct OpenRequest {
    std::vector<std::filesystem::path> files; // 絶対パス。空なら、ウィンドウを前に出すだけ
    std::size_t line = 0;                     // 0 でなければ、最初のファイルのその行へ
};
/// 同じ利用者の動いている Velox に渡す。改行を含む名前のファイルは渡せない。受け取られたら true。
[[nodiscard]] bool hand_over(const OpenRequest& request);

/// 後から起動した Velox の頼みを受ける。
/// Thread-safety: externally-synchronized
class RequestListener {
public:
    /// 受ける役になる。ほかの Velox がもう受けていれば空。start を呼ぶまで、頼みは待たせておく。
    [[nodiscard]] static std::unique_ptr<RequestListener> claim();
    /// received は専用のスレッドで呼ばれる。1 回だけ呼ぶ。
    void start(std::function<void(OpenRequest)> received);
    ~RequestListener();
    RequestListener(const RequestListener&) = delete;
    RequestListener& operator=(const RequestListener&) = delete;

private:
    struct Impl;
    explicit RequestListener(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace velox::platform
