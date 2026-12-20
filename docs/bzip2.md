# bzip2 streams

The supported profile is the modern non-randomized BZh format. The
[reference vectors and traces](../test/fixtures/bzip2/) use Julian
Seward's bzip2 1.0.8. See `compress.c`, `decompress.c`, `bzlib.c` and
`crctable.c` from that release. DBR1 remains a separate native format.

## Wire layout

Read every field most significant bit first, including across bytes.
A stream has one or more byte-aligned members, each starting with
ASCII BZh and a digit 1–9. The digit times 100000 gives the maximum
byte count **after** the first run-length transform in each block.
Zero or more blocks follow without alignment.

| Bits | Field |
| --- | --- |
| 48 | Block marker 0x314159265359 |
| 32 | CRC of this block's original bytes |
| 1 | Randomized flag, required to be zero |
| 24 | Zero-based row of the original rotation |
| 16 | Presence bitmap for groups of 16 bytes, lowest group first |
| 16 per present group | In-use bitmap, lowest byte first |
| 3 | Number of Huffman tables, 2–6 |
| 15 | Selector count, one per started group of 50 coded symbols including EOB |
| Variable | Unary selectors, then each table's code lengths, then the coded symbols |

A first-stage run of 1–3 copies is literal. Four copies introduce an
additional unsigned count byte. The encoder splits runs at 255 original
bytes and keeps a run record together when moving to the next block.
Apply cyclic BWT to these bytes. Start move-to-front (MTF) with the
distinct transformed bytes in ascending order. Encode nonzero rank r as
r+1 and terminate with alphabet size + 1 (EOB). A run of front ranks
uses bijective binary digits, least significant first. RUNA (symbol 0)
adds one unit and RUNB (symbol 1) adds two, doubling the unit per digit.

Selectors are MTF ranks over initially ascending table numbers, coded
as rank ones then zero. Each table begins with a 5-bit length. Before
each symbol in numeric order, 10 increments the current length and 11
decrements it. Zero assigns the current length. Lengths stay in 1–20.
Use complete canonical prefix codes, shortest first and then ascending
symbol. Decode groups of 50 with the selected tables through EOB.

The 48-bit end marker 0x177245385090 replaces the next block marker.
A 32-bit combined CRC follows, then zero bits to a byte boundary.
The block CRC starts at all ones, feeds original bytes MSB first
with polynomial 0x04c11db7 (no reflection), and complements the result.
Start the combined CRC at zero per member. For each block, rotate it
left by one bit and XOR in that block CRC.

## Encoder choices

The writer builds a single frequency histogram including EOB, giving a
weight of one to absent symbols. It reuses the length-limited package
merge from DEFLATE with a 15-bit limit. Both transmitted Huffman tables
are identical and all selectors choose table zero. This avoids iterative
table selection but can cost more bits than adapting to local statistics.
The reader accepts differing tables, including lengths up to 20.
