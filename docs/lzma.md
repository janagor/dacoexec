# LZMA1 streams

This profile follows the [7-Zip LZMA specification](https://www.7-zip.org/sdk.html)
and the [legacy .lzma format](https://github.com/tukaani-project/xz/blob/master/doc/lzma-file-format.txt).
It reads and writes one stream, either a 13-byte .lzma header followed by
LZMA1 data or raw LZMA1 with properties supplied by the caller. [LZMA2,
XZ](xz.md) and 7z have separate framing.

| Feature | Decoder | Encoder |
| --- | --- | --- |
| Literal properties | lc 0–8, lp 0–4, pb 0–4, within the configured context budget | Same field ranges |
| Dictionary | Up to the configured byte limit | Advertises the requested size and searches up to 64 KiB |
| Output size | Known length with optional, required or forbidden marker, unknown length with required marker | Known length with or without a marker, unknown length with a marker |
| Integrity | Validates range termination, decoded length when present and exact EOF | No embedded checksum |

## CLI

```sh
dacoexec compress --algorithm lzma input.bin stream.lzma
dacoexec decompress --format lzma --max-output-size 1048576 stream.lzma restored.bin
dacoexec compress --algorithm lzma-raw input.bin raw.lzma1
dacoexec decompress --format lzma-raw --max-output-size 1048576 raw.lzma1 restored-raw.bin
```

Select both forms explicitly. CLI writing uses an 8 MiB dictionary,
lc/lp/pb of 3/0/2, unknown size and an end marker. Raw reading assumes
these properties. File reading uses the header and limits the dictionary
to 8 MiB and lc + lp to four. The C++ API accepts other settings.

## Reading

Include `<dacoexec/lzma/decoder.hpp>`. The following example decodes a
raw stream with a known size and no end marker. To read a .lzma file,
omit `raw_` and use the default `marker_` policy.

```cpp
#include <dacoexec/lzma/decoder.hpp>
#include <array>
#include <span>
#include <vector>

auto decode_raw(std::span<std::byte const> input, std::uint64_t size, auto accept)
    -> dacoexec::result<dacoexec::step_status>
{
    namespace lzma = dacoexec::lzma;
    using status = dacoexec::step_status;
    lzma::limits limits{
        .max_output_bytes_ = 16ULL << 20U,
        .max_dictionary_bytes_ = 65536,
        .raw_ = lzma::raw_stream{.properties_ = {.dictionary_size_ = 65536},
                                  .size_ = size},
        .marker_ = lzma::end_marker::forbidden
    };
    lzma::decoder stream;
    std::vector<std::byte> scratch(stream.workspace_size(limits));
    auto started = stream.reset(limits, scratch);
    if (auto error = started.error_if())
        return dacoexec::result<status>::fail(*error);
    std::array<std::byte, 4096> output{};
    for (;;) {
        auto step = stream.step(input, true, output, 256);
        auto progress = stream.progress();
        input = input.subspan(progress.consumed_);
        if (step.error_if()) return step;
        accept(std::span(output).first(progress.written_));
        if (*step.value_if() == status::done) return step;
    }
}
```

Follow the [strict decoder protocol](strict-decoding.md). Retain the
unused input suffix, append more bytes on `need_input` and provide an
output page on `need_output`. Resume after `yielded` with a positive work
quota. Pass `final = true` only when the supplied suffix extends to EOF.
Errors and cancellation require a reset.

### Limits and progress

- `max_input_bytes_` and `max_output_bytes_` default to `UINT64_MAX`.
  The input budget includes the header. Each literal or match reserves
  its full output before the first byte is copied. A matched literal
  consults the most recent distance. Repeats and overlapping copies
  can reference only available history within the declared dictionary.
- For dictionary cap D and context bit cap C, `workspace_size(limits)`
  returns D + 2 × (1846 + 768 × 2^C) bytes. D must be at least 4096
  and C at most 12. The default C of four covers liblzma's profiles.
  The size query returns zero for invalid bounds or arithmetic overflow.
  Reset validates the limits and supplied span. Pass the same options to
  the query and reset. Keep the writable storage alive and disjoint from
  input and output. It can start at any byte and contain arbitrary data.
- The .lzma header carries one properties byte, a little-endian dictionary
  size and an eight-byte little-endian output size. A dictionary below
  4096 is interpreted as 4096. All ones in the size field denotes unknown
  output size. Raw settings specify a dictionary of at least 4096 bytes.
  A non-default `raw_` value selects raw input even for an empty stream.
- `end_marker::automatic` accepts a known-size stream ending in a finished
  range state or an explicit end marker. Unknown sizes require the marker.
  `required` also demands a marker for known sizes. `forbidden` requires
  a known size and a finished range state at that boundary. The marker is
  identified by the all-ones distance. Final range code must be zero.
  Trailing bytes and concatenated streams are rejected.
- One work unit takes a header field group, initializes up to 4096 bytes
  of probabilities, attempts one command or copies up to 64 output bytes.
  A command can pause on any missing normalization byte. The decoder
  holds at most 48 such bytes and commits probability changes only after
  the full command arrives. The caller's input and output pages are
  released at each return. The decoder makes no allocations.
- `frames_` advances once on success. `verified_bytes_` stays zero because
  the wire has no checksum. Keep output provisional until successful
  completion and check any enclosing integrity information separately.
  Header errors point to the relevant field. Truncation identifies the
  first missing bit. A range-coded error can lack a precise bit offset.

## Writing

Use `<dacoexec/lzma/encoder.hpp>` with the [native callbacks](encoding.md).
This example writes the raw profile shown above.

```cpp
#include <dacoexec/lzma/encoder.hpp>

auto encode_raw(dacoexec::encode_source auto &read,
                dacoexec::encode_sink auto &write, std::uint64_t size)
{
    return dacoexec::lzma::encode(read, write, {
        .max_input_bytes_ = 16ULL << 20U,
        .max_output_bytes_ = 20ULL << 20U,
        .properties_ = {.dictionary_size_ = 65536},
        .size_ = size,
        .raw_ = true,
        .end_marker_ = false
    });
}
```

The default settings write a .lzma header with unknown length. The
writer verifies any explicit input size against EOF. Input pages of
1–65536 bytes are supported, defaulting to 65536. The writer uses the
bounded greedy LZ77 matcher over each page and its preceding page,
with a maximum match length of 273. Probability state and the four
recent distances persist across pages. The output is one continuous
range-coded stream. A count of delayed carry bytes keeps the output
buffer bounded. `blocks_` counts input pages including a single empty
page for empty input. `frames_` counts the complete stream.

An optional fourth argument supplies a stop token. A short write is
terminal and callback exceptions can propagate. Check for
`encode_status::complete` before publishing. See the
[installed example](../test/fixtures/install_consumer/lzma_header.cpp)
and [reference checks](../test/interop/README.md#lzma).
