# Live release checks

The offline fixture tests build without upstream libraries. With the CLI
and Python interpreter, CTest also executes the README command pairs,
checks selector help, and verifies the 56 native archive hashes in
[the manifest](../fixtures/native-v1.sha256). Those are the native files
under `test/fixtures` and `fuzz_test/corpus/ans_decoder` at
`e0ff897389bf8972578694f0404c07c30dc7d516`. From the repository root,
`sha256sum --check test/fixtures/native-v1.sha256` repeats that check.

For the full Linux suite use the source revisions and bzip2 tarball hash
in [CI](../../.github/workflows/ci.yml). Place the liblz4, liblzf, FSE
and bzip2 trees under `out/` as shown below. Use Python 3.9 or later
with bz2 and zlib enabled, and Go with access to the modules pinned by
the Snappy and Simple-8b go.sum files.

```sh
sh test/interop/fse/build.sh
make -C out/bzip2-1.0.8 bzip2
cmake -S . -B out/interop -G Ninja -Ddacoexec_BUILD_CLI=ON -Ddacoexec_BUILD_TESTS=ON \
  -Ddacoexec_LIBLZ4_SOURCE_DIR="$PWD/out/liblz4" -Ddacoexec_LIBLZF_SOURCE_DIR="$PWD/out/liblzf" \
  -Ddacoexec_TEST_FSE=ON -Ddacoexec_BZIP2_EXECUTABLE="$PWD/out/bzip2-1.0.8/bzip2" \
  -Ddacoexec_TEST_GO_SNAPPY=ON -Ddacoexec_TEST_GO_SIMPLE8B=ON -Ddacoexec_REQUIRE_RELEASE_INTEROP=ON
cmake --build out/interop
ctest --test-dir out/interop -R '^(interop[.]|cli[.])' --output-on-failure --no-tests=error
```

The required mode fails configuration for missing test registrations
or reference tools. Each live codec comparison checks decoded bytes both
ways. The FSE reference sees extracted compressed bodies only. The Go
Snappy writer emits no bytes on empty input, so that one framed case
runs from C++ to Go only. Each external decoder has specific rejection
examples. Bare formats may accept overlapping sets of byte strings.

Redistribution terms for the test fixtures and fuzz seeds are unconfirmed.
Check with the owner before redistributing them. See the
[provenance notes](../../docs/strict-decoding.md#provenance).

## ZIP

Run `python3 test/interop/zip_archive.py path/to/dacoexec path/to/dacoexec_zip_interop` or CTest
`interop.zip`. Python 3.13.13 `zipfile` creates the independent fixtures,
including a sparse file with a local offset above 4 GiB. Info-ZIP Zip
3.0 and UnZip 6.00 also cross-read when available. The archive payloads
and fuzz seeds are original test data.
No reference tool code is shipped. To regenerate the hand-checked seed
from the repository root, run

```sh
python3 -B -c 'import runpy, pathlib; pathlib.Path("fuzz_test/corpus/zip_decoder/two.zip").write_bytes(runpy.run_path("test/interop/zip_archive.py")["fixture"]())'
```

The two local headers begin at bytes 0 and 34. The raw DEFLATE body is
`ab a8 ac 02 00` at 65, immediately followed by the directory at 70.
The two 47-byte directory records end at 164. The 22-byte end record
finishes at 186. The same bytes exercise the exception-disabled and
allocation probes.

## PNG

Run `python3 test/interop/png_image.py path/to/dacoexec` or CTest
`interop.png`. Python 3.13.13 with zlib 1.3.2 packs independent chunks,
checks each CRC and compares the inflated rows to hand-coded filter
predictions. With `magick` on PATH, ImageMagick 7.1.2-35 and libpng 1.6.59
also cross-read RGB and RGBA pixels at both sample depths. The fixtures
are original generated data under this project's terms. Reference code
is used only for testing. Regenerate the decoder seeds from the project
root with

```sh
python3 -B - <<'PY'
import pathlib, runpy
for name, data in runpy.run_path("test/interop/png_image.py")["seeds"]().items():
    pathlib.Path(f"fuzz_test/corpus/png_decoder/{name}.png").write_bytes(data)
PY
printf 'filters and rows' >fuzz_test/corpus/png_round_trip/text
```

The 69-byte RGB seed contains a single unfiltered row with values
97, 98 and 99. Its IDAT begins at byte 33, the compressed stream at 41,
the IDAT CRC at 53 and IEND at 57. The tall strict fixture uses the same
header builder with height 4096 and `zlib.compress(b"\0abc" * 4096)`.

The Clang 22.1.5 ASan/UBSan campaigns used a 900-second budget per
target with leak detection disabled. `png_decoder` used seed 1863275584,
a 65,536-byte input cap and 11,973,988 executions. `png_round_trip` used
seed 2359099277, a 4,096-byte input cap and 571,220 executions. The
decoder harness compares one-unit split input with a bulk schedule.
The writer harness varies RGB8 dimensions, filter, interlace and IDAT
size and checks the decoded sample count and CRC32. The generated inputs
were replayed with exceptions disabled on GCC 16.2.0 and Clang 22.1.5.

## QOI

Run `python3 test/interop/qoi_image.py path/to/dacoexec` or CTest
`interop.qoi` for hand-checked packets, malformed files, conversion,
determinism and publication checks. To enable the upstream cross-reader
and writer, run from the project root

```sh
nix develop .#qoi-reference --command python3 test/interop/qoi_image.py path/to/dacoexec
```

This optional shell supplies the pinned Nixpkgs `qoi` development header
(version 0-unstable-2026-04-21) and sets `QOI_INCLUDE_DIR`. The test
compiles [a small adapter](qoi_reference.c) in a temporary directory.
It compares the reference decoder's sample bytes and the reference
writer's dimensions, channel count, colorspace and decoded samples.
The reference header is MIT-licensed by Dominic Szablewski and stays
outside the installed library. The test data are original vectors.
The random sample seed is 0x67BD0D8A.

Regenerate the seeds with

```sh
python3 -B - <<'PY'
import pathlib, runpy
for name, data in runpy.run_path("test/interop/qoi_image.py")["seeds"]().items():
    pathlib.Path(f"fuzz_test/corpus/qoi_decoder/{name}.qoi").write_bytes(data)
PY
printf 'rows and 64 cache slots' >fuzz_test/corpus/qoi_round_trip/text
```

The 38-byte RGBA seed contains nine pixels. Byte 14 starts a one-pixel
run. RGB, DIFF and LUMA produce (1,2,3), (2,3,4) and (3,4,5) with
opaque alpha. The last replaces black at slot 53. Byte 22 sets all four
components, followed by two repeats and indices 53 and 0. Byte 30
begins the marker. The same vector exercises the allocation and
exception-disabled consumers.

Both Clang 22.1.5 ASan/UBSan campaigns ran for 900 seconds with leak
detection disabled. `qoi_decoder` used seed 3552410354 and a 65,536-byte
cap for 14,051,939 executions. `qoi_round_trip` used seed 2416578847 and
a 4,096-byte cap for 10,174,083 executions. The generated inputs were
replayed without exceptions on GCC 16.2.0 and Clang 22.1.5.

## TAR

Run `python3 test/interop/tar_archive.py path/to/dacoexec` or CTest
`interop.tar` inside the locked flake environment. Python 3.13.13
`tarfile`, `gzip` and `bz2` and GNU tar 1.35 independently read and
write the test archives. The GNU checks run when the executable is
available. Tests include 0, 1, 511, 512 and 513-byte members, long pax
paths, duplicate names, directories, concatenated compressed members
and corrupted outer trailers after the selected data.

The seed archives contain original synthetic bytes. No third-party
implementation or sample files are included.
To regenerate the two small seeds, remove tarfile's optional blocking
zeros after the two required zero records.

```sh
python3 - <<'PY'
import bz2, io, pathlib, tarfile
for sample, name, profile, length in [
    ("simple", "file", tarfile.USTAR_FORMAT, 2048),
    ("pax", "A"*101, tarfile.PAX_FORMAT, 3072),
]:
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w", format=profile) as writer:
        info = tarfile.TarInfo(name)
        info.size = 3
        writer.addfile(info, io.BytesIO(b"abc"))
    seed = data.getvalue()[:length]
    pathlib.Path("fuzz_test/corpus/tar_decoder", sample).write_bytes(seed)
    if sample == "simple":
        print(list(bz2.compress(seed)))
PY
printf 'abc' >fuzz_test/corpus/tar_round_trip/plain
```

In `simple`, bytes 148 through 155 hold the octal sum 006600, a NUL and
a space. Byte 156 is the regular-file tag. Bytes 512 through 514 hold
`abc`, followed by 509 padding bytes and two end records. The strict
consumer reconstructs those fields and the allocation test uses the
printed bzip2 bytes with dirty scratch. The pax seed places an extended
header and its padded path record before the file header. The nested
reader schedule in `tar_tests.cpp` uses xorshift32 seed `0x9327551`.

Both Clang 22.1.5 ASan/UBSan campaigns ran for 900 seconds with leak
detection disabled. `tar_decoder` used seed 2138736529 and a 65,536-byte
cap for 13,557,438 executions. `tar_round_trip` used seed 2502017638 and
a 4,096-byte cap for 9,011,420 executions. After final refactoring both
harnesses ran another 1,000 sanitizer inputs. The generated inputs were
replayed without exceptions on GCC 16.2.0 and Clang 22.1.5.

## GIF

CTest `interop.gif` reads the three committed seeds and a hand-packed
stream with a saturated LZW dictionary. It exercises every palette
depth, split codes, one-byte data sub-blocks, transparency, interlace,
animation and failure-safe publication. The optional flake environment
uses Pillow 12.2.0 and Python 3.13.13 to compare the displayed RGBA
frames, delays, disposal values and loop count independently.

```sh
nix develop .#gif-reference --command python3 test/interop/gif_image.py path/to/dacoexec
```

All seeds are original synthetic data. Pillow runs only on the host.
To regenerate the independent fixtures from
the repository root in `nix develop .#gif-reference`, run

```sh
python3 - <<'PY'
import pathlib, runpy
for name, data in runpy.run_path("test/interop/gif_image.py")["seeds"]():
    pathlib.Path("fuzz_test/corpus/gif_decoder", name).write_bytes(data)
PY
printf 'ABABABA' >fuzz_test/corpus/gif_round_trip/repeated
```

`single` is a hand-annotated GIF87a black pixel. Bytes 13 through 18
are the global black and white entries. The image separator starts at
19. Byte 29 sets the minimum code size to 2. At 31 the LSB-first codes
4, 0 and 5 mean clear, black and end. The strict consumer exercises
these bytes with an optional disposal control and dirty storage.
`interlace` and `animation` use the same 64 by 64 random indices from
seed 741. The second animation frame replaces the center rectangle and
uses disposal 3. The native frame schedule uses xorshift32 seeds
`0x931`, `0x3784a` and `0x67`.

The following Clang 22.1.5 ASan/UBSan campaigns ran for 900 seconds
each with leak detection disabled. Decoder inputs were capped at 65,536
bytes and round trips at 4,096 bytes.

| Harness | Seed | Executions |
| --- | ---: | ---: |
| `gif_decoder` | 2383585071 | 1,077,706 |
| `gif_round_trip` | 131215475 | 2,103,647 |
| `lzw_decoder` | 2631377427 | 1,734,835 |
| `cross_codec_round_trip` | 2632274757 | 7,778 |

Both GIF harnesses exercised another 1,000 inputs each after cleanup.
GCC 16.2.0 and Clang 22.1.5 exception-disabled consumers replayed the
GIF and DLW1 decoder corpora, the GIF writer inputs and DLW1 round
trips over the cross-codec corpus. The broader cross-codec host harness
uses throwing test helpers.

## Zstandard

CTest `interop.zstd` always exercises independent committed frames and
verifies the native writer's wire fields. With the upstream `zstd` CLI
available it also compares decoded bytes both ways, including known
and unknown sizes, optional checksums and multi-block history. The
reference tools run only on the host.

```sh
nix develop .#zstd-reference --command python3 test/interop/zstd_stream.py path/to/dacoexec
```

The five compressed seeds are original synthetic data.
The first three encode empty input, `abc`, and 130 repetitions
of `ABCD`. The other two use Python's deterministic random generator with
seeds 371 and 429. Generate them in the flake shell with zstd 1.5.7 and
Python 3.13. The checksums use xxhsum 0.8.3.

```sh
python3 -B - <<'PY'
import pathlib, runpy
for name, data in runpy.run_path("test/interop/zstd_stream.py")["seeds"]("zstd"):
    pathlib.Path("fuzz_test/corpus/zstd_decoder", name).write_bytes(data)
PY
printf 'abcabcabcabcabcabcabcabcabcabcabcabcabcabcabc' >fuzz_test/corpus/zstd_round_trip/repeated
printf abc | xxhsum -H1
python3 -c 'import sys; sys.stdout.buffer.write(bytes(range(256)))' | xxhsum -H1
```

The strict consumer checks the 25-byte `sequence` fixture. It contains
the single-segment size 520 at byte 5, a compressed block header at
byte 7, four raw literals at byte 11, one sequence at byte 15 and the
content checksum at byte 21. Tests cover each truncation and every split
of the valid frame and a damaged checksum. Separate hand-built blocks
exercise repeated one-symbol FSE tables and a repeated Huffman tree.

Clang 22.1.5 ran each ASan/UBSan campaign for 900 seconds with a
512 MiB RSS limit and leak detection disabled. The DEFLATE family
shares the writer's final-block lookahead.

| Target | Seed | Executions |
| --- | ---: | ---: |
| `zstd_decoder` | 1942067163 | 2,028,452 |
| `zstd_round_trip` | 1187162370 | 329,279 |
| `deflate_round_trip` | 1188174656 | 27,159 |
| `zlib_round_trip` | 1188320831 | 72,086 |
| `gzip_round_trip` | 1191296562 | 133,493 |

Each target ran another 1,000 inputs after cleanup. GCC 16.2.0 and
Clang 22.1.5 replayed the generated inputs with exceptions disabled.
The DEFLATE, zlib and gzip replays paired native encoder schedules
with their strict decoders to avoid throwing host test helpers.

## LZMA

CTest `interop.lzma` uses Python's `lzma` module to exchange raw LZMA1
and .lzma files in both directions. If `7zz` is available, the 7-Zip
decoder also reads the native .lzma output. The reference environment
uses Python 3.13.13, XZ Utils 5.8.3 and 7-Zip 26.01.

```sh
nix develop .#lzma-reference --command python3 test/interop/lzma_stream.py path/to/dacoexec
```

Generate the synthetic input corpus in that shell with

```sh
python3 -B - <<'PY'
import pathlib, runpy
for name, data in runpy.run_path("test/interop/lzma_stream.py")["seeds"]():
    pathlib.Path("fuzz_test/corpus/lzma_decoder", name).write_bytes(data)
PY
printf 'abcabcabcabcabcabcabcabcabcabcabcabcabcabcabc' >fuzz_test/corpus/lzma_round_trip/repeated
```

The independent `repeat` fixture represents 130 copies of `ABCD`. Its
31 bytes start with 0x5d for lc/lp/pb of 3/0/2. Offsets 1 and 5 hold
the 4096-byte dictionary size and unknown output size. The range coder
starts with zero at byte 13 and initial code 0x20908476 at byte 14.
The first literal is A. Four literals are followed by two overlapping
matches at distance four and an end marker. The `raw` fixture omits the
header. Additional tests use dictionary distances of 4097, verify a
markerless known-length stream and reject incomplete normalization.

Clang 22.1.5 ran both ASan/UBSan campaigns for 900 seconds with a
512 MiB RSS limit and leak detection disabled. Both targets ran a
further 1,000 inputs after cleanup. GCC 16.2.0 and Clang 22.1.5
replayed each generated corpus with exceptions disabled.

| Target | Seed | Executions |
| --- | ---: | ---: |
| `lzma_decoder` | 2974184114 | 461,323 |
| `lzma_round_trip` | 421434594 | 299,581 |

## LZMA2 and XZ

CTest `interop.xz` exchanges raw LZMA2 and XZ streams with Python
3.13.13's `lzma` module and XZ Utils 5.8.3. The second executable
writes nondefault reset policies, checks, ARM and PowerPC branch
filters and Delta at distance 256. Build both `dacoexec_cli` and
`dacoexec_xz_interop`, then run

```sh
nix develop .#lzma-reference --command python3 test/interop/xz_stream.py \
    path/to/dacoexec path/to/dacoexec_xz_interop
```

All inputs are synthetic. Redistribution terms remain unconfirmed
unless the project owner supplies them. In that shell regenerate the
decoder and writer seeds with

```sh
python3 -B - <<'PY'
import pathlib, runpy
root = pathlib.Path("fuzz_test/corpus")
for profile, name, plain, data in runpy.run_path("test/interop/xz_stream.py")["seeds"]():
    (root / (profile + "_decoder") / name).write_bytes(data)
for profile in ("lzma2", "xz"):
    (root / (profile + "_round_trip") / "repeated").write_bytes(b"Hello" * 200)
PY
```

The Python-generated compressed raw seed begins with E0, 03E7,
0010 and 5D. It carries 17 range-coded bytes representing 1000 bytes,
then a zero control. The hand-assembled `preserved` seed inserts 16
stored As between compressed chunks. The third chunk reuses the model
from the first. The XZ `stored` seed is 60 bytes. The block starts
at byte 12 and contains seven LZMA2 bytes at offset 24. One padding
byte precedes the CRC64 at 32. The index at 40 records one block,
27 unpadded bytes and three plaintext bytes. The footer begins at 48.

The shared LZMA1 and new LZMA2 and XZ targets ran for 900 seconds
each under Clang 22.1.5 ASan/UBSan, with a 512 MiB RSS limit and leak
detection disabled. Each ran another 1,000 inputs after cleanup. Both
GCC 16.2.0 and Clang 22.1.5 replayed the generated reader and writer
corpora with exceptions disabled.

| Target | Seed | Executions |
| --- | ---: | ---: |
| `lzma_decoder` | 4139846183 | 363,091 |
| `lzma_round_trip` | 4138646086 | 198,602 |
| `lzma2_decoder` | 247263621 | 712,460 |
| `lzma2_round_trip` | 245634406 | 201,458 |
| `xz_decoder` | 248458697 | 643,200 |
| `xz_round_trip` | 249743326 | 115,754 |

## Brotli

CTest `interop.brotli` uses CPython 3.13.13 and the Google Brotli
1.2.0 binding from the optional flake shell. Without that binding
CTest reports a skip. The reference package supplies no runtime code
to the core. The [data provenance](../../docs/brotli.md#data-provenance)
covers the dictionary, context and transform tables. Their MIT notice
travels with the generated header.

```sh
nix develop .#brotli-reference
python3 -B test/interop/brotli_tables.py --check
python3 -B test/interop/brotli_stream.py path/to/dacoexec
```

The Python test exchanges empty, text, mixed, incompressible and
multi-block streams, covering all standard window sizes, quality
settings 0–11 and explicit compressor flushes. Hand-packed distances
exercise every postfix width with and without direct codes. For each of the 121
transforms it constructs a singleton-tree reference to a 12-byte
dictionary word. The reference decoder determines the transformed
length and expected bytes. The strict 16-byte vector is produced by
`brotli.compress(b"Hello" * 200, lgwin=10)`. The short malformed
maps and distances in the native tests are hand-packed from RFC 7932.
Redistribution terms for synthetic fixtures remain unconfirmed unless
the project owner supplies them.

Regenerate the seeds from the repository root in that shell with

```sh
python3 -B - <<'PY'
import pathlib, runpy
root = pathlib.Path("fuzz_test/corpus")
for name, data in runpy.run_path("test/interop/brotli_stream.py")["seeds"]():
    (root / "brotli_decoder" / name).write_bytes(data)
(root / "brotli_round_trip/repeated").write_bytes(b"hello world" * 100)
PY
```

Clang 22.1.5 ASan/UBSan ran the following 900-second campaigns with
a 512 MiB RSS limit and leak detection disabled. The six existing
readers exercise the shared low-bit reader. The Brotli reader compares
whole and fragmented schedules up to 64 KiB of output with a 22-bit
window cap. The writer compares fragmented and whole reads with
257-byte blocks, then decodes and checks up to 4096 input bytes.

| Target | Seed | Executions |
| --- | ---: | ---: |
| `deflate_primitives_decoder` | 2108164683 | 30,727,007 |
| `inflate_decoder` | 2110071855 | 333,636 |
| `zlib_decoder` | 2100083687 | 365,678 |
| `gzip_decoder` | 2106826748 | 613,930 |
| `png_decoder` | 2101287242 | 12,263,338 |
| `zip_decoder` | 2107396419 | 11,337,341 |
| `brotli_decoder` | 3845619881 | 314,829 |
| `brotli_round_trip` | 3846216379 | 157,483 |

The two Brotli targets ran an additional 1,000 inputs each after
cleanup. GCC 16.2.0 and Clang 22.1.5 replayed the generated reader
and writer corpora with exceptions disabled. The native tests also
cover a 16,384-entry context map encoded by a singleton or a zero
run. The CLI cross-reads 16-, 20- and 24-bit meta-block lengths and
checks the exact decoded size limit and one byte less.

## FLAC

CTest `interop.flac` uses CPython 3.13.13 and the reference FLAC
1.5.0 command line supplied by the flake. Without `flac` the test
reports a skip. The core has no reference codec dependency. All PCM
samples are synthetic silence, signed extremes, ramps and deterministic
noise. Redistribution terms for these fixtures remain unconfirmed
unless the project owner supplies them.

```sh
nix develop .#flac-reference
python3 -B test/interop/flac_stream.py path/to/dacoexec
```

The reference tool writes at levels 0, 5 and 8 with and without
ancillary metadata. The test compares every interleaved byte, declared
format, sample count and supplied MD5. It checks all 1–8 channel counts
and byte-aligned depths, including fixed frame numbers above 127.
One block uses all eight channels and 65535 sample frames at the
maximum 32-bit depth and 1048575 Hz rate.
For each significant depth 4–32, the test supplies a known count and
PCM digest in the streaming writer's otherwise unknown fields and
asks `flac -t` to verify its own decoded samples. It also checks
truncation, corruption, partial samples, output limits and preservation
of existing files. The strict 57-byte vector removes the vendor block
from the silence seed and marks STREAMINFO last. The variable-block,
residual, LPC and stereo vectors in the native tests are packed by
hand from [RFC 9639](https://www.rfc-editor.org/rfc/rfc9639.html).

To regenerate the six seeds from the repository root in that shell, run

```sh
python3 -B - <<'PY'
from pathlib import Path
import runpy
module = runpy.run_path("test/interop/flac_stream.py")
root = Path("fuzz_test/corpus")
for name, data in module["seeds"]():
    source = root / "flac_round_trip" / name
    source.write_bytes(data)
    module["reference"](source, root / "flac_decoder" / name)
PY
```

Clang 22.1.5 ran both ASan/UBSan campaigns for 900 seconds with
a 512 MiB RSS limit and leak detection disabled. The decoder compares
whole and fragmented schedules with output capped at 64 KiB. The
writer compares fragmented and whole reads and checks the decoded
PCM for up to 4096 input bytes with 257 sample frames per block.

| Target | Seed | Executions | Peak MiB |
| --- | ---: | ---: | ---: |
| `flac_decoder` | 2536292850 | 3,483,465 | 261 |
| `flac_round_trip` | 2537268445 | 391,690 | 276 |

After adding checks for short metadata blocks and cleaning up the
harnesses, both targets ran a further 1,000 inputs each.
GCC and Clang replayed the generated reader and writer corpora with exceptions disabled.

## TIFF and BigTIFF

`nix develop .#tiff-reference` supplies libtiff 4.7.1, Pillow 12.2.0 and
CPython 3.13.13. Run `python3 -B test/interop/tiff_image.py path/to/dacoexec`.
The optional CTest `interop.tiff` skips with status 77 when the tools are absent.
The script generates deterministic grayscale, RGB and RGBA data, reads
`tiffcp` output through the CLI, and uses `tiffcp` and Pillow to verify
CLI output. It includes both byte orders, classic and BigTIFF directories,
multiple pages, short strips, tiled and planar data, Predictor 2, PackBits,
LZW and Deflate. LZW tests include 253 through 256 distinct literals and a
20,000-byte noise strip to exercise dictionary width changes and clears.
The 99-byte [strict vector](../cmake/strict/tiff_cases.hpp) was written
by hand. All samples are synthetic. Redistribution terms for the
generated fixtures remain unconfirmed until the project owner supplies them.

To regenerate the five seeds in the reference shell, run

```sh
python3 -B - <<'END'
from pathlib import Path
from PIL import Image
import subprocess

root = Path("fuzz_test/corpus")
data = bytes((i * 177) % 256 for i in range(19 * 17 * 3))
(root / "tiff_round_trip" / "rgb").write_bytes(data)
source = root / "tiff_decoder" / "raw"
Image.frombytes("RGB", (19, 17), data).save(source, format="TIFF")
for name, options in [
    ("packbits", ["-r", "7", "-c", "packbits"]),
    ("lzw", ["-B", "-t", "-l", "16", "-w", "16", "-c", "lzw:2"]),
    ("deflate", ["-8", "-p", "separate", "-r", "7", "-c", "zip:2"]),
]:
    subprocess.run(["tiffcp", *options, source, root / "tiff_decoder" / name], check=True)
END
```

Clang 22.1.5 ran both ASan/UBSan targets for 900 seconds with a
512 MiB RSS limit and leak detection disabled. The decoder compares
whole and fragmented range schedules, capped at four pages, 512 tags
and 512 blocks per page, 64 KiB of input, output and expanded block
data, and 128 KiB of caller workspace. The writer varies compression,
predictor, byte order, tiling and planar layout for RGB8 rasters
derived from up to 4096 input bytes.

| Target | Seed | Executions | Peak MiB |
| --- | ---: | ---: | ---: |
| `tiff_decoder` | 3424255599 | 4,795,735 | 267 |
| `tiff_round_trip` | 3425060867 | 140,833 | 406 |

The helper refactor and diagnostic fixes included three additional
1,000-input checks per target. GCC and Clang replayed 350 generated
decoder inputs and 658 writer inputs with exceptions disabled.

## 7z

CTest `interop.seven_zip` uses CPython 3.13.13 and 7-Zip 26.01 from
`nix develop .#lzma-reference`. It returns skip status 77 when the
independent CLI is unavailable. Run it directly with

```sh
nix develop .#lzma-reference --command python3 test/interop/seven_zip_archive.py path/to/dacoexec
```

The test creates independent Copy, LZMA, LZMA2, ARM, PowerPC and
Delta archives, including solid streams, encoded headers, empty
files and directories. It verifies non-solid output with `7zz l -slt`,
`7zz t` and `7zz x -so`, including duplicate names. It also checks
130 entries across 65 independent solid folders and the 1024-entry
capacity boundary. A manually constructed
solid folder checks that a subsequent sibling's failed CRC prevents
publishing the chosen file. A separate vector exercises a packed
CRC without plaintext CRCs. The strict consumer includes an annotated
71-byte Copy archive with a single three-byte file.

The synthetic seeds use arithmetic byte sequences, two regular files,
one empty file and a directory. Their redistribution terms are
unconfirmed. Rebuild them in the reference shell with

```sh
python3 - <<'END'
from pathlib import Path
import runpy
runpy.run_path("test/interop/seven_zip_archive.py")["seeds"](Path("fuzz_test/corpus"))
END
```

Clang 22.1.5 ran both ASan/UBSan targets for 900 seconds with a
512 MiB RSS limit and leak detection disabled. The decoder compares
single-byte reads and one-unit quotas against larger ranges and quotas.
It caps packed input, expanded data and dictionary size at 64 KiB each,
on-disk and expanded header data at 16 KiB each, and folder and entry
counts at eight each. The writer splits at most 4096 bytes over two
entries and varies methods and filters.

| Target | Seed | Executions | Peak MiB |
| --- | ---: | ---: | ---: |
| `seven_zip_decoder` | 3162195140 | 2,731,993 | 259 |
| `seven_zip_round_trip` | 3161155200 | 152,092 | 364 |

Three further 1,000-run checks per target covered helper refactoring,
index progress and cancellation accounting. GCC and Clang replayed
233 generated decoder inputs and 549 writer inputs with exceptions
disabled. Both mutation passes caught changes to the workspace bound,
next-header checksum and selected-file publication.
