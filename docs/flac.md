# Native FLAC and signed PCM

Use `<dacoexec/flac/decoder.hpp>` for strict incremental decoding,
`<dacoexec/flac/encoder.hpp>` for encoding, and `<dacoexec/pcm.hpp>` for sample
layouts and typed views. These C++20 headers implement native
[RFC 9639](https://www.rfc-editor.org/rfc/rfc9639.html) streams.
The flake's reference tool is only used for [interoperability tests](../test/interop/README.md#flac).

## Supported profiles

| Operation | Scope |
| --- | --- |
| Read | One native stream with fixed or variable blocking, constant sample rate, depth and channel count. Constant, verbatim, fixed orders 0–4, LPC orders 1–32, wasted bits, partitioned Rice and Rice2 with escape partitions, independent channels and all three stereo assignments. |
| Write | Fixed blocking, independent channels, constant or verbatim samples or fixed orders 0–4 with one Rice partition. The encoder weighs each predictor against verbatim storage and emits one STREAMINFO block. |
| PCM | 1–8 channels, 4–32 significant bits, 1–1048575 Hz. No resampling, gain adjustment, speaker remapping or floating-point conversion. |

The marker must come first. Ogg wrapping, leading ID3 tags, sample rate
zero for non-audio data, changing PCM formats, seeking and recovery
after corrupt frames are outside this profile. The decoder skips
ancillary metadata in bounded slices. It checks lengths, singleton
seek tables, comments and cuesheets, and zero-filled padding. It does
not interpret tag strings, track records, picture data or URLs, and
does not validate their internal contents. The encoder does not
preserve ancillary metadata.

## Sample layout

A sample frame contains one signed value per channel at the same
time. `pcm::layout::sample_frames_` counts those instants. A FLAC
frame is a coded block of sample frames. `pcm::measure` checks the
layout and the packed byte products. For a `pcm::view`, it additionally
requires exactly `sample_frames_ * channels_` signed 32-bit values.
Interleaved views keep channels adjacent at each instant. Planar
views store each complete channel consecutively.

Callbacks accept or deliver interleaved little-endian PCM. Use
`ceil(bits_per_sample_ / 8)` bytes per value, sign-extended to the
next whole byte. For example, 12-bit −1 is `ff ff`, and 12-bit
−2048 is `00 f8`. A partial sample frame, out-of-range value or
incorrect sign extension fails encoding. A decode output page may
end partway through a sample. Concatenate the reported byte prefixes.

## Example

The typed overload reads the original view twice. It validates the
values and calculates STREAMINFO MD5 before the first callback.
Keep the sample storage alive and unchanged through the call.
This example exercises both channels using a four-frame test vector.

```cpp
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/flac.hpp>
#include <span>
#include <vector>

int main()
{
  namespace flac = dacoexec::flac;
  constexpr std::array<std::int32_t, 8> values{0, 0, -32768, 32767, 1, -1, 0, 0};
  dacoexec::pcm::view input{.format_ = {.sample_frames_ = 4}, .samples_ = values};
  std::vector<std::byte> file;
  auto write = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    file.insert(file.end(), bytes.begin(), bytes.end());
    return {.accepted_ = bytes.size()};
  };
  auto encoded = flac::encode(input, write, {.block_size_ = 16});
  if (!encoded.has_value() ||
      encoded.value_if()->status_ != dacoexec::encode_status::complete) return 1;

  constexpr flac::limits caps{.max_output_bytes_ = 16,
                              .max_block_size_ = 16, .max_channels_ = 2};
  std::array<std::byte, flac::decoder::workspace_size(caps)> scratch{};
  std::array<std::byte, 16> pcm{};
  flac::decoder reader;
  if (!reader.reset(caps, scratch).has_value()) return 2;
  auto pending = std::span<std::byte const>(file);
  auto output = std::span<std::byte>(pcm);
  for (;;) {
    auto step = reader.step(pending, true, output, 8);
    if (!step.has_value()) return 3;
    auto progress = reader.progress();
    pending = pending.subspan(progress.consumed_);
    output = output.subspan(progress.written_);
    if (*step.value_if() == dacoexec::step_status::done) break;
    if (*step.value_if() != dacoexec::step_status::yielded) return 4;
  }
  return pending.empty() && output.empty() && reader.md5_verified()
      && reader.sample_frames() == 4 && pcm[5] == std::byte{0x80} ? 0 : 5;
}
```

## Streaming and integrity

`flac::inspect(bytes)` reads the marker and first metadata block from
a 42-byte prefix. It returns a `stream_info` with the declared layout,
block and frame bounds and digest. It does not check the remaining
file. The [strict reader](strict-decoding.md) retains this information
in `info()` after parsing STREAMINFO. The actual count of reconstructed
sample frames is available separately as `sample_frames()`.

Every frame header has a CRC-8. A frame's CRC-16 also covers that
header, all subframes and alignment bits. The decoder withholds PCM
until the frame CRC and reconstructed sample ranges pass. Its
`verified_bytes_` tracks this frame-checked prefix, even if an EOF
check later fails. `frames_` and `blocks_` count complete FLAC
frames. Check `step_status::done` before publishing results. A
nonzero STREAMINFO count and any supplied nonzero MD5 must agree
at EOF. Only a successful digest comparison sets `md5_verified()`.
Zero in either field means unknown. Without those checks an input
ending exactly on a frame boundary may be indistinguishable from a
complete shorter stream. CRCs and the [RFC 1321](https://www.rfc-editor.org/rfc/rfc1321.html)
checksum provide corruption detection only.

`flac::encode(source, sink, options, stop)` uses the ordinary
[callback protocol](encoding.md). Set `options.format_` to the
interleaved PCM layout. A nonzero total or `options.md5_` is written
up front and checked against the actual PCM. Defaults leave both
unknown for single-pass nonseekable output. A late mismatch or stop
can leave a sink prefix, so publish only a completed stream. The
typed overload takes the layout from the view. A supplied digest
must agree with the computed one.

The block size is in sample frames, default 4096 and range 16–65535.
A final short block may contain as little as one sample frame.
Empty input produces STREAMINFO alone. The encoder buffers the
current PCM block, encoded frame and one channel of working values.
It reports accepted output bytes and completed frames, checking
cancellation at callback and frame boundaries.

## Reader limits

`workspace_size(limits)` is `8 * max_block_size_ * max_channels_`
bytes, up to 4,194,240 bytes. Any byte alignment works. Zero or
out-of-format values for either dimension give a workspace size
of zero and an invalid reset. Storage must remain exclusively
available for the session. Each new block is checked against the
configured sample-frame cap before use, even if STREAMINFO lists a
larger possible maximum. `max_samples_` counts individual channel
values. `max_frames_` counts FLAC frames. `max_metadata_bytes_`
includes STREAMINFO, every metadata header and payload, excluding
the four-byte marker. Separate limits apply to total wire bytes,
packed output bytes and sample rate. All checks apply to whole and
fragmented input.

## CLI

```sh
dacoexec compress --algorithm flac --channels 2 --sample-rate 48000 --bits-per-sample 24 source.raw file.flac
dacoexec decompress --format flac --max-output-size 1048576 file.flac decoded.raw
```

Compression defaults to signed 16-bit stereo at 44100 Hz. The CLI
uses the single-pass writer, leaving sample count and MD5 unknown.
Decoding preserves the source format. Both commands publish through
the standard temporary output only after success.
