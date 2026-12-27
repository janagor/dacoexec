# DRL1 run-length archives

DRL1 compresses consecutive equal bytes. It is a dacoexec format with its
own magic and packet rules. Readers for DHF1, DAN1 or DAC1 reject DRL1.
The CLI selects the decoder from the archive header.

```sh
dacoexec compress --algorithm rle --block-size 65536 input.bin output.drl
dacoexec decompress --max-output-size 1048576 output.drl restored.bin
```

## Incremental decoding

Use `<dacoexec/rle/decoder.hpp>` alone in exception-disabled C++20
consumers. Check `dacoexec::rle::decoder_revision` for the supported API.
The example supplies a whole archive but uses a small output page.

```cpp
#include <dacoexec/rle/decoder.hpp>
#include <array>
#include <span>

auto decode(std::span<const std::byte> input, auto &sink)
    -> dacoexec::result<dacoexec::step_status>
{
    static_assert(dacoexec::rle::decoder_revision == 1);
    std::array<std::byte, 4096> scratch{};
    std::array<std::byte, 64> output{};
    dacoexec::rle::decoder decoder;
    auto ready = decoder.reset({scratch.size(), 1048576}, scratch);
    if (auto error = ready.error_if()) {
        return dacoexec::result<dacoexec::step_status>::fail(*error);
    }
    for (;;) {
        auto status = decoder.step(input, true, output, 128);
        auto progress = decoder.progress();
        input = input.subspan(progress.consumed_);
        sink.write(std::span(output).first(progress.written_));
        if (!status.has_value() || *status.value_if() == dacoexec::step_status::done) {
            return status;
        }
    }
}
```

This example accepts frames up to 4096 bytes and at most 1 MiB in total.
The sink handles host errors and must stop on a short write. Never replay
a partially accepted write. Source errors are distinct from EOF.

- One owner controls a decoder. Keep the workspace exclusively available
  until reset, destruction, cancellation or another terminal outcome.
  Input and output spans last one call. All three spans and the decoder
  object must be disjoint.
- After every call, including failure, advance by `consumed_` and accept
  exactly `written_` bytes once. For paged input, set final only when the
  last page is known. Keep final true and resubmit the exact remaining
  suffix, including an empty suffix during drains.
- `need_input` requests another page. `need_output` requests space for
  verified bytes. `yielded` exhausts the positive work quota. One unit
  processes a header fragment, a packet fragment, a RAW copy, a CRC slice,
  an output drain or the EOF check. Copies, checks and drains take at most
  4096 bytes per unit.
- `progress()` reports cumulative wire bytes and interpreted bits, reserved
  output, decoded plaintext, verified plaintext, delivered bytes and verified
  frame count. Only `done` certifies END and EOF. A later error preserves
  earlier verified data. `cancel()` ends active work between steps with
  `cancelled`. Reset after any terminal outcome. Failed reset leaves the
  object inactive. Repeated steps report `invalid_state` with zero new counts.
- [Result errors](strict-decoding.md) include a field and an optional bit
  position. The decoder uses no internal allocation or host I/O. Invalid
  host pointers, process-wide exhaustion and runtime initialization failure
  are outside this guarantee.

## Encoding

Include `<dacoexec/rle/encoder.hpp>` for `rle::encode(source, sink, options, stop)`.
The [native encoding contract](encoding.md) covers callback counts,
cancellation and the full wire budget. A successful empty archive contains
a signature and END with `frames_ == 0`.

## Wire layout

The eight-byte header is `44 52 4c 31 00 00 00 00` in hex. Each frame has a
one-byte tag, followed by three little-endian 32-bit unsigned integers
giving the original size N, body size P and IEEE CRC32 of the original
bytes. P counts every byte following the frame header up to the next frame.
No packet spans frames. See the [common envelope](archive-formats.md) for
the checksum definition and rejection codes.

| Tag (hex) | Body |
| --- | --- |
| `00` RAW | N unchanged bytes, P = N |
| `01` RLE | P bytes of packets expanding to exactly N bytes |
| `ff` END | All three integers zero, no body and immediate EOF |

The first byte of each packet is an unsigned control value C.

- For 0 through 127, copy the next C + 1 literal bytes.
- For 128 through 255, repeat the next byte C − 125 times (3 through 130).

The encoder starts a repeat at three equal bytes. It takes up to 130
equal bytes, then evaluates the remaining input again. For instance, 132
copies of A become `ff 41 01 41 41`. A literal packet stops at 128 bytes or
before the next repeat. The encoder selects RLE only when P < N.
For `AAAB`, the candidate `80 41 00 42` ties the original four bytes,
so the frame uses RAW. The decoder accepts any complete packet sequence
within the limits, even when P ≥ N. Short packets, excess output, extra
packets or too few decoded bytes in a complete body give `invalid_payload`.
A short read of the declared body gives `truncated_archive`.

The complete [independent fixture](../test/fixtures/rle/README.md) for
`AAAA` has CRC32 `9b0d08f1` and a two-byte body.

```text
44 52 4c 31 00 00 00 00
01 04 00 00 00 02 00 00 00 f1 08 0d 9b
81 41
ff 00 00 00 00 00 00 00 00 00 00 00 00
```

## Bounds and memory

`encode_options::block_size_` defaults to 1 MiB and
`limits::max_frame_size_` to 16 MiB. Each option accepts 1 byte
through 16 MiB. The decoder checks both N and P against that frame limit
before reading any body bytes. It checks N against the remaining
`max_output_bytes_` at the same point and each packet against remaining
frame capacity before expanding. The default total is `UINT64_MAX`.
Zero permits only the empty 21-byte archive.

For input block limit B and largest input block N ≤ B, the streaming encoder budgets
**B + N + ceil(N / 128) + O(1)** bytes. The staged input and candidate
are live together. Each repeat saves at least one byte, enough for a
preceding partial literal control. Full literal packets add one control
per 128 bytes. The candidate needs no extra temporary buffer.
The decoder needs **max_frame_size_ + O(1)** bytes including caller
scratch. It never stages the body. A shorter workspace fails at reset
with `capacity_exceeded`. A valid declaration above either configured
limit gives `output_limit_exceeded` at the completed frame header.
