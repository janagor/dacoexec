# Incremental decoding

## Reference baseline

The starting point is dacoexec 0.0.2 at
`28354494da5fd530e665fd7bfad86cd2499c1e34`. The reference run used
Linux x86-64, the Clang shell from the locked Nix flake (Clang 22.1.5,
CMake 4.1.2 and Ninja 1.13.2), C++20 with extensions disabled. The
ordinary installed consumer passed after copying the installation to a
different prefix. Reproduce in `nix develop .#clang` with these commands.

```sh
cmake -S . -B out/core -G Ninja -Ddacoexec_BUILD_TESTS=OFF -Ddacoexec_INSTALL=ON
cmake -DSOURCE_DIR="$PWD" -DBUILD_DIR="$PWD/out/core" -DGENERATOR=Ninja \
  -P test/cmake/run_install_consumer.cmake
```

This checks the header-only core with CLI, execution, fuzzing and
benchmarks disabled. Native regressions use the `unixlike-clang-debug`
and `unixlike-gcc-debug` presets with tests, installation and CLI enabled
and the matching `test-` presets. Keep `unixlike-clang-fuzz` separate.
Use cached copies of the dependencies pinned in Dependencies.cmake for
offline builds. None is needed by a core-only consumer.

### Provenance

The tracked history lists Jan Aleksander Górski, Jan Górski and Template
Janitor. Authorship alone does not establish ownership or permissions.
There is no tracked project license at the reference revision. Confirm
terms for the library and fixtures with the owner before redistribution.

The [DRL1 vectors](../test/fixtures/rle/README.md) were hand-packed with
Python. Raw DEFLATE examples are hand-packed in the inflate tests.
The [zlib](../test/fixtures/zlib/README.md) and
[gzip](../test/fixtures/gzip/README.md) vectors were generated with
CPython 3.13.13 (PSF license) and zlib 1.3.2 (zlib license). The linked
records include generation instructions. These tool licenses do not
establish redistribution terms for the repository or its test data.

## Wire contract

The reference vectors use half-open byte ranges relative to each stream.
The exact output limit below admits the complete plaintext. Completion
always requires EOF. The raw payload in both Wikipedia files is identical.

| Fixture | Plaintext | Payload | Exact limit | Integrity and completion |
| --- | --- | --- | ---: | --- |
| rle/repeat.drl | AAAA | [21,23) | 4 | frame CRC at [17,21), END at [23,36) |
| raw 72 04 0c 08 00 | AAAA | [0,5) | 4 | structural only, final EOB ends at bit 40 |
| zlib/wikipedia.z | Wikipedia | [2,13) | 9 | Adler-32 at [13,17), provisional until EOF |
| gzip/wikipedia.gz | Wikipedia | [10,21) | 9 | member CRC and ISIZE at [21,29), more members allowed |

The new diagnostic policy distinguishes checksum mismatch after
provisional output, malformed framing (including unexpected suffixes),
truncated input and a configured output limit. A second invalid gzip
member cannot revoke verification of the first. A DRL1 header that
declares four bytes with a cap of three fails at byte 21 before any body
read, even if the body is missing. No part of a failing frame is delivered.

## Throughput baseline

Use the Clang shell without sanitizers. The standalone benchmark prepares
one MiB of 32-byte runs, cycling through values 0–250. It checks full
plaintext on success and requires failure after deleting the last wire
byte. Report the median of five batches of 32 decodes in plaintext MiB/s,
including attempted plaintext for rejected input. Count C++ allocation
attempts only inside the decode loop, excluding the host buffers.

```sh
clang++ -std=c++20 -O3 -DNDEBUG -Iinclude benchmarks/decode_baseline.cpp \
  test/support/peak_allocations.cpp -o out/decode-baseline
out/decode-baseline
```

| Codec | Valid MiB/s | Attempts | Truncated MiB/s | Attempts |
| --- | ---: | ---: | ---: | ---: |
| DRL1 | 324 | 3 | 320 | 8 |
| Raw DEFLATE | 457 | 0 | 470 | 4 |
| zlib | 168 | 0 | 183 | 4 |
| gzip | 125 | 0 | 181 | 4 |

The host was also compiling tests. Rerun both binaries on an idle host
before attributing any difference to implementation changes.

## Failure categories

Include `<dacoexec/errc.hpp>` for numeric codes. Invalid archive, frame
or payload describes malformed input. Truncation distinguishes a missing
required archive field from a missing field in an external stream.
Checksum mismatch reports failed integrity. Invalid argument or state
reports caller misuse. Insufficient workspace is `capacity_exceeded`,
a configured output policy is `output_limit_exceeded` and an
unrepresentable count is `numeric_overflow`. Host reporting remains in
`<dacoexec/error.hpp>`.

### Results

`<dacoexec/result.hpp>` provides `result<T>::success(value)` and
`result<T>::fail(failure)`. Use `has_value()` to distinguish success.
`value_if()` and `error_if()` point into the result and return null for
the inactive alternative. Do not retain them across replacement or
destruction. `result<void>::success()` carries no value and has no
`value_if()`. The `result_value` constraint admits small trivial values
up to 64 bytes with nonthrowing copy, move and destruction. A failure
requires a code and a field. If `has_offset_` is true, `bit_offset_`
denotes the offending field start or the first missing bit measured
from the beginning of the supplied stream. Zero is a valid location.

## Strict headers and capability checks

Include the selected header directly for a dependency-free C++20 decoder.
The shared headers are `<dacoexec/errc.hpp>`, `<dacoexec/result.hpp>` and
`<dacoexec/decoder.hpp>`. All supported decoders expose `reset`, `step`,
`progress` and `cancel`. The table uses namespaces within `dacoexec`.

| Header | Capability | Output verification |
| --- | --- | --- |
| [`<dacoexec/rle_decoder.hpp>`](rle.md) | `rle::decoder_revision == 1` | Each frame before delivery |
| [`<dacoexec/deflate_decoder.hpp>`](deflate.md) | `deflate::decoder_revision == 1` | No integrity check |
| [`<dacoexec/zlib_decoder.hpp>`](zlib.md) | `zlib::decoder_revision == 1` | One stream at EOF |
| [`<dacoexec/gzip_decoder.hpp>`](gzip.md) | `gzip::decoder_revision == 1` | Each member after CRC32 and ISIZE |

A package reporting version 0.0.2 can predate these declarations. Require
the selected revision and compile real calls with the same options as the
consumer. The [consumer probe](../test/cmake/strict/main.cpp) exercises
each decoder against both installed and embedded targets. The installation
test also stages an outdated revision under the same package version and
requires the matching assertion to fail.

## DRL1 capability revision 1

Use the [DRL1 step loop](rle.md) with caller-owned scratch. The shared
protocol and DRL1 decoder headers are tested in C++20 with exceptions
disabled. The ordinary umbrella and encoding headers still require
exceptions. Test a clean installation with both consumer variants.

```sh
cmake --install out/core --prefix "$PWD/out/prefix"
cmake -G Ninja -S test/cmake/strict -B out/probe -DCMAKE_PREFIX_PATH="$PWD/out/prefix"
cmake --build out/probe
ctest --test-dir out/probe --output-on-failure --no-tests=error
```

On Linux x86-64 with the baseline Clang shell, `failure` occupies 16 bytes.
Both `result<void>` and `result<step_status>` occupy 24 bytes and are
trivially copyable. The decoder occupies 248 bytes with alignment 8.
These are measurements, not ABI guarantees. Its reset, step, cancellation
and progress operations use fixed fields, spans, bounded copies and a
constant CRC table. They call no C allocator or host I/O. The
`streaming.memory` test also counts C++ allocation attempts across success,
failure and cancellation, and repeats two and twenty frames at the same
8192-byte workspace.

During an initial concurrent build, even the unchanged raw decoder lost
more than half its measured throughput. Repeating the release comparison
with both binaries pinned to CPU 5 gave 274 versus 269 MiB/s on valid
DRL1 and 272 versus 271 MiB/s after truncation. Both differences were
below 5%. The new decode loop made zero allocations for either workload.

## Local source mutations

Run `CXX=clang++ python3 test/mutation/run.py` from the Clang shell. This
host-only tool runs the exception-disabled probe against a clean copy of
the headers and each [single-site mutation](../test/mutation/manifest.json)
in a fresh temporary directory. The manifest names the exit code of the
specific [DRL1](../test/cmake/strict/rle_cases.hpp) or
[DEFLATE family](../test/cmake/strict/stream_cases.hpp) assertion that must
catch each defect. A crash or unrelated failure never counts as a kill. Both
campaigns must agree and the source and fixture hashes must stay unchanged.
