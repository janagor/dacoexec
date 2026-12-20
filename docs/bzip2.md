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
#include <sstream>
#include <string_view>

int main()
{
  constexpr std::string_view input = "banana bandana";
  auto wire = dacoexec::bzip2::compress(input, { .level_ = 1 });
  std::ostringstream plain;
  auto stats = dacoexec::bzip2::decompress_stream(
    wire, plain, { .max_output_bytes_ = input.size() });
  return plain.str() == input && stats.blocks_ == 1 ? 0 : 1;
}
```

`compress` and `decompress` return owned byte vectors. The stream
forms `compress_stream` and `decompress_stream` take a byte output
iterator, ostream or sink accepting a span of bytes. All four consume
single-pass byte ranges. The encoder writes one member, including for
empty input. The decoder requires at least one member and consumes the
entire range. The checked 64-bit counters `input_bytes_` and
`output_bytes_` include all wire overhead on the compressed side.
`blocks_` counts data blocks across members, excluding end records.

`stream_options::level_` defaults to 9. Use `compress --algorithm bzip2`
with optional `--level 1` through `--level 9`. The CLI rejects
`--block-size` and `--table-log`. Select `decompress --format bzip2`
explicitly. The default CLI detector only recognizes native archives.
`--max-output-size` and `decode_options::max_output_bytes_` limit the
total plaintext across all blocks and members, defaulting to UINT64_MAX.
Zero allows only empty output.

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
| `invalid_argument` | Compression level outside 1–9, checked before I/O |
| `invalid_archive` | Bad initial BZh signature or level |
| `truncated_input` | Short field, missing end record or incomplete next member |
| `unsupported_coder` | Randomized block |
| `invalid_payload` | Bad marker, row, bitmap, code, selector, run, nonzero padding or non-member suffix |
| `checksum_mismatch` | Bad block or combined CRC |
| `output_limit_exceeded` | Decoded run exceeds the remaining stream budget |
| `numeric_overflow` | Stream statistics overflow |
| `io_error` | Ostream write failure without a client exception |

The decoder requires nonempty listed bitmap groups, exactly the
selectors consumed through EOB, complete trees and zero end padding.
Some readers tolerate redundant selectors or ignore padding.

## Work and storage

Let B be the level times 100000, n the number of first-RLE bytes in
a block, p the corresponding plaintext size and w the wire size.
The cyclic prefix-doubling sort takes O(n log n) time. MTF has at
most 256 entries. With the alphabet and code width limits fixed, the
other encode work is O(p + n + w) and decoding is O(w + n + p).
No stream history or compressed candidate buffers persist across blocks.

The following sizes count live requested heap storage for common
64-bit release standard libraries, excluding allocator metadata, debug
iterators, caller storage and the source and destination. Vector forms
also retain their growing result. A streaming caller can avoid this.

* Encoding reserves B bytes for first RLE. During sorting the four
  32-bit index arrays add 12n + 4 max(n, 256) bytes. Later the BWT
  column and 16-bit symbols add n + 2(n + 1) bytes. Package merge
  uses at most 15 lists of fewer than 516 items each, plus leaves,
  temporary pairs and vector descriptors. Allow 192 KiB for this
  workspace with 16-byte items. The peak is the larger of the two
  phases, bounded by 17B plus 64 KiB for all levels.
* Decoding reserves B bytes for the BWT last column. Selectors occupy
  at most floor(B/50) + 1 bytes, and up to six decode tables hold
  258 symbols and three 21-entry interval arrays each. Inverse BWT
  adds 4n forward permutation bytes and n output bytes. At most 6B plus
  64 KiB is live. A five-byte first-RLE record can decode to 259
  bytes, including count values beyond the encoder's maximum.
  No buffer grows with that expansion.
* Stack storage is independent of the block size apart from the
  standard library sort on the bounded symbol alphabet. It includes
  fixed alphabet, frequency, code and MTF arrays, scalar bit cursors,
  the inverse BWT bucket array and a 4096-byte publication buffer in
  separate phases. The static CRC table occupies 1024 bytes.

The streaming memory test generates 45900000 equal bytes for one
full level-9 block, then validates every decoded byte with a counting
sink. To run live comparisons with both Python and the reference,
[build bzip2 1.0.8](../test/fixtures/bzip2/) and configure tests
and CLI with `-Ddacoexec_BZIP2_EXECUTABLE="$PWD/out/bzip2-1.0.8/bzip2"`.
Run `ctest -R '^interop[.]bzip2$' --no-tests=error` in the build tree.
