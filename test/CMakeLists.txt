include(CTest)
add_subdirectory(cmake/strict)

# Workaround clang>=22 flagging __COUNTER__ as a C2y extension inside Catch2.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 22)
  set(dacoexec_catch_compile_definitions CATCH_CONFIG_NO_COUNTER)
endif()

get_target_property(dacoexec_type dacoexec TYPE)
if(NOT
   dacoexec_type
   STREQUAL
   "INTERFACE_LIBRARY")
  message(FATAL_ERROR "dacoexec is ${dacoexec_type}, expected INTERFACE_LIBRARY")
endif()

get_target_property(dacoexec_link_libs dacoexec INTERFACE_LINK_LIBRARIES)
if(dacoexec_link_libs)
  foreach(lib IN LISTS dacoexec_link_libs)
    if(lib MATCHES "Catch2|CLI11|stdexec|benchmark|fuzzer|fmt::|spdlog|ftxui|dacoexec_options|dacoexec_warnings")
      message(FATAL_ERROR "Public target links ${lib}")
    endif()
  endforeach()
endif()

if(NOT COMMAND catch_discover_tests)
  if(DEFINED Catch2_SOURCE_DIR)
    list(APPEND CMAKE_MODULE_PATH "${Catch2_SOURCE_DIR}/extras")
  endif()
  if(DEFINED Catch2_DIR)
    list(APPEND CMAKE_MODULE_PATH "${Catch2_DIR}")
  endif()
  include(Catch)
endif()

add_test(NAME cmake.sanitizers.apple_excludes_leak
         COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/test_sanitizers_apple_excludes_leak.cmake)
add_test(NAME cmake.sanitizers.non_apple_includes_leak
         COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/test_sanitizers_non_apple_includes_leak.cmake)

add_executable(
  dacoexec_tests
  tests.cpp
  error_contract_tests.cpp
  decoder_tests.cpp
  encoder_tests.cpp
  stream_decoder_tests.cpp
  trace_tests.cpp
  error_category_identity.cpp
  facade_tests.cpp
  transform_view_tests.cpp
  ans_tests.cpp
  rans4_tests.cpp
  rle_tests.cpp
  lz77_tests.cpp
  lzss_tests.cpp
  adaptive_huffman_tests.cpp
  lz4_tests.cpp
  lz4_frame_tests.cpp
  snappy_tests.cpp
  snappy_frame_tests.cpp
  lzf_tests.cpp
  lz78_tests.cpp
  lzw_tests.cpp
  mtf_tests.cpp
  numeric_tests.cpp
  packing_tests.cpp
  timeseries_tests.cpp
  integer_tests.cpp
  bwt_tests.cpp
  bzip2_tests.cpp
  bwt_rle_tests.cpp
  ppm_tests.cpp
  higher_order_tests.cpp
  higher_order_archive_tests.cpp
  fse_tests.cpp
  deflate_primitives_tests.cpp
  deflate_tests.cpp
  zip_tests.cpp
  png_tests.cpp
  tiff_tests.cpp
  seven_zip_tests.cpp
  tar_tests.cpp
  zstd_tests.cpp
  lzma_tests.cpp
  xz_tests.cpp
  brotli_tests.cpp
  flac_tests.cpp
  gif_tests.cpp
  qoi_tests.cpp
  gzip_tests.cpp
  zlib_tests.cpp
  inflate_tests.cpp
  cross_codec_archive_tests.cpp
  arithmetic_compatibility_tests.cpp
  arithmetic_range_tests.cpp
  arithmetic_binary_tests.cpp
  arithmetic_binary_codec_tests.cpp
  arithmetic_context_model_tests.cpp
  arithmetic_context_codec_tests.cpp
  arithmetic_static_tests.cpp
  arithmetic_adaptive_model_tests.cpp
  arithmetic_adaptive_tests.cpp
  arithmetic_archive_tests.cpp
  arithmetic_facade_tests.cpp
  model_tests.cpp
  tans_tests.cpp
  codec_infrastructure_tests.cpp
  ranges_tests.cpp
  bit_tests.cpp
  integer_coding_tests.cpp
  integer_coding_sequence_tests.cpp
  integer_coding_view_tests.cpp
  huffman_tests.cpp
  huffman_checked_tests.cpp
  huffman_codec_tests.cpp
  streaming_tests.cpp
  cli_file_tests.cpp)
target_compile_definitions(dacoexec_tests PRIVATE DACOEXEC_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_link_libraries(
  dacoexec_tests
  PRIVATE dacoexec::dacoexec
          dacoexec_options
          dacoexec_warnings
          Catch2::Catch2WithMain)
if(dacoexec_catch_compile_definitions)
  target_compile_definitions(dacoexec_tests PRIVATE ${dacoexec_catch_compile_definitions})
endif()
if(MSVC)
  target_compile_options(dacoexec_tests PRIVATE /Zc:__cplusplus)
endif()
dacoexec_configure_linker(dacoexec_tests)
catch_discover_tests(dacoexec_tests)

add_executable(dacoexec_constexpr_tests constexpr_tests.cpp)
target_link_libraries(dacoexec_constexpr_tests PRIVATE dacoexec::dacoexec dacoexec_options dacoexec_warnings)
if(MSVC)
  target_compile_options(dacoexec_constexpr_tests PRIVATE /Zc:__cplusplus)
endif()
dacoexec_configure_linker(dacoexec_constexpr_tests)
add_test(NAME constexpr.cxx20 COMMAND dacoexec_constexpr_tests)

# Infrastructure tests reconfigure the project. Give them the same compiler the
# current build selected, including extra standard-library flags.
set(dacoexec_infrastructure_arguments
    -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DBUILD_DIR=${PROJECT_BINARY_DIR}
    -DGENERATOR=${CMAKE_GENERATOR}
    -DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}
    -DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}
    -DBUILD_TYPE=${CMAKE_BUILD_TYPE}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DC_COMPILER=${CMAKE_C_COMPILER}
    "-DCXX_FLAGS=${CMAKE_CXX_FLAGS}"
    "-DLINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}"
    -DCONFIG=$<CONFIG>)

# GCC's optimized null-dereference diagnostics depend on libstdc++ assertion mode.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT CMAKE_CROSSCOMPILING)
  separate_arguments(flac_compiler_flags NATIVE_COMMAND "${CMAKE_CXX_FLAGS}")
  foreach(mode IN ITEMS D U)
    add_test(
      NAME decoder.flac.${mode}_GLIBCXX_ASSERTIONS
      COMMAND
        "${CMAKE_CXX_COMPILER}" ${flac_compiler_flags} -std=c++20 -O2 -${mode}_GLIBCXX_ASSERTIONS
        -Werror=null-dereference -isystem "${PROJECT_SOURCE_DIR}/include" -c
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/flac_step.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/flac_step_${mode}.o")
  endforeach()
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
   AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU"
   AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME decoder.dictionary_initialization
           COMMAND ${CMAKE_COMMAND} ${dacoexec_infrastructure_arguments} -P
                   ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_dictionary_initialization.cmake)
endif()

add_test(NAME configure.core_only COMMAND ${CMAKE_COMMAND} ${dacoexec_infrastructure_arguments} -P
                                          ${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_core_only_configure.cmake)
set_tests_properties(
  configure.core_only
  PROPERTIES TIMEOUT
             600
             RUN_SERIAL
             TRUE)

add_test(NAME configure.global_options COMMAND ${CMAKE_COMMAND} ${dacoexec_infrastructure_arguments} -P
                                               ${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_global_options.cmake)
set_tests_properties(
  configure.global_options
  PROPERTIES TIMEOUT
             600
             RUN_SERIAL
             TRUE)

if(dacoexec_TEST_SUBPROJECT_CONSUMER)
  add_test(NAME subproject.consumer COMMAND ${CMAKE_COMMAND} ${dacoexec_infrastructure_arguments} -P
                                            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_subproject_consumer.cmake)
  set_tests_properties(
    subproject.consumer
    PROPERTIES TIMEOUT
               900
               RUN_SERIAL
               TRUE)
endif()

if(dacoexec_TEST_INSTALL_CONSUMER AND dacoexec_INSTALL)
  add_test(NAME install.core_only COMMAND ${CMAKE_COMMAND} ${dacoexec_infrastructure_arguments} -P
                                          ${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_core_only_install.cmake)
  set_tests_properties(
    install.core_only
    PROPERTIES TIMEOUT
               900
               RUN_SERIAL
               TRUE)
  add_test(NAME install.consumer COMMAND ${CMAKE_COMMAND} ${dacoexec_infrastructure_arguments} -P
                                         ${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_install_consumer.cmake)
  set_tests_properties(
    install.consumer
    PROPERTIES TIMEOUT
               900
               RUN_SERIAL
               TRUE)
endif()

add_executable(dacoexec_streaming_memory_tests streaming_memory_tests.cpp support/peak_allocations.cpp)
target_link_libraries(dacoexec_streaming_memory_tests PRIVATE dacoexec::dacoexec dacoexec_options dacoexec_warnings)
if(MSVC)
  target_compile_options(dacoexec_streaming_memory_tests PRIVATE /Zc:__cplusplus)
endif()
dacoexec_configure_linker(dacoexec_streaming_memory_tests)
add_test(NAME streaming.memory COMMAND dacoexec_streaming_memory_tests)
option(dacoexec_TEST_LARGE_STREAMS "Run streaming tests exceeding 4 GiB" OFF)
if(dacoexec_TEST_LARGE_STREAMS)
  add_test(NAME streaming.large COMMAND dacoexec_streaming_memory_tests --large)
  set_tests_properties(
    streaming.large
    PROPERTIES LABELS
               large
               TIMEOUT
               7200)
endif()
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME interop.wire_contract COMMAND Python3::Interpreter
                                              "${CMAKE_CURRENT_SOURCE_DIR}/interop/wire_contract.py")
  add_executable(dacoexec_integer_interop interop/integer.cpp)
  target_link_libraries(dacoexec_integer_interop PRIVATE dacoexec::dacoexec dacoexec_warnings)
  dacoexec_configure_linker(dacoexec_integer_interop)
  add_test(NAME interop.integer COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/integer.py"
                                        $<TARGET_FILE:dacoexec_integer_interop>)
endif()

if(dacoexec_BUILD_CLI)
  if(Python3_Interpreter_FOUND)
    set(dacoexec_BZIP2_EXECUTABLE
        ""
        CACHE FILEPATH "Pinned bzip2 1.0.8 executable for live comparisons")
    add_test(NAME interop.dhf1 COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/dhf1.py"
                                       $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.bzip2 COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/bzip2_stream.py"
                                        $<TARGET_FILE:dacoexec_cli> "${dacoexec_BZIP2_EXECUTABLE}")
    add_test(NAME cli.examples COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/cli_matrix.py"
                                       $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME cli.short_write COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/cli_short_write.py"
                                          $<TARGET_FILE:dacoexec_cli>)
    set_tests_properties(cli.short_write PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME interop.release COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/release.py"
                                          $<TARGET_FILE:dacoexec_cli>)
    option(dacoexec_TEST_FSE "Cross-decode with out/fse-tool from test/interop/fse/build.sh" OFF)
    if(dacoexec_TEST_FSE)
      add_test(
        NAME interop.fse
        COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/interop/fse/check.py" $<TARGET_FILE:dacoexec_cli>
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/..")
    endif()
    add_test(NAME interop.gzip COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/gzip_stream.py"
                                       $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.zlib COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/zlib_stream.py"
                                       $<TARGET_FILE:dacoexec_cli>)
    add_executable(dacoexec_zip_interop interop/zip_archive.cpp)
    target_link_libraries(dacoexec_zip_interop PRIVATE dacoexec::dacoexec dacoexec_warnings)
    dacoexec_configure_linker(dacoexec_zip_interop)
    add_test(NAME interop.png COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/png_image.py"
                                      $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.tar COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/tar_archive.py"
                                      $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.zstd COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/zstd_stream.py"
                                       $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.lzma COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/lzma_stream.py"
                                       $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.brotli COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/brotli_stream.py"
                                         $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.flac COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/flac_stream.py"
                                       $<TARGET_FILE:dacoexec_cli>)
    set_tests_properties(interop.brotli PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME interop.tiff COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/tiff_image.py"
                                       $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.seven_zip
             COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/seven_zip_archive.py"
                     $<TARGET_FILE:dacoexec_cli>)
    set_tests_properties(interop.tiff PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(interop.seven_zip PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(interop.flac PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(dacoexec_xz_interop interop/xz_filters.cpp)
    target_link_libraries(dacoexec_xz_interop PRIVATE dacoexec::dacoexec dacoexec_warnings)
    dacoexec_configure_linker(dacoexec_xz_interop)
    add_test(NAME interop.xz COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/xz_stream.py"
                                     $<TARGET_FILE:dacoexec_cli> $<TARGET_FILE:dacoexec_xz_interop>)
    add_test(NAME interop.gif COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/gif_image.py"
                                      $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.qoi COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/qoi_image.py"
                                      $<TARGET_FILE:dacoexec_cli>)
    add_test(NAME interop.zip COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/zip_archive.py"
                                      $<TARGET_FILE:dacoexec_cli> $<TARGET_FILE:dacoexec_zip_interop>)
    add_test(NAME interop.deflate COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/interop/deflate.py"
                                          $<TARGET_FILE:dacoexec_cli>)
  endif()
  add_test(
    NAME cli.smoke
    COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:dacoexec_cli> -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cli-smoke
            -DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_cli_smoke.cmake)
endif()

# Each translation unit includes just one public header. Disable unity and PCH
# so neither can conceal missing includes, even in an enclosing build.
# Catch transitive leaks as well, e.g. a PNG encoder pulling in the zlib decoder.
set(no_encoders "")
set(no_decoders "")
foreach(codec IN LISTS DACOEXEC_CODECS)
  string(TOUPPER "${codec}" guard)
  string(APPEND no_encoders "#ifdef DACOEXEC_${guard}_ENCODER_HPP\n#error Unexpected ${codec} encoder\n#endif\n")
  string(APPEND no_decoders "#ifdef DACOEXEC_${guard}_DECODER_HPP\n#error Unexpected ${codec} decoder\n#endif\n")
endforeach()

set(dacoexec_header_test_sources "")
foreach(header IN LISTS DACOEXEC_PUBLIC_HEADERS)
  file(
    RELATIVE_PATH
    relative_header
    "${PROJECT_SOURCE_DIR}/include"
    "${header}")
  # Preserve directory boundaries so png_decoder.hpp and png/decoder.hpp have distinct probes.
  set(header_source "${CMAKE_CURRENT_BINARY_DIR}/public_headers/${relative_header}.cpp")
  set(probe "#include <${relative_header}> // IWYU pragma: keep\n")
  if(relative_header MATCHES "^dacoexec/([a-z0-9_]+)[/_]decoder[.]hpp$")
    string(APPEND probe "static_assert(sizeof(dacoexec::${CMAKE_MATCH_1}::decoder) > 0);\n${no_encoders}")
  elseif(relative_header MATCHES "^dacoexec/([a-z0-9_]+)/encoder[.]hpp$")
    string(APPEND probe "static_assert(sizeof(dacoexec::${CMAKE_MATCH_1}::encode_options) > 0);\n${no_decoders}")
  endif()
  file(
    GENERATE
    OUTPUT "${header_source}"
    CONTENT "${probe}")
  list(APPEND dacoexec_header_test_sources "${header_source}")
endforeach()
add_library(dacoexec_public_header_tests OBJECT ${dacoexec_header_test_sources})
target_link_libraries(dacoexec_public_header_tests PRIVATE dacoexec::dacoexec dacoexec_warnings)
set_target_properties(
  dacoexec_public_header_tests
  PROPERTIES CXX_STANDARD 20
             CXX_STANDARD_REQUIRED YES
             CXX_EXTENSIONS NO
             UNITY_BUILD OFF
             DISABLE_PRECOMPILE_HEADERS ON)
if(MSVC)
  target_compile_options(dacoexec_public_header_tests PRIVATE /Zc:__cplusplus)
endif()

if(dacoexec_BUILD_EXECUTION)
  if(dacoexec_TEST_SUBPROJECT_CONSUMER)
    add_test(NAME subproject.execution_consumer
             COMMAND ${CMAKE_COMMAND} ${dacoexec_infrastructure_arguments} -DEXECUTION_SUBPROJECT=ON -P
                     ${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_subproject_consumer.cmake)
    set_tests_properties(
      subproject.execution_consumer
      PROPERTIES TIMEOUT
                 900
                 RUN_SERIAL
                 TRUE)
  endif()

  add_executable(dacoexec_execution_tests execution_tests.cpp parallel_decompression_tests.cpp
                                          arithmetic_execution_tests.cpp)
  dacoexec_suppress_stdexec_stack_escape(dacoexec_execution_tests)
  target_link_libraries(
    dacoexec_execution_tests
    PRIVATE dacoexec::execution
            dacoexec_options
            dacoexec_warnings
            Catch2::Catch2WithMain)
  if(dacoexec_catch_compile_definitions)
    target_compile_definitions(dacoexec_execution_tests PRIVATE ${dacoexec_catch_compile_definitions})
  endif()
  if(MSVC)
    target_compile_options(dacoexec_execution_tests PRIVATE /Zc:__cplusplus)
  endif()
  dacoexec_configure_linker(dacoexec_execution_tests)
  catch_discover_tests(
    dacoexec_execution_tests
    TEST_PREFIX
    execution.
    PROPERTIES
    LABELS
    execution
    TIMEOUT
    120)

  if(dacoexec_TEST_INSTALL_CONSUMER AND dacoexec_INSTALL)
    add_test(
      NAME install.execution_consumer
      COMMAND ${CMAKE_COMMAND} ${dacoexec_infrastructure_arguments} -DEXECUTION_CONSUMER=ON
              "-DSTDEXEC_PACKAGE_DIR=${stdexec_DIR}" -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_install_consumer.cmake)
    set_tests_properties(
      install.execution_consumer
      PROPERTIES TIMEOUT
                 900
                 RUN_SERIAL
                 TRUE)
  endif()

  set(execution_header_sources "")
  foreach(header IN LISTS DACOEXEC_EXECUTION_HEADERS)
    file(
      RELATIVE_PATH
      relative_header
      "${PROJECT_SOURCE_DIR}/include"
      "${header}")
    string(MAKE_C_IDENTIFIER "${relative_header}" header_id)
    set(header_source "${CMAKE_CURRENT_BINARY_DIR}/public_headers/${header_id}.cpp")
    file(
      GENERATE
      OUTPUT "${header_source}"
      CONTENT "#include <${relative_header}> // IWYU pragma: keep\n")
    list(APPEND execution_header_sources "${header_source}")
  endforeach()
  add_library(dacoexec_execution_header_tests OBJECT ${execution_header_sources})
  target_link_libraries(dacoexec_execution_header_tests PRIVATE dacoexec::execution dacoexec_warnings)
  set_target_properties(
    dacoexec_execution_header_tests
    PROPERTIES CXX_STANDARD 20
               CXX_STANDARD_REQUIRED YES
               CXX_EXTENSIONS NO
               UNITY_BUILD OFF
               DISABLE_PRECOMPILE_HEADERS ON)
  if(MSVC)
    target_compile_options(dacoexec_execution_header_tests PRIVATE /Zc:__cplusplus)
  endif()
endif()

# Optional source checkout for live comparisons. The public target remains header-only.
set(dacoexec_LIBLZF_SOURCE_DIR
    ""
    CACHE PATH "Pinned liblzf source directory for interoperability tests")
if(dacoexec_LIBLZF_SOURCE_DIR)
  enable_language(C)
  add_library(dacoexec_liblzf_reference STATIC "${dacoexec_LIBLZF_SOURCE_DIR}/lzf_c.c"
                                               "${dacoexec_LIBLZF_SOURCE_DIR}/lzf_d.c")
  target_include_directories(dacoexec_liblzf_reference SYSTEM PUBLIC "${dacoexec_LIBLZF_SOURCE_DIR}")
  target_compile_definitions(dacoexec_liblzf_reference PRIVATE INIT_HTAB=1 STRICT_ALIGN=1)
  add_executable(dacoexec_lzf_interop interop/lzf.cpp)
  target_link_libraries(dacoexec_lzf_interop PRIVATE dacoexec::dacoexec dacoexec_liblzf_reference dacoexec_warnings)
  dacoexec_configure_linker(dacoexec_lzf_interop)
  add_test(NAME interop.lzf COMMAND dacoexec_lzf_interop)
endif()

set(dacoexec_LIBLZ4_SOURCE_DIR
    ""
    CACHE PATH "Pinned liblz4 source directory for interoperability tests")
if(dacoexec_LIBLZ4_SOURCE_DIR)
  enable_language(C)
  add_library(
    dacoexec_liblz4_reference STATIC
    "${dacoexec_LIBLZ4_SOURCE_DIR}/lib/lz4.c"
    "${dacoexec_LIBLZ4_SOURCE_DIR}/lib/lz4hc.c"
    "${dacoexec_LIBLZ4_SOURCE_DIR}/lib/lz4frame.c"
    "${dacoexec_LIBLZ4_SOURCE_DIR}/lib/xxhash.c")
  target_include_directories(dacoexec_liblz4_reference SYSTEM PUBLIC "${dacoexec_LIBLZ4_SOURCE_DIR}/lib")
  add_executable(dacoexec_lz4_interop interop/lz4.cpp)
  target_link_libraries(dacoexec_lz4_interop PRIVATE dacoexec::dacoexec dacoexec_liblz4_reference dacoexec_warnings)
  dacoexec_configure_linker(dacoexec_lz4_interop)
  add_test(NAME interop.lz4 COMMAND dacoexec_lz4_interop)
  add_executable(dacoexec_lz4_frame_interop interop/lz4_frame.cpp)
  target_link_libraries(dacoexec_lz4_frame_interop PRIVATE dacoexec::dacoexec dacoexec_liblz4_reference
                                                           dacoexec_warnings)
  dacoexec_configure_linker(dacoexec_lz4_frame_interop)
  add_test(NAME interop.lz4_frame COMMAND dacoexec_lz4_frame_interop)
endif()

option(dacoexec_TEST_GO_SNAPPY "Cross-decode Snappy blocks and streams with Go Snappy on Linux" OFF)
if(dacoexec_TEST_GO_SNAPPY)
  find_program(dacoexec_GO_EXECUTABLE go REQUIRED)
  add_executable(dacoexec_snappy_interop interop/snappy.cpp)
  target_link_libraries(dacoexec_snappy_interop PRIVATE dacoexec::dacoexec dacoexec_warnings)
  dacoexec_configure_linker(dacoexec_snappy_interop)
  add_test(
    NAME interop.snappy
    COMMAND "${dacoexec_GO_EXECUTABLE}" run -mod=readonly . verify $<TARGET_FILE:dacoexec_snappy_interop>
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/interop/snappy")
endif()

option(dacoexec_TEST_GO_SIMPLE8B "Compare Simple-8b words with InfluxDB on Linux" OFF)
if(dacoexec_TEST_GO_SIMPLE8B)
  find_program(dacoexec_GO_EXECUTABLE go REQUIRED)
  add_executable(dacoexec_simple8b_interop interop/simple8b.cpp)
  target_link_libraries(dacoexec_simple8b_interop PRIVATE dacoexec::dacoexec dacoexec_warnings)
  dacoexec_configure_linker(dacoexec_simple8b_interop)
  add_test(
    NAME interop.simple8b
    COMMAND "${dacoexec_GO_EXECUTABLE}" run -mod=readonly . $<TARGET_FILE:dacoexec_simple8b_interop>
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/interop/simple8b")
endif()

# Keep optional tools out of ordinary builds, but fail closed for release measurements.
option(dacoexec_REQUIRE_RELEASE_INTEROP "Require the complete live reference suite" OFF)
if(dacoexec_REQUIRE_RELEASE_INTEROP)
  foreach(
    name IN
    ITEMS release
          fse
          deflate
          zlib
          gzip
          lzf
          lz4
          lz4_frame
          snappy
          bzip2
          simple8b
          integer)
    if(NOT TEST interop.${name})
      message(FATAL_ERROR "Missing required interop.${name} (see test/interop/README.md)")
    endif()
  endforeach()
  if(NOT EXISTS "${dacoexec_BZIP2_EXECUTABLE}" OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../out/fse-tool")
    message(FATAL_ERROR "Build the pinned bzip2 and FSE references before configuring release checks")
  endif()
endif()
