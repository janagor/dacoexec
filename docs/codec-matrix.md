# Release codec matrix

The [JSON measurement file](codec-matrix.json) contains five repetitions
for each of 140 cases and the Google Benchmark aggregates. The tables
report medians. Follow the [reproduction steps](../benchmarks/README.md#release-codec-matrix)
to rebuild the target, export the five inputs and run the measurements.

## Compatibility and scope

The [archive registry](archive-formats.md#registry) and
[CLI examples](../README.md#cli) cover 11 native compression selectors
across ten distinct magic values. The native pairing test runs all 121
writer and reader combinations on compressed frames. Both ANS selectors
share DAN1 and accept either encoding. The remaining readers reject foreign
magic before publishing bytes. Static range is the CLI arithmetic mode.
Additional C++ arithmetic modes share DAC1. Native archives carry CRC32
per frame and reset coding state between frames. Only the compressed
[DFE1 body](fse.md) interoperates with the pinned standalone FSE profile.

The raw DEFLATE row measures a single RFC 1951 stream. Its history can
span blocks. It has no native framing, wrapper or checksum. Use
`decompress --format deflate` for this format. MTF and BWT operate on
individual blocks in C++. The transform tables exclude archive framing
and any serialization of BWT primary indices.

## Reading the results

Each sample processes 1 MiB of plaintext in 32 KiB blocks on one thread.
Rates use plaintext MiB per elapsed second in either direction. Ratio
divides complete output bytes by plaintext bytes. RAW % counts native
data frames stored without compression. A value of 100 still incurs
archive and frame overhead.

Peak B measures live requested heap bytes above a baseline with caller
buffers already allocated. The allocation probe runs during timing.
A zero means no additional tracked heap allocation. Stack-resident state,
including inflate history, still occupies memory. The [workspace tests](archive-formats.md#streaming-regression-ceilings)
exercise separate 8 KiB fixtures. Fixture generation, preparing inputs
for decoding and verifying the complete restored output happen outside
the timed operation.

On uniform data all 11 native encoders selected RAW for all 32 frames.
The resulting 437 extra bytes are the eight-byte archive header, 32
frame headers and END. The trial encoding cost still varies. For example,
PPM reached 14,634,800 live heap bytes while deciding to store this input.
On skewed bytes PPM produced the smallest native archive at a ratio of
0.113546. FSE stores a singleton alphabet as RAW, which explains the
constant row. The text fixture repeats a short document within DEFLATE's
history window, so its ratio depends heavily on that repetition.

## Native archives

| Input | Selector | Encode MiB/s | Decode MiB/s | Ratio | RAW % | Encode peak B | Decode peak B |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| constant | huffman | 65.22 | 106.85 | 0.133229 | 0 | 49,248 | 40,400 |
| constant | rans | 102.11 | 171.33 | 0.000722 | 0 | 49,248 | 39,052 |
| constant | tans | 112.98 | 186.78 | 0.000844 | 0 | 49,248 | 41,104 |
| constant | arithmetic | 122.47 | 32.56 | 0.000752 | 0 | 49,248 | 34,973 |
| constant | rle | 304.36 | 436.39 | 0.015859 | 0 | 65,888 | 33,402 |
| constant | lz77 | 113.67 | 235.01 | 0.012624 | 0 | 331,920 | 33,296 |
| constant | lz78 | 34.49 | 205.67 | 0.023824 | 0 | 141,368 | 45,399 |
| constant | lzw | 32.71 | 217.76 | 0.012136 | 0 | 92,216 | 57,856 |
| constant | bwt-rle | 29.47 | 124.49 | 0.015981 | 0 | 557,152 | 197,246 |
| constant | ppm | 57.70 | 45.50 | 0.000661 | 0 | 49,248 | 36,024 |
| constant | fse | 202.28 | 270.61 | 1.000417 | 100 | 49,248 | 32,896 |
| periodic | huffman | 66.79 | 90.50 | 0.269612 | 0 | 49,248 | 44,869 |
| periodic | rans | 119.67 | 152.56 | 0.256124 | 0 | 57,440 | 47,409 |
| periodic | tans | 108.61 | 157.90 | 0.256276 | 0 | 63,766 | 49,462 |
| periodic | arithmetic | 120.54 | 31.95 | 0.256154 | 0 | 57,440 | 43,330 |
| periodic | rle | 276.65 | 269.89 | 1.000417 | 100 | 65,888 | 32,896 |
| periodic | lz77 | 99.71 | 267.40 | 0.012905 | 0 | 332,304 | 33,307 |
| periodic | lz78 | 25.32 | 142.89 | 0.076558 | 0 | 164,408 | 73,623 |
| periodic | lzw | 23.82 | 194.26 | 0.038777 | 0 | 115,496 | 58,729 |
| periodic | bwt-rle | 10.92 | 124.64 | 0.016456 | 0 | 557,152 | 197,263 |
| periodic | ppm | 50.89 | 41.76 | 0.023940 | 0 | 51,608 | 50,875 |
| periodic | fse | 162.03 | 155.54 | 0.256093 | 0 | 65,632 | 57,658 |
| skewed | huffman | 53.93 | 86.51 | 0.194890 | 0 | 49,248 | 42,489 |
| skewed | rans | 93.48 | 141.51 | 0.131252 | 0 | 49,248 | 42,662 |
| skewed | tans | 88.13 | 153.82 | 0.158831 | 0 | 51,720 | 45,608 |
| skewed | arithmetic | 98.70 | 31.08 | 0.131289 | 0 | 49,248 | 38,583 |
| skewed | rle | 231.68 | 294.54 | 0.227025 | 0 | 65,888 | 40,554 |
| skewed | lz77 | 26.34 | 219.03 | 0.224492 | 0 | 388,128 | 40,457 |
| skewed | lz78 | 23.14 | 79.33 | 0.192423 | 0 | 217,688 | 138,891 |
| skewed | lzw | 16.85 | 112.41 | 0.163699 | 0 | 228,496 | 62,967 |
| skewed | bwt-rle | 14.27 | 89.54 | 0.274818 | 0 | 557,152 | 206,002 |
| skewed | ppm | 19.70 | 16.40 | 0.113546 | 0 | 1,051,688 | 1,051,316 |
| skewed | fse | 110.47 | 162.22 | 0.141435 | 0 | 65,632 | 53,994 |
| uniform | huffman | 218.12 | 256.04 | 1.000417 | 100 | 49,248 | 33,160 |
| uniform | rans | 115.00 | 269.51 | 1.000417 | 100 | 82,016 | 34,952 |
| uniform | tans | 98.69 | 254.93 | 1.000417 | 100 | 137,338 | 34,952 |
| uniform | arithmetic | 106.57 | 252.04 | 1.000417 | 100 | 82,016 | 34,968 |
| uniform | rle | 278.90 | 261.74 | 1.000417 | 100 | 65,888 | 32,896 |
| uniform | lz77 | 4.71 | 230.15 | 1.000417 | 100 | 1,903,440 | 32,896 |
| uniform | lz78 | 9.01 | 271.02 | 1.000417 | 100 | 759,168 | 32,896 |
| uniform | lzw | 13.19 | 263.84 | 1.000417 | 100 | 235,616 | 32,896 |
| uniform | bwt-rle | 24.99 | 251.51 | 1.000417 | 100 | 557,152 | 32,896 |
| uniform | ppm | 0.49 | 270.01 | 1.000417 | 100 | 14,634,800 | 32,896 |
| uniform | fse | 144.55 | 271.18 | 1.000417 | 100 | 131,168 | 32,896 |
| text | huffman | 51.54 | 30.64 | 0.620726 | 0 | 55,379 | 56,467 |
| text | rans | 96.64 | 107.72 | 0.617265 | 0 | 82,016 | 59,106 |
| text | tans | 85.27 | 118.68 | 0.620303 | 0 | 91,936 | 61,248 |
| text | arithmetic | 93.04 | 29.83 | 0.617300 | 0 | 82,016 | 55,027 |
| text | rle | 289.39 | 285.75 | 1.000417 | 100 | 65,888 | 32,896 |
| text | lz77 | 18.34 | 233.10 | 0.179034 | 0 | 458,832 | 38,781 |
| text | lz78 | 12.24 | 23.83 | 0.716491 | 0 | 445,568 | 418,044 |
| text | lzw | 12.91 | 49.77 | 0.494634 | 0 | 235,616 | 73,801 |
| text | bwt-rle | 9.64 | 78.38 | 0.550406 | 0 | 557,152 | 214,769 |
| text | ppm | 9.39 | 9.21 | 0.341882 | 0 | 753,336 | 740,028 |
| text | fse | 112.99 | 99.77 | 0.615848 | 0 | 65,632 | 69,538 |

## Raw RFC 1951 streams

| Input | Selector | Encode MiB/s | Decode MiB/s | Ratio | Encode peak B | Decode peak B |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| constant | deflate | 66.89 | 501.72 | 0.001385 | 1,114,160 | 0 |
| periodic | deflate | 57.64 | 553.30 | 0.002463 | 1,114,544 | 0 |
| skewed | deflate | 13.37 | 159.53 | 0.158439 | 1,172,144 | 0 |
| uniform | deflate | 1.92 | 265.23 | 1.000153 | 2,686,160 | 0 |
| text | deflate | 8.47 | 693.99 | 0.010388 | 1,241,072 | 0 |

## Standalone block transforms

| Input | Transform | Forward MiB/s | Inverse MiB/s | Forward peak B | Inverse peak B |
| --- | --- | ---: | ---: | ---: | ---: |
| constant | MTF | 110.77 | 615.68 | 32,768 | 32,768 |
| constant | BWT | 46.34 | 206.80 | 524,288 | 163,840 |
| periodic | MTF | 109.28 | 250.04 | 32,768 | 32,768 |
| periodic | BWT | 12.41 | 195.47 | 524,288 | 163,840 |
| skewed | MTF | 92.51 | 525.60 | 32,768 | 32,768 |
| skewed | BWT | 18.31 | 156.14 | 524,288 | 163,840 |
| uniform | MTF | 47.55 | 113.88 | 32,768 | 32,768 |
| uniform | BWT | 54.28 | 184.93 | 524,288 | 163,840 |
| text | MTF | 66.07 | 149.33 | 32,768 | 32,768 |
| text | BWT | 11.41 | 181.00 | 524,288 | 163,840 |

## Run metadata

- Measured revision `853e2fc73c3221faa8ea98d3c52c9ca3e0bd1066` on 2026-12-19.
- Linux x86-64 on Intel Core i5-12450H, 12 logical CPUs. Frequency scaling
  was enabled and the process was unpinned. Scheduling and frequency
  changes can affect timings. Results describe this run and workload.
- Clang 22.1.5, CMake 4.1.2, release preset `unixlike-clang-bench`,
  Google Benchmark 1.9.5 at `192ef10025eb2c4cdd392bc502f0c852196baa48`.
- C++ flags `-O3 -DNDEBUG -std=c++20 -DBENCHMARK_STATIC_DEFINE`, with
  `DACOEXEC_MATRIX_TEXT` pointing to the checkout's `README_design.md`.
  IPO and sanitizers were off. Diagnostic flags were
  `-fcolor-diagnostics -Wall -Wextra -Wshadow -Wnon-virtual-dtor -Wold-style-cast -Wcast-align -Wunused -Woverloaded-virtual -Wpedantic -Wconversion -Wnull-dereference -Wdouble-promotion -Wformat=2 -Wimplicit-fallthrough -Werror`.
- JSON SHA-256 `bed97bdc4416ed34715a00f6faab2e30ebd97d1061330549d8846f0a6c9a5ece`.

Both random inputs use a fresh MT19937 with seed 1729. The skewed
generator emits zero unless the draw is divisible by 16, in which
case it emits the low byte of the next draw. Uniform uses the low byte
of every draw. Repeat patterns and text truncate at exactly 1 MiB.

| Input | Source | SHA-256 |
| --- | --- | --- |
| constant | Zero bytes | `30e14955ebf1352266dc2ff8067e68104607e750abb9d3b36582b8af909fcb58` |
| periodic | Repeated ASCII `abracadabra` | `48ace7b390b34eebfb8c38102bbd665d826fc465d4d1490f9bd43e37a29c937a` |
| skewed | Sparse random draws | `0757e348ee1f055bc49b0d306f89a73bc3b3ff0d54bb103196fb8d4376be5a67` |
| uniform | Random draws | `a6d3e12191ff0c04e937fa449b8ae2b7d89b5fe4a4bad5017a099a25ee884d87` |
| text | Repeated [design guide](../README_design.md) | `b294b67222576ca7cd2f81bef8a52bd23fc5760c6a5769c7ad2e0514406eb41c` |
| Text source before repetition | 7704 bytes at the measured revision | `58fca7a0137fd28311f83bfbc8ce1b5e3d8133233631579c3a7a0f05573d22b1` |
