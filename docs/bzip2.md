# bzip2 streams

The supported profile is the modern non-randomized BZh format. The
[reference vectors and traces](../test/fixtures/bzip2/) use Julian
Seward's bzip2 1.0.8. See `compress.c`, `decompress.c`, `bzlib.c` and
`crctable.c` from that release. DBR1 remains a separate native format.

## Wire layout

Read every field most significant bit first, including across bytes.
A stream has one or more byte-aligned members, each starting with
ASCII BZh and a digit 1–9. The digit times 100000 gives the maximum
byte count **after** the first run-length transform in each block.
Zero or more blocks follow without alignment.

| Bits | Field |
| --- | --- |
| 48 | Block marker 0x314159265359 |
| 32 | CRC of this block's original bytes |
| 1 | Randomized flag, required to be zero |
| 24 | Zero-based row of the original rotation |
| 16 | Presence bitmap for groups of 16 bytes, lowest group first |
| 16 per present group | In-use bitmap, lowest byte first |
| 3 | Number of Huffman tables, 2–6 |
| 15 | Selector count, one per started group of 50 coded symbols including EOB |
| Variable | Unary selectors, then each table's code lengths, then the coded symbols |

A first-stage run of 1–3 copies is literal. Four copies introduce an
additional unsigned count byte. The encoder splits runs at 255 original
bytes and keeps a run record together when moving to the next block.
Apply cyclic BWT to these bytes. Start move-to-front (MTF) with the
distinct transformed bytes in ascending order. Encode nonzero rank r as
r+1 and terminate with alphabet size + 1 (EOB). A run of front ranks
uses bijective binary digits, least significant first. RUNA (symbol 0)
adds one unit and RUNB (symbol 1) adds two, doubling the unit per digit.

Selectors are MTF ranks over initially ascending table numbers, coded
as rank ones then zero. Each table begins with a 5-bit length. Before
each symbol in numeric order, 10 increments the current length and 11
decrements it. Zero assigns the current length. Lengths stay in 1–20.
Use complete canonical prefix codes, shortest first and then ascending
symbol. Decode groups of 50 with the selected tables through EOB.

The 48-bit end marker 0x177245385090 replaces the next block marker.
A 32-bit combined CRC follows, then zero bits to a byte boundary.
The block CRC starts at all ones, feeds original bytes MSB first
with polynomial 0x04c11db7 (no reflection), and complements the result.
Start the combined CRC at zero per member. For each block, rotate it
left by one bit and XOR in that block CRC.

## Encoder choices

The writer builds a single frequency histogram including EOB, giving a
weight of one to absent symbols. It reuses the length-limited package
merge from DEFLATE with a 15-bit limit. Both transmitted Huffman tables
are identical and all selectors choose table zero. This avoids iterative
table selection but can cost more bits than adapting to local statistics.
The reader accepts differing tables, including lengths up to 20.

## C++ and CLI

```cpp
#include <dacoexec/bzip2.hpp>
#include <algorithm>
#include <span>
#include <string_view>
#include <vector>

int main()
{
  namespace bz = dacoexec::bzip2;
  constexpr std::string_view input = "banana bandana";
  auto remaining = std::as_bytes(std::span(input));
  auto source = [&](std::span<std::byte> page) -> dacoexec::read_result {
    auto part = remaining.first(std::min(page.size(), remaining.size()));
    std::ranges::copy(part, page.begin());
    remaining = remaining.subspan(part.size());
    return { .count_ = part.size(), .final_ = remaining.empty() };
  };
  std::vector<std::byte> wire;
  auto sink = [&](std::span<std::byte const> page) -> dacoexec::write_result {
    wire.insert(wire.end(), page.begin(), page.end());
    return { .accepted_ = page.size() };
  };
  auto const encoded = bz::encode(source, sink, { .level_ = 1 });
  if (!encoded.value_if() || encoded.value_if()->status_ != dacoexec::encode_status::complete) {
    return 1;
  }
  bz::limits const limits{ .max_output_bytes_ = input.size(), .max_level_ = 1 };
  std::vector<std::byte> scratch(bz::decoder::workspace_size(limits));
  std::vector<std::byte> plain(input.size());
  bz::decoder decoder;
  if (!decoder.reset(limits, scratch).has_value()) { return 1; }
  auto const done = decoder.step(wire, true, plain, 4096);
  return done.value_if() && *done.value_if() == dacoexec::step_status::done
         && decoder.progress().blocks_ == 1
         && std::ranges::equal(plain, std::as_bytes(std::span(input))) ? 0 : 1;
}
```

Include `<dacoexec/bzip2_decoder.hpp>` for exception-disabled decoding.
Use the [incremental protocol](strict-decoding.md), keeping caller scratch
alive until termination or reset. The decoder requires at least one member
and checks the entire input through EOF. Progress reports `input_bytes_`
including overhead, `decoded_bytes_`, `verified_bytes_`, `delivered_bytes_`,
`blocks_` and `members_`. Data blocks count once their CRC passes. A member
counts after the combined CRC and padding pass.

The [native encoder](encoding.md) writes one member, including for
empty input. `encode_options::level_` defaults to 9. The options
`max_input_bytes_` and `max_output_bytes_` cap plaintext and wire bytes
respectively and both default to UINT64_MAX. The writer keeps a pending
run across reads and flushes complete wire bytes at block boundaries.
A stop request observed between reads or blocks returns `cancelled`.
Discard the incomplete output. Use `compress --algorithm bzip2`
with optional `--level 1` through `--level 9`. The CLI rejects
`--block-size` and `--table-log`. Select `decompress --format bzip2`
explicitly. The default CLI detector only recognizes native archives.
`--max-output-size` and `limits::max_output_bytes_` limit the
total plaintext across all blocks and members, defaulting to UINT64_MAX.
Zero allows only empty output. The decoder accepts `limits::max_level_`
in the range 1 through 9. The default 9 accepts all level digits. The
workspace query returns zero for an invalid level and reset reports
`invalid_argument`.

Inverse BWT follows the stable first-to-last permutation forward
from the primary row, advancing before each output byte. It takes
exactly one step per last-column byte, including for periodic blocks
with shorter cycles. This matches the bzip2 reference even when a
malformed cycle does not divide the block length.

A block reaches the sink only after its full size and CRC pass. The
reader checks the remaining budget before processing each run, verifies
the CRC and then expands the same records again in small chunks.
A later failure, including a bad combined CRC, missing end marker,
padding or trailing junk, can leave all earlier verified bytes in the
sink. The CLI publishes its temporary file only after success. Client
exceptions propagate and sink writes are never retried.

| Error | Condition |
| --- | --- |
| `invalid_argument` | Level or configured ceiling outside 1–9, or a callback reports an impossible count |
| `invalid_archive` | Bad initial BZh signature or level |
| `capacity_exceeded` | Short workspace or legal member level above the configured ceiling |
| `truncated_input` | Short field, missing end record or incomplete next member |
| `unsupported_coder` | Randomized block |
| `invalid_payload` | Bad marker, row, bitmap, code, selector, run, nonzero padding or non-member suffix |
| `checksum_mismatch` | Bad block or combined CRC |
| `input_limit_exceeded` | Encoder input exceeds the plaintext cap |
| `output_limit_exceeded` | Encoder wire budget or decoder cumulative plaintext budget exceeded |
| `numeric_overflow` | Stream statistics overflow |
| `io_error` | Source or sink reports a failure or a write accepts only a prefix |

The decoder requires nonempty listed bitmap groups, exactly the
selectors consumed through EOB, complete trees and zero end padding.
Some readers tolerate redundant selectors or ignore padding.
The diagnostic identifies the offending field start in bits, or the
first missing bit at EOF. A malformed delta points to its change bit,
a bad tree to the start of its table and an unused or missing selector
to the selector count. A first-RLE error or run budget failure after
inverse BWT identifies the start of the coded symbol sequence. CRC
errors identify the corresponding checksum field.

One work unit handles a field of at most 48 bits, one Huffman code bit,
a fixed-alphabet table or state transition, a permutation or zero-run
slice of at most 4096 entries, or one run of at most 259 bytes. A
short output page can split even one run across calls.

## Work and storage

Let B be the level times 100000, n the number of first-RLE bytes in
a block, p the corresponding plaintext size and w the wire size.
The cyclic prefix-doubling sort takes O(n log n) time. MTF has at
most 256 entries. With the alphabet and code width limits fixed, the
other encode work is O(p + n + w) and decoding is O(w + n + p).
No stream history or compressed candidate buffers persist across blocks.

The following sizes count live requested heap storage for common
64-bit release standard libraries, excluding allocator metadata, debug
iterators, caller storage and the source and destination. A caller
collecting the result in a vector also needs space for that vector.

* Encoding reserves B bytes for first RLE. During sorting the four
  32-bit index arrays add 12n + 4 max(n, 256) bytes. Later the BWT
  column and 16-bit symbols add n + 2(n + 1) bytes. Package merge
  uses at most 15 lists of fewer than 516 items each, plus leaves,
  temporary pairs and vector descriptors. Allow 192 KiB for this
  workspace with 16-byte items. The peak is the larger of the two
  phases, bounded by 17B plus 64 KiB for all levels. The input and
  wire pages each take another 4096 bytes of automatic storage.
* Decoding uses `decoder::workspace_size(limits)` bytes of caller
  storage. For B equal to the configured level ceiling times 100000,
  reserve exactly 5B + floor(B/50) + 1 bytes. This covers the BWT column,
  a four-byte forward permutation per entry and selectors. The memory
  may be unaligned and needs no initialization. The decoder state also
  holds six fixed Huffman tables, a 256-entry bucket array and bounded
  field and run state. The static CRC table occupies 1024 bytes.
  Decoding performs no allocation. A first-RLE record of five bytes can
  yield 259 original bytes without needing an expanded block buffer.

The streaming memory test generates 45900000 equal bytes for one
full level-9 block, then validates every decoded byte with a counting
sink. To run live comparisons with both Python and the reference,
use bzip2 1.0.8 from the flake shell and configure tests and CLI with
`-Ddacoexec_BZIP2_EXECUTABLE="$(command -v bzip2)"`.
Run `ctest -R '^interop[.]bzip2$' --no-tests=error` in the build tree.
