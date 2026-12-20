# Raw LZF blocks

The caller supplies one complete compressed span and its exact expected
plaintext length. This API has no file header, checksum, END marker,
dictionary, CLI selector or .lzf container. Empty plaintext maps to an
empty span and back with expected size zero. For nonempty blocks see the
[compatible reference implementation](https://github.com/nemequ/liblzf/tree/fb25820c3c0aeafd127956ae6c115063b47e459a).

```cpp
#include <dacoexec/lzf.hpp>
#include <vector>

int main()
{
  std::vector<std::byte> input(265, std::byte{'A'});
  auto block = dacoexec::lzf::compress(input);
  return dacoexec::lzf::decompress(block, input.size(),
    { .max_input_bytes_ = 512, .max_output_bytes_ = 265 }) == input ? 0 : 1;
}
```

## Control stream

Each control byte below 32 introduces that byte plus one literal bytes
(1–32). Otherwise the high three bits hold length minus two. If this
field equals seven, add an unsigned extension byte immediately after the
control. The low five control bits are the high bits of distance minus
one. The next byte after the optional extension contains its low eight
bits. Lengths are 3–264 and distances 1–8192. Copy one byte at a time
from the given distance behind the current output, allowing overlap and
requiring actual preceding bytes. For example `00 41 e0 ff 00` expands
to 265 copies of A.

Consume every byte of the input. The compressor accepts an optional
plaintext byte limit (default 16 MiB). Decoder defaults are 32 MiB for
`max_input_bytes_` and 16 MiB for `max_output_bytes_`. The wire cap
allows even one literal per packet. Adjust limits explicitly for larger
blocks. Input cap violations raise `capacity_exceeded`, checked before the
decoder compares the expected size to the output cap
(`output_limit_exceeded`). Impossible vector capacities raise
`numeric_overflow`. Missing literal, extension or offset bytes raise
`truncated_input`. Invalid distances, output overruns and size mismatches
at packet boundaries raise `invalid_payload`. No result is published until
validation succeeds.

## Cost

For plaintext size N and H = min(N, 8192), encoding takes
O(N log(H+1) + N × 64 × 264) time. Search the newest 64 matching
three-byte prefixes and prefer the nearest longest match. Peak heap
storage is N + ceil(N/32) + H × (sizeof(size_t) + M) + O(1) bytes,
where M is the ordered map node size. Each match saves at least one byte,
covering a possible extra literal control. The encoder emits directly
into the candidate while retaining prefix nodes and predecessor positions.
Decoding P bytes takes O(P + N) time with an N-byte result and an
8192-byte stack ring. Other scratch is constant. Both use caller-owned
input without staging. Counts exclude spare capacity and allocator overhead.

The [fixture instructions](../test/fixtures/lzf/README.md) cover offline
verification and live liblzf comparisons in both directions.
