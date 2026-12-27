# TAR

Read and write [POSIX ustar and pax](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/pax.html)
regular files and directories. Use the same stream with raw TAR, gzip or
bzip2. The format is explicit in the API and CLI, regardless of filename.

## CLI

```sh
dacoexec tar-create bundle.tar --file notes.txt data.bin
dacoexec tar-list bundle.tar
dacoexec tar-read bundle.tar 1 selected.bin --max-output-size 1048576
dacoexec tar-create backup.tar.gz --compression gzip --pax --file notes.txt folder
dacoexec tar-list backup.tar.gz --compression gzip
dacoexec tar-read backup.tar.gz 0 copy.txt --compression gzip
dacoexec tar-create backup.tar.bz2 --compression bzip2 --file data.bin
```

Creation uses basenames in argument order, with an explicit directory
entry and no recursion. Supply `--pax` to allow longer names or larger
sizes. An empty file list produces exactly two zero blocks before
compression. The CLI writes numeric owner and group zero, permissions
0644 for files or 0755 for directories, and a zero modification time.

As with [ZIP](zip.md#cli), listing prints the zero-based index, size, kind
and escaped name separated by tabs. Duplicate names have distinct indices.
The CLI reads a regular file into an explicitly chosen destination. No
archive name is used as a host path. Extraction writes a temporary file
and publishes it after the entire archive and outer stream succeed.
Pass `--force` to replace an existing destination in a trusted directory.
A later malformed header, missing end record, bad outer checksum or
failed flush leaves the previous destination in place.

## Reading

Include `<dacoexec/tar/decoder.hpp>` for the strict, allocation-free reader.
Use `tar::decoder`, `tar::gzip_decoder` or `tar::bzip2_decoder`.
A reset without an index lists entries and skips every payload. With an
index, the reader still visits all entries but delivers bytes only for
that regular file. Missing indices and directory selections fail.

```cpp
#include <dacoexec/tar/decoder.hpp>
#include <span>

auto first_file(std::span<std::byte const> input, std::span<std::byte> output)
    -> dacoexec::result<std::uint64_t>
{
    namespace tar = dacoexec::tar;
    using result = dacoexec::result<std::uint64_t>;
    tar::decoder reader;
    auto started = reader.reset({.max_output_bytes_ = output.size()}, 0);
    if (auto error = started.error_if()) return result::fail(*error);
    for (;;) {
        auto step = reader.step(input, true, output, 32);
        auto progress = reader.progress();
        input = input.subspan(progress.consumed_);
        output = output.subspan(progress.written_);
        if (auto error = step.error_if()) return result::fail(*error);
        if (*step.value_if() == tar::status::done)
            return result::success(progress.verified_bytes_);
        if (*step.value_if() == tar::status::entry) {
            auto entry = reader.current();
            // Inspect the borrowed name here or copy it for later use.
            (void)entry;
        }
    }
}
```

Each `entry` event pauses before that entry's body. The shared
`archive::entry` contains raw name bytes, index, kind, size and whole
Unix seconds. The name is valid until the next step, cancellation or
reset. Compressed sizes are absent because no per-file compressed range
is tracked. The entry is provisional and its `verified_` flag is false.
Raw TAR checks the header sum and structure only. It has no file data
checksum.

For fragmented input, retain the unused suffix on every return. Refill
on `need_input`, provide space on `need_output` and resume on `yielded`.
Work must be positive. Passing `final = true` commits the exact remaining
input length. Errors, `cancel()` and `done` require another reset. The
[installed example](../test/fixtures/install_consumer/tar_header.cpp)
shows both directions with gzip.

The compressed readers alternate one unit of the existing decoder with
one TAR operation as their 4096-byte internal page fills and drains.
They process concatenated members and check the outer trailer through
physical EOF. Only `done` certifies the delivered prefix. Counters report
physical input and selected plaintext. A wrapper failure reports the
physical position when available. For a TAR failure inside compression,
`tar_error()` retains the position in uncompressed TAR bits and the main
error omits the physical offset.

## Writing

Include `<dacoexec/tar/encoder.hpp>`. Pass a source with a `next()` operation
and an ordinary `encode_sink` to `tar::encode`. A successful empty
optional ends the archive. A file name must remain live until its header
has been copied. Holding it until the next `next()` call is sufficient.

```cpp
#include <dacoexec/tar/encoder.hpp>
#include <algorithm>
#include <span>

struct source {
    std::span<std::byte const> remaining;
    bool started = false;

    auto next() -> dacoexec::tar::next_file {
        using namespace dacoexec::tar;
        if (started) return next_file::success({});
        started = true;
        return next_file::success(file{.name_ = "message", .size_ = remaining.size()});
    }

    auto operator()(std::span<std::byte> page) -> dacoexec::read_result {
        auto count = std::min(page.size(), remaining.size());
        std::ranges::copy(remaining.first(count), page.begin());
        remaining = remaining.subspan(count);
        return {.count_ = count, .final_ = remaining.empty()};
    }
};

auto write_one(std::span<std::byte const> message, dacoexec::encode_sink auto &sink) {
    namespace tar = dacoexec::tar;
    return tar::encode(source{message}, sink, {.compression_ = tar::compression::gzip});
}
```

Each regular file requires exactly the declared bytes and a final read,
including an empty file. EOF may accompany the last bytes or a separate
probe. Directories require size zero and have no source reads. The
writer buffers a bounded header and optional pax records. Compressed
writing adds the native encoder's block allocations. Allocation errors
may propagate. A short write or source failure terminates the operation.
Only a successful `encode_status::complete` certifies the sink. On
cancellation, statistics count accepted file bytes, physical output and
entries accepted from the provider.

## Limits and supported variants

| Limit | Meaning |
| --- | --- |
| `max_input_bytes_`, `max_output_bytes_` | Reader physical input and selected file output. Writer total file input and physical output |
| `max_archive_bytes_` | TAR bytes including headers, padding, terminal records and any extra zero blocks |
| `max_entry_bytes_` | Every member, including skipped members |
| `max_entries_` | Regular files and directories, default 1,000,000 |
| `max_metadata_bytes_` | Header blocks, pax data, padding and terminal records, default 64 MiB |
| `max_name_bytes_`, `max_pax_record_bytes_` | Name and individual pax record, hard ceilings of 4096 and 8192 bytes |

Other byte limits default to the maximum unsigned 64-bit count. Use
`Decoder::workspace_size()` to size scratch. Raw TAR and gzip require
none. For bzip2, pass a writable byte span as the third reset argument,
disjoint from input and output and live until termination or another
reset. No extra alignment is required.

- Octal fields including the checksum require a trailing space or NUL.
  The parser checks the unsigned header checksum, the
  ustar signature, zero padding and at least two terminal zero records.
  Trailing zero blocks must be complete. Unknown member types fail.
- The writer splits paths at a slash into up to 155 prefix bytes and
  100 name bytes. With `pax_ = true`, unrepresentable names, sizes or
  timestamps use an `x` header. The reader accepts global `g` and local
  `x` headers. Global values persist. Local values override them for
  one ordinary member. Later assignments win and an empty value clears
  the inherited assignment, restoring the ustar field. Interleaving
  global headers within pending local headers is rejected.
- Supported pax keys are `path`, `size` and nonnegative `mtime`.
  Fractional seconds are discarded. Keywords and interpreted values
  reject embedded NULs. Unknown metadata values can contain binary data
  and are skipped by the declared record length. Names are bytes with
  no transcoding.
- GNU headers, binary numeric fields, GNU long names, sparse files,
  hard links, symbolic links, devices and FIFOs are unsupported.
  GNU tar can exchange archives using `--format=ustar` or `--format=pax`.

See the [independent checks and seed provenance](../test/interop/README.md#tar).
