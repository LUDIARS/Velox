// Domain: session
// 開いている 1 つのファイル。編集中の本文と見えている範囲を持ち、読み込みと保存を裏で進める。
#pragma once
#include "velox/base/clock.h"
#include "velox/base/jobs.h"
#include "velox/editor/commands.h"
#include "velox/editor/document.h"
#include "velox/layout/viewport.h"
#include "velox/session/save.h"
#include "velox/text/encoding.h"
#include "velox/text/mapped_file.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace velox::session {

/// 裏の仕事の頼み先と、結果の届け先。どの FileSession よりも長く生き、pool は mailbox
/// より先に止める。
struct Services {
    base::JobPool& pool;
    base::Mailbox& mailbox;
};

/// 開くのにかかった時間の内訳 (ms)。
struct OpenTimes {
    double map = 0;         // ファイルを開いてメモリに写す
    double detect = 0;      // 文字コードの判定
    double prepare = 0;     // 本文の用意
    double index_begin = 0; // 開き始めてから、数え始めるまで
    double index = 0;       // 開いてから全行を数え終わるまで。0 ならまだ
};

/// Thread-safety: main-thread-only (裏の仕事の結果は Mailbox を通して届く)
class FileSession {
public:
    static constexpr std::size_t kPreview = 65536; // UTF-8 でないファイルで、先に見せる長さ

    [[nodiscard]] static std::shared_ptr<FileSession> untitled(const Services& services,
                                                               int number);
    [[nodiscard]] static std::expected<std::shared_ptr<FileSession>, text::FileError> open(
        const std::filesystem::path& path, const Services& services);
    /// ファイルではなく、検索の結果などを見せるための本文。
    [[nodiscard]] static std::shared_ptr<FileSession> scratch(const Services& services,
                                                              std::string name);
    ~FileSession();
    FileSession(const FileSession&) = delete;
    FileSession& operator=(const FileSession&) = delete;

    [[nodiscard]] editor::Document& document() noexcept { return document_; }
    [[nodiscard]] const editor::Document& document() const noexcept { return document_; }
    [[nodiscard]] layout::Viewport& viewport() noexcept { return viewport_; }
    [[nodiscard]] const layout::Viewport& viewport() const noexcept { return viewport_; }

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    } // 空なら保存したことが無い
    [[nodiscard]] std::string name() const;
    [[nodiscard]] text::Encoding encoding() const noexcept { return encoding_; }
    [[nodiscard]] text::LineEnding line_ending() const noexcept { return line_ending_; }
    [[nodiscard]] std::string_view line_break() const noexcept;
    [[nodiscard]] const OpenTimes& times() const noexcept { return times_; }
    [[nodiscard]] std::size_t estimated_lines() const noexcept { return estimated_lines_; }

    /// 先頭だけを見せていて、残りを変換している間は false。編集できない。
    [[nodiscard]] bool complete() const noexcept { return complete_; }
    [[nodiscard]] bool saving() const noexcept { return saving_; }
    /// 保存していない変更がある。文字コードだけを変えたときも含む。
    [[nodiscard]] bool modified() const noexcept {
        return document_.modified() || encoding_changed_;
    }

    [[nodiscard]] bool is_scratch() const noexcept { return !title_.empty(); }
    /// 中身を text だけにし、書き足しを始める。finish_output までは編集できない。
    void start_output(std::string_view text);
    void append_output(std::string_view text);
    void finish_output() noexcept { complete_ = true; }

    void set_encoding(text::Encoding encoding) noexcept;
    /// 本文の改行をすべて ending にする。大きな本文では裏で直し、その間に編集されたらやめる。
    void set_line_ending(text::LineEnding ending);

    using Saved = std::function<void(const std::expected<void, std::string>&)>;
    /// 今の版を path へ保存する。done は終わったときに UI
    /// スレッドで呼ぶ。保存の途中なら、終わってからもう一度保存する。
    void save(const std::filesystem::path& path, Saved done);
    /// ディスクの中身を読み直す。保存していない変更は消える。
    [[nodiscard]] std::expected<void, text::FileError> reload();

    enum class Disk : std::uint8_t { Same, Changed, Missing };
    /// ディスクの側の様子を裏で調べ、変わっていたら report を呼ぶ。同じ変化は 1 度だけ伝える。
    void check_disk(std::function<void(Disk)> report);

private:
    explicit FileSession(const Services& services) : services_(services) {}
    [[nodiscard]] std::expected<void, text::FileError> load();
    void decode_rest(const std::shared_ptr<text::Storage>& source);
    void count_lines(const std::shared_ptr<text::Storage>& storage);
    void copy_from_disk(const std::shared_ptr<text::Storage>& mapped);

    Services services_;
    std::weak_ptr<FileSession> self_;
    std::filesystem::path path_;
    int number_ = 0;
    std::string title_; // scratch の名前
    editor::Document document_;
    layout::Viewport viewport_;
    text::Encoding encoding_ = text::Encoding::Utf8;
    text::LineEnding line_ending_ = text::LineEnding::Lf;
    OpenTimes times_;
    base::Time opened_;
    std::size_t estimated_lines_ = 1;
    Stamp stamp_;
    base::CancelFlag loading_;
    std::uint64_t generation_ = 0;
    bool complete_ = true;
    bool saving_ = false;
    bool encoding_changed_ = false;
    bool checking_ = false;
    std::optional<std::pair<std::filesystem::path, Saved>> save_again_;
};

} // namespace velox::session
