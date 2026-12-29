# Velox のモジュールとテストの共通の作り方。

function(_velox_configure target)
  target_link_libraries(${target} PUBLIC ludiars_cxx_usage PRIVATE ludiars_cxx_warnings)
  ludiars_cxx_mark_warnings_compliant(${target})
  # sanitizer と標準ライブラリの検査を付けるビルドでは baseline が受け持つ (RULE_CODE_CPP §C2.9)。
  if(NOT LUDIARS_CXX_HARDENING)
    lorica_harden_target(${target})
  endif()
  lorica_set_contract_semantic(${target} quick_enforce)
  if(MSVC)
    target_compile_options(${target} PRIVATE /arch:AVX2)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
  else()
    target_compile_options(${target} PRIVATE -mavx2)
  endif()
endfunction()

# velox_add_module(<名前> SOURCES ... [PUBLIC ...] [PRIVATE ...])
#   src/<名前>/ の SOURCES から velox_<名前> を作る。公開ヘッダーは include/velox/<名前>/。
function(velox_add_module name)
  cmake_parse_arguments(ARG "" "" "SOURCES;PUBLIC;PRIVATE" ${ARGN})
  list(TRANSFORM ARG_SOURCES PREPEND "${PROJECT_SOURCE_DIR}/src/${name}/")
  add_library(velox_${name} STATIC ${ARG_SOURCES})
  add_library(Velox::${name} ALIAS velox_${name})
  target_include_directories(velox_${name} PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/src/${name}")
  target_link_libraries(velox_${name} PUBLIC ${ARG_PUBLIC} PRIVATE ${ARG_PRIVATE})
  _velox_configure(velox_${name})
endfunction()

# velox_add_test(<モジュール> <単位> [LIBS ...] [LABELS ...])
#   tests/<モジュール>/test_<単位>.cpp を <モジュール>.<単位> として登録する。
function(velox_add_test module unit)
  cmake_parse_arguments(ARG "" "" "LIBS;LABELS" ${ARGN})
  set(target velox_test_${module}_${unit})
  add_executable(${target} "${PROJECT_SOURCE_DIR}/tests/${module}/test_${unit}.cpp")
  target_link_libraries(${target} PRIVATE velox_${module} Lapilli::test_main ${ARG_LIBS})
  _velox_configure(${target})
  add_test(NAME ${module}.${unit} COMMAND ${target})
  set_tests_properties(${module}.${unit} PROPERTIES TIMEOUT 120 LABELS "${module};${ARG_LABELS}")
  add_dependencies(velox_tests ${target})
endfunction()

# velox_add_shaders(<モジュール> <ファイル>...)
#   shaders/ の GLSL を SPIR-V にし、<ファイル>.inc として C++ から取り込めるようにする。
function(velox_add_shaders name)
  set(out "${PROJECT_BINARY_DIR}/shaders")
  file(MAKE_DIRECTORY "${out}")
  foreach(shader IN LISTS ARGN)
    add_custom_command(OUTPUT "${out}/${shader}.inc"
      COMMAND Vulkan::glslc --target-env=vulkan1.2 -O -mfmt=c -o "${out}/${shader}.inc" "${PROJECT_SOURCE_DIR}/shaders/${shader}"
      DEPENDS "${PROJECT_SOURCE_DIR}/shaders/${shader}" VERBATIM)
    target_sources(velox_${name} PRIVATE "${out}/${shader}.inc")
  endforeach()
  target_include_directories(velox_${name} PRIVATE "${out}")
endfunction()
