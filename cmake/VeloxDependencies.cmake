# 取り込む部品。すべてコミットを固定する。手元のチェックアウトは
# -DFETCHCONTENT_SOURCE_DIR_<名前>=絶対パス で差し替えられる。
include(FetchContent)
set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE NEVER)

# 標準ライブラリの型を部品と受け渡すので、sanitizer は部品にも付ける。片方だけだと、
# 正しいコードを誤りとして報告する (libc++ の container-overflow や、TSan の見落とし)。
if(NOT MSVC AND LUDIARS_CXX_SANITIZE STREQUAL "asan-ubsan")
  add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address)
elseif(NOT MSVC AND LUDIARS_CXX_SANITIZE STREQUAL "tsan")
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()

# LUDIARS の部品 (AGENTS.md の表と同じコミット)
FetchContent_Declare(lorica GIT_REPOSITORY https://github.com/LUDIARS/Lorica.git
  GIT_TAG bf6e494bb709b9c567e1f73c40968e35553dffe1 EXCLUDE_FROM_ALL SYSTEM)
FetchContent_Declare(lapilli GIT_REPOSITORY https://github.com/LUDIARS/Lapilli.git
  GIT_TAG 1e0376759104bdffce5defeb1cf0125c59a135cc SOURCE_SUBDIR native EXCLUDE_FROM_ALL SYSTEM)
FetchContent_Declare(pictor GIT_REPOSITORY https://github.com/LUDIARS/Pictor.git
  GIT_TAG 0e5539463e2cec4060542cc09522b7f0f9a91e1c EXCLUDE_FROM_ALL SYSTEM)
FetchContent_Declare(tela GIT_REPOSITORY https://github.com/LUDIARS/Tela.git
  GIT_TAG fcb8d9339bf2f8fa1b36957fc7c646484da263aa EXCLUDE_FROM_ALL SYSTEM)

# 計測 (Tracy v0.11.1)。TRACY_ENABLE が OFF なら何も組み込まれない。
option(TRACY_ENABLE "Tracy の計測を組み込む (このコンピューターからの接続だけを受ける)" OFF)
set(TRACY_ONLY_LOCALHOST ON CACHE BOOL "" FORCE)
set(TRACY_NO_BROADCAST ON CACHE BOOL "" FORCE)
FetchContent_Declare(tracy GIT_REPOSITORY https://github.com/wolfpld/tracy.git
  GIT_TAG 5d542dc09f3d9378d005092a4ad446bd405f819a GIT_SHALLOW OFF EXCLUDE_FROM_ALL SYSTEM)

# 設定ファイル (toml++ v3.4.0)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
  GIT_TAG 30172438cee64926dc41fdd9c11fb3ba5b2ba9de EXCLUDE_FROM_ALL SYSTEM)

# 正規表現。RE2 (2023-03-01、abseil に依存しない最後の版) を既定にし、先読みなどは PCRE2 (10.50) で補う。
FetchContent_Declare(re2 GIT_REPOSITORY https://github.com/google/re2.git
  GIT_TAG 3a8436ac436124a57a4e22d5c8713a2d42b381d7 EXCLUDE_FROM_ALL SYSTEM)
FetchContent_Declare(pcre2 GIT_REPOSITORY https://github.com/PCRE2Project/pcre2.git
  GIT_TAG 0553d50c83f3862d5100518110f83ff7f7fe3e49 EXCLUDE_FROM_ALL SYSTEM)

# 構文解析 (tree-sitter v0.27.3 と、C++ の文法 v0.23.4)。CMake の設定は使わず、C のソースだけを組み込む。
FetchContent_Declare(treesitter GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter.git
  GIT_TAG a1e07467b9bcfffe154936c496450ef0f7c0e80a SOURCE_SUBDIR lib EXCLUDE_FROM_ALL SYSTEM)
FetchContent_Declare(treesitter_cpp GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-cpp.git
  GIT_TAG f41e1a044c8a84ea9fa8577fdd2eab92ec96de02 SOURCE_SUBDIR src EXCLUDE_FROM_ALL SYSTEM)

# プロジェクト解析のパイプライン (LUDIARS/Canalis の native)。
# JSON は Canalis と同じ版。Boost は Canalis の通信だけが使い、Velox は使わないので、取りに行かせない。
FetchContent_Declare(json GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG 9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03 EXCLUDE_FROM_ALL SYSTEM)
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/no-boost")
set(FETCHCONTENT_SOURCE_DIR_BOOST "${PROJECT_BINARY_DIR}/no-boost" CACHE PATH "" FORCE)
FetchContent_Declare(canalis GIT_REPOSITORY https://github.com/LUDIARS/Canalis.git
  GIT_TAG a8845de9f720d5f467b4c361988be04d3f731d79 SOURCE_SUBDIR native EXCLUDE_FROM_ALL SYSTEM)

# ウィンドウと入力 (SDL 3.4.22)。Windows では使わない。
FetchContent_Declare(sdl GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
  GIT_TAG 4efb4a0d95e8187a77f2574d197e6843e483c5bf GIT_SHALLOW OFF EXCLUDE_FROM_ALL SYSTEM)

find_package(Threads REQUIRED)

set(LORICA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(lorica)
lorica_use_iso_cxx23()

set(LAPILLI_NATIVE_CRYPTO OFF CACHE BOOL "" FORCE)
set(LAPILLI_NATIVE_ONE_SHOT OFF CACHE BOOL "" FORCE)
set(LAPILLI_NATIVE_NET OFF CACHE BOOL "" FORCE)
set(LAPILLI_NATIVE_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "取り込む部品のテストを登録しない" FORCE)
set(RE2_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(PCRE2_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(PCRE2_BUILD_PCRE2GREP OFF CACHE BOOL "" FORCE)
set(PCRE2_SHOW_REPORT OFF CACHE BOOL "" FORCE)
set(PCRE2_SUPPORT_JIT ON CACHE BOOL "" FORCE)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(CANALIS_COMPILE_BEAST OFF CACHE BOOL "" FORCE)
set(CANALIS_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(lapilli tomlplusplus tracy tela re2 pcre2 treesitter treesitter_cpp json canalis)

add_library(treesitter_cpp_static STATIC EXCLUDE_FROM_ALL
  "${treesitter_SOURCE_DIR}/lib/src/lib.c"
  "${treesitter_cpp_SOURCE_DIR}/src/parser.c" "${treesitter_cpp_SOURCE_DIR}/src/scanner.c")
target_include_directories(treesitter_cpp_static SYSTEM PUBLIC "${treesitter_SOURCE_DIR}/lib/include"
  PRIVATE "${treesitter_SOURCE_DIR}/lib/src")
set_source_files_properties("${treesitter_cpp_SOURCE_DIR}/src/parser.c" "${treesitter_cpp_SOURCE_DIR}/src/scanner.c"
  PROPERTIES INCLUDE_DIRECTORIES "${treesitter_cpp_SOURCE_DIR}/src")
set_target_properties(treesitter_cpp_static PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
if(NOT MSVC)
  target_compile_definitions(treesitter_cpp_static PRIVATE _POSIX_C_SOURCE=200112L _DEFAULT_SOURCE)
endif()

if(VELOX_BUILD_APP)
  find_package(Vulkan REQUIRED COMPONENTS glslc)
  set(PICTOR_BUILD_DEMO OFF CACHE BOOL "" FORCE)
  set(PICTOR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(pictor)
  if(NOT WIN32)
    find_package(Fontconfig REQUIRED)
    foreach(unused AUDIO CAMERA GPU HAPTIC HIDAPI JOYSTICK POWER RENDER SENSOR TRAY)
      set(SDL_${unused} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(sdl)
  endif()
endif()
