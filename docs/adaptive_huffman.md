# DAH1 adaptive Huffman archives

`dacoexec::adaptive_huffman` learns a byte code as it reads each frame.
The independent [DHF1](dhf1.md) format and its canonical code lengths
remain unchanged. Use `--algorithm adaptive-huffman` for CLI compression
and the default native detection for decompression.

```cpp
#include <algorithm>
#include <dacoexec/adaptive_huffman.hpp>
#include <span>
#include <string>

int main()
{
  namespace fgk = dacoexec::adaptive_huffman;
  std::string const input = "ABRACADABRA!ABRACADABRA!";
  auto const archive = fgk::compress(input, { .block_size_ = 12 });
  auto const output = fgk::decompress(archive, { .max_output_bytes_ = input.size() });
  return std::ranges::equal(output, std::as_bytes(std::span(input))) ? 0 : 1;
}
```

The [public header](../include/dacoexec/adaptive_huffman.hpp) also provides
`compress_stream` and `decompress_stream`. Supply a single-pass byte range
and a byte output iterator, ostream or sink accepting a span of const bytes.
Statistics count input bytes, output bytes and data frames. Wire counts
include all headers and END. The [native limits](archive-formats.md#validation-and-publication)
apply. The default block is 1 MiB. Block and frame limits accept 1 byte
through 16 MiB. The default frame limit is 16 MiB and the cumulative
output limit defaults to UINT64_MAX bytes.

## Wire layout

Use the [native envelope](archive-formats.md#envelope) with magic
`44 41 48 31` and four zero bytes. Frame lengths and plaintext IEEE CRC32
are little-endian. Each data frame starts fresh. Tag `00` copies N bytes.
Tag `01` stores the complete packed stream in P bytes, without a tree
header. The writer uses RAW whenever P is at least N. END (`ff` and
twelve zero bytes) must occur exactly at EOF.

1. Begin with a single not-yet-transmitted (NYT) leaf numbered 512
   with weight zero. Emit each byte's current root-to-leaf path, left
   zero and right one. For a new byte, use the NYT path followed by
   the eight bits of the byte. Pack every field most significant bit first.
2. On first occurrence, replace NYT number j with a branch at j. Its left
   child j−2 is the new zero-weight NYT. Its right child j−1 holds the
   byte. Assign the branch and right child weight one, then continue at
   the branch's parent. On later occurrences begin at the symbol leaf.
3. At each visited node choose the highest order number of the same
   weight. Unless that node is the current node or its parent, exchange
   the two subtrees, including their order positions. Increment the
   current node's weight and continue at its parent in the updated tree.
   Finish after incrementing the root. This is the FGK rule. The frame
   bound keeps weights within 32 bits without rescaling.
4. Decode exactly N symbols. Only zero to seven trailing zero bits may
   remain. For example, six ASCII A bytes start with `41`, then use five
   right edges and three padding zeros, giving `41 f8`.

The decoder rejects repeated NYT literals, NYT after all 256 symbols,
incomplete paths or literals in a complete body, and bad padding with
`invalid_payload`. A short body on the wire yields `truncated_archive`.
The [native error table](archive-formats.md#validation-and-publication)
covers header, size, limit, checksum and termination failures. Each frame
must pass length, padding and checksum verification before publication.
Earlier verified output may remain on a later error. Source and sink
exceptions propagate and a sink can retain a partial write.

## Cost

Let H be maximum path length, at most 256. Siblings have consecutive
order numbers and weights are nondecreasing. A binary search locates
the leader of a weight class in O(log 513) time. Subtree exchanges repair
only the immediate child or symbol indexes. Encoding and decoding take
O(N (H + 1) log 513 + P) time per frame, linear with this fixed alphabet.

For block limit B and input length N, the encoder requests B bytes for
staged input and N + 33 bytes for the candidate. It abandons the candidate
once N whole bytes have been written. One symbol can add at most 256 path
bits and eight literal bits before this check. RAW reuses the staged bytes.
Decoding needs P staged bytes and up to N bytes for verified plaintext.
No additional history or candidate buffers persist across frames.

Both directions keep 513 nodes, 256 symbol indexes and the NYT index on
the stack. Add fixed framing, iterator and bit I/O state, including
stream view allocations. The encoder also uses
256 booleans for path reversal. Budget actual vector capacities, allocator
overhead, caller input and sink storage separately. Returning a vector
also retains the entire result.

[Independent fixtures and update traces](../test/fixtures/adaptive_huffman/README.md)
exercise this exact profile.

## Decoder migration inventory

The `1a9b958` range and stream readers used a throwing native parser,
compressed-body staging, an MSB bit reader and a vector of verified output.
The [independent FGK trace and seven fixtures](../test/fixtures/adaptive_huffman/README.md)
cover new and known symbols, padding and repeated introductions. Reject an
incomplete path or literal, an exhausted NYT, a repeated literal, nonzero
padding or any trailing whole byte. A CRC failure withholds the entire frame.

Use the common incremental envelope and CRC driver with one caller-owned
plaintext frame of 1 through 16 MiB. Keep a fixed 513-node tree, 256 symbol
indexes, the NYT and current node, one unfinished literal and bit positions.
No compressed-body allocation or history across frames is needed. A single
packed byte requires at most eight path steps and eight updates. Each update
can visit at most 257 nodes in the fixed tree.
