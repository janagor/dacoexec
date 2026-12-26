cmake_minimum_required(VERSION 3.29)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  project(strict_consumer LANGUAGES CXX)
  find_package(dacoexec CONFIG REQUIRED)
  enable_testing()
endif()

set(strict_sources main.cpp)
foreach(
  header IN
  ITEMS errc
        archive
        zip_decoder
        image
        png_decoder
        tiff_decoder
        seven_zip_decoder
        tar_decoder
        zstd_decoder
        lzma_decoder
        lzma2_decoder
        brotli_decoder
        flac_decoder
        pcm
        xz_decoder
        gif_decoder
        qoi_decoder
        bwt
        mtf
        numeric
        packing
        timeseries
        integer
        bit
        result
        decoder
        trace
        rle_decoder
        huffman_decoder
        bzip2_decoder
        lz4_decoder
        snappy_decoder
        lzf_decoder
        ans_decoder
        arithmetic_decoder
        fse_decoder
        ppm3_decoder
        ppm_decoder
        context_range_decoder
        bwt_rle_decoder
        lzw_decoder
        lz78_decoder
        lzss_decoder
        lz77_decoder
        adaptive_huffman_decoder
        deflate_decoder
        zlib_decoder
        gzip_decoder)
  set(probe "${CMAKE_CURRENT_BINARY_DIR}/${header}.cpp")
  file(
    GENERATE
    OUTPUT "${probe}"
    CONTENT "#include <dacoexec/${header}.hpp>\n")
  list(APPEND strict_sources "${probe}")
endforeach()

function(add_decoder_consumer name)
  add_executable(${name} ${strict_sources})
  target_link_libraries(${name} PRIVATE dacoexec::dacoexec)
  set_target_properties(
    ${name}
    PROPERTIES CXX_STANDARD 20
               CXX_STANDARD_REQUIRED ON
               CXX_EXTENSIONS OFF
               UNITY_BUILD OFF
               DISABLE_PRECOMPILE_HEADERS ON)
  add_test(NAME ${name} COMMAND ${name})
  foreach(
    codec IN
    ITEMS rle
          zip
          png
          tiff
          seven_zip
          tar
          zstd
          lzma
          lzma2
          brotli
          flac
          xz
          gif
          qoi
          huffman
          packing
          timeseries
          integer
          bwt_inverse
          numeric_layout
          bzip2
          lz4
          lz4_frame
          snappy
          snappy_frame
          lzf
          ans
          arithmetic
          fse
          ppm3
          ppm
          context_range
          bwt_rle
          lzw
          lz78
          lzss
          lz77
          adaptive_huffman
          frame_parser
          inflate
          zlib
          gzip)
    set(directory "${codec}_decoder")
    if(codec STREQUAL "frame_parser" OR codec STREQUAL "bwt_inverse" OR codec STREQUAL "numeric_layout")
      set(directory "${codec}")
    endif()
    file(
      GLOB
      corpus
      CONFIGURE_DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/../../../fuzz_test/corpus/${directory}/*")
    if(corpus AND NOT CMAKE_CROSSCOMPILING)
      add_test(NAME ${name}.${codec}_corpus COMMAND ${name} ${codec} ${corpus})
    endif()
  endforeach()
endfunction()

add_decoder_consumer(decoder_consumer)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
  add_decoder_consumer(strict_decoder_consumer)
  target_compile_options(strict_decoder_consumer PRIVATE -fno-exceptions)
  target_link_options(strict_decoder_consumer PRIVATE -fno-exceptions)
  target_compile_definitions(strict_decoder_consumer PRIVATE DACOEXEC_TEST_NO_EXCEPTIONS)

  try_compile(
    throw_compiled SOURCE_FROM_CONTENT
    throwing.cpp "inline void invalid() { throw 1; } int main() { return 0; }"
    COMPILE_DEFINITIONS
      -fno-exceptions
      CXX_STANDARD
      20
      CXX_EXTENSIONS
      OFF)
  if(throw_compiled)
    message(FATAL_ERROR "Exception-disabled probe accepted a throwing definition")
  endif()
endif()
