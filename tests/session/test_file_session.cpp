// Domain: session
#include "velox/session/cursor.h"
#include "velox/session/file_session.h"

#include <lapilli/test/check.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

using namespace velox;
using namespace std::chrono_literals;
using editor::Selection;
using session::FileSession;
using session::Motion;

namespace {

class Fixture {
public:
    Fixture()
        : folder(std::filesystem::temp_directory_path() /
                 ("velox-session-" +
                  std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        std::filesystem::create_directories(folder);
    }
    ~Fixture() {
        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    std::filesystem::path write(const std::string& name, const std::string& bytes) const {
        std::ofstream(folder / name, std::ios::binary) << bytes;
        return folder / name;
    }
    static std::string read(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }
    /// done になるまで裏の仕事の結果を受け取る。
    bool until(const std::function<bool()>& done) {
        const auto limit = std::chrono::steady_clock::now() + 20s;
        while (!done() && std::chrono::steady_clock::now() < limit) {
            mailbox.drain();
            std::this_thread::sleep_for(1ms);
        }
        return done();
    }

    std::filesystem::path folder;
    base::Mailbox mailbox;
    base::JobPool pool{3};
    session::Services services{pool, mailbox};
};

} // namespace

LAPILLI_TEST("開いてすぐ編集でき、数え上げと写しが終わっても編集が残る") {
    Fixture fixture;
    std::string content;
    for (int i = 0; i < 20000; ++i) content += "line " + std::to_string(i) + "\n";
    const auto path = fixture.write("a.txt", content);
    const auto file = FileSession::open(path, fixture.services).value();
    LAPILLI_CHECK(file->complete() && !file->document().text().counted());
    file->document().edit(0, 0, "先頭\n");
    LAPILLI_CHECK(fixture.until([&] {
        return file->document().text().counted() && !file->document().text().storage()->mapped();
    }));
    LAPILLI_CHECK_EQ(file->document().text().line_count(), std::size_t{20002});
    LAPILLI_CHECK(file->document().text().str() == "先頭\n" + content);
    LAPILLI_CHECK(file->modified() && file->document().undo() && !file->modified());

    file->document().edit(0, 4, "LINE");
    bool saved = false;
    file->save(path, [&](const auto& result) { saved = result.has_value(); });
    file->document().edit(0, 0, "!"); // 保存の途中の編集は、未保存のまま残る
    LAPILLI_CHECK(fixture.until([&] { return saved; }));
    LAPILLI_CHECK(Fixture::read(path) == "LINE" + content.substr(4));
    LAPILLI_CHECK(file->modified() && file->document().undo() && !file->modified());
}

LAPILLI_TEST("Shift_JIS は先頭だけ先に見せ、同じ文字コードで保存できる") {
    Fixture fixture;
    const std::string sjis = "\x8A\xBF\x8E\x9A\r\n"; // 漢字
    std::string content;
    for (int i = 0; i < 30000; ++i) content += sjis;
    const auto path = fixture.write("sjis.txt", content);
    const auto file = FileSession::open(path, fixture.services).value();
    LAPILLI_CHECK(!file->complete() && file->encoding() == text::Encoding::ShiftJis &&
                  file->line_ending() == text::LineEnding::CrLf);
    LAPILLI_CHECK(file->document().text().slice(0, 8) == "漢字\r\n");
    LAPILLI_CHECK(fixture.until([&] { return file->complete(); }));
    LAPILLI_CHECK_EQ(file->document().text().line_count(), std::size_t{30001});
    file->document().edit(0, 0, "表");
    std::optional<std::string> error;
    const auto done = [&](const auto& result) { error = result ? std::string() : result.error(); };
    file->save(path, done);
    LAPILLI_CHECK(fixture.until([&] { return error.has_value(); }));
    LAPILLI_CHECK(error->empty() && Fixture::read(path) == "\x95\x5C" + content);
    // 変換先に無い文字があれば、ファイルには触らない。
    file->document().edit(0, 0, "😀");
    error.reset();
    file->save(path, done);
    LAPILLI_CHECK(fixture.until([&] { return error.has_value(); }));
    LAPILLI_CHECK(!error->empty() && file->modified() &&
                  Fixture::read(path) == "\x95\x5C" + content);
}

LAPILLI_TEST("裏の仕事が終わる前に閉じても落ちない") {
    Fixture fixture;
    const auto path = fixture.write("a.txt", std::string(300'000, 'a') + "\n");
    for (int i = 0; i < 200; ++i) {
        auto file = FileSession::open(path, fixture.services);
        LAPILLI_CHECK(file.has_value());
        if (!file) return;
        if (i % 2 == 0) fixture.mailbox.drain();
        if (i % 3 == 0) (*file)->save(fixture.folder / "b.txt", [](const auto&) {});
    }
    // 残っている仕事をすべて終わらせてから、届いた結果も捨てられることを確かめる。
    std::atomic<bool> last = false;
    fixture.pool.submit(base::Priority::Low, [&] { last = true; });
    LAPILLI_CHECK(fixture.until([&] { return last.load(); }));
    fixture.mailbox.drain();
}

LAPILLI_TEST("BOM は本文に見せず、保存で書き戻す") {
    Fixture fixture;
    const auto path = fixture.write("bom.txt", "\xEF\xBB\xBFx\n");
    const auto file = FileSession::open(path, fixture.services).value();
    LAPILLI_CHECK_EQ(file->document().text().str(), std::string("x\n"));
    file->document().edit(0, 1, "y");
    bool saved = false;
    file->save(path, [&](const auto& result) { saved = result.has_value(); });
    LAPILLI_CHECK(fixture.until([&] { return saved; }));
    LAPILLI_CHECK_EQ(Fixture::read(path), std::string("\xEF\xBB\xBFy\n"));
}

LAPILLI_TEST("外での書き換えと削除に気付き、読み直せる") {
    Fixture fixture;
    const auto path = fixture.write("watch.txt", "one\n");
    const auto file = FileSession::open(path, fixture.services).value();
    LAPILLI_CHECK(fixture.until([&] {
        return file->document().text().counted() && !file->document().text().storage()->mapped();
    }));
    std::optional<FileSession::Disk> seen;
    const auto check = [&] {
        file->check_disk([&](FileSession::Disk disk) { seen = disk; });
        std::this_thread::sleep_for(2ms);
        return seen.has_value();
    };
    fixture.write("watch.txt", "one\ntwo\n");
    LAPILLI_CHECK(fixture.until(check) && seen == FileSession::Disk::Changed);
    LAPILLI_CHECK(file->reload().has_value() && file->document().text().str() == "one\ntwo\n");
    LAPILLI_CHECK(fixture.until([&] {
        return file->document().text().counted() && !file->document().text().storage()->mapped();
    }));
    seen.reset();
    std::filesystem::remove(path);
    LAPILLI_CHECK(fixture.until(check) && seen == FileSession::Disk::Missing);
    LAPILLI_CHECK(!FileSession::open(path, fixture.services));
}

LAPILLI_TEST("改行の種類をそろえ直しても、カーソルの行は変わらない") {
    Fixture fixture;
    const auto file = FileSession::untitled(fixture.services, 1);
    file->document().edit(0, 0, "a\nb\r\nc\n");
    file->document().adopt_counts();
    file->document().select(Selection::caret(2));
    file->set_line_ending(text::LineEnding::CrLf);
    LAPILLI_CHECK(
        fixture.until([&] { return file->document().text().str() == "a\r\nb\r\nc\r\n"; }));
    file->set_line_ending(text::LineEnding::Lf);
    LAPILLI_CHECK(fixture.until([&] { return file->document().text().str() == "a\nb\nc\n"; }));
    LAPILLI_CHECK(file->modified() && file->name() == "無題");
}

LAPILLI_TEST("上下の移動は元の桁を保ち、行頭と行末は行の中身に止まる") {
    Fixture fixture;
    const auto file = FileSession::untitled(fixture.services, 1);
    auto& document = file->document();
    document.edit(0, 0, "  abcdef\r\nx\r\n漢字漢字漢字\r\n");
    file->viewport().resize(80, 10);
    session::Cursor cursor;
    const auto go = [&](Motion motion, bool extend = false) {
        cursor.move(*file, motion, extend);
        return document.selection().head;
    };
    document.select(Selection::caret(6));
    LAPILLI_CHECK_EQ(go(Motion::Down), std::size_t{11});
    LAPILLI_CHECK_EQ(go(Motion::Down), std::size_t{13 + 9});
    LAPILLI_CHECK_EQ(go(Motion::Up), std::size_t{11});
    LAPILLI_CHECK_EQ(go(Motion::Up), std::size_t{6});
    LAPILLI_CHECK_EQ(go(Motion::LineEnd), std::size_t{8});
    LAPILLI_CHECK_EQ(go(Motion::LineStart), std::size_t{2});
    LAPILLI_CHECK_EQ(go(Motion::LineStart), std::size_t{0});
    LAPILLI_CHECK_EQ(go(Motion::Up), std::size_t{0});
    LAPILLI_CHECK_EQ(go(Motion::TextEnd, true), document.text().size());
    LAPILLI_CHECK(document.selection().begin() == 0);
    LAPILLI_CHECK_EQ(go(Motion::Left), std::size_t{0});
}
