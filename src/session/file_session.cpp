// Domain: session
#include "velox/session/file_session.h"

#include "velox/base/wide.h"
#include "velox/text/storage.h"

#include <lorica/contracts.hpp>

#include <algorithm>
#include <utility>

namespace velox::session {

using text::Text;

namespace {

/// 中身をメモリに写し、ファイルを手放すファイルの大きさの上限。
#ifdef _WIN32
// 100MB を開いたときに増えるメモリを 50MB 以内に抑える (設計書の性能目標)。これより大きい
// ファイルはマップしたまま使い、その間、ほかのプログラムはこのファイルを縮められない。
constexpr std::size_t kCopyLimit = std::size_t{48} << 20;
#else
// マップしたファイルをほかのプログラムが縮めると読めなくなって落ちるので、必ず写す。
constexpr std::size_t kCopyLimit = std::size_t(-1);
#endif

} // namespace

FileSession::~FileSession() {
    loading_.cancel();
    // 大きな本文の後始末で UI スレッドを止めない。
    services_.pool.submit(base::Priority::Low,
                          [document = std::make_shared<editor::Document>(
                               std::move(document_))]() mutable { document.reset(); });
}

std::shared_ptr<FileSession> FileSession::untitled(const Services& services, int number) {
    std::shared_ptr<FileSession> session(new FileSession(
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): 非公開のコンストラクター (§C2.2)
        services));
    session->self_ = session;
    session->number_ = number;
    session->line_ending_ = text::detect_line_ending({});
    return session;
}

std::expected<std::shared_ptr<FileSession>, text::FileError> FileSession::open(
    const std::filesystem::path& path, const Services& services) {
    std::shared_ptr<FileSession> session(new FileSession(
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): 非公開のコンストラクター (§C2.2)
        services));
    session->self_ = session;
    session->path_ = path;
    if (const auto loaded = session->load(); !loaded) return std::unexpected(loaded.error());
    return session;
}

std::shared_ptr<FileSession> FileSession::scratch(const Services& services, std::string name) {
    auto session = untitled(services, 0);
    session->title_ = std::move(name);
    session->line_ending_ = text::LineEnding::Lf;
    return session;
}

void FileSession::start_output(std::string_view text) {
    complete_ = false;
    document_.reset(Text::from_string(text).with_counts());
    document_.select(editor::Selection::caret(0));
    viewport_.settle(document_.text(), 0);
}

void FileSession::append_output(std::string_view text) {
    // 書き足した分は取り消しの対象にしない。
    document_.reset(document_.text().insert(document_.text().size(), text));
}

std::string FileSession::name() const {
    if (!title_.empty()) return title_;
    if (!path_.empty()) return base::path_to_utf8(path_.filename());
    return "無題" + (number_ > 1 ? " " + std::to_string(number_) : std::string());
}

std::string_view FileSession::line_break() const noexcept {
    return line_ending_ == text::LineEnding::CrLf ? "\r\n" : "\n";
}

std::expected<void, text::FileError> FileSession::load() {
    opened_ = base::Clock::now();
    auto file = text::MappedFile::open(path_);
    if (!file) return std::unexpected(file.error());
    loading_.cancel();
    loading_ = {};
    ++generation_;
    times_ = {.map = base::elapsed_ms(opened_)};

    const auto detecting = base::Clock::now();
    const std::string_view bytes = file->bytes();
    encoding_ = text::detect_encoding(bytes);
    encoding_changed_ = false;
    times_.detect = base::elapsed_ms(detecting);

    const auto preparing = base::Clock::now();
    auto storage = std::make_shared<text::Storage>(std::move(*file));
    complete_ = text::is_utf8(encoding_) || storage->original().size() <= kPreview;
    Text text;
    if (text::is_utf8(encoding_)) {
        text = Text(storage);
        if (encoding_ == text::Encoding::Utf8Bom) text = text.erase(0, 3);
    } else {
        // 表示する分だけ先に変換し、残りは裏で変換する。先頭からのバイト位置は変換が進んでも変わらない。
        const std::size_t cut = complete_
                                    ? storage->original().size()
                                    : text::safe_cut(storage->original(), encoding_, kPreview);
        text = Text(std::make_shared<text::Storage>(
            text::decode(storage->original().substr(0, cut), encoding_)));
    }
    line_ending_ = text::detect_line_ending(text.chunk_at(0).substr(0, kPreview));
    estimated_lines_ = text::estimate_lines(storage->original());
    const bool first = document_.version() == 1;
    if (first)
        document_ = editor::Document(std::move(text));
    else
        document_.reset(std::move(text));
    // 全体を読む仕事は、どのコアも使う。コアが多ければすぐに始め、少なければ、最初の画面を描く
    // 邪魔をしないよう、描いた後に受信箱から始める。
    constexpr std::size_t kMany = 11;
    if (complete_ && services_.pool.size() >= kMany)
        count_lines(storage);
    else
        services_.mailbox.post([self = self_, generation = generation_, storage] {
            const auto session = self.lock();
            if (!session || session->generation_ != generation) return;
            if (session->complete_)
                session->count_lines(storage);
            else
                session->decode_rest(storage);
        });
    // 書き換えられた時刻を読むのは、画面に出した後でよい。
    services_.pool.submit(base::Priority::Normal, [path = path_, mailbox = &services_.mailbox,
                                                   self = self_, generation = generation_] {
        mailbox->post([stamp = stamp_of(path), self, generation] {
            if (const auto session = self.lock(); session && session->generation_ == generation)
                session->stamp_ = stamp;
        });
    });
    times_.prepare = base::elapsed_ms(preparing);
    return {};
}

void FileSession::count_lines(const std::shared_ptr<text::Storage>& storage) {
    services_.pool.submit(base::Priority::High, [storage, cancel = loading_, services = services_,
                                                 self = self_, generation = generation_] {
        const auto begun = base::Clock::now();
        auto index = std::make_shared<text::LineIndex>(storage->count_lines(services.pool, cancel));
        const auto done = base::Clock::now();
        if (cancel.cancelled()) return;
        services.mailbox.post([=] {
            const auto session = self.lock();
            if (!session || session->generation_ != generation) return;
            storage->set_index(std::move(*index));
            session->document_.adopt_counts();
            session->times_.index_begin = base::elapsed_ms(session->opened_, begun);
            session->times_.index = base::elapsed_ms(session->opened_, done);
            if (storage->mapped() && storage->original().size() <= kCopyLimit)
                session->copy_from_disk(storage);
        });
    });
}

void FileSession::copy_from_disk(const std::shared_ptr<text::Storage>& mapped) {
    // マップしたままだと、ほかのプログラムがこのファイルを縮めて保存できず、縮められた側も読めなくなる。
    services_.pool.submit(base::Priority::Low, [mapped, cancel = loading_, services = services_,
                                                self = self_, generation = generation_] {
        if (cancel.cancelled()) return;
        auto copy = std::make_shared<text::Storage>(mapped->copy_original(services.pool));
        copy->set_index(mapped->index());
        services.mailbox.post([mapped, copy, services, self, generation] {
            const auto session = self.lock();
            if (!session || session->generation_ != generation) return;
            session->document_.rebase(copy);
            services.pool.submit(base::Priority::Low, [mapped] {}); // マップの解放もワーカーで行う
        });
    });
}

void FileSession::decode_rest(const std::shared_ptr<text::Storage>& source) {
    services_.pool.submit(base::Priority::High, [source, encoding = encoding_, cancel = loading_,
                                                 services = services_, self = self_,
                                                 generation = generation_] {
        auto decoded = text::decode_parallel(source->original(), encoding, services.pool, cancel);
        if (!decoded) return;
        auto storage = std::make_shared<text::Storage>(std::move(*decoded));
        storage->set_index(storage->count_lines(services.pool, cancel));
        const auto done = base::Clock::now();
        if (cancel.cancelled()) return;
        services.mailbox.post([=] {
            const auto session = self.lock();
            if (!session || session->generation_ != generation) return;
            const std::size_t top = session->viewport_.top();
            session->document_.reset(Text(storage).with_counts());
            session->viewport_.settle(session->document_.text(), top);
            session->complete_ = true;
            session->times_.index = base::elapsed_ms(session->opened_, done);
        });
    });
}

void FileSession::set_encoding(text::Encoding encoding) noexcept {
    if (std::exchange(encoding_, encoding) != encoding) encoding_changed_ = true;
}

void FileSession::set_line_ending(text::LineEnding ending) {
    line_ending_ = ending;
    services_.pool.submit(
        base::Priority::Normal,
        [text = document_.text(), version = document_.version(), wanted = std::string(line_break()),
         services = services_, self = self_] {
            const std::string before = text.str();
            std::string after = editor::with_line_breaks(before, wanted);
            if (after == before) return;
            services.mailbox.post([after = std::move(after), version, self] {
                const auto session = self.lock();
                if (!session || session->document_.version() != version) return;
                auto& document = session->document_;
                const bool counted = document.text().counted();
                const std::size_t line =
                    counted ? document.text().line_of(document.selection().head) : 0;
                document.edit(0, document.text().size(), after, editor::EditKind::Other,
                              editor::Selection::caret(0));
                if (counted)
                    document.select(editor::Selection::caret(document.text().line_start(line)));
                session->viewport_.reveal(document.text(), document.selection().head);
            });
        });
}

void FileSession::save(const std::filesystem::path& path, Saved done) {
    LORICA_PRE(!path.empty());
    if (!complete_) {
        done(std::unexpected(std::string("読み込みが終わるまで保存できません")));
        return;
    }
    if (saving_) {
        save_again_.emplace(path, std::move(done));
        return;
    }
    saving_ = true;
    services_.pool.submit(
        base::Priority::High, [path, text = document_.text(), encoding = encoding_,
                               done = std::move(done), services = services_, self = self_] {
            auto result = session::save(path, text, encoding);
            services.mailbox.post([=] {
                const auto session = self.lock();
                if (!session) return;
                session->saving_ = false;
                if (result) {
                    session->path_ = path;
                    session->stamp_ = *result;
                    session->document_.mark_saved(text);
                    if (session->encoding_ == encoding) session->encoding_changed_ = false;
                }
                done(result ? std::expected<void, std::string>() : std::unexpected(result.error()));
                if (auto again = std::exchange(session->save_again_, std::nullopt))
                    session->save(again->first, std::move(again->second));
            });
        });
}

std::expected<void, text::FileError> FileSession::reload() {
    LORICA_PRE(!path_.empty());
    const std::size_t top = viewport_.top();
    if (const auto loaded = load(); !loaded) return loaded;
    viewport_.settle(document_.text(), top);
    return {};
}

void FileSession::check_disk(std::function<void(Disk)> report) {
    if (path_.empty() || checking_ || saving_ || !stamp_.exists) return;
    checking_ = true;
    services_.pool.submit(base::Priority::Low, [path = path_, services = services_, self = self_,
                                                generation = generation_, known = stamp_,
                                                report = std::move(report)] {
        services.mailbox.post([stamp = stamp_of(path), self, generation, known, report] {
            const auto session = self.lock();
            if (!session) return;
            session->checking_ = false;
            // 調べている間に保存や読み直しをしていたら、古い結果は使わない。
            if (session->generation_ != generation || session->saving_ ||
                session->stamp_ != known || stamp == known)
                return;
            session->stamp_ = stamp;
            report(stamp.exists ? Disk::Changed : Disk::Missing);
        });
    });
}

} // namespace velox::session
