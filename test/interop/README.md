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
