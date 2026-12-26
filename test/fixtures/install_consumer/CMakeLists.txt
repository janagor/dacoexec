cmake_minimum_required(VERSION 3.29)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

project(dacoexec_install_consumer LANGUAGES CXX)

if(MSVC)
  add_compile_options(/Zc:__cplusplus)
endif()

find_package(dacoexec CONFIG REQUIRED)

# Imported interface targets wrap their usage requirements in $<BUILD_INTERFACE>,
# which here means "when a consumer compiles", not "this came from the build tree".
function(dacoexec_usage_include_paths raw_includes out_var)
  set(expanded "")
  foreach(entry IN LISTS raw_includes)
    if(entry MATCHES "^\\$<(BUILD|INSTALL)_INTERFACE:(.+)>$")
      list(APPEND expanded "${CMAKE_MATCH_2}")
    else()
      list(APPEND expanded "${entry}")
    endif()
  endforeach()
  set(${out_var}
      "${expanded}"
      PARENT_SCOPE)
endfunction()

get_target_property(dacoexec_includes dacoexec::dacoexec INTERFACE_INCLUDE_DIRECTORIES)
if(NOT dacoexec_includes)
  message(FATAL_ERROR "Installed dacoexec does not publish an include directory")
endif()
dacoexec_usage_include_paths("${dacoexec_includes}" dacoexec_usage_includes)

if(DACOEXEC_SOURCE_DIR)
  cmake_path(
    ABSOLUTE_PATH
    DACOEXEC_SOURCE_DIR
    NORMALIZE
    OUTPUT_VARIABLE
    dacoexec_source_root)
  set(dacoexec_source_include "${dacoexec_source_root}/include")
  foreach(include_dir IN LISTS dacoexec_usage_includes)
    cmake_path(
      ABSOLUTE_PATH
      include_dir
      NORMALIZE
      OUTPUT_VARIABLE
      include_norm)
    cmake_path(
      IS_PREFIX
      dacoexec_source_include
      "${include_norm}"
      NORMALIZE
      source_include_is_prefix)
    if(source_include_is_prefix OR include_norm STREQUAL dacoexec_source_include)
      message(FATAL_ERROR "Installed dacoexec still exposes a source-tree include: ${include_dir}")
    endif()
  endforeach()
endif()

if(DACOEXEC_INSTALL_PREFIX)
  cmake_path(
    ABSOLUTE_PATH
    DACOEXEC_INSTALL_PREFIX
    NORMALIZE
    OUTPUT_VARIABLE
    dacoexec_install_root)
  set(prefix_found FALSE)
  foreach(include_dir IN LISTS dacoexec_usage_includes)
    cmake_path(
      ABSOLUTE_PATH
      include_dir
      NORMALIZE
      OUTPUT_VARIABLE
      include_norm)
    cmake_path(
      IS_PREFIX
      dacoexec_install_root
      "${include_norm}"
      NORMALIZE
      install_prefix_is_prefix)
    if(install_prefix_is_prefix)
      set(prefix_found TRUE)
    endif()
  endforeach()
  if(NOT prefix_found)
    message(
      FATAL_ERROR "Installed include directories are not under ${DACOEXEC_INSTALL_PREFIX}: ${dacoexec_usage_includes}")
  endif()
endif()

get_target_property(dacoexec_type dacoexec::dacoexec TYPE)
if(NOT
   dacoexec_type
   STREQUAL
   "INTERFACE_LIBRARY")
  message(FATAL_ERROR "dacoexec::dacoexec is ${dacoexec_type}, expected INTERFACE_LIBRARY")
endif()

add_executable(
  consumer
  main.cpp
  error_header.cpp
  huffman_header.cpp
  ans_header.cpp
  arithmetic_header.cpp
  rle_header.cpp
  lz77_header.cpp
  lzss_header.cpp
  adaptive_huffman_header.cpp
  lz4_header.cpp
  snappy_header.cpp
  lzf_header.cpp
  lz78_header.cpp
  lzw_header.cpp
  bwt_rle_header.cpp
  ppm_header.cpp
  ppm3_header.cpp
  context_range_header.cpp
  fse_header.cpp
  deflate_header.cpp
  png_header.cpp
  tiff_header.cpp
  seven_zip_header.cpp
  tar_header.cpp
  zstd_header.cpp
  lzma_header.cpp
  lzma2_header.cpp
  brotli_header.cpp
  flac_header.cpp
  xz_header.cpp
  gif_header.cpp
  qoi_header.cpp
  zip_header.cpp
  zlib_header.cpp
  gzip_header.cpp
  bzip2_header.cpp
  mtf_header.cpp
  integer_header.cpp
  packing_header.cpp
  timeseries_header.cpp
  numeric_header.cpp
  bwt_header.cpp
  views_header.cpp
  bit_header.cpp)
target_link_libraries(consumer PRIVATE dacoexec::dacoexec)

enable_testing()
add_test(NAME consumer.runs COMMAND consumer)

# Imported targets supply only installed include directories. No PCH or unity
# compilation can hide missing dependencies in these single-header units.
set(standalone_header_sources "")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/dacoexec_hpp.cpp"
  CONTENT "#include <dacoexec/dacoexec.hpp>\n")
list(APPEND standalone_header_sources "${CMAKE_CURRENT_BINARY_DIR}/dacoexec_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/huffman_hpp.cpp"
  CONTENT "#include <dacoexec/huffman.hpp>\n")
list(APPEND standalone_header_sources "${CMAKE_CURRENT_BINARY_DIR}/huffman_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ans_hpp.cpp"
  CONTENT "#include <dacoexec/ans.hpp>\n")
list(APPEND standalone_header_sources "${CMAKE_CURRENT_BINARY_DIR}/ans_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/views_hpp.cpp"
  CONTENT "#include <dacoexec/views.hpp>\n")
list(APPEND standalone_header_sources "${CMAKE_CURRENT_BINARY_DIR}/views_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/bit_hpp.cpp"
  CONTENT "#include <dacoexec/bit.hpp>\n")
list(APPEND standalone_header_sources "${CMAKE_CURRENT_BINARY_DIR}/bit_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/error_hpp.cpp"
  CONTENT "#include <dacoexec/error.hpp>\n")
list(APPEND standalone_header_sources "${CMAKE_CURRENT_BINARY_DIR}/error_hpp.cpp")
add_library(installed_public_headers OBJECT ${standalone_header_sources})
target_link_libraries(installed_public_headers PRIVATE dacoexec::dacoexec)
set_target_properties(installed_public_headers PROPERTIES UNITY_BUILD OFF DISABLE_PRECOMPILE_HEADERS ON)

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arithmetic_hpp.cpp"
  CONTENT "#include <dacoexec/arithmetic.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/arithmetic_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/rle_hpp.cpp"
  CONTENT "#include <dacoexec/rle.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/rle_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lz77_hpp.cpp"
  CONTENT "#include <dacoexec/lz77.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/lz77_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lzss_hpp.cpp"
  CONTENT "#include <dacoexec/lzss.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/lzss_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/adaptive_huffman_hpp.cpp"
  CONTENT "#include <dacoexec/adaptive_huffman.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/adaptive_huffman_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lzf_hpp.cpp"
  CONTENT "#include <dacoexec/lzf.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/lzf_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lz78_hpp.cpp"
  CONTENT "#include <dacoexec/lz78.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/lz78_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lzw_hpp.cpp"
  CONTENT "#include <dacoexec/lzw.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/lzw_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/bwt_rle_hpp.cpp"
  CONTENT "#include <dacoexec/bwt_rle.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/bwt_rle_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ppm_hpp.cpp"
  CONTENT "#include <dacoexec/ppm.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ppm_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ppm3_hpp.cpp"
  CONTENT "#include <dacoexec/ppm3.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ppm3_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/context_range_hpp.cpp"
  CONTENT "#include <dacoexec/context_range.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/context_range_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fse_hpp.cpp"
  CONTENT "#include <dacoexec/fse.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/fse_hpp.cpp")
file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/deflate_hpp.cpp"
  CONTENT "#include <dacoexec/deflate.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deflate_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mtf_hpp.cpp"
  CONTENT "#include <dacoexec/mtf.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/mtf_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/bwt_hpp.cpp"
  CONTENT "#include <dacoexec/bwt.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/bwt_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/timeseries_hpp.cpp"
  CONTENT "#include <dacoexec/timeseries.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/timeseries_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/packing_hpp.cpp"
  CONTENT "#include <dacoexec/packing.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/packing_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/numeric_hpp.cpp"
  CONTENT "#include <dacoexec/numeric.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/numeric_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/integer_hpp.cpp"
  CONTENT "#include <dacoexec/integer.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/integer_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/zlib_hpp.cpp"
  CONTENT "#include <dacoexec/zlib.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/zlib_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/bzip2_hpp.cpp"
  CONTENT "#include <dacoexec/bzip2.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/bzip2_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/gzip_hpp.cpp"
  CONTENT "#include <dacoexec/gzip.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/gzip_hpp.cpp")

file(
  GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/snappy_hpp.cpp"
  CONTENT "#include <dacoexec/snappy.hpp>\n")
target_sources(installed_public_headers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/snappy_hpp.cpp")

foreach(
  header IN
  ITEMS errc
        archive
        zip
        zip_decoder
        image
        png
        tiff
        seven_zip
        png_decoder
        tiff_decoder
        seven_zip_decoder
        tar
        zstd
        lzma
        lzma2
        brotli
        flac
        xz
        gif
        qoi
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
        result
        decoder
        trace
        encoder
        rle_decoder
        huffman_decoder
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
  set(probe "${CMAKE_CURRENT_BINARY_DIR}/${header}_hpp.cpp")
  file(
    GENERATE
    OUTPUT "${probe}"
    CONTENT "#include <dacoexec/${header}.hpp>\n")
  target_sources(installed_public_headers PRIVATE "${probe}")
endforeach()

# Both ordinary and exception-disabled consumers link only the relocated package.
add_subdirectory("../../cmake/strict" strict)
