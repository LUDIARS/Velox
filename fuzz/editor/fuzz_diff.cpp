// Domain: tests
// 差分を当てると、後の本文になることを確かめる。
#include "../input.h"
#include "velox/editor/diff.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const std::string before = input.bytes(input.number(300));
    const std::string after = input.rest();
    const auto old_lines = editor::split_lines(before);
    const auto new_lines = editor::split_lines(after);
    const auto changes = editor::diff_lines(old_lines, new_lines);
    const auto splice = editor::merge_changes(before, after, changes, before);
    fuzz::check(splice.has_value());
    std::string made = before;
    made.replace(splice->begin, splice->end - splice->begin, splice->text);
    fuzz::check(made == after);
    return 0;
}
