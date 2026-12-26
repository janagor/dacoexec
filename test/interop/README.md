# Live release checks

The offline fixture tests build without upstream libraries. With the CLI
and Python interpreter, CTest also executes the README command pairs,
checks selector help, and verifies the 56 native archive hashes in
[the manifest](../fixtures/native-v1.sha256). Those are the native files
under `test/fixtures` and `fuzz_test/corpus/ans_decoder` at
`e0ff897389bf8972578694f0404c07c30dc7d516`. From the repository root,
`sha256sum --check test/fixtures/native-v1.sha256` repeats that check.

For the full Linux suite use the source revisions and bzip2 tarball hash
in [CI](../../.github/workflows/ci.yml). Place the liblz4, liblzf, FSE
and bzip2 trees under `out/` as shown below. Use Python 3.9 or later
with bz2 and zlib enabled, and Go with access to the modules pinned by
the Snappy and Simple-8b go.sum files.

```sh
sh test/interop/fse/build.sh
make -C out/bzip2-1.0.8 bzip2
cmake -S . -B out/interop -G Ninja -Ddacoexec_BUILD_CLI=ON -Ddacoexec_BUILD_TESTS=ON \
  -Ddacoexec_LIBLZ4_SOURCE_DIR="$PWD/out/liblz4" -Ddacoexec_LIBLZF_SOURCE_DIR="$PWD/out/liblzf" \
  -Ddacoexec_TEST_FSE=ON -Ddacoexec_BZIP2_EXECUTABLE="$PWD/out/bzip2-1.0.8/bzip2" \
  -Ddacoexec_TEST_GO_SNAPPY=ON -Ddacoexec_TEST_GO_SIMPLE8B=ON -Ddacoexec_REQUIRE_RELEASE_INTEROP=ON
cmake --build out/interop
ctest --test-dir out/interop -R '^(interop[.]|cli[.])' --output-on-failure --no-tests=error
```

The required mode fails configuration for missing test registrations
or reference tools. Each live codec comparison checks decoded bytes both
ways. The FSE reference sees extracted compressed bodies only. The Go
Snappy writer emits no bytes on empty input, so that one framed case
runs from C++ to Go only. Each external decoder has specific rejection
examples. Bare formats may accept overlapping sets of byte strings.

## ZIP

Run `python3 test/interop/zip_archive.py path/to/dacoexec path/to/dacoexec_zip_interop` or CTest
`interop.zip`. Python 3.13.13 `zipfile` creates the independent fixtures,
including a sparse file with a local offset above 4 GiB. Info-ZIP Zip
3.0 and UnZip 6.00 also cross-read when available. The archive payloads
and fuzz seeds are original test data, redistributable with this project.
No reference tool code is shipped. To regenerate the hand-checked seed
from the repository root, run

```sh
python3 -B -c 'import runpy, pathlib; pathlib.Path("fuzz_test/corpus/zip_decoder/two.zip").write_bytes(runpy.run_path("test/interop/zip_archive.py")["fixture"]())'
```

The two local headers begin at bytes 0 and 34. The raw DEFLATE body is
`ab a8 ac 02 00` at 65, immediately followed by the directory at 70.
The two 47-byte directory records end at 164. The 22-byte end record
finishes at 186. The same bytes exercise the exception-disabled and
allocation probes.
