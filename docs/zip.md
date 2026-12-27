# ZIP archives

Use `<dacoexec/zip/decoder.hpp>` for seekable reading and `<dacoexec/zip/encoder.hpp>`
for writing. The [installed example](../test/fixtures/install_consumer/zip_header.cpp)
creates a two-entry archive in memory, lists duplicate names and reads the
second by index.

## CLI

```sh
dacoexec zip-create example.zip --store photo.jpg --deflate notes.txt
dacoexec zip-list example.zip
dacoexec zip-read example.zip 1 notes-copy.txt --max-output-size 1048576
```

Creation accepts zero or more files per method. Store entries precede
Deflate entries. Only the basename goes into the ZIP. Add `--zip64` to
select wide output before writing a large file. Listing prints zero-based
index, uncompressed size, kind and escaped name bytes separated by tabs.
Reading requires a regular file and an explicit destination. Only the chosen
entry is decoded. The CLI never turns a member name into an output path.
Both writers use [temporary publication](../src/cli/temporary_output.hpp)
and require `--force` to replace an existing file in a trusted directory.

## Reading

1. Keep the same immutable byte source for listing and extraction. Use
   `archive::memory_source{bytes}` or supply a nonthrowing callback taking
   an absolute `std::uint64_t` offset and a writable byte span. Return
   `read_result` with the count, physical EOF flag and failure flag. Short
   reads resume at the next byte. An empty nonfinal read is an error.
2. Call `zip::index::reset(extent, limits)`, then `step(source, work)`
   until `zip::index_status::done`. Check the result for errors first.
   Resume on `yielded`. On `entry`, inspect `current()`. The name span is
   borrowed until the next index operation. Raw DOS date and time occupy
   the high and low halves of `info_.modified_->value_`. Listing checks
   directory structure. It leaves local headers and CRCs unverified.
3. At the selected index call `zip::decoder::reset(index.current(), limits)`.
   It copies the name and metadata. Finish listing to validate the rest of
   the directory before publishing anything. Then call
   `decoder.step(source, output, work)`, consume `progress().written_`
   provisional bytes and supply another span after `need_output` or
   `yielded`. Failure and `cancel()` are terminal until reset. Discard all
   provisional bytes unless the result is `step_status::done`.
4. On completion `metadata().verified_` is true, `verified_bytes_` counts the CRC-checked plaintext and
   `end_offset()` points past the compressed data and optional descriptor.
   Progress input counts and logical bits refer to the entry payload.
   Errors with positions use absolute archive bits. A location that cannot
   be represented in 64 bits is omitted.

The selected reader revisits the directory under the same work quota
to determine the nearest higher local header offset. This bounds the
payload and descriptor independently of central record order, without
storing a table of every entry. The reader checks the local name, method, flags, sizes, compressed extent
and descriptor against the central record. Method 8 gives the existing raw
DEFLATE decoder exactly the declared range, including the final signal.
The index and decoder contain their own fixed buffers. No external scratch
or allocation is required. Allow space for both objects, particularly on
small stacks. `sizeof(zip::index)` and `sizeof(zip::decoder)` give their
exact requirements for the current ABI. A work unit runs at most one
4096-byte source read, a bounded metadata operation (one record, with up
to 65,535 bytes each of name and extra fields), one Store page or one unit
of the raw decoder. Zero work terminates the operation with an error.
The reader retains no input or output page pointers.

## Writing

Construct `zip::writer<decltype(sink)> writer(sink, options, stop)` over an
[encoder sink](encoding.md). Keep the sink alive through `finish()`.
Call `writer.add(name, source, zip::method::store)` or
`writer.add(name, source, zip::method::deflate)` with a fresh encoder source
for each member. For a directory, use Store, a trailing slash and an empty
source. Names are caller-supplied bytes without NUL. Each call borrows
the name and source until it returns. Check every result and
`encode_status::complete`. Only `finish()` writes the directory and
certifies the whole archive. A short write or a failed or cancelled entry
ends the writer. `progress().output_bytes_` counts the actual accepted
wire prefix including partial writes.

The native writer allocates directory storage proportional to the entry
count and names, plus the existing bounded DEFLATE block workspace.
It computes CRC32 while reading, then sends a signed descriptor without
seeking. ZIP32 is the default and supports up to 65,535 entries. Set `encode_options::zip64_` to write wide
local and central fields, descriptors, end record and locator.
No automatic promotion occurs after a local header has been emitted.

## Limits and profile

`zip::limits` defaults to one million entries, 64 MiB of directory metadata
and unrestricted 64-bit input and output counts. For reading, input limits
bound the physical archive, output limits apply per selected entry, and
the metadata limit bounds the directory through EOF and separately each
selected local header with name and extra fields. For writing, input is
aggregate plaintext, output is aggregate wire bytes and metadata is the
serialized directory including end records. Configure smaller limits when
processing untrusted inputs.

| Operation | Supported profile |
| --- | --- |
| Read | Single disk, ZIP32 or fixed ZIP64 end records, Store and Deflate, signed or unsigned descriptors, comments, regular files and directories |
| Write | Single disk, ZIP32 or explicit ZIP64, Store and Deflate, signed descriptors, regular files and directories, DOS epoch timestamps |

Encryption, multi-volume archives, special files, unsupported methods and
flags, ZIP64 extensible data, directory signatures, streaming reads without
a seekable source, bulk extraction and path normalization are outside this
profile. The index does not prove that unrelated payloads or names are
safe for filesystem extraction. CRC32 detects corruption and provides no
authentication.

The wire layout follows [PKWARE APPNOTE sections 4.3 and 4.5](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT).
See [interoperability checks](../test/interop/README.md#zip) for fixture
provenance and independent consumers.
