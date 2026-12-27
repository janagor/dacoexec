# 7z archives

Use `<dacoexec/seven_zip/decoder.hpp>` for seekable listing and reading,
and `<dacoexec/seven_zip/encoder.hpp>` for non-solid writing.
A 7z *folder* is a decoding graph over packed data. It can contain
several files in one solid stream. Directory entries have no packed data.

## CLI

```sh
dacoexec 7z-create sample.7z --copy notes.txt --lzma2 records.bin
dacoexec 7z-list sample.7z
dacoexec 7z-read sample.7z 1 records.copy --max-output-size 1048576 --max-folder-size 8388608
```

The list prints the zero-based index, size, kind and escaped UTF-8 name.
Duplicate names are distinct entries. Extraction uses the destination you
specify. `--force` permits replacing an existing file after successful
completion. The folder cap applies to each folder during listing and
bounds how much neighboring data a selection can require.

Creation stages up to 256 MiB of file contents by default. Change this
with `--max-input-size` and cap the complete archive with
`--max-output-size`. Paths contribute basenames in `--copy`, `--lzma`,
`--lzma2` group order. Directories contribute a single empty entry
without recursion. Symlinks are rejected. Optional `--branch arm` or
`--branch powerpc` and `--delta 1` through `--delta 256` apply to all
nonempty files.

## Reading

Use a stable [range source](../include/dacoexec/archive.hpp) throughout
listing and reading. A short read can supply part of a requested range.
The final flag means physical EOF. Each `step` takes a positive work
quota. A unit can read up to 4096 bytes, parse a bounded stream table,
process one property or filename, advance one child decoder unit, or
process part of a folder page. Both objects support `cancel()` and reuse
after `reset`.

This example stages the chosen file until the entire folder passes its
checks. An application requiring a plaintext checksum should also require
`reader.metadata().verified_` at completion.

```cpp
#include <dacoexec/seven_zip.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sz = dacoexec::seven_zip;

bool extract(std::span<std::byte const> wire, std::uint64_t wanted,
             std::vector<std::byte>& destination) {
    dacoexec::archive::memory_source source{wire};
    sz::limits limits{.max_input_bytes_ = 64U << 20,
                      .max_output_bytes_ = 1U << 20,
                      .max_folder_bytes_ = 8U << 20};
    sz::index index;
    sz::decoder reader;
    std::vector<std::byte> directory(sz::index::workspace_size(limits));
    std::vector<std::byte> scratch;
    if (!index.reset(wire.size(), limits, directory).has_value()) return false;
    bool found = false;
    for (;;) {
        auto step = index.step(source, 64);
        if (!step.has_value()) return false;
        if (*step.value_if() == sz::index_status::done) break;
        if (*step.value_if() != sz::index_status::entry) continue;
        auto const& entry = index.current();
        if (entry.info().index_ != wanted) continue;
        scratch.resize(entry.workspace_size());
        if (!reader.reset(entry, limits, scratch).has_value()) return false;
        found = true;
    }
    if (!found) return false;

    std::array<std::byte, 4096> page{};
    std::vector<std::byte> staged;
    for (;;) {
        auto step = reader.step(source, page, 64);
        if (!step.has_value()) return false;
        auto bytes = std::span(page).first(reader.progress().written_);
        staged.insert(staged.end(), bytes.begin(), bytes.end());
        if (*step.value_if() == dacoexec::step_status::done) break;
    }
    destination.swap(staged);
    return true;
}
```

`index.current()` and its name and substreams are borrowed until the next
index operation. Reset the reader while the entry is current. The reader
copies the selected metadata and substream sizes and checksums. Supply
separate scratch buffers while both objects are live. Neither object
allocates on strict calls. Allow room for their fixed-size tables as well
as caller storage when choosing whether to place the objects on the stack.

`entry.info()` gives the shared archive metadata, including a Windows
FILETIME modification timestamp when supplied. Solid files have no
individual compressed size. The entry also exposes `solid()`,
`compression()`, `filters()`, `folder_bytes()`, `packed_crc()`,
`folder_crc()` and `file_crc()`. Listing validates the directory and
stream mapping. Payload integrity requires reading.

The reader replays the entire selected folder in order, discarding other
files and checking all supplied CRC32 values, including those of later
siblings. Output is provisional until `done`. The reader counts packed
folder input in `input_bytes_`, all expanded substream bytes in
`replayed_bytes()`, and only the chosen file in `decoded_bytes_` and
`delivered_bytes_`. After completion, `verified_bytes_` covers the chosen
file if a folder or file CRC protected its plaintext. A packed CRC alone
does not certify plaintext. Files without a stream have no such check.
CRC32 detects corruption and provides no authentication.

## Writing

The writer accepts a span of file descriptions and an [encoder
sink](encoding.md). Keep the UTF-8 names and byte buffers alive and
immutable until it returns. A directory has empty data and
`kind_ = dacoexec::archive::kind::directory`. Names must be nonempty and
contain no NUL. The optional `modified_` field takes an unsigned FILETIME.

```cpp
bool create(std::span<std::byte const> data, std::vector<std::byte>& wire) {
    std::array files{sz::file{.name_ = "records.bin", .data_ = data,
                              .method_ = sz::method::lzma2}};
    std::vector<std::byte> staged;
    auto sink = [&](std::span<std::byte const> part) {
        staged.insert(staged.end(), part.begin(), part.end());
        return dacoexec::write_result{.accepted_ = part.size()};
    };
    auto result = sz::encode(files, sink);
    if (!result.has_value() ||
        result.value_if()->status_ != dacoexec::encode_status::complete) return false;
    wire.swap(staged);
    return true;
}
```

The native writer first measures each packed stream and constructs the
plain header. It then writes the signature, recompresses each nonempty
file to the sink and appends the header. This allows a nonseekable sink
without buffering all compressed files. Storage includes the file and
folder descriptions, header buffers and the selected codec's working
memory. Pass `encode_options` and a stop token after the sink to configure
limits, LZMA properties, filters and cancellation. The result counts
accepted wire bytes, completed nonempty folders in `blocks_` and plaintext
read on the output pass in `input_bytes_`. Only a complete archive reports the
total entry count in `members_`.

## Limits and supported profiles

| Limit | Default | Scope |
| --- | ---: | --- |
| `max_input_bytes_` | 64-bit maximum | Physical archive on read, aggregate plaintext on write |
| `max_output_bytes_` | 64-bit maximum | Selected file on read, entire archive on write |
| `max_folder_bytes_`, `max_total_bytes_` | 64-bit maximum | Expanded data per folder and across all file folders |
| `max_header_bytes_` | 1 MiB | Next header plus any packed header stream, excluding the fixed 32-byte prefix |
| `max_expanded_header_bytes_` | 1 MiB | Independently bounded encoded-header expansion |
| `max_dictionary_bytes_` | 16 MiB | Each LZMA or LZMA2 dictionary including header decoding |
| `max_entries_`, `max_folders_` | 1024, 512 | Hard maxima for directory entries and data folders |
| `max_name_bytes_`, `max_coders_` | 4096, 3 | Hard maxima for UTF-8 bytes per name and coders per graph |

The index scratch requirement is the larger of the physical header cap
and the expanded header cap plus decoder workspace at the dictionary
limit. The selected entry reports the workspace for its actual dictionary.
Copy uses no external payload scratch.

- Both directions support contiguous single-volume archives, regular
  files, directories, Copy, [LZMA](lzma.md) with `lc + lp <= 4`, and
  [LZMA2](xz.md). The linear decoder chain can apply Delta followed by
  ARM or PowerPC branch conversion at offset zero. Each filter is optional.
- Reading supports plain headers or one encoded header stream, solid or
  separate data folders and optional packed, folder and file CRCs.
- Writing uses a plain header and separate folders with packed and
  plaintext CRCs.
- Encryption, split volumes, self-extracting prefixes, trailing bytes,
  external properties, additional streams, anti-items, multi-input
  coders, x86 BCJ and other methods are outside the profile. File
  attributes do not cause filesystem operations. Treat names as untrusted.

See the [7z overview](https://www.7-zip.org/7z.html),
[format description](https://github.com/ip7z/7zip/blob/main/DOC/7zFormat.txt),
[method identifiers](https://github.com/ip7z/7zip/blob/main/DOC/Methods.txt)
and [independent fixtures](../test/interop/README.md#7z).
