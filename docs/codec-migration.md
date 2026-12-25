# Native codec migration inventory

## Available operations

After DHF1, five codecs expose the [bounded decoder](strict-decoding.md)
and [native encoder](encoding.md). The decoder header for each is
`<dacoexec/<name>_decoder.hpp>`. Require the codec namespace's
`decoder_revision == 1`. The encoder header is `<dacoexec/<name>.hpp>`.
The narrower decoder headers and common result protocol are covered by
exception-disabled builds. Native allocation and callback errors can still
propagate as host exceptions outside that profile.

| Name | Verified output | Optional execution |
| --- | --- | --- |
| `rle` | Each DRL1 frame | None |
| `huffman` | Each DHF1 frame | Ordered compression and decompression senders |
| `deflate` | No checksum in the raw format | None |
| `zlib` | One Adler-32 stream at EOF | None |
| `gzip` | Each member after CRC32 and ISIZE | None |

DHF1 and DRL1 share the native signature, field checks, work accounting,
RAW path, scratch-backed CRC pass and publication state machine. DHF1 also
provides a reusable checked writer for native frame headers, optional
metadata, RAW fallback and END. Its ordered senders supply typed codec
errors, host exception pointers and distinct stop completion. No browser
or exception-disabled encoder qualification is claimed.

## Remaining work

Each direction needs a measured workspace bound, differential primitive
tests, checked public cutover and installed probes. Keep direct callers
of the shared tools covered until their final migration. The sequence
below uses the committed [samples](../test/fixtures) and
[decoder corpora](../fuzz_test/corpus), together with workspace sharing
and format dependencies. Seed counts measure present test material. They
do not establish relative workload frequency.

| Order | Family | Evidence and dependency |
| --- | --- | --- |
| 1 | DAH1 adaptive Huffman | Seven decoder seeds. The fixed 513-node model resets per frame. Exercise the new native frame driver with another entropy codec. |
| 2 | D771 LZ77 and DSS1 LZSS | 13 and 6 seeds. Share checked match and overlap logic with the existing bounded history implementation. Keep raw LZF and DEFLATE tests active. |
| 3 | D781 LZ78 and DLW1 LZW | 13 seeds each, including dictionary reset cases. Bound prefix chains and iterative phrase expansion before writing. |
| 4 | DBR1 BWT-RLE | Nine seeds. Preserve DRL1 packet checks, bound the inverse permutation and retain the independent BWT vectors. |
| 5 | DPP1 PPM, DCR1 range and DPC1 PPM3 | 10, 8 and 8 seeds. Convert shared range and probability model helpers first. Check escapes, rescaling and bounded context storage. |
| 6 | DFE1 FSE | 15 seeds. Check normalized counts, interleaved states and the reverse bitstream, with a measured bound on staged compressed data. |
| 7 | DAC1 arithmetic and DAN1 ANS | 28 and 8 archive or payload seeds, plus 10 binary seeds. Include every tag, mixed profiles, RAW and empty frames, both senders and their installed consumers. |
| 8 | LZF, LZ4 and Snappy | 4 LZF, 12 LZ4 and 6 Snappy block and frame seeds. Split raw block operations from framing. Cover linked history, checksums and skipped chunks. |
| 9 | bzip2 | Five decoder seeds plus live reference comparisons. Budget the post-RLE block separately from expanded output and preserve multi-stream checks. |
| 10 | Integer, packing, numeric, time-series and transforms | Four integer, seven packing and eight time-series decoder seeds plus round trips and independent interoperability cases. Migrate remaining bit, block, shuffle and view primitives with their callers. |

### Exception users after DHF1

A source search at the DHF1 cutover finds direct references in 93 library
headers, two CLI sources, 56 test files and 24 fuzz sources. These counts
include declarations and header comments. The benchmark sources have no
direct references. Recheck with the following command and follow the
include paths to account for indirect callers.

```sh
rg -l 'dacoexec::exception|\bthrow exception\(|class exception\b' include src test fuzz_test benchmarks
```

* The throwing native and external codec families above still own their
  payload and framing errors. Public references also remain in `bit.hpp`,
  `lzf.hpp`, `lz4.hpp`, `snappy.hpp`, `packing.hpp` and `timeseries.hpp`.
* Shared users include the byte frequency model, RLE packet helpers,
  LZ history and matcher, frame parser, verified-frame and stream drivers,
  counters, archive and transform views, integer views, frame reader and
  output sink. The LZ matcher and RLE packet helpers also serve migrated
  callers through checked operations. Keep their regression suites active.
* Execution still supports the older arithmetic and ANS sender sources.
  Remove obsolete branches from the ordered sender only after the remaining
  public senders and internal sender tests have migrated.
* The CLI's file and command handlers, fixture clients, malformed-input
  matchers, allocation probes, fuzz rejection policies and user examples
  need a final audit. Keep host exceptions distinct from codec failures.
  Remove the type in `error.hpp` only with the last actual user and retain
  `errc`, category and standard error-code formatting.
