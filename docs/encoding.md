# Native encoding

Include the selected codec header and call its `encode` function with
two callbacks. The common types live in `<dacoexec/encoder.hpp>`.
The encoder borrows the callbacks until it returns. Each page is valid
only during its callback.

| Namespace | Header | Default block bytes | Maximum | Completed units |
| --- | --- | ---: | ---: | --- |
| `rle` | `<dacoexec/rle.hpp>` | 1048576 | 16777216 | `frames_` |
| `deflate` | `<dacoexec/deflate.hpp>` | 65535 | 65535 | `blocks_` |
| `zlib` | `<dacoexec/zlib.hpp>` | 65535 | 65535 | `blocks_` |

```cpp
#include <algorithm>
#include <array>
#include <dacoexec/rle.hpp>
#include <span>
#include <vector>

int main()
{
  constexpr std::array text{'A', 'A', 'A', 'A'};
  std::span<std::byte const> input = std::as_bytes(std::span(text));
  std::vector<std::byte> wire;
  auto source = [&](std::span<std::byte> page) -> dacoexec::read_result {
    auto part = input.first(std::min(page.size(), input.size()));
    std::ranges::copy(part, page.begin());
    input = input.subspan(part.size());
    return {.count_ = part.size(), .final_ = input.empty()};
  };
  auto sink = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return {.accepted_ = bytes.size()};
  };
  auto encoded = dacoexec::rle::encode(source, sink,
      {.block_size_ = 4, .max_input_bytes_ = 4, .max_output_bytes_ = 36});
  if (encoded.error_if()) { return 1; }
  auto const &stats = *encoded.value_if();
  if (stats.status_ == dacoexec::encode_status::cancelled) { return 2; }
  return stats.frames_ == 1 && stats.output_bytes_ == wire.size() ? 0 : 3;
}
```

A source fills a nonempty page and returns its byte count. It may signal
EOF with the last bytes or on a separate read. A zero-byte read without
EOF or failure is invalid. The sink reports the exact accepted prefix.
Either callback can set `failed_` and retain details for its caller. A
short write or reported failure stops immediately with `io_error`. No
accepted prefix is replayed. A count larger than the offered span gives
`invalid_argument`. Unexpected callback exceptions and allocation failures
propagate to the host. Native encoding can allocate.

Each codec's `encode_options` accepts a positive `block_size_` within the
table bounds. Invalid sizes fail before any callback. `max_input_bytes_`
and `max_output_bytes_` default to `UINT64_MAX`. The output budget includes
all framing. Exceeding either cap gives `input_limit_exceeded` or
`output_limit_exceeded` respectively. When EOF is unknown the source can
be asked for one excess byte to distinguish exact input from overflow.

Optionally pass a `std::stop_token` as the fourth argument. A request
observed before starting, between reads or at a block boundary returns
statistics with status `cancelled`. Input counts include bytes already
read. Output counts include only bytes accepted by the sink. Only
`encode_status::complete` certifies the encoded stream. Publish a file
only after successful completion, flush and close.
