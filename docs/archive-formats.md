# Archive formats

The first four ASCII bytes identify the format and version. An incompatible
wire change needs a new magic. Readers reject unknown magic values. Each
archive uses one magic, even when frames select different coders.

## Registry

| Magic | Status | C++ namespace under `dacoexec` | Compressed frame tags (hex) | CLI compression selector |
| --- | --- | --- | --- | --- |
| [DHF1](dhf1.md) | Shipped | `huffman` | `01` canonical Huffman | `huffman` |
| [DAH1](adaptive_huffman.md) | Shipped | `adaptive_huffman` | `01` adaptive Huffman (FGK) | `adaptive-huffman` |
| [DAN1](dan1.md) | Shipped | `ans` | `01` rANS (default), `02` tANS, `03` [rANS4](rans4.md) | `rans`, `rans4`, `tans` |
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
Select `--algorithm bzip2` or `--format bzip2`.

Use the same explicit selectors for [Zstandard](zstd.md) (`zstd`),
[LZMA](lzma.md) (`lzma` or `lzma-raw`), [LZMA2 and XZ](xz.md)
(`lzma2` or `xz`), [Brotli](brotli.md) (`brotli`) and [FLAC](flac.md)
(`flac`). All external streams omit the native envelope below.
[Raw LZF](lzf.md) uses externally sized blocks in C++ only.
The standalone `mtf` and `bwt` transforms expose C++ block operations
without an archive envelope.

Use separate commands for [ZIP](zip.md#cli), [TAR](tar.md#cli),
[7z](seven_zip.md#cli) and [images](codec-migration.md#images).
See the [support matrix](codec-migration.md) for read and write profiles.
The [phase-two matrix](codec-matrix-v2.md)
and [phase-one matrix](codec-matrix.md) preserve earlier measurements.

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
  no larger than the configured frame limit. Validate sizes before reading
  a body. Bound metadata separately where it is excluded from P.
- `max_output_bytes_` defaults to `UINT64_MAX`. Zero permits only empty
  decoded output. Check N against the remaining cumulative budget before decoding.
  Check additions, products and narrowing conversions. Bound each run,
  match or phrase by the remaining frame output before expansion.
- Require exactly N decoded bytes and exact payload consumption including
  the specified termination and padding. Verify the CRC before publishing
  any bytes of that frame. Earlier verified writes may survive a later
  failure. A failing sink can leave a partial write.
- Continue stepping until `step_status::done` to validate END and EOF.
  Account for `consumed_` and `written_` from `progress()` after each
  step, including a failed step. Cumulative byte counters include archive
  overhead on the wire side. Only data frames contribute to the frame
  count. Counters use checked 64-bit arithmetic.

[DRL1](rle.md), [DHF1](dhf1.md), [DAH1](adaptive_huffman.md),
[D771](lz77.md), [DSS1](lzss.md), [D781](lz78.md), [DLW1](lzw.md), [DBR1](bwt_rle.md),
[DAC1](dac1.md), [DAN1](dan1.md), [DCR1](context_range.md), [DPP1](ppm.md), [DPC1](ppm3.md) and [DFE1](fse.md)
use the [strict decoder](strict-decoding.md) and
[native encoder](encoding.md). The decoder reports failures and progress
through the step API. It checks both sizes and the remaining output budget
before reading any body bytes. The encoder reports declared I/O failures
and byte limits through its result. Require `encode_status::complete`
before publishing an archive.

Host callbacks and allocating operations can
propagate exceptions.

| Condition | `dacoexec::errc` |
| --- | --- |
| Invalid options, including zero block or frame size | `invalid_argument` |
| Strict decoder scratch shorter than the required workspace | `capacity_exceeded` |
| Unsupported coder selector | `unsupported_coder` |
| Bad magic, nonzero flags or reserved bytes, or data after END | `invalid_archive` |
| Short archive read, including missing or partial END | `truncated_archive` |
| Invalid frame header, including unknown tag, illegal size or nonzero END fields | `invalid_frame` |
| Malformed complete payload, including bad padding or termination | `invalid_payload` |
| Decoded bytes fail the CRC check | `checksum_mismatch` |
| Configured frame limit or cumulative output limit exceeded | `output_limit_exceeded` |
| Checked encoder input limit exceeded | `input_limit_exceeded` |
| Checked encoder callback reports failure or a short write | `io_error` |
| Counter overflow | `numeric_overflow` |

## Sequential working memory

For the strict decoders listed above, budget one fixed
[decoder object](strict-decoding.md#storage) and caller-owned
scratch of `decoder::workspace_size(max_frame_size_)` bytes. DBR1 requires
six times the frame limit. DCR1, DPP1 and DPC1 add context rows and
index storage to their plaintext. DFE1 reserves twice the frame limit
for staging the reverse bitstream and private output. All other native archive decoders require only the frame limit. Choose this limit to cover
both N and P in every frame, including expanded compressed bodies where
P exceeds N. The decoder consumes the body incrementally and verifies
plaintext in that same scratch. DFE1 stages its entire compressed body
there before initializing its two states.

For encoding budget **B + C + T + W** plus fixed framing storage. B is
the staged input block limit, C the candidate payload buffer before RAW
selection, T any temporary payload buffer and W the workspace below.
Include metadata in W for codecs that exclude it from P. The table gives
candidate sizes for a frame of N bytes. A reusable buffer may retain
capacity from a larger frame, so use B for N when budgeting a stream.
Account for unused capacity, allocator overhead and overlapping
allocations during vector growth.

| Coder | C and T | Workspace W |
| --- | --- | --- |
| RLE | N + ceil(N / 128) bytes reserved, T = 0 | Constant packet counters and spans |
| LZSS | N − 1 bytes, T = 0 | Up to 4096 predecessor positions and prefix nodes on encode. Decode uses the preceding 4096 plaintext bytes in scratch. |
| LZ77 | N − 1 bytes, T = 0 | Up to 32768 predecessor positions and prefix nodes on encode. Decode uses the preceding 32768 plaintext bytes in scratch. |
| LZ78 | N − 1 bytes, T = 0 | Up to 65535 prefix nodes on encode. The decoder holds 65535 phrase endpoints and child links. |
| LZW | N − 1 bytes, T = 0 | Up to 3840 prefix nodes on encode. The decoder holds 3840 plaintext slices and represents literals implicitly. |
| [BWT-RLE](bwt_rle.md) | 4 + N + ceil(N / 128) bytes reserved, T = 0 | 12N + 4 × max(N, 256) bytes for sorting, 5N bytes on decode, plus fixed tables |
| [Context range](context_range.md) | N bytes, T = 0 | 256 u16 counters and a u32 total per row. Up to 257 rows in order one, 65793 with a pair index and bitmap in order two. |
| [PPM3](ppm3.md) | N bytes, T = 0 | DPP1 storage plus at most 16384 order-three rows and 32768 radix tree slots |
| [PPM](ppm.md) | N bytes, T = 0 | Up to 65793 rows of 256 u16 counters with totals and scan bounds, a pair index and a bitmap |
| [FSE](fse.md) | N bytes, T = 0 | Fixed 1024 encoder states, up to 4096 decoder rows and one spread byte per row, plus bounded symbol tables |
| Huffman | Packed candidate only if it saves space, T = 0 | Histogram, tree, 256 lengths, canonical codes and a fixed prefix tree on decode |
| Adaptive Huffman | N − 1 bytes, T = 0 | 513 nodes, 256 symbol indexes and a 256-edge encoder path |
| rANS | At most N bytes including model and state, T = 0 | Byte histogram and normalized model. Decoding uses cumulative search |
| [rANS4](rans4.md) | At most N bytes including model and states, T = 0 | Same model and search as scalar rANS, four states |
| tANS | At most N bytes including model, prefix and packed bits, T = 0 | Model, 2 KiB transforms and 24 KiB of transition tables. Only the 16 KiB forward table is needed for decoding. |
| Static range | At most N bytes including flush, T = 0 | Byte histogram and fixed frequency and cumulative tables |
| Adaptive range | At most N bytes including flush, T = 0 | 256 frequencies, 257 Fenwick nodes and total |
| Binary | At most N bytes including termination, T = 0 | Two outcome counts and a fixed binary model |
| Context binary | At most N bytes including termination, T = 0 | 32 adaptive binary models and history |

The alphabets, table logs and coding precision are bounded. Candidate
storage grows at most linearly with B, even when a candidate loses to RAW.
Streaming memory is independent of total stream length. The bounds exclude
caller-owned input and output buffers. A caller that collects all output in
a vector must also budget for that vector's capacity.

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
file buffers, allocator overhead and caller storage. For strict decoders,
the test preallocates scratch and requires zero allocation attempts. Their
effective heap ceiling below is zero even where a looser byte ceiling
also exists. The ceilings apply only to this test configuration.

| Codec | Encode KiB | Decode KiB |
| --- | ---: | ---: |
| Huffman | 128 | 0 |
| Adaptive Huffman | 32 | 0 |
| rANS and rANS4 | 64 | 64 |
| tANS | 96 | 96 |
| All four arithmetic modes | 64 | 64 |
| RLE | 32 | 0 |
| LZSS | 448 | 0 |
| LZ77 | 896 | 0 |
| LZ78 | 896 | 0 |
| LZW | 448 | 0 |
| BWT-RLE | 160 | 64 |
| Range1 | 192 | 192 |
| Range2 | 5376 | 5376 |
| PPM-C and PPM-D | 10240 | 10240 |
| PPM | 5376 | 5376 |
| FSE | 64 | 96 |
| Raw DEFLATE / inflate | 4096 | 0 |
| zlib | 4096 | 0 |
| gzip | 4096 | 0 |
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
bytes. The [strict archive checks](../test/support/native_contract.hpp)
exercise DAH1, D771, DSS1, D781 and DLW1 with full and fragmented input.
The [range checks](../test/archive_contract.hpp) exercise vectors,
streams and exhausted views for codecs that still expose them. Both
suites flip a known second-frame CRC bit to check
that only the first frame is published, then separately remove the last END
byte from a valid archive to check truncation. Fixture notes cover
[DHF1](../test/fixtures/dhf1.md), [DAN1](../test/fixtures/dan1.md) and
[DAC1](../test/fixtures/dac1/README.md).
