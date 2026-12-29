// Domain: syntax
#include "velox/syntax/language.h"

#include <algorithm>
#include <string>
#include <vector>

namespace velox::syntax {
namespace {

/// 空白で区切った語の並び。
std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find_first_of(" \n"), text.size());
        if (end > 0) out.emplace_back(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

LexerRules c_like() {
    LexerRules rules;
    rules.line_comments = {"//"};
    rules.block_comments = {{"/*", "*/"}};
    return rules;
}

LexerRules cpp() {
    LexerRules rules = c_like();
    rules.raw_strings = true;
    rules.preprocessor = true;
    rules.uppercase_types = true;
    rules.keywords = words(
        "alignas alignof and and_eq asm break case catch class co_await co_return co_yield "
        "compl concept const const_cast consteval constexpr constinit continue contract_assert "
        "decltype default delete do dynamic_cast else enum explicit export extern final for "
        "friend goto if inline mutable namespace new noexcept not not_eq operator "
        "or or_eq override private protected public register reinterpret_cast requires "
        "return sizeof static static_assert static_cast struct switch template this thread_local "
        "throw try typedef typeid typename union using virtual volatile while xor xor_eq");
    rules.types = words(
        "auto bool char char8_t char16_t char32_t double float int long short "
        "signed unsigned void wchar_t size_t ptrdiff_t int8_t int16_t int32_t "
        "int64_t uint8_t uint16_t uint32_t uint64_t intptr_t uintptr_t byte");
    rules.constants = words("true false nullptr NULL");
    return rules;
}

LexerRules shader() {
    LexerRules rules = c_like();
    rules.preprocessor = true;
    rules.keywords = words(
        "attribute break buffer case cbuffer centroid coherent const continue default discard do "
        "else flat for groupshared highp if in inline inout invariant layout lowp mediump "
        "noperspective out packoffset patch precision readonly register return shared smooth "
        "static struct subroutine switch uniform varying void while writeonly");
    rules.types = words(
        "bool bvec2 bvec3 bvec4 double float float2 float3 float4 float2x2 float3x3 float4x4 half "
        "half2 half3 half4 image2D int int2 int3 int4 ivec2 ivec3 ivec4 mat2 mat3 mat4 sampler "
        "sampler2D sampler3D samplerCube uint uint2 uint3 uint4 uvec2 uvec3 uvec4 vec2 vec3 vec4 "
        "Texture2D Texture3D TextureCube RWTexture2D RWTexture3D StructuredBuffer "
        "RWStructuredBuffer ByteAddressBuffer SamplerState");
    rules.constants = words("true false");
    return rules;
}

LexerRules script() {
    LexerRules rules = c_like();
    rules.long_strings = {{"`", "`"}};
    rules.uppercase_types = true;
    rules.keywords = words(
        "abstract as async await break case catch class const continue debugger declare default "
        "delete do else enum export extends finally for from function get if implements import in "
        "infer instanceof interface is keyof let namespace new of private protected public "
        "readonly return satisfies set static super switch this throw try type typeof var void "
        "while with yield");
    rules.types = words("any bigint boolean never number object string symbol unknown");
    rules.constants = words("true false null undefined NaN Infinity");
    return rules;
}

LexerRules rust() {
    LexerRules rules = c_like();
    rules.quotes = "\""; // ' は寿命の名前にも使う
    rules.uppercase_types = true;
    rules.keywords = words(
        "as async await break const continue crate dyn else enum extern fn for if impl in let "
        "loop match mod move mut pub ref return self static struct super trait type union unsafe "
        "use where while");
    rules.types = words(
        "bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 "
        "usize Self");
    rules.constants = words("true false None Some Ok Err");
    return rules;
}

LexerRules go() {
    LexerRules rules = c_like();
    rules.long_strings = {{"`", "`"}};
    rules.keywords = words(
        "break case chan const continue default defer else fallthrough for func go goto if import "
        "interface map package range return select struct switch type var");
    rules.types = words(
        "any bool byte complex64 complex128 error float32 float64 int int8 int16 "
        "int32 int64 rune string uint uint8 uint16 uint32 uint64 uintptr");
    rules.constants = words("true false nil iota");
    return rules;
}

LexerRules python() {
    LexerRules rules;
    rules.line_comments = {"#"};
    rules.long_strings = {{R"(""")", R"(""")"}, {"'''", "'''"}};
    rules.uppercase_types = true;
    rules.keywords = words(
        "and as assert async await break case class continue def del elif else except finally for "
        "from global if import in is lambda match nonlocal not or pass raise return self try "
        "while with yield");
    rules.types = words("bool bytes dict float frozenset int list object set str tuple");
    rules.constants = words("True False None");
    return rules;
}

/// # で始まるコメントと、いくつかの語だけの言語。
LexerRules simple(std::string_view keywords, std::string_view constants) {
    LexerRules rules;
    rules.line_comments = {"#"};
    rules.keywords = words(keywords);
    rules.constants = words(constants);
    return rules;
}

LexerRules rules_for(std::string_view name) {
    if (name == "C++") return cpp();
    if (name == "GLSL") return shader();
    if (name == "TypeScript") return script();
    if (name == "Rust") return rust();
    if (name == "Go") return go();
    if (name == "Python") return python();
    if (name == "TOML") {
        LexerRules rules = simple("", "true false inf nan");
        rules.long_strings = {{R"(""")", R"(""")"}, {"'''", "'''"}};
        return rules;
    }
    if (name == "YAML") return simple("", "true false null yes no on off");
    if (name == "JSON") {
        LexerRules rules = c_like();
        rules.quotes = "\"";
        rules.constants = words("true false null");
        return rules;
    }
    if (name == "CMake") {
        LexerRules rules = simple(
            "if elseif else endif foreach endforeach while endwhile function endfunction macro "
            "endmacro block endblock return break continue include",
            "ON OFF TRUE FALSE NOT AND OR DEFINED EXISTS PUBLIC PRIVATE INTERFACE REQUIRED STATIC "
            "SHARED OBJECT ALIAS");
        rules.quotes = "\"";
        rules.block_comments = {{"#[[", "]]"}};
        return rules;
    }
    if (name == "Makefile")
        return simple("ifeq ifneq ifdef ifndef else endif include define endef export", "");
    LexerRules none;
    none.quotes.clear();
    return none;
}

} // namespace

LexerRules known_rules(std::string_view name) { return prepared(rules_for(name)); }

} // namespace velox::syntax
