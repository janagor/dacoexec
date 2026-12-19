# Standalone FSE fixtures

The eight `log*.body` files are exact return buffers from
[FSE_compress2 at 9f30e09](https://github.com/Cyan4973/FiniteStateEntropy/tree/9f30e0918f87bd835fa040d922a208d7b219e50b).
Only the compressed frame body is interchangeable. Neither DFE1 framing
nor Zstandard frames belong to this profile. The tool checks the returned
length and decoded bytes using `FSE_decompress`. A return of zero indicates
incompressible data and one indicates a singleton alphabet. Neither supplies
a compressed block. DFE1 stores those inputs as RAW.

The generator uses lengths 4 × 2^log + 1 + (log mod 2), with a single
byte 07 for logs 5–8 or the full ascending byte alphabet for logs 9–12,
followed by repetitions of 00 00 00 01 truncated to fit. This covers both
parities, low-probability slots and every supported actual table log.
`binary.dfe` wraps a standalone block built with FSE_writeNCount and
FSE_compress_usingCTable using counts 512, 512 for 32 repetitions of
00 01. The body is `15 e0 ff 10 55 55 55 55 55 55 d5 05 00 04`.
Python struct and zlib.crc32 supply the independent archive framing,
including the empty archive and a RAW byte 5a. The expanded fixture
uses the same balanced table with just two repetitions of 00 01.

Generated on Linux x86-64 with Clang 22.1.5, C99 and -O2. The build script
checks the SHA-256 manifest for the reference sources and headers. From the
repository root run

```sh
git clone https://github.com/Cyan4973/FiniteStateEntropy.git out/fse-reference
git -C out/fse-reference checkout 9f30e0918f87bd835fa040d922a208d7b219e50b
CC=clang sh test/interop/fse/build.sh
python3 test/fixtures/fse/generate.py
git diff --exit-code -- test/fixtures/fse
```

The same script writes the [decoder corpus](../../../fuzz_test/corpus/fse_decoder).
It wraps both extreme logs, copies the four archive fixtures and mutates
the balanced block to exercise malformed tables, states and termination.
For live bidirectional checks, run the following after building the CLI
and the reference tool.

```sh
python3 -B test/interop/fse/check.py out/plan/src/cli/dacoexec
```

The check wraps each newly generated standalone block in DFE1, verifies
the CLI output, then extracts the CLI's compressed body and checks its
decoded length and bytes with the reference executable.
