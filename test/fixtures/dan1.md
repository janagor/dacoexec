# DAN1 golden fixtures

The cross-codec tests use the empty, RAW (ASCII A) and repeated (4096 copies
of A) rANS archives from the [decoder corpus](../../fuzz_test/corpus/ans_decoder/).
These are the wire vectors in the DAN1 serialization test.

`tans-repeated.dan` was packed independently from the wire specification
using little-endian fields and IEEE CRC32. For the same 4096 copies of A,
the default table log is 10 and the sole model entry stores symbol 65 and
frequency minus one of 1023. Both the final state and bit count are zero.

[Four-state rANS fixtures](rans4/README.md) cover a one-symbol model,
a two-symbol stream with interleaved renormalization and a bad lane.
