# DHF1 version 1

DHF1 is a sequential, independently decoded block archive. All integers are
unsigned little-endian. The magic includes the version; incompatible versions
must use another magic. There is no archive length, index, or frame count.

The archive begins with exactly eight bytes: `44 48 46 31 00 00 00 00`.
The first four bytes are ASCII `DHF1`; the next two are flags and the last two
are reserved. Flags and reserved fields must be zero.

Every frame starts with a 13-byte header:

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 1 | Kind: RAW = 0, HUFFMAN = 1, END = 255 |
| 1 | 4 | Uncompressed byte count |
| 5 | 4 | Payload byte count |
| 9 | 4 | IEEE CRC32 of uncompressed bytes |

RAW stores exactly payload-count original bytes after its header. Both sizes
must be equal and positive. HUFFMAN stores 256 code-length bytes in symbol
order followed by exactly payload-count compressed bytes. The length table
is excluded from payload count. Zero lengths denote absent symbols; nonzero
lengths are at most 32. Codes are canonical, with equal lengths ordered by
symbol. The singleton alphabet uses a one-bit zero code; other nonempty
alphabets must form a complete prefix code. Bits are emitted most significant
first. After the declared number of symbols, fewer than eight zero padding
bits may remain. Extra whole bytes and incomplete codewords are invalid.

Both data-frame sizes must be in [1, 16777216]. A decoder may enforce a lower
limit before allocating payload storage. Unknown kinds are invalid. END has
zero sizes and CRC, no payload and no length table. END is mandatory and no
bytes may follow it. Empty input encodes as the archive header followed by END.
Truncation at any point, including missing END, is an error.

CRC32 uses the reflected IEEE polynomial `0xEDB88320`, initial state
`0xFFFFFFFF` and final XOR `0xFFFFFFFF`. The check value for ASCII `123456789`
is `0xCBF43926`. CRC32 detects corruption; it is not authentication.

The default encoder block size is 1048576 bytes and its maximum is 16777216.
Huffman is selected only when payload count plus 256 is strictly less than
original count; otherwise RAW is selected. Identical input and block settings
produce identical output. Total archive and output sizes may exceed 4 GiB.

# Library usage

Use `<dacoexec/huffman/decoder.hpp>` and the
[shared incremental protocol](strict-decoding.md). The decoder borrows a
writable plaintext frame until reset or destruction. Set a frame limit in
1..16 MiB and supply at least that many bytes of scratch, separate from the
input and output spans. The default frame limit is 16 MiB. The cumulative
output limit may be zero for an empty archive.

```cpp
#include <dacoexec/huffman/decoder.hpp>
#include <array>
#include <span>

bool unpack(std::span<const std::byte> wire, std::span<std::byte> output) {
    std::array<std::byte, 4096> scratch{};
    dacoexec::huffman::decoder decoder;
    if (!decoder.reset({scratch.size(), output.size()}, scratch).has_value()) {
        return false;
    }
    auto status = decoder.step(wire, true, output, 1024);
    while (status.has_value() && *status.value_if() == dacoexec::step_status::yielded) {
        wire = wire.subspan(decoder.progress().consumed_);
        output = output.subspan(decoder.progress().written_);
        status = decoder.step(wire, true, output, 1024);
    }
    return status.has_value() && *status.value_if() == dacoexec::step_status::done;
}
```

A quota unit can check the fixed header, read up to 256 widths and construct
the codebook, traverse one packed byte (at most eight symbols), check up to
4096 plaintext bytes of CRC, or copy a bounded RAW or output slice. Follow
the [step loop](rle.md) for separate pages and cancellation. A bad codebook
reports `invalid_frame` at the table. Invalid data bits and nonzero low
padding bits report `invalid_payload`. The CRC must match before the decoder
delivers any byte of that frame. Earlier verified frames can remain visible.

On failure, `decoded_bytes_` includes every symbol reconstructed into scratch,
even when a later bit of the same byte is invalid. The byte counts include
the entire fetched byte. The logical cursor advances through the invalid
branch bit, while the diagnostic identifies that bit's starting position.
Padding is checked as one field through the end of the byte. Neither
verified nor delivered progress includes the rejected frame.

The parallel sender validates the same headers, limits and payloads, then
publishes a batch only after all of its frames verify. A compressed worker
checks the width table and rejects counts above eight symbols per payload
byte before allocating plaintext. A RAW worker verifies the acquired buffer
in place and transfers ownership on success. Codec failures use
`set_error(dacoexec::failure)` with absolute bit offsets when known. Host
failures use `std::exception_ptr` and cancellation uses stopped completion.

For encoding include `<dacoexec/huffman/encoder.hpp>` and call `huffman::encode`
with the [native callbacks](encoding.md). The default block is 1 MiB.
Use `encode_options` to configure the block size and total input and output
limits. The output budget includes all headers, metadata and END. Check
`encode_status::complete` before publishing. The encoder fills each block
across short reads. An empty non-final read, a short write or a callback
reporting failure ends the operation. Accepted bytes remain in the sink.

The optional encoding sender uses the same candidate builder and serializer.
It forwards typed codec failures, propagates host exceptions and drains
active workers before stopped completion. Input and sink access remain
serialized. A batch that fails in a worker publishes none of its frames.

# CLI

Build with `-Ddacoexec_BUILD_CLI=ON` to enable CLI11 2.6.1. Core-only consumers
do not resolve or link CLI11.

```
dacoexec compress --algorithm huffman --block-size 1048576 input.bin output.dhf
dacoexec decompress --max-output-size 1073741824 output.dhf restored.bin
```

Existing output requires `--force`; identical input/output files are rejected.
The CLI holds an exclusively created same-directory temporary file handle
through all writes, flushes and closes it successfully, then
publishes it. Failures remove temporary files. Without force, publication uses
an exclusive hard link to prevent replacing a concurrently created destination;
the filesystem must support hard links. Forced publication uses rename (MoveFileExW with replacement on Windows). This is not a crash-durability guarantee.
Errors go to stderr and return a nonzero status.

The destination directory must be trusted: other processes must not be able
to replace the temporary directory entry during processing or publication.
Writes retain the exclusive handle, but publication and cleanup use its
pathname. Hostile replacement of that entry may cause another file or symlink
to be published. The CLI does not provide protection against hostile directory
modification; the no-force destination-exists protection still applies.

# Validation

The regular Catch2 suite includes golden bytes, malformed archives, codec and
stream failure tests, plus deterministic destination-publication races. Each
public header also compiles in its own strict C++20 translation unit, without
unity builds or precompiled headers. `streaming.memory` measures retained ordinary and aligned heap allocation
for increasing input lengths in a separate process. Configure
`-Ddacoexec_TEST_LARGE_STREAMS=ON` to register `streaming.large`, which processes
4 GiB + 4096 bytes in both directions using generated sources and checking
sinks. It retains neither the source nor the archive and is excluded by default.

## Native migration inventory

At `389eafd`, the decode facade included whole vectors,
incremental range-to-sink calls and the archive decode view. They reached the
throwing frame parser in `detail/views/huffman_frame_parser.hpp`, canonical
length validation, trie construction and the lazy bit decoder under
`detail/huffman/`, then the verified frame and stream helpers. Parallel
decompression owned the frame bodies and verified one batch before writing
it in order. CLI, benchmark, fuzz, streaming, installed and optional
execution callers exercised these paths.

The [checked decoder](strict-decoding.md) uses the native 8-byte signature
and 13-byte header validators, DRL1's work and publication protocol and the
shared CRC check.
DHF1 adds 256 one-byte widths and a prefix tree with at most 511 nodes
(256 leaves and 255 internal nodes). Singleton zero needs only two nodes.
Reading a byte at a time through the tree needs at most one unfinished
path of depth 32. The decoder needs one caller-owned plaintext frame up
to 16 MiB and fixed state, with no compressed frame staging. The parallel
source can additionally own up to one encoded body per in-flight frame.
Each body is bounded by the configured frame limit plus the width table.

Invalid widths, oversubscribed or incomplete trees, an unused singleton
branch, incomplete symbols, extra bytes and nonzero low padding must fail
before CRC promotion. Reserve the declared plaintext budget before
reading the table. Preserve previous verified frames on later damage.
Use the [independently packed fixtures](../test/fixtures/dhf1.md) and
the decoder corpus, including 255- and 256-symbol and 32-bit tables, as
compatibility checks.

The [release comparison](../benchmarks/huffman_baseline.cpp) uses one
MiB each of 32-byte runs cycling through 0–250, a singleton and a full
byte alphabet. The original Clang 22.1.5 Linux x86-64 build decoded
6.57, 29.25 and 70.31 MiB/s respectively and allocated 4, 4 and 2 times
per successful decode. These initial measurements were taken under load.
Each rate is the median of five batches of five calls. The damaged case
removes the last END byte.

```sh
clang++ -std=c++20 -O3 -DNDEBUG -Iinclude benchmarks/huffman_baseline.cpp \
  test/support/peak_allocations.cpp -o out/dhf-baseline
out/dhf-baseline
```

## Decoder qualification

Clang 22.1.5 on Linux x86-64 measured 1,536 bytes for the decoder
object. A caller supplies the input and output pages plus one plaintext
frame. The allocation probe observed no allocator calls inside the decoder
for either successful or interrupted sessions. GCC 16.2.0 and Clang both
compiled the standalone header and consumer with exceptions disabled.
The [independent Python writer](../test/interop/dhf1.py) checks exact
archive bytes, RAW ties, mixed frames, legal long codes and padding.

The Clang ASan and UBSan campaigns used `dacoexec_FUZZ_SECONDS=900`
and a 64 KiB input bound. Each passed after 901 seconds. The exception-
disabled consumers also replayed the generated corpus on both compilers.

| Harness | Executions | Generated files replayed |
| --- | ---: | ---: |
| `huffman_decoder` | 6,432,792 | 237 |
| `frame_parser` | 1,628,976 | 218 |
| `rle_decoder` (shared framing) | 6,071,322 | 229 |

The [Python decoder reference](../fuzz_test/huffman_reference.py)
independently checked the same generated archives plus the committed
seeds. It matched both acceptance and the exact verified prefix after
rejection on all 250 decoder inputs (9 valid) and 232 parser inputs
(10 valid). The malformed inputs include oversized declarations,
damaged tables, truncation, nonzero padding and bad checksums.

## Encoder inventory at f8a56ad

The range encoder, archive encode view and compression sender shared a block
encoder that counted frequencies, built an ordered tree, assigned canonical
words, packed bits and chose RAW when the candidate could not save space.
Node exhaustion, weight overflow, invalid widths and missing codewords
reached the old codec exception path. The range and sender drivers also
validated block size, updated counters and serialized frame metadata.

The release comparison above measured 16.17, 17.38 and 73.82 MiB/s under
load for the three source patterns, with 12, 12 and 10 allocations per
archive. Encoded sizes were 1,046,246, 131,362 and 1,048,610 bytes.
Compression requires no preceding frame. The checked writer uses a source
block of B bytes, one reusable candidate of fewer than B bytes, 256
frequency counters, 511 tree nodes, a 256-entry heap, a bounded traversal
stack, one width table and 256 canonical words. B ranges from 1 to 16 MiB.
The writer follows the DRL1 source, sink, stop and completion contract.
The ordered sender reuses the candidate builder and serializer with
one owned input or result per slot and transient tree storage per worker.

## Native encoding qualification

The checked writer shares the source buffer across frames. A compressed
candidate needs strictly fewer than B − 256 payload bytes. The allocation
probe counts the reusable source and candidate storage, excluding the host's
input and output spans. The largest two individual encoder stack frames
in the Clang 22.1.5 Linux x86-64 release build were 28,760 bytes for
`packed_candidate::build` and 8,216 bytes for `length_builder::depths_from`.
These are per-function measurements from `-fstack-usage`. A caller must also
allow for the active call chain and its callbacks.

The 900-second ASan and UBSan campaigns each finished in 901 seconds.
Both harnesses compared full and fragmented source schedules including a
separate EOF. The [Python writer](../test/interop/dhf1.py) reproduced each
result byte for byte from the committed and generated inputs.

| Harness | Maximum input | Executions | Independent comparisons |
| --- | ---: | ---: | ---: |
| `round_trip` | 65,536 | 405,661 | 153 |
| `cross_codec_round_trip` | 4,096 | 5,600 | 681 |

Both mutation runs killed all 19 designated mutants, including the DHF1
incomplete tree, nonzero padding and RAW tie checks. GCC 16.2.0 and Clang
22.1.5 passed the relocated native examples. MSVC and Apple Clang remain
unverified. The native writer allocates and has no exception-disabled or
browser qualification.

### Matched release comparison

Five pairs of release runs used the original `f0c4a78` benchmark and the
checked APIs on CPU 5, alternating which binary ran first. Each number is
the median of the five batch medians in MiB/s. The benchmark excludes
caller-owned pages and scratch from the allocator counts. The three archive
sizes remained identical. No measured path crossed the 5% regression
threshold.

| Pattern | Operation | Original | Checked | Allocations before → after | Peak heap bytes before → after |
| --- | --- | ---: | ---: | ---: | ---: |
| 32-byte runs | Encode | 40.16 | 120.72 | 12 → 2 | 2,096,972 → 2,094,532 |
| | Decode | 24.82 | 48.71 | 4 → 0 | 2,098,060 → 0 |
| | Truncated | 23.93 | 47.40 | 9 → 0 | 2,098,060 → 0 |
| Singleton | Encode | 41.81 | 126.25 | 12 → 2 | 1,572,952 → 1,179,648 |
| | Decode | 72.73 | 169.40 | 4 → 0 | 1,183,176 → 0 |
| | Truncated | 70.11 | 168.71 | 9 → 0 | 1,183,176 → 0 |
| Full alphabet | Encode | 186.99 | 261.73 | 10 → 1 | 1,572,952 → 1,048,576 |
| | Decode | 173.60 | 297.45 | 2 → 0 | 1,048,960 → 0 |
| | Truncated | 170.76 | 300.17 | 7 → 0 | 1,048,960 → 0 |
