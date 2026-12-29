// Domain: editing
#include "velox/editor/diff.h"

#include <lapilli/test/check.hpp>

#include <random>
#include <string>

using namespace velox;
using Changes = std::vector<editor::LineChange>;

namespace {

Changes diff(std::string_view before, std::string_view after) {
    return editor::diff_lines(editor::split_lines(before), editor::split_lines(after));
}

/// 違いを before に当てたもの。
std::string apply(std::string_view before, std::string_view after, const Changes& changes) {
    const auto a = editor::split_lines(before);
    const auto b = editor::split_lines(after);
    std::string out;
    std::size_t at = 0;
    for (const auto& change : changes) {
        for (; at < change.old_begin; ++at) out += a[at];
        for (std::size_t i = change.new_begin; i < change.new_end; ++i) out += b[i];
        at = change.old_end;
    }
    for (; at < a.size(); ++at) out += a[at];
    return out;
}

} // namespace

LAPILLI_TEST("行ごとの違いを、まとまりに分けて返す") {
    LAPILLI_CHECK(diff("a\nb\n", "a\nb\n").empty());
    LAPILLI_CHECK(diff("a\nb\nc\n", "a\nX\nc\n") == (Changes{{1, 2, 1, 2}}));
    LAPILLI_CHECK(diff("a\nb\nc\nd\ne\n", "a\nc\nd\nY\ne\n") ==
                  (Changes{{1, 2, 1, 1}, {4, 4, 3, 4}}));
    LAPILLI_CHECK(diff("", "a\n") == (Changes{{0, 0, 0, 1}}));
    LAPILLI_CHECK(diff("a", "a\n") == (Changes{{0, 1, 0, 1}})); // 末尾の改行だけの違い
}

LAPILLI_TEST("でたらめに書き換えた本文でも、違いを当てると後の本文になる") {
    std::mt19937 random(7);
    for (int round = 0; round < 300; ++round) {
        std::string before;
        std::string after;
        const auto some = [&](unsigned most) { return static_cast<unsigned>(random() % most); };
        for (unsigned i = some(40); i > 0; --i) {
            const std::string line = std::string(1, static_cast<char>('a' + some(4))) + "\n";
            before += line;
            if (some(5) != 0) after += line;
            if (some(5) == 0) after += "z\n";
        }
        const auto changes = diff(before, after);
        LAPILLI_CHECK_EQ(apply(before, after, changes), after);
    }
    // 違いが多すぎるときも、正しさは保つ。
    std::string many;
    std::string other;
    for (int i = 0; i < 3000; ++i) {
        many += "x" + std::to_string(i) + "\n";
        other += "y" + std::to_string(i) + "\n";
    }
    LAPILLI_CHECK_EQ(apply(many, other, diff(many, other)), other);
}

LAPILLI_TEST("選んだ違いだけを、あとから変わった本文に当てる") {
    const std::string before = "a\nb\nc\nd\ne\n";
    const std::string after = "a\nB\nc\nd\nE\nf\n";
    const auto changes = diff(before, after);
    LAPILLI_CHECK_EQ(changes.size(), 2U);
    const auto merged = [&](std::string current, std::span<const editor::LineChange> chosen) {
        const auto splice = editor::merge_changes(before, after, chosen, current);
        if (!splice) return std::string("conflict");
        return current.replace(splice->begin, splice->end - splice->begin, splice->text);
    };
    LAPILLI_CHECK_EQ(merged(before, changes), after);
    const std::span all(changes);
    // 1 つ目を採用したあとで、2 つ目を採用する。
    const std::string first = merged(before, all.first(1));
    LAPILLI_CHECK_EQ(first, std::string("a\nB\nc\nd\ne\n"));
    LAPILLI_CHECK_EQ(merged(first, all.last(1)), after);
    // 前に行が増えていてもよい。
    LAPILLI_CHECK_EQ(merged("x\ny\n" + before, changes), "x\ny\n" + after);
    // 同じ行が変わっていたら、当てない。
    LAPILLI_CHECK_EQ(merged("a\nZ\nc\nd\ne\n", all.first(1)), std::string("conflict"));
    LAPILLI_CHECK_EQ(merged("a\nZ\nc\nd\ne\n", all.last(1)), std::string("a\nZ\nc\nd\nE\nf\n"));
    LAPILLI_CHECK_EQ(merged(first, all.first(1)), std::string("conflict")); // 2 度は当てない
}
