# DAN1 archives

## Decoding

The former `ans::decompress`, `decompress_stream`, block and frame views and
ordered sender use exceptions for archive, model, state, output-limit and
checksum failures. The reader uses the native frame driver with the
sparse model and ordered batch parser already shared with [DAC1](dac1.md).
No history crosses a frame boundary. A verified plaintext frame is the
publication unit.

Both N (plaintext) and P (payload) must fit the configured frame limit B
from 1 byte to 16 MiB. Caller scratch of exactly B bytes holds plaintext.
Metadata of at most 771 bytes lies outside P. The fixed-size decoder holds
the two 256-entry uint32 model arrays, at most four rANS states and 4096
four-byte tANS transitions. The ordered worker owns its input, validates the
model before allocating output and reuses RAW payload storage. Empty input
to the writer produces just the eight-byte signature and the 13-byte END.
Each data tag chooses its own profile, independent of the preceding frame.

| Tag | Body | Required checks |
| --- | --- | --- |
| 0 | RAW, no model | N equals P |
| 1 | rANS, precision 1–16 | One LE32 state, exact byte consumption, final state 2²³ |
| 2 | [tANS](tans.md), log 8–12 | LE32 state and bit count, exact bits, zero padding and terminal state zero |
| 3 | [rANS4](rans4.md), precision 1–16 | Four LE32 states, unused and final lanes at 2²³ |
| 255 | END | Zero fields and physical EOF |

The independent [wire fixtures](../test/fixtures/dan1.md), scalar lane
traces, tANS transition tests and bitwise reference packer cover the profiles.
Use mixed-profile archives, all splits, strict consumers, bounded allocation
and ordered publication tests to verify their integration. Performance runs
are deferred at the user's request. This inventory covers native builds.

### Checked reader

Include `<dacoexec/ans_decoder.hpp>` and test `ans::decoder_revision == 1`.
Supply `ans::decoder::workspace_size(B)` bytes at reset. Use the
[strict step contract](strict-decoding.md) through END and physical EOF.
The native Clang x86-64 decoder object occupies 19,568 bytes, separate from
the caller workspace. No step allocates. The decoder searches cumulative
frequencies for rANS, and constructs the transition table only for tANS.

Malformed models name the offending normalized-count field. Invalid initial
or terminal states name the relevant LE32 lane. A tANS count inconsistent
with P names the bit-count field. Missing or surplus packed data names the
current logical cursor, and nonzero low padding names the first padding bit.
No failed frame reaches the caller. The ordered decoder reports codec
failures through `set_error(failure)`, host exceptions through
`set_error(std::exception_ptr)` and cancellation through `set_stopped()`.

## Encoding

The former `ans::compress`, `compress_stream`, block views and ordered
writer own each frame to encode in reverse. They validate the selector on
empty input as well. Scalar and interleaved rANS use precision 12, ignoring
the tANS setting. Only tANS requires a checked table log in 8 through 12,
default 10. The common frame candidate shares sparse metadata and
normalization with DAC1, selecting RAW on equality or expansion.

The sequential writer needs one plaintext block of at most B bytes, one
candidate limited to B bytes including model and prefix and a fixed amount
of table storage. At log 12 tANS needs 16 KiB for forward transitions, 8 KiB
for inverse slots and 2 KiB for symbol transforms. Reverse bit emission
uses the same buffer as the final payload. The ordered writer stages
one candidate or owned RAW block per in-flight slot. Invalid options, source,
sink and input-limit failures use the [encoding contract](encoding.md).
Test every selector and table log against independent vectors and captured
pre-migration archive checksums, including ties and empty input.

### Checked writer

Include `<dacoexec/ans.hpp>` and pass `ans::encode_options` to `ans::encode`.
Set `coder_` to `ans::entropy_coder::rans` (the default), `rans4` or `tans`.
The [native encoder](encoding.md) validates the profile and block size before
reading any input or emitting the signature. The ordered sender accepts the
same profiles in `parallel_options`. It shares worker checks with the sequential
writer and uses the same error and stop channels as the ordered reader.
