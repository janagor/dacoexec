# Brotli

Use `brotli` for one [RFC 7932 stream](https://www.rfc-editor.org/rfc/rfc7932.html).
Brotli has no signature or checksum. Select it explicitly. Successful
decoding confirms the framing and output lengths. Applications that
need integrity should check the enclosing format or a separate digest.

| Feature | Read | Write |
| --- | --- | --- |
| Window exponent | 10 through 24 | 10 through 24, default 22 |
| Meta-blocks | Compressed and stored through 16 MiB, metadata skips, final marker | Compressed or stored, 1 through 65536 input bytes, final empty marker |
| Prefix codes | Simple and complex, all literal modes, block switching, context maps with runs and inverse MTF | One type and one fixed tree per category, literal mode zero |
| Backward distances | Cache, direct distances and all postfix widths | Explicit distances within the current block, no direct or postfix bits |
| Static dictionary | All 121 standard transforms, including omitted and bytewise uppercase forms | No dictionary references |

The decoder rejects the reserved window extension with
`unsupported_coder`. External dictionaries, large-window extensions
and concatenated streams are outside this profile. A trailing byte
fails even if it is zero.

## CLI

```sh
dacoexec compress --algorithm brotli --block-size 65536 input.bin file.br
dacoexec decompress --format brotli --max-output-size 1048576 file.br restored.bin
```

The writer tries a greedy LZ77 parse and compares its compressed bit
count, including tree descriptions, with the input size in bits.
It stores the block when that comparison shows no savings. Set
`compressed_ = false` in the API to force stored blocks.

## API

The following example encodes one stream and decodes a complete input
span in bounded steps. The host owns the vectors. A successful decode
swaps a temporary destination into place only after the final padding
and EOF have passed validation.

```cpp
#include <dacoexec/brotli.hpp>
#include <algorithm>
#include <array>
#include <span>
#include <vector>

using bytes = std::span<std::byte const>;
using buffer = std::vector<std::byte>;

bool compress(bytes input, buffer& destination) {
    buffer encoded;
    auto read = [&](std::span<std::byte> page) -> dacoexec::read_result {
        auto n = std::min(input.size(), page.size());
        std::ranges::copy(input.first(n), page.begin());
        input = input.subspan(n);
        return {.count_ = n, .final_ = input.empty()};
    };
    auto write = [&](bytes page) -> dacoexec::write_result {
        encoded.insert(encoded.end(), page.begin(), page.end());
        return {.accepted_ = page.size()};
    };
    auto result = dacoexec::brotli::encode(read, write, {.window_bits_ = 16});
    if (!result.has_value() ||
        result.value_if()->status_ != dacoexec::encode_status::complete) return false;
    destination.swap(encoded);
    return true;
}

bool decompress(bytes input, buffer& destination) {
    dacoexec::brotli::decoder decoder;
    dacoexec::brotli::limits policy{
        .max_output_bytes_ = 1U << 20U,
        .max_input_bytes_ = input.size(),
        .max_metadata_bytes_ = 4096,
        .max_blocks_ = 128,
        .max_window_bits_ = 16,
        .max_trees_ = 4
    };
    buffer scratch(decoder.workspace_size(policy));
    if (!decoder.reset(policy, scratch).has_value()) return false;
    buffer decoded;
    std::array<std::byte, 4096> page{};
    for (;;) {
        auto result = decoder.step(input, true, page, 128);
        if (!result.has_value()) return false;
        auto progress = decoder.progress();
        input = input.subspan(progress.consumed_);
        auto part = bytes(page).first(progress.written_);
        decoded.insert(decoded.end(), part.begin(), part.end());
        if (progress.complete_) {
            destination.swap(decoded);
            return true;
        }
    }
}
```

For the [strict API](strict-decoding.md), include only
`<dacoexec/brotli_decoder.hpp>`. The decoder reserves each full
meta-block output length before expanding it. Decoded and delivered
counts rise together and `verified_bytes_` remains zero. `blocks_`
includes metadata and the empty marker when present. `frames_` reaches
one only at successful EOF. A final compressed meta-block can end
without a separate marker.

Input, output, total skipped metadata payload and meta-block count
limits default to `UINT64_MAX`. A limit of zero permits none of that
resource. The window cap defaults to 24 and the tree cap defaults to
256 per category. A smaller tree cap limits the numbers of literal,
command and distance trees independently. Auxiliary block-switch
trees and the temporary context tree have separate fixed storage.
The workspace in bytes is

```text
(1 << max_window_bits_) - 16 + 17408 + 1440 * (7 + 3 * max_trees_)
```

The workspace query returns zero for a window outside 10–24 or a tree
cap outside 1–256. Allocation belongs to the caller. The decoder uses
the actual stream window to distinguish history matches from dictionary
references. Metadata contributes neither output nor history.

The [native encoder](encoding.md) uses at most one block plus one
byte of lookahead as input and keeps its match search, command list
and staged output bounded by the chosen block size. It counts its
final empty marker as a block. Discard partial output on cancellation.

## Data provenance

The [generated header](../include/dacoexec/detail/brotli/data.hpp)
contains the 122784 dictionary bytes, context tables and transform
data from [Google Brotli v1.2.0](https://github.com/google/brotli/tree/v1.2.0/c/common).
The pinned source comes from the optional `brotli-reference` flake
shell. Its [MIT notice](https://github.com/google/brotli/blob/v1.2.0/LICENSE)
is preserved in that header. Redistribute the notice with copies or
substantial portions of the data. The core links no reference library.

Run the [generator](../test/interop/brotli_tables.py) with
`nix develop .#brotli-reference --command python3 -B test/interop/brotli_tables.py --check`
to compare the checked-in header. Omit `--check` to regenerate it.
See the [independent tests](../test/interop/README.md) for seed generation
and cross-reading commands.
