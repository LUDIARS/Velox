// Domain: tests
// libFuzzer が無い環境でも、取っておいた入力を全部試す。引数は入力のファイルを入れたフォルダー。
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

// 相手は libFuzzer と同じ口なので、テストの部品の main は使えない。
// NOLINTNEXTLINE(cpp-rules-C3.2): libFuzzer の main の代わり (§C3.2)
int main(int count, char** arguments) {
    if (count != 2) return 2;
    int tried = 0;
    try {
        for (const auto& entry : std::filesystem::directory_iterator(arguments[1])) {
            std::ifstream file(entry.path(), std::ios::binary);
            const std::vector<char> read((std::istreambuf_iterator<char>(file)), {});
            const std::vector<std::uint8_t> bytes(read.begin(), read.end());
            // どこで止まったか分かるよう、試す前に出す。
            std::printf("%s\n", entry.path().filename().string().c_str());
            std::fflush(stdout);
            LLVMFuzzerTestOneInput(bytes.data(), bytes.size());
            ++tried;
        }
    } catch (const std::exception& error) {
        std::printf("例外: %s\n", error.what());
        return 1;
    }
    return tried > 0 ? 0 : 1;
}
