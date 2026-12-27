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
set(standalone_headers
    archive
    bit
    bwt
    dacoexec
    decoder
    encoder
    errc
    error
    image
    integer
    mtf
    numeric
    packing
    pcm
    result
    timeseries
    trace
    views)
foreach(
  codec IN
  ITEMS adaptive_huffman
        ans
        arithmetic
        brotli
        bwt_rle
        bzip2
        context_range
        deflate
        flac
        fse
        gif
        gzip
        huffman
        lz4
        lz77
        lz78
        lzf
        lzma
        lzma2
        lzss
        lzw
        png
        ppm
        ppm3
        qoi
        rle
        seven_zip
        snappy
        tar
        tiff
        xz
        zip
        zlib
        zstd)
  list(
    APPEND
    standalone_headers
    "${codec}"
    "${codec}/encoder"
    "${codec}_decoder")
endforeach()
# The strict consumer below compiles each canonical decoder on its own.
set(standalone_header_sources "")
foreach(header IN LISTS standalone_headers)
  set(probe "${CMAKE_CURRENT_BINARY_DIR}/headers/${header}.cpp")
  file(
    GENERATE
    OUTPUT "${probe}"
    CONTENT "#include <dacoexec/${header}.hpp>\n")
  list(APPEND standalone_header_sources "${probe}")
endforeach()
add_library(installed_public_headers OBJECT ${standalone_header_sources})
target_link_libraries(installed_public_headers PRIVATE dacoexec::dacoexec)
set_target_properties(installed_public_headers PROPERTIES UNITY_BUILD OFF DISABLE_PRECOMPILE_HEADERS ON)

# Both ordinary and exception-disabled consumers link only the relocated package.
add_subdirectory("../../cmake/strict" strict)
