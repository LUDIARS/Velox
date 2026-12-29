// Domain: syntax
#include "velox/syntax/outline.h"

#include <lapilli/test/check.hpp>

#include <string>

using namespace velox;
using namespace velox::syntax;

namespace {

/// 1 つずつ「種類 外側::名前 行:桁」の行にする。宣言だけのものには印を付ける。
std::string listing(std::string_view code) {
    const Outline found = outline(*Grammar::find("C++"), text::Text::from_string(code), {});
    std::string out;
    for (const auto& symbol : found.symbols) {
        out += std::string(to_string(symbol.kind)) + " ";
        if (symbol.scope_size > 0) out += std::string(found.scope(symbol)) + "::";
        out += std::string(found.name(symbol)) + " " + std::to_string(symbol.line) + ":" +
               std::to_string(symbol.column) + (symbol.definition ? "\n" : " 宣言\n");
    }
    for (const auto& path : found.includes) out += "取り込み " + path + "\n";
    return out;
}

} // namespace

LAPILLI_TEST("型、関数、メンバー、定数、マクロの定義と宣言を取り出す") {
    LAPILLI_CHECK_EQ(listing(R"(#include <vector>
#include "a/b.h"
#define LIMIT 3
namespace app::core {
enum class Color { red, blue };
class Reader {
public:
    explicit Reader(int size);
    int* next() { int local = 1; return nullptr; }
    int a = 0, *b;
};
template <typename T> T twice(const T& value) { return value + value; }
using Id = int;
extern int counter;
}
int* app::core::Reader::other(int x) { return nullptr; }
)"),
                     std::string("マクロ LIMIT 2:8\n"
                                 "名前空間 app::core 3:10\n"
                                 "型 app::core::Color 4:11\n"
                                 "定数 app::core::Color::red 4:19\n"
                                 "定数 app::core::Color::blue 4:24\n"
                                 "型 app::core::Reader 5:6\n"
                                 "関数 app::core::Reader::Reader 7:13 宣言\n"
                                 "関数 app::core::Reader::next 8:9\n"
                                 "メンバー app::core::Reader::a 9:8\n"
                                 "メンバー app::core::Reader::b 9:16\n"
                                 "関数 app::core::twice 11:24\n"
                                 "型 app::core::Id 12:6\n"
                                 "変数 app::core::counter 13:11\n"
                                 "関数 app::core::Reader::other 15:24\n"
                                 "取り込み vector\n"
                                 "取り込み a/b.h\n"));
}

LAPILLI_TEST("書きかけや壊れたコードでも、読める所を取り出す") {
    const std::string out = listing("struct A {\n  void run(\n};\nint after() { return 1; }\n");
    LAPILLI_CHECK(out.contains("after"));
    LAPILLI_CHECK_EQ(listing(""), std::string());
}
