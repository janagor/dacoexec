# Design Choices

dacoexec is a header-only C++20 library. Its core target has no third-party
dependencies. A parent project can use the same public headers through
`add_subdirectory` or the installed CMake package.

## Build and testing

[CMakeLists.txt](CMakeLists.txt) selects C++20 by default and disables
language extensions for standalone builds. A subproject respects its
parent's language mode. The `dacoexec::dacoexec` target declares its
minimum C++ standard to consumers.

[ProjectOptions.cmake](ProjectOptions.cmake) keeps developer flags on
`dacoexec_options` and `dacoexec_warnings`. Standalone builds normally
enable tests, installation, warnings as errors and internal hardening.
Sanitizers, static analysis, link-time optimization, the CLI, benchmarks,
libFuzzer targets and the execution layer are opt-in. For example, use
`-Ddacoexec_ENABLE_CLANG_TIDY=ON` to enable clang-tidy.

[Dependencies.cmake](Dependencies.cmake) checks for dependency targets
before using CPM. The Catch2 suite covers runtime and compile-time behavior.
Separate consumers test the subproject and relocated package, including
the [strict profile](docs/codec-migration.md#strict-profile) with exceptions
disabled. Allocation-tracked streaming tests check that working memory
stays bounded as input length grows.

## Public API and implementation visibility

The supported API consists only of declarations documented in the public facade
headers. All other declarations, including implementation classes, concrete
archive representations, codec bases, helper algorithms, and internal execution
facilities, are unsupported implementation details. Internal headers are
installed only to satisfy compilation requirements of the header-only library.

CMake registers the four paths for each of the 34 paired codecs through
`DACOEXEC_CODECS` and `DACOEXEC_PUBLIC_HEADERS`. Each `<dacoexec/name.hpp>`
umbrella includes `<dacoexec/name/decoder.hpp>` and
`<dacoexec/name/encoder.hpp>`. Both headers work independently, even when
one format embeds another. For example, the PNG writer uses the zlib writer.
The former `<dacoexec/name_decoder.hpp>` path forwards to the decoder.
The [support matrix](docs/codec-migration.md) documents integrity checks and
operations tested with exceptions disabled. Concrete view, iterator and
sender types are unspecified.

### Incremental decoding

Use the codec's `decoder` from `<dacoexec/<name>/decoder.hpp>`. Supply
the limits and any required workspace at `reset`. Each `step` takes
input and output spans and a work quota. Use `progress()` to account for
bytes consumed, delivered and verified, including on failure. Only
`step_status::done` confirms complete decoding through EOF. LZ4 and
Snappy also expose `block_decoder` for raw blocks.

The fourteen native archives share header validation, work accounting
and publication in `detail/codec/`. The decoder reconstructs one frame
in caller storage and checks its CRC before publishing any of that frame.
Earlier verified output survives a later error. Other formats can deliver
bytes ahead of checksum verification. See the [decoder contract](docs/strict-decoding.md).

### Native encoding

Use `encode` from `<dacoexec/<name>/encoder.hpp>` with source and sink callbacks.
LZ4 and Snappy also provide `encode_block`. Inspect the
`result<encode_statistics>` and require `encode_status::complete` before
publishing output. Codec errors and declared I/O failures use checked
results. Allocation and host callbacks can throw. The [encoding guide](docs/encoding.md)
describes limits, callback lifetimes and partial writes.

### Ordered execution

The optional `dacoexec::execution` target adds `<dacoexec/execution.hpp>`
and stdexec. Huffman, arithmetic and ANS each expose `compress_parallel_on`
and `decompress_parallel_on`. These six lazy, single-use senders process
bounded batches and commit in input order. A decompression batch must
verify before its first write. Earlier writes remain visible on failure.

Success delivers the codec's `stream_statistics`. Codec failures use
`set_error(failure)`, host exceptions use `set_error(std::exception_ptr)`
and cancellation uses `set_stopped()`. Keep borrowed sources, sinks,
streams and scheduler contexts alive through terminal completion.
See [execution lifetimes](docs/execution-lifetimes.md).

### Utility operations and models

[Checked utilities](docs/checked-utilities.md) document span capacity,
overlap and error handling. Bit I/O classes live in `dacoexec` in
`bit.hpp`. ZigZag and bit unpacking views compose with ranges.

The codecs estimate their own models. Shared frequency counting and
normalization helpers live in `detail/model/`. Huffman builds code lengths
from a bounded histogram. ANS normalizes its counts to a power-of-two
total. Codec-specific validation and wire formats stay in each codec's
implementation directory.
