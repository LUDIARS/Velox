cmake_minimum_required(VERSION 3.25)
project(Velox VERSION 0.1.0 LANGUAGES C CXX)
if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND MSVC_VERSION LESS 1952)
  message(FATAL_ERROR "Velox: ISO C++23 には MSVC 19.52 以上 (Visual Studio 2026 18.12 以降) が要ります")
endif()
option(VELOX_BUILD_APP "画面のあるエディタ本体を作る (Vulkan が要る)" ON)
option(VELOX_BUILD_TESTS "テストを作る" ON)
option(VELOX_BUILD_FUZZERS "でたらめな入力で試すもの (Clang の libFuzzer) を作る" OFF)

# 実行ファイルと DLL を 1 か所に置く。
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")

include(cmake/LudiarsCxxBaseline.cmake)
include(cmake/VeloxDependencies.cmake)
include(cmake/VeloxTargets.cmake)

velox_add_module(base
  SOURCES fuzzy.cpp jobs.cpp log.cpp marks.cpp newline.cpp unicode.cpp wide.cpp
  PUBLIC Threads::Threads)
if(LUDIARS_CXX_SANITIZE STREQUAL "tsan")
  target_sources(velox_base PRIVATE tests/tsan_libcxx.cpp)
endif()
if(WIN32)
  set(text_platform file_windows.cpp sjis_windows.cpp)
else()
  set(text_platform file_posix.cpp sjis_posix.cpp)
endif()
velox_add_module(text
  SOURCES encoding.cpp file_error.cpp ${text_platform} line_index.cpp storage.cpp text.cpp
  PUBLIC velox_base PRIVATE Lorica::contracts)

velox_add_module(layout
  SOURCES rows.cpp viewport.cpp
  PUBLIC velox_text)
velox_add_module(scene
  SOURCES scene.cpp
  PUBLIC velox_base PRIVATE Lorica::contracts)
velox_add_module(editor
  SOURCES commands.cpp diff.cpp document.cpp motion.cpp
  PUBLIC velox_text PRIVATE Lorica::contracts)
velox_add_module(syntax
  SOURCES highlighter.cpp language.cpp lex_states.cpp lexer.cpp outline.cpp tree.cpp
  PUBLIC velox_editor PRIVATE treesitter_cpp_static)
velox_add_module(settings
  SOURCES command.cpp edit.cpp keymap.cpp screen.cpp settings.cpp theme.cpp
  PUBLIC velox_syntax velox_scene PRIVATE tomlplusplus::tomlplusplus)
velox_add_module(search
  SOURCES finder.cpp literal.cpp pattern.cpp
  PUBLIC velox_editor PRIVATE re2::re2 pcre2-8-static)
velox_add_module(project
  SOURCES files.cpp grep.cpp ignore.cpp
  PUBLIC velox_search)
velox_add_module(analysis
  SOURCES cache.cpp index.cpp overview.cpp pipeline.cpp
  PUBLIC velox_project velox_syntax PRIVATE canalis::runner canalis::save)
if(WIN32)
  set(http http_winhttp.cpp)
  set(http_libs winhttp)
  set(child child_win32.cpp)
else()
  find_package(CURL 7.85 REQUIRED)
  set(http http_curl.cpp)
  set(child child_posix.cpp)
  set(http_libs CURL::libcurl)
endif()
velox_add_module(net
  SOURCES ${http} url.cpp
  PUBLIC velox_base PRIVATE ${http_libs})
velox_add_module(ai
  SOURCES agent.cpp claude.cpp client.cpp openai.cpp sse.cpp toolbox.cpp
  PUBLIC velox_analysis PRIVATE velox_net nlohmann_json::nlohmann_json)
velox_add_module(markdown
  SOURCES markdown.cpp page.cpp
  PUBLIC velox_syntax PRIVATE md4c nlohmann_json::nlohmann_json)
velox_add_module(voice
  SOURCES listener.cpp phrases.cpp spoken.cpp
  PUBLIC velox_base)
velox_add_module(lsp
  SOURCES ${child} client.cpp protocol.cpp
  PUBLIC velox_project PRIVATE nlohmann_json::nlohmann_json)
velox_add_module(session
  SOURCES cursor.cpp file_session.cpp save.cpp
  PUBLIC velox_editor velox_layout PRIVATE Lorica::contracts)
velox_add_module(view
  SOURCES editor_view.cpp
  PUBLIC velox_session velox_settings)
velox_add_module(ui
  SOURCES chrome.cpp find_bar.cpp icons.cpp menu.cpp palette.cpp panel.cpp side_bar.cpp
  PUBLIC velox_scene velox_settings Tela::Core PRIVATE Tela::GpuFrame)

if(VELOX_BUILD_APP)
  if(WIN32)
    set(font_search font_search_windows.cpp)
    set(font_libs dwrite)
    set(window instance_win32.cpp process_win32.cpp secret_win32.cpp web_view_win32.cpp text_service.cpp text_store.cpp window_win32.cpp)
    set(window_libs webview2 advapi32 dwmapi imm32 ole32 oleaut32 shell32 user32 uuid)
  else()
    set(font_search font_search_linux.cpp)
    set(font_libs Fontconfig::Fontconfig)
    set(window instance_posix.cpp process_linux.cpp secret_none.cpp web_view_none.cpp window_sdl.cpp)
    set(window_libs SDL3::SDL3-static)
  endif()
  velox_add_module(render
    SOURCES canvas.cpp font.cpp font_source.cpp ${font_search} glyph_atlas.cpp renderer.cpp
    PUBLIC velox_base velox_scene velox_text PRIVATE Lorica::contracts pictor Vulkan::Vulkan Tracy::TracyClient ${font_libs})
  velox_add_shaders(render scene.vert scene.frag)
  velox_add_module(platform
    SOURCES ${window}
    PUBLIC velox_base PRIVATE ${window_libs})
  velox_add_module(speech
    SOURCES recognizer.cpp recorder.cpp
    PUBLIC velox_voice PRIVATE miniaudio whisper)
  add_executable(velox src/app/ai_commands.cpp src/app/app.cpp src/app/assistant.cpp src/app/appearance.cpp src/app/bench.cpp src/app/commands.cpp src/app/files.cpp src/app/find.cpp src/app/look.cpp
    src/app/frame.cpp src/app/input.cpp src/app/main.cpp src/app/options.cpp src/app/navigate.cpp src/app/preview.cpp src/app/project.cpp
    src/app/project_commands.cpp src/app/review.cpp src/app/servers.cpp src/app/side.cpp src/app/symbols.cpp src/app/voice.cpp src/app/voice_commands.cpp)
  target_link_libraries(velox PRIVATE velox_ai velox_analysis velox_lsp velox_markdown velox_platform velox_render velox_speech velox_ui velox_view)
  if(WIN32)
    # コンソールの窓を出さない。引数は wmain で UTF-16 のまま受け取る。
    target_sources(velox PRIVATE src/app/windows/velox.manifest src/app/windows/velox.rc)
    target_link_options(velox PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:wmainCRTStartup)
  endif()
  _velox_configure(velox)
endif()

if(VELOX_BUILD_TESTS)
  enable_testing()
  add_custom_target(velox_tests)
  velox_add_test(base unicode)
  velox_add_test(base jobs LABELS concurrency)
  velox_add_test(text text)
  velox_add_test(text file)
  velox_add_test(text encoding)
  velox_add_test(layout rows)
  velox_add_test(editor document)
  velox_add_test(editor commands)
  velox_add_test(editor diff)
  velox_add_test(syntax lexer)
  velox_add_test(syntax outline)
  velox_add_test(syntax highlighter LABELS concurrency)
  velox_add_test(settings settings)
  velox_add_test(settings edit)
  velox_add_test(search search)
  velox_add_test(project project)
  velox_add_test(analysis index LABELS concurrency)
  velox_add_test(net http LIBS $<$<PLATFORM_ID:Windows>:ws2_32> LABELS concurrency)
  velox_add_test(ai ai LIBS nlohmann_json::nlohmann_json $<$<PLATFORM_ID:Windows>:ws2_32> LABELS concurrency)
  velox_add_test(markdown markdown)
  velox_add_test(lsp protocol)
  velox_add_test(lsp client LABELS concurrency)
  add_executable(velox_fake_server tests/lsp/fake_server.cpp)
  target_link_libraries(velox_fake_server PRIVATE velox_lsp nlohmann_json::nlohmann_json)
  _velox_configure(velox_fake_server)
  add_dependencies(velox_test_lsp_client velox_fake_server)
  target_compile_definitions(velox_test_lsp_client PRIVATE VELOX_FAKE_SERVER="$<TARGET_FILE:velox_fake_server>")
  velox_add_test(voice spoken)
  velox_add_test(voice listener LABELS concurrency)
  velox_add_test(session file_session LABELS concurrency)
  velox_add_test(view editor_view)
  velox_add_test(ui palette)
  velox_add_test(ui menu)
  if(VELOX_BUILD_APP AND WIN32)
    velox_add_test(platform text_service LIBS ole32 user32 uuid)
  endif()
  if(VELOX_BUILD_APP)
    velox_add_test(platform instance LABELS concurrency)
    velox_add_test(render canvas)
    target_include_directories(velox_test_render_canvas PRIVATE src/render)
    velox_add_test(speech recognizer)
    target_compile_definitions(velox_test_speech_recognizer PRIVATE
      VELOX_SOURCE_FILE="${PROJECT_SOURCE_DIR}/README.md"
      VELOX_EMPTY_MODEL="${whisper_SOURCE_DIR}/models/for-tests-ggml-tiny.bin")
  endif()
endif()

if(VELOX_BUILD_TESTS OR VELOX_BUILD_FUZZERS)
  velox_add_fuzz(text text)
  velox_add_fuzz(text encoding)
  velox_add_fuzz(editor diff)
  velox_add_fuzz(syntax lexer)
  velox_add_fuzz(syntax outline)
  velox_add_fuzz(settings settings)
  velox_add_fuzz(settings edit)
  velox_add_fuzz(search pattern)
  velox_add_fuzz(project ignore)
  velox_add_fuzz(project results)
  velox_add_fuzz(net url)
  velox_add_fuzz(ai sse)
  velox_add_fuzz(lsp protocol)
  velox_add_fuzz(markdown markdown)
  velox_add_fuzz(voice spoken)
endif()

ludiars_cxx_check_targets(PREFIX velox_ MODE FATAL_ERROR)
