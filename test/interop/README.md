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

## ZIP

Run `python3 test/interop/zip_archive.py path/to/dacoexec path/to/dacoexec_zip_interop` or CTest
`interop.zip`. Python 3.13.13 `zipfile` creates the independent fixtures,
including a sparse file with a local offset above 4 GiB. Info-ZIP Zip
3.0 and UnZip 6.00 also cross-read when available. The archive payloads
and fuzz seeds are original test data, redistributable with this project.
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
outside the installed library. The test data are original vectors
redistributable with this project. The random sample seed is 0x67BD0D8A.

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

The seed archives contain original synthetic bytes under the repository
license. No third-party implementation or sample files are redistributed.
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

All seeds are original synthetic data under the project license. Pillow
is used only on the host. To regenerate the independent fixtures from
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
