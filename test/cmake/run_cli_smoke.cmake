if(NOT DEFINED CLI OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "CLI and WORK_DIR are required")
endif()
file(MAKE_DIRECTORY "${WORK_DIR}")
set(input "${WORK_DIR}/input.bin")
set(archive "${WORK_DIR}/output.dhf")
set(restored "${WORK_DIR}/restored.bin")
file(COPY_FILE "${FIXTURE_DIR}/cli-input.bin" "${input}")
file(REMOVE "${archive}" "${restored}")
function(run_success)
  execute_process(
    COMMAND "${CLI}" ${ARGN}
    RESULT_VARIABLE result
    ERROR_VARIABLE diagnostic)
  if(NOT
     result
     EQUAL
     0)
    message(FATAL_ERROR "CLI failed: ${diagnostic}")
  endif()
endfunction()
function(run_failure)
  execute_process(COMMAND "${CLI}" ${ARGN} RESULT_VARIABLE result)
  if(result EQUAL 0)
    message(FATAL_ERROR "CLI unexpectedly succeeded: ${ARGN}")
  endif()
endfunction()
function(run_failure_with_code expected_code)
  execute_process(
    COMMAND "${CLI}" ${ARGN}
    RESULT_VARIABLE result
    ERROR_VARIABLE diagnostic)
  if(result EQUAL 0
     OR NOT
        diagnostic
        MATCHES
        "\\[dacoexec:${expected_code}\\]")
    message(FATAL_ERROR "Expected CLI error code ${expected_code}: ${ARGN}\n${diagnostic}")
  endif()
endfunction()
run_success(
  compress
  --algorithm
  huffman
  "${input}"
  "${archive}")
run_success(decompress "${archive}" "${restored}")
file(SHA256 "${input}" expected)
file(SHA256 "${restored}" actual)
if(NOT
   expected
   STREQUAL
   actual)
  message(FATAL_ERROR "CLI round trip differs")
endif()
# errc::invalid_argument = 1: path-policy rejection happens before opening files.
run_failure_with_code(
  1
  compress
  --algorithm
  huffman
  "${input}"
  "${archive}")
run_failure_with_code(
  1
  compress
  --algorithm
  huffman
  --force
  "${input}"
  "${input}")
run_failure(
  decompress
  --force
  --max-output-size
  0
  "${archive}"
  "${restored}")
file(SHA256 "${restored}" preserved)
if(NOT
   expected
   STREQUAL
   preserved)
  message(FATAL_ERROR "Failed operation replaced existing output")
endif()
file(WRITE "${archive}" "corrupt")
run_failure(
  decompress
  --force
  "${archive}"
  "${restored}")
file(SHA256 "${restored}" preserved)
if(NOT
   expected
   STREQUAL
   preserved)
  message(FATAL_ERROR "Corrupt input replaced existing output")
endif()
run_success(
  compress
  --algorithm
  huffman
  --force
  "${input}"
  "${archive}")
run_success(
  decompress
  --force
  "${archive}"
  "${restored}")
run_failure(
  compress
  --algorithm
  unsupported
  "${input}"
  "${archive}")
file(GLOB leftovers "${WORK_DIR}/*.tmp.*")
if(leftovers)
  message(FATAL_ERROR "Temporary outputs leaked: ${leftovers}")
endif()

set(ans_archive "${WORK_DIR}/output.dan")
set(ans_restored "${WORK_DIR}/ans-restored.bin")
run_success(
  compress
  --algorithm
  rans
  --force
  "${input}"
  "${ans_archive}")
run_success(
  decompress
  --force
  "${ans_archive}"
  "${ans_restored}")
file(SHA256 "${input}" ans_expected)
file(SHA256 "${ans_restored}" ans_actual)
if(NOT
   ans_expected
   STREQUAL
   ans_actual)
  message(FATAL_ERROR "ANS CLI round trip differs")
endif()
run_failure(
  decompress
  --force
  --max-output-size
  0
  "${ans_archive}"
  "${ans_restored}")
file(SHA256 "${ans_restored}" ans_preserved)
if(NOT
   ans_expected
   STREQUAL
   ans_preserved)
  message(FATAL_ERROR "Failed ANS operation replaced existing output")
endif()

string(
  REPEAT
  "ABBAABAB"
  16
  rans4_input)
file(WRITE "${WORK_DIR}/rans4.bin" "${rans4_input}")
run_success(
  compress
  --algorithm
  rans4
  --force
  "${WORK_DIR}/rans4.bin"
  "${ans_archive}")
file(
  READ "${ans_archive}" rans4_tag
  OFFSET 8
  LIMIT 1
  HEX)
if(NOT
   rans4_tag
   STREQUAL
   "03")
  message(FATAL_ERROR "Expected a coded rANS4 frame")
endif()
run_success(
  decompress
  --force
  "${ans_archive}"
  "${ans_restored}")
file(READ "${ans_restored}" rans4_actual)
if(NOT
   rans4_actual
   STREQUAL
   rans4_input)
  message(FATAL_ERROR "rANS4 CLI round trip differs")
endif()
run_failure(
  decompress
  --force
  --max-output-size
  0
  "${ans_archive}"
  "${ans_restored}")
file(READ "${ans_restored}" rans4_preserved)
if(NOT
   rans4_preserved
   STREQUAL
   rans4_input)
  message(FATAL_ERROR "Failed rANS4 decode replaced existing output")
endif()

foreach(table_log 8 10 12)
  run_success(
    compress
    --algorithm
    tans
    --table-log
    ${table_log}
    --force
    "${input}"
    "${ans_archive}")
  run_success(
    decompress
    --force
    "${ans_archive}"
    "${ans_restored}")
  file(SHA256 "${ans_restored}" tans_actual)
  if(NOT
     ans_expected
     STREQUAL
     tans_actual)
    message(FATAL_ERROR "tANS CLI round trip differs at table log ${table_log}")
  endif()
endforeach()
run_failure(
  compress
  --algorithm
  tans
  --table-log
  7
  --force
  "${input}"
  "${ans_archive}")
run_failure(
  compress
  --algorithm
  tans
  --table-log
  13
  --force
  "${input}"
  "${ans_archive}")

foreach(
  other_algorithm
  rans
  rans4
  huffman
  arithmetic
  rle
  lz77
  lzss
  adaptive-huffman
  lz78
  lzw
  bwt-rle
  ppm
  range1
  range2
  ppm-c
  ppm-d
  fse)
  run_failure(
    compress
    --algorithm
    ${other_algorithm}
    --table-log
    10
    --force
    "${input}"
    "${ans_archive}")
endforeach()

set(arithmetic_archive "${WORK_DIR}/output.dac")
set(arithmetic_restored "${WORK_DIR}/arithmetic-restored.bin")
run_success(
  compress
  --algorithm
  arithmetic
  --block-size
  4096
  --force
  "${input}"
  "${arithmetic_archive}")
run_success(
  decompress
  --force
  "${arithmetic_archive}"
  "${arithmetic_restored}")
file(SHA256 "${arithmetic_restored}" arithmetic_actual)
if(NOT
   expected
   STREQUAL
   arithmetic_actual)
  message(FATAL_ERROR "Arithmetic CLI round trip differs")
endif()
run_failure(
  decompress
  --force
  --max-output-size
  0
  "${arithmetic_archive}"
  "${arithmetic_restored}")
file(SHA256 "${arithmetic_restored}" arithmetic_preserved)
if(NOT
   expected
   STREQUAL
   arithmetic_preserved)
  message(FATAL_ERROR "Failed arithmetic operation replaced existing output")
endif()
file(
  READ
  "${arithmetic_archive}"
  arithmetic_bytes
  HEX)
if(NOT
   arithmetic_bytes
   MATCHES
   "^44414331")
  message(FATAL_ERROR "Arithmetic CLI did not write DAC1")
endif()

# A compressed block followed by a RAW tail. Limit failure occurs after
# writing the first verified block to the temporary output.
function(
  check_native_archive
  algorithm
  block_size
  plain
  prefix)
  set(native_input "${WORK_DIR}/${algorithm}.bin")
  set(native_archive "${WORK_DIR}/${algorithm}.archive")
  set(native_restored "${WORK_DIR}/${algorithm}-restored.bin")
  file(WRITE "${native_input}" "${plain}")
  run_success(
    compress
    --algorithm
    ${algorithm}
    --block-size
    ${block_size}
    --force
    "${native_input}"
    "${native_archive}")
  file(
    READ
    "${native_archive}"
    native_bytes
    HEX)
  if(NOT
     native_bytes
     MATCHES
     "^${prefix}")
    message(FATAL_ERROR "${algorithm} CLI did not write the expected ${algorithm} frames")
  endif()
  run_success(
    decompress
    --force
    "${native_archive}"
    "${native_restored}")
  file(READ "${native_restored}" native_plain)
  if(NOT
     native_plain
     STREQUAL
     "${plain}")
    message(FATAL_ERROR "${algorithm} CLI round trip differs")
  endif()
  file(WRITE "${native_restored}" "preserve this file")
  run_failure_with_code(
    8
    decompress
    --force
    --max-output-size
    ${block_size}
    "${native_archive}"
    "${native_restored}")
  file(APPEND "${native_archive}" "trailing")
  run_failure_with_code(
    3
    decompress
    --force
    "${native_archive}"
    "${native_restored}")
  file(READ "${native_restored}" native_preserved)
  if(NOT
     native_preserved
     STREQUAL
     "preserve this file")
    message(FATAL_ERROR "Failed ${algorithm} operation replaced existing output")
  endif()
endfunction()

check_native_archive(
  rle
  4
  "AAAAZ"
  "44524c3100000000010400000002000000f1080d9b814100")
check_native_archive(
  lz77
  6
  "AAAAAAZ"
  "44373731000000000106000000050000007ede1caa024101000200")
check_native_archive(
  lzss
  6
  "AAAAAAZ"
  "44535331000000000106000000040000007ede1caa0141002000")
check_native_archive(
  adaptive-huffman
  6
  "AAAAAAZ"
  "44414831000000000106000000020000007ede1caa41f800")
check_native_archive(
  lz78
  18
  "AAAAAAAAAAAAAAAAAAZ"
  "443738310000000001120000001100000025bb9bbf000041010041020041030041040041030000")
check_native_archive(
  lzw
  6
  "AAAAAAZ"
  "444c5731000000000106000000050000007ede1caa041100101000")
check_native_archive(
  bwt-rle
  16
  "babababababababaZ"
  "444252310000000001100000000c0000006f19553708000000006284000062840000")
check_native_archive(
  ppm
  16
  "AAAAAAAAAAAAAAAAZ"
  "44505031000000000110000000060000000b5704bb0040ffffbf0000")
check_native_archive(
  range1
  32
  "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAZ"
  "44435231000000000120000000170000001e6f31ad00414140ffffc5ce2c96f26099ff4b7f73d6a9e17bff0000")
check_native_archive(
  range2
  32
  "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAZ"
  "44435231000000000220000000170000001e6f31ad00414140ffffffc5ce2c96f26099ff4b7f73d6a94d847c00")
check_native_archive(
  ppm-c
  32
  "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAZ"
  "44504331000000000120000000060000001e6f31ad0040ffffbf0000")
check_native_archive(
  ppm-d
  32
  "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAZ"
  "44504331000000000220000000060000001e6f31ad0040ffffbf0000")
check_native_archive(
  fse
  32
  "ABABABABABABABABABABABABABABABABZ"
  "4446453100000000012000000011000000bf13808115c0ffffffffff05f83f105555d505000400")

# Empty archives need no plaintext, even for codecs with large default workspaces.
foreach(fixture IN ITEMS bwt_rle/empty.dbr models/ppm3-empty.bin)
  run_success(
    decompress
    --force
    --max-output-size
    0
    "${FIXTURE_DIR}/${fixture}"
    "${restored}")
  file(SIZE "${restored}" empty_size)
  if(NOT
     empty_size
     EQUAL
     0)
    message(FATAL_ERROR "${fixture} produced unexpected plaintext")
  endif()
endforeach()

# These one-byte frames have six-byte payloads. An exact output cap must
# leave the configured frame limit intact.
foreach(fixture IN ITEMS bwt_rle/expanded.dbr ppm/expanded.dpp)
  run_success(
    decompress
    --force
    --max-output-size
    1
    "${FIXTURE_DIR}/${fixture}"
    "${restored}")
  file(READ "${restored}" expanded_plain)
  if(NOT
     expanded_plain
     STREQUAL
     "A")
    message(FATAL_ERROR "${fixture} produced incorrect plaintext")
  endif()
endforeach()

# Fixed Huffman literal A and end-of-block with nonzero unused bits.
set(raw "${WORK_DIR}/raw.deflate")
string(
  ASCII 115
        4
        252
        raw_data)
file(WRITE "${raw}" "${raw_data}")
run_failure(
  decompress
  --force
  "${raw}"
  "${restored}")
run_failure(
  decompress
  --format
  gzip
  --force
  "${raw}"
  "${restored}")
run_success(
  decompress
  --format
  deflate
  --max-output-size
  1
  --force
  "${raw}"
  "${restored}")
file(READ "${restored}" actual)
if(NOT
   actual
   STREQUAL
   "A")
  message(FATAL_ERROR "Explicit DEFLATE decoding failed")
endif()
file(WRITE "${restored}" "preserved")
run_failure_with_code(
  8
  decompress
  --format
  deflate
  --force
  --max-output-size
  0
  "${raw}"
  "${restored}")
file(APPEND "${raw}" "trailing")
run_failure_with_code(
  6
  decompress
  --format
  deflate
  --force
  "${raw}"
  "${restored}")
file(READ "${restored}" actual)
if(NOT
   actual
   STREQUAL
   "preserved")
  message(FATAL_ERROR "Failed DEFLATE decode replaced existing output")
endif()

# Raw encoding is opt-in. The fixed stream for one literal A ends with zero padding.
file(WRITE "${input}" "A")
run_success(
  compress
  --algorithm
  deflate
  --force
  "${input}"
  "${raw}")
file(
  READ
  "${raw}"
  actual
  HEX)
if(NOT
   actual
   STREQUAL
   "730400")
  message(FATAL_ERROR "Unexpected fixed DEFLATE stream")
endif()
foreach(size IN ITEMS 0 65536)
  run_failure(
    compress
    --algorithm
    deflate
    --block-size
    "${size}"
    --force
    "${input}"
    "${raw}")
  file(
    READ
    "${raw}"
    actual
    HEX)
  if(NOT
     actual
     STREQUAL
     "730400")
    message(FATAL_ERROR "Invalid DEFLATE block size replaced existing output")
  endif()
endforeach()

# Only an explicit wrapper reader accepts the corresponding stream.
function(check_wrapper selector expected)
  set(wrapped "${WORK_DIR}/wrapped.${selector}")
  run_success(
    compress
    --algorithm
    ${selector}
    --force
    "${input}"
    "${wrapped}")
  file(
    READ
    "${wrapped}"
    actual
    HEX)
  if(NOT
     actual
     STREQUAL
     "${expected}")
    message(FATAL_ERROR "Unexpected ${selector} stream")
  endif()
  run_success(
    decompress
    --format
    ${selector}
    --max-output-size
    1
    --force
    "${wrapped}"
    "${restored}")
  file(READ "${restored}" actual)
  if(NOT
     actual
     STREQUAL
     "A")
    message(FATAL_ERROR "Explicit ${selector} decoding failed")
  endif()
  set(invalid_size 65536)
  if(selector STREQUAL "lz4")
    set(invalid_size 65535)
  elseif(selector STREQUAL "snappy")
    set(invalid_size 65537)
  endif()
  foreach(size IN ITEMS 0 ${invalid_size})
    run_failure(
      compress
      --algorithm
      ${selector}
      --block-size
      "${size}"
      --force
      "${input}"
      "${wrapped}")
  endforeach()
  run_failure_with_code(
    1
    compress
    --algorithm
    ${selector}
    --table-log
    9
    --force
    "${input}"
    "${wrapped}")
  file(
    READ
    "${wrapped}"
    actual
    HEX)
  if(NOT
     actual
     STREQUAL
     "${expected}")
    message(FATAL_ERROR "Invalid options replaced existing ${selector} stream")
  endif()
  file(WRITE "${restored}" "preserved")
  run_failure(
    decompress
    --force
    "${wrapped}"
    "${restored}")
  run_failure_with_code(
    8
    decompress
    --format
    ${selector}
    --max-output-size
    0
    --force
    "${wrapped}"
    "${restored}")
  if(selector STREQUAL "snappy")
    set(suffix_code 11)
  else()
    set(suffix_code 6)
  endif()
  file(APPEND "${wrapped}" "suffix")
  run_failure_with_code(
    ${suffix_code}
    decompress
    --format
    ${selector}
    --force
    "${wrapped}"
    "${restored}")
  file(READ "${restored}" actual)
  if(NOT
     actual
     STREQUAL
     "preserved")
    message(FATAL_ERROR "Failed ${selector} decode replaced existing output")
  endif()

endfunction()
check_wrapper(zlib "789c73040000420042")
check_wrapper(snappy "ff060000734e6150705901050000b3ad603e41")
check_wrapper(lz4 "04224d186440a70100008041000000004d9a6510")
check_wrapper(bzip2 "425a683931415926535981b02d8b00000004002000200021184682ee48a70a12103605b160")
foreach(level IN ITEMS 0 10)
  run_failure(
    compress
    --algorithm
    bzip2
    --level
    "${level}"
    --force
    "${input}"
    "${restored}")
endforeach()
run_failure_with_code(
  1
  compress
  --algorithm
  gzip
  --level
  1
  --force
  "${input}"
  "${restored}")
run_failure_with_code(
  1
  compress
  --algorithm
  bzip2
  --block-size
  1
  --force
  "${input}"
  "${restored}")
check_wrapper(gzip "1f8b08000000000000ff7304008b9ed9d301000000")

# Every selector must accept the requested algorithm and report a missing
# source as io_error. A rejected selector would fail during argument parsing.
foreach(
  selector
  huffman
  rans
  rans4
  tans
  arithmetic
  rle
  lz77
  lzss
  adaptive-huffman
  lz78
  lzw
  bwt-rle
  ppm
  range1
  range2
  ppm-c
  ppm-d
  fse
  deflate
  zlib
  gzip
  bzip2
  snappy
  lz4)
  run_failure_with_code(
    10
    compress
    --algorithm
    ${selector}
    --force
    "${WORK_DIR}/absent.bin"
    "${WORK_DIR}/unused-${selector}.archive")
endforeach()
