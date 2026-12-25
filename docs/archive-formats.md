# Archive formats

The first four ASCII bytes identify the format and version. An incompatible
wire change needs a new magic. Readers reject unknown magic values. Each
archive uses one magic, even when frames select different coders.

## Registry

| Magic | Status | C++ namespace under `dacoexec` | Compressed frame tags (hex) | CLI compression selector |
| --- | --- | --- | --- | --- |
| [DHF1](dhf1.md) | Shipped | `huffman` | `01` canonical Huffman | `huffman` |
| [DAH1](adaptive_huffman.md) | Shipped | `adaptive_huffman` | `01` adaptive Huffman (FGK) | `adaptive-huffman` |
| [DAN1](tans.md) | Shipped | `ans` | `01` rANS (default), `02` tANS, `03` [rANS4](rans4.md) | `rans`, `rans4`, `tans` |
| [DAC1](dac1.md) | Shipped | `arithmetic` | `01` static range (default), `02` adaptive range, `03` binary, `04` context binary | `arithmetic` (static range) |
| [DRL1](rle.md) | Shipped | `rle` | `01` run-length encoding | `rle` |
| [D771](lz77.md) | Shipped | `lz77` | `01` LZ77 | `lz77` |
| [DSS1](lzss.md) | Shipped | `lzss` | `01` LZSS | `lzss` |
| [D781](lz78.md) | Shipped | `lz78` | `01` LZ78 | `lz78` |
| [DLW1](lzw.md) | Shipped | `lzw` | `01` LZW | `lzw` |
| [DBR1](bwt_rle.md) | Shipped | `bwt_rle` | `01` BWT → MTF → RLE | `bwt-rle` |
| [DCR1](context_range.md) | Shipped | `context_range` | `01` order one (default), `02` order two | `range1`, `range2` |
| [DPC1](ppm3.md) | Shipped | `ppm3` | `01` PPM-C (default), `02` PPM-D | `ppm-c`, `ppm-d` |
| [DPP1](ppm.md) | Shipped | `ppm` | `01` PPM | `ppm` |
| [DFE1](fse.md) | Shipped | `fse` | `01` FSE | `fse` |

The [CLI examples](../README.md#cli) cover every compression selector.
[Raw DEFLATE](deflate.md) has no native magic. Use `--algorithm deflate`
to encode and `--format deflate` to decode. [zlib](zlib.md) uses RFC 1950
framing with Adler-32 and requires `--algorithm zlib` or `--format zlib`.
[gzip](gzip.md) uses RFC 1952 members with CRC32 and requires
`--algorithm gzip` or `--format gzip`. [LZ4 frames](lz4.md) use XXH32 checksums
and require `--algorithm lz4` or `--format lz4`. [Snappy streams](snappy.md)
use masked CRC32C per chunk and require `--algorithm snappy` or
`--format snappy`. Raw Snappy blocks are C++ only.
[bzip2](bzip2.md) uses BZh1–9 with both block and combined CRCs.
Select `--algorithm bzip2` or `--format bzip2`. These external streams omit the
native envelope below. [Raw LZF](lzf.md) uses externally sized blocks in C++ only. The standalone `mtf` and
`bwt` transforms expose C++ block operations without an archive envelope.
The [phase-two matrix](codec-matrix-v2.md) covers all selectors,
raw blocks and typed data. The [phase-one matrix](codec-matrix.md)
preserves the original measurements.

## Envelope

The archive starts with the magic followed by four zero bytes. Every frame
has a 13-byte header followed by its body. Integers are unsigned and
little-endian. Each codec defines bit order within its payload.

| Offset | Type | Field |
| --- | --- | --- |
| 0 | u8 | Tag, with `00` for RAW and `ff` for END |
| 1 | u32 | N, original byte count |
| 5 | u32 | P, payload byte count |
| 9 | u32 | IEEE CRC32 over the N original bytes |

CRC32 uses the reflected polynomial `0xedb88320`, initial value
`0xffffffff` and final XOR `0xffffffff`. The check value for ASCII
`123456789` is `0xcbf43926`.

END has zero N, P and CRC, no body and immediate EOF. An empty archive
contains only the archive header and END (21 bytes). RAW stores the
original bytes with P = N. Models, dictionaries and coding state reset
at every data frame.

**DHF1, DAN1 and DAC1** exclude metadata from P. Read this metadata between
the frame header and the P payload bytes.

| Compressed frame | Metadata bytes |
| --- | --- |
| DHF1 | 256 code lengths |
| DAN1 or DAC1 static range | 3 + 3 per present symbol, at most 771 bytes total |
| DAC1 binary | 4 frequency bytes |
| DAC1 adaptive range or context binary | 0 |

**DAH1, DRL1, D771, DSS1, D781, DLW1, DBR1, DPP1, DCR1, DPC1 and DFE1** count the entire body in P, including all codec
parameters. In all formats the encoder selects compression only if the
complete body is smaller than N. Ties use RAW. Decoders accept valid
compressed frames whose bodies equal or exceed N within the format and
configured limits.

## Validation and publication

- Validate options before reading or writing. The default block is 1 MiB.
  Both `block_size_` and `max_frame_size_` must be between 1 byte and
  16 MiB inclusive. The default frame limit is 16 MiB.
- For data frames require N and P individually in that same range and
  no larger than the configured frame limit. Validate sizes before staging
  a body. Bound metadata separately where it is excluded from P.
- `max_output_bytes_` defaults to `UINT64_MAX`. Zero permits only empty
  output. Check N against the remaining cumulative budget before decoding.
  Check additions, products and narrowing conversions. Bound each run,
  match or phrase by the remaining frame output before expansion.
- Require exactly N decoded bytes and exact payload consumption including
  the specified termination and padding. Verify the CRC before publishing
  any bytes of that frame. Earlier verified writes may survive a later
  failure. A failing sink can leave a partial write.
- Exhaust decode views to validate END and EOF. Successful stream statistics
  count input and output bytes, including all archive overhead on the wire
  side, and data frames only. Counters use checked 64-bit arithmetic.

The [DRL1](rle.md) and [DHF1](dhf1.md) decoders report failures and
progress through the step API. Both check each size and the remaining
output budget before reading body bytes.
Other native readers report [structured errors](../include/dacoexec/error.hpp)
through `dacoexec::exception`. Source, sink and allocation exceptions
propagate unchanged.

| Condition | `dacoexec::errc` |
| --- | --- |
| Invalid options, including zero block or frame size | `invalid_argument` |
| Unsupported coder selector | `unsupported_coder` |
| Bad magic, nonzero flags or reserved bytes, or data after END | `invalid_archive` |
| Short archive read, including missing or partial END | `truncated_archive` |
| Invalid frame header, including unknown tag, illegal size or nonzero END fields | `invalid_frame` |
| Malformed complete payload, including bad padding or termination | `invalid_payload` |
| Decoded bytes fail the CRC check | `checksum_mismatch` |
| Configured frame limit or cumulative output limit exceeded | `output_limit_exceeded` |
| Counter overflow | `numeric_overflow` |

## Sequential working memory

DRL1 and DHF1 decoding use one caller-owned plaintext buffer of the configured
frame limit plus fixed state. Both consume the body in fragments. For the other
readers and all encoders, budget **B + C + T + W** bytes to encode and
**P + N + W** to decode, plus fixed framing storage. B is the staged input
block limit, C the candidate payload buffer before RAW selection, T any
temporary payload buffer and W the workspace below. Include metadata in W
for codecs that exclude it from P. Use peak buffer capacities when budgeting allocations,
including overlapping allocations during vector growth. Logical payload
lengths alone exclude allocator overhead and unused capacity.

| Coder | C and T | Workspace W |
| --- | --- | --- |
| RLE | N + ceil(N / 128) bytes reserved, T = 0 | Constant packet counters and spans |
| LZSS | N + ceil(N / 8) bytes reserved, T = 0 | Up to 4096 predecessor positions and prefix nodes on encode, 4 KiB ring on decode |
| LZ77 | N + ceil(N / 8) bytes reserved, T = 0 | Up to 32768 predecessor positions and prefix nodes on encode, 32 KiB ring on decode |
| LZ78 | 3N bytes reserved, T = 0 | Up to 65535 prefix nodes, plus a bounded parent table on decode |
| LZW | ceil(3N / 2) bytes reserved, T = 0 | Up to 3840 prefix nodes on encode, 4096 parent entries on decode |
| [BWT-RLE](bwt_rle.md) | 4 + N + ceil(N / 128) bytes reserved, T = 0 | 12N + 4 × max(N, 256) bytes for sorting, 5N bytes on decode, plus fixed tables |
| [Context range](context_range.md) | Up to 2N + 5 bytes, T = 0 | At most 65793 rows of 256 u16 counters and a u32 total plus up to 66048 index pointers |
| [PPM3](ppm3.md) | Up to 10N + 5 bytes, T = 0 | DPP1 storage plus at most 16384 ordered map nodes with a triple key and row |
| [PPM](ppm.md) | At most 8N + 5 range bytes including flush, T = 0 | Up to 65793 rows of 256 u16 counters with totals and scan bounds, plus up to 66048 index pointers |
| [FSE](fse.md) | At most 417 + ceil((10N + 1) / 8) bytes, T = 0 | Fixed 1024 encoder states, up to 4096 decoder rows and one spread byte per row, plus bounded symbol tables |
| Huffman | Packed candidate only if it saves space, T = 0 | Histogram, tree, 256 lengths, canonical codes and a fixed prefix tree on decode |
| Adaptive Huffman | N + 33 bytes reserved, T = 0 | 513 nodes, 256 symbol indexes and a 256-edge encoder path |
| rANS | 4-byte state plus renormalization bytes, T = 0 | Byte histogram and normalized model, plus a byte per model slot on decode |
| [rANS4](rans4.md) | 16 bytes plus at most 2N renormalization bytes, T = 0 | Same model and lookup as scalar rANS, four states |
| tANS | 8-byte prefix plus packed bits, T = packed bits in reverse order | Model, 2 KiB transforms and 6 × 2^table_log bytes of transition tables |
| Static range | Range bytes including flush, T = 0 | Byte histogram and fixed frequency and cumulative tables |
| Adaptive range | Range bytes including flush, T = 0 | Two 256-entry tables and total |
| Binary | Packed arithmetic bits including termination, T = 0 | Two outcome counts and a fixed binary model |
| Context binary | Packed arithmetic bits including termination, T = 0 | 32 adaptive binary models and history |

The alphabets, table logs and coding precision are bounded. Candidate
storage grows at most linearly with B, even when a candidate loses to RAW.
Streaming memory is independent of total stream length. Exclude caller-owned
source and sink buffers. Vector APIs additionally retain the complete result.
Archive views can also retain the previous output buffer's capacity when
loading the next frame.

### Streaming regression ceilings

The [memory test](../test/streaming_memory_tests.cpp) feeds a single-pass
generator through 8 and 128 repetitions of the same 8 KiB block. LZ4 uses
64 KiB. BZh1 uses 100000 post-RLE bytes per repetition (100000 noise
bytes or 320000 bytes of alternating runs of length 16). The test uses
a low-alphabet pattern and deterministic SplitMix64 noise. A counting file
sink spools the wire bytes and a counting plaintext sink checks every
restored byte. Each direction must release all measured storage and its
longer run may never exceed the shorter run's peak.

These ceilings in KiB apply to live bytes requested through ordinary or
aligned C++ allocation on those fixtures. The budgets round up the frame
and workspace terms above for container capacity, map nodes, metadata and
debug bookkeeping. For example, sorting 8192 rotations takes up to 128 KiB
in addition to the staged 8 KiB. PPM can create at most 8192 order-two
rows, 256 order-one rows and their indices on this input size. The
[raw DEFLATE](deflate.md#memory) encoder can fill its 32 KiB history
even at this smaller block size. Its decoder keeps the window and pending
output in the object itself. The probe excludes stack storage, C library
file buffers, allocator overhead and caller storage. The ceilings apply only to this test configuration.

| Codec | Encode KiB | Decode KiB |
| --- | ---: | ---: |
| Huffman | 128 | 128 |
| Adaptive Huffman | 32 | 32 |
| rANS and rANS4 | 64 | 64 |
| tANS | 96 | 96 |
| All four arithmetic modes | 64 | 64 |
| RLE | 32 | 32 |
| LZSS | 448 | 32 |
| LZ77 | 896 | 32 |
| LZ78 | 896 | 320 |
| LZW | 448 | 64 |
| BWT-RLE | 160 | 64 |
| Range1 | 192 | 192 |
| Range2 | 5376 | 5376 |
| PPM-C and PPM-D | 10240 | 10240 |
| PPM | 5376 | 5376 |
| FSE | 64 | 96 |
| Raw DEFLATE / inflate | 4096 | 16 |
| zlib | 4096 | 16 |
| gzip | 4096 | 16 |
| Snappy streams | 52 | 16 |
| LZ4 frames (64 KiB blocks) | 645 | 128 |
| bzip2 level 1 | 1728 | 656 |

The [bzip2 level 9 check](bzip2.md#work-and-storage) uses a separate
full post-RLE block representing 45900000 plaintext bytes.

## Reproducing the baseline

After building with tests enabled, run the focused check from the repository root.

```sh
ctest --test-dir out/plan -R 'Legacy archives' --output-on-failure --no-tests=error
```

The [cross-codec tests](../test/cross_codec_archive_tests.cpp)
splice reviewed frames into mixed and multiframe archives and compare exact
bytes. The [shared checks](../test/archive_contract.hpp) exercise vectors,
streams and exhausted views. They flip a known second-frame CRC bit to check
that only the first frame is published, then separately remove the last END
byte from a valid archive to check truncation. Fixture notes cover
[DHF1](../test/fixtures/dhf1.md), [DAN1](../test/fixtures/dan1.md) and
[DAC1](../test/fixtures/dac1/README.md).
