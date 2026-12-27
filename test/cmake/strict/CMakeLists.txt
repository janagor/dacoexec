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
        zip/decoder
        image
        png/decoder
        tiff/decoder
        seven_zip/decoder
        tar/decoder
        zstd/decoder
        lzma/decoder
        lzma2/decoder
        brotli/decoder
        flac/decoder
        pcm
        xz/decoder
        gif/decoder
        qoi/decoder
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
        rle/decoder
        huffman/decoder
        bzip2/decoder
        lz4/decoder
        snappy/decoder
        lzf/decoder
        ans/decoder
        arithmetic/decoder
        fse/decoder
        ppm3/decoder
        ppm/decoder
        context_range/decoder
        bwt_rle/decoder
        lzw/decoder
        lz78/decoder
        lzss/decoder
        lz77/decoder
        adaptive_huffman/decoder
        deflate/decoder
        zlib/decoder
        gzip/decoder)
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
    if(codec STREQUAL "frame_parser"
       OR codec STREQUAL "bwt_inverse"
       OR codec STREQUAL "numeric_layout")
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
