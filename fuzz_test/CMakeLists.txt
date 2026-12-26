# Instrument only these private executables (the codec is header-only).
if(NOT
   CMAKE_CXX_COMPILER_ID
   STREQUAL
   "Clang"
   OR WIN32
   OR EMSCRIPTEN)
  message(FATAL_ERROR "Codec fuzzing requires Unix Clang with libFuzzer, ASan and UBSan runtimes")
endif()
if(dacoexec_ENABLE_SANITIZER_THREAD
   OR dacoexec_ENABLE_SANITIZER_MEMORY
   OR dacoexec_ENABLE_GLOBAL_HARDENING
   OR dacoexec_ENABLE_COVERAGE
   OR dacoexec_ENABLE_IPO)
  message(
    FATAL_ERROR "Fuzzing is incompatible with TSan, MSan, global hardening, coverage and IPO; use unixlike-clang-fuzz")
endif()

include(CheckCXXSourceCompiles)
include(CMakePushCheckState)
cmake_push_check_state(RESET)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer,address,undefined")
set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=fuzzer,address,undefined")
check_cxx_source_compiles(
  "#include <cstddef>
   extern \"C\" auto LLVMFuzzerTestOneInput(unsigned char const*, std::size_t) -> int { return 0; }"
  dacoexec_HAS_LIBFUZZER)
cmake_pop_check_state()
if(NOT dacoexec_HAS_LIBFUZZER)
  message(FATAL_ERROR "Clang cannot link libFuzzer/ASan/UBSan; install compiler-rt for this toolchain")
endif()

set(dacoexec_FUZZ_SECONDS
    30
    CACHE STRING "Per-target CTest fuzz budget in seconds")
foreach(
  harness IN
  ITEMS huffman_decoder
        zip_decoder
        png_decoder
        tiff_decoder
        seven_zip_decoder
        qoi_decoder
        gif_decoder
        zstd_decoder
        lzma_decoder
        lzma2_decoder
        brotli_decoder
        flac_decoder
        xz_decoder
        tar_decoder
        qoi_round_trip
        gif_round_trip
        zstd_round_trip
        lzma_round_trip
        lzma2_round_trip
        brotli_round_trip
        flac_round_trip
        xz_round_trip
        tar_round_trip
        png_round_trip
        tiff_round_trip
        seven_zip_round_trip
        zip_round_trip
        frame_parser
        round_trip
        arithmetic_payload_round_trip
        cross_codec_round_trip
        mtf_round_trip
        numeric_round_trip
        numeric_layout
        integer_round_trip
        integer_decoder
        packing_decoder
        packing_round_trip
        timeseries_decoder
        timeseries_round_trip
        bwt_round_trip
        bwt_inverse
        rle_decoder
        lz77_decoder
        lzss_decoder
        adaptive_huffman_decoder
        lz4_frame_decoder
        snappy_frame_decoder
        lz4_frame_round_trip
        snappy_frame_round_trip
        lz4_decoder
        snappy_decoder
        lz4_round_trip
        snappy_round_trip
        lzf_decoder
        lzf_round_trip
        lz78_decoder
        lzw_decoder
        bwt_rle_decoder
        ppm_decoder
        ppm3_decoder
        context_range_decoder
        models_round_trip
        fse_decoder
        deflate_primitives_decoder
        deflate_round_trip
        zlib_decoder
        gzip_decoder
        bzip2_decoder
        bzip2_round_trip
        zlib_round_trip
        gzip_round_trip
        inflate_decoder
        ans_decoder
        arithmetic_decoder
        binary_decoder)
  set(target dacoexec_fuzz_${harness})
  add_executable(${target} ${harness}.cpp)
  dacoexec_configure_linker(${target})
  target_link_libraries(${target} PRIVATE dacoexec::dacoexec dacoexec_warnings)
  target_compile_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer
                                           -fno-sanitize-recover=all)
  target_link_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined)
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/corpus/${harness}"
       "${CMAKE_CURRENT_BINARY_DIR}/artifacts/${harness}")
  set(fuzz_max_len 65536)
  if(harness STREQUAL "cross_codec_round_trip"
     OR harness STREQUAL "zip_round_trip"
     OR harness STREQUAL "png_round_trip"
     OR harness STREQUAL "tiff_round_trip"
     OR harness STREQUAL "seven_zip_round_trip"
     OR harness STREQUAL "qoi_round_trip"
     OR harness STREQUAL "gif_round_trip"
     OR harness STREQUAL "zstd_round_trip"
     OR harness STREQUAL "lzma_round_trip"
     OR harness STREQUAL "lzma2_round_trip"
     OR harness STREQUAL "brotli_round_trip"
     OR harness STREQUAL "flac_round_trip"
     OR harness STREQUAL "xz_round_trip"
     OR harness STREQUAL "tar_round_trip"
     OR harness STREQUAL "models_round_trip"
     OR harness STREQUAL "deflate_round_trip"
     OR harness STREQUAL "lz4_frame_round_trip"
     OR harness STREQUAL "snappy_frame_round_trip"
     OR harness STREQUAL "lz4_round_trip"
     OR harness STREQUAL "snappy_round_trip"
     OR harness STREQUAL "lzf_round_trip"
     OR harness STREQUAL "zlib_round_trip"
     OR harness STREQUAL "gzip_round_trip"
     OR harness STREQUAL "bzip2_round_trip"
     OR harness STREQUAL "mtf_round_trip"
     OR harness STREQUAL "numeric_round_trip"
     OR harness STREQUAL "integer_round_trip"
     OR harness STREQUAL "packing_round_trip"
     OR harness STREQUAL "timeseries_round_trip"
     OR harness STREQUAL "bwt_round_trip")
    set(fuzz_max_len 4096)
  elseif(harness STREQUAL "arithmetic_payload_round_trip")
    set(fuzz_max_len 4097)
  endif()
  add_test(
    NAME fuzz.${harness}
    COMMAND
      ${target} "${CMAKE_CURRENT_BINARY_DIR}/corpus/${harness}" "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${harness}"
      -max_total_time=${dacoexec_FUZZ_SECONDS} -max_len=${fuzz_max_len} -timeout=5 -rss_limit_mb=512
      "-artifact_prefix=${CMAKE_CURRENT_BINARY_DIR}/artifacts/${harness}/" -print_final_stats=1)
  math(EXPR fuzz_timeout "${dacoexec_FUZZ_SECONDS} + 30")
  set_tests_properties(
    fuzz.${harness}
    PROPERTIES LABELS
               fuzz
               TIMEOUT
               ${fuzz_timeout})
endforeach()

add_executable(dacoexec_generate_corpus EXCLUDE_FROM_ALL generate_corpus.cpp)
dacoexec_configure_linker(dacoexec_generate_corpus)
target_link_libraries(dacoexec_generate_corpus PRIVATE dacoexec::dacoexec dacoexec_warnings)

# Replay committed seeds before the coverage-guided campaigns.
# Keep a writable first corpus so libFuzzer never writes to source fixtures.
function(
  dacoexec_add_corpus_replay
  codec
  harness
  max_len)
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/corpus/${codec}_replay")
  add_test(
    NAME fuzz.${codec}_corpus
    COMMAND dacoexec_fuzz_${harness} "${CMAKE_CURRENT_BINARY_DIR}/corpus/${codec}_replay"
            "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${harness}" -runs=0 -max_len=${max_len} -timeout=5 -rss_limit_mb=512)
  set_tests_properties(
    fuzz.${codec}_corpus
    PROPERTIES LABELS
               fuzz
               TIMEOUT
               30)
  set_tests_properties(fuzz.${harness} PROPERTIES DEPENDS fuzz.${codec}_corpus)
endfunction()

foreach(
  codec IN
  ITEMS arithmetic
        ans
        rle
        huffman
        lz77
        lzss
        adaptive_huffman
        lz4_frame
        snappy_frame
        lz4
        snappy
        lzf
        lz78
        lzw
        bwt_rle
        ppm
        ppm3
        context_range
        deflate_primitives
        inflate
        zlib
        gzip
        bzip2
        fse)
  dacoexec_add_corpus_replay(${codec} ${codec}_decoder 65536)
endforeach()
dacoexec_add_corpus_replay(frame_parser frame_parser 65536)
dacoexec_add_corpus_replay(huffman_round_trip round_trip 65536)
dacoexec_add_corpus_replay(cross_codec cross_codec_round_trip 4096)
dacoexec_add_corpus_replay(models models_round_trip 4096)
dacoexec_add_corpus_replay(mtf mtf_round_trip 4096)
dacoexec_add_corpus_replay(bwt bwt_round_trip 4096)
dacoexec_add_corpus_replay(bwt_inverse bwt_inverse 65536)
dacoexec_add_corpus_replay(deflate deflate_round_trip 4096)
dacoexec_add_corpus_replay(zlib_round_trip zlib_round_trip 4096)
dacoexec_add_corpus_replay(gzip_round_trip gzip_round_trip 4096)
dacoexec_add_corpus_replay(bzip2_round_trip bzip2_round_trip 4096)
dacoexec_add_corpus_replay(numeric numeric_round_trip 4096)
dacoexec_add_corpus_replay(numeric_layout numeric_layout 65536)
dacoexec_add_corpus_replay(integer integer_round_trip 4096)
dacoexec_add_corpus_replay(integer_decoder integer_decoder 65536)
dacoexec_add_corpus_replay(packing packing_round_trip 4096)
dacoexec_add_corpus_replay(packing_decoder packing_decoder 65536)
dacoexec_add_corpus_replay(timeseries timeseries_round_trip 4096)
dacoexec_add_corpus_replay(timeseries_decoder timeseries_decoder 65536)
dacoexec_add_corpus_replay(lzf_round_trip lzf_round_trip 4096)
dacoexec_add_corpus_replay(lz4_round_trip lz4_round_trip 4096)
dacoexec_add_corpus_replay(snappy_round_trip snappy_round_trip 4096)
dacoexec_add_corpus_replay(lz4_frame_round_trip lz4_frame_round_trip 4096)
dacoexec_add_corpus_replay(snappy_frame_round_trip snappy_frame_round_trip 4096)

# Replay both committed and newly discovered inputs against an independent decoder.
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
  add_executable(dacoexec_stream_reference stream_reference.cpp)
  dacoexec_configure_linker(dacoexec_stream_reference)
  target_link_libraries(dacoexec_stream_reference PRIVATE dacoexec::dacoexec dacoexec_warnings)
  foreach(codec IN ITEMS inflate zlib gzip)
    add_test(
      NAME fuzz.${codec}_reference
      COMMAND
        Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/stream_reference.py" $<TARGET_FILE:dacoexec_stream_reference>
        ${codec} "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${codec}_decoder"
        "${CMAKE_CURRENT_BINARY_DIR}/corpus/${codec}_decoder")
    set_tests_properties(
      fuzz.${codec}_reference
      PROPERTIES LABELS
                 fuzz
                 DEPENDS
                 fuzz.${codec}_decoder
                 TIMEOUT
                 120)
  endforeach()
  foreach(harness IN ITEMS huffman_decoder frame_parser)
    add_test(
      NAME fuzz.${harness}_reference
      COMMAND
        Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/huffman_reference.py"
        $<TARGET_FILE:dacoexec_stream_reference> ${harness} "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${harness}"
        "${CMAKE_CURRENT_BINARY_DIR}/corpus/${harness}")
    set_tests_properties(
      fuzz.${harness}_reference
      PROPERTIES LABELS
                 fuzz
                 DEPENDS
                 fuzz.${harness}
                 TIMEOUT
                 120)
  endforeach()
  add_executable(dacoexec_encoder_reference encoder_reference.cpp)
  dacoexec_configure_linker(dacoexec_encoder_reference)
  target_link_libraries(dacoexec_encoder_reference PRIVATE dacoexec::dacoexec dacoexec_warnings)
  function(dacoexec_add_fse_reference name harness driver)
    add_test(
      NAME fuzz.fse_${name}_reference
      COMMAND
        Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/fse_reference.py" $<TARGET_FILE:${driver}> ${harness}
        "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${harness}" "${CMAKE_CURRENT_BINARY_DIR}/corpus/${harness}")
    set_tests_properties(fuzz.fse_${name}_reference PROPERTIES LABELS fuzz DEPENDS fuzz.${harness} TIMEOUT 120)
  endfunction()
  dacoexec_add_fse_reference(decoder fse_decoder dacoexec_stream_reference)
  dacoexec_add_fse_reference(encoder cross_codec_round_trip dacoexec_encoder_reference)
  foreach(harness IN ITEMS round_trip cross_codec_round_trip)
    add_test(
      NAME fuzz.huffman_${harness}_reference
      COMMAND
        Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/../test/interop/dhf1.py"
        $<TARGET_FILE:dacoexec_encoder_reference> ${harness} "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${harness}"
        "${CMAKE_CURRENT_BINARY_DIR}/corpus/${harness}")
    set_tests_properties(
      fuzz.huffman_${harness}_reference
      PROPERTIES LABELS
                 fuzz
                 DEPENDS
                 fuzz.${harness}
                 TIMEOUT
                 120)
  endforeach()
  foreach(codec IN ITEMS deflate zlib gzip)
    add_test(
      NAME fuzz.${codec}_encoder_reference
      COMMAND
        Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/encoder_reference.py"
        $<TARGET_FILE:dacoexec_encoder_reference> ${codec} "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${codec}_round_trip"
        "${CMAKE_CURRENT_BINARY_DIR}/corpus/${codec}_round_trip")
    set_tests_properties(
      fuzz.${codec}_encoder_reference
      PROPERTIES LABELS
                 fuzz
                 DEPENDS
                 fuzz.${codec}_round_trip
                 TIMEOUT
                 120)
  endforeach()
endif()
