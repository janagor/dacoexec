# Incremental decoding

## Reference baseline

The starting point is dacoexec 0.0.2 at
`28354494da5fd530e665fd7bfad86cd2499c1e34`. The reference run used
Linux x86-64, the Clang shell from the locked Nix flake (Clang 22.1.5,
CMake 4.1.2 and Ninja 1.13.2), C++20 with extensions disabled. The
ordinary installed consumer passed after copying the installation to a
different prefix. Reproduce in `nix develop .#clang` with these commands.

```sh
cmake -S . -B out/core -G Ninja -Ddacoexec_BUILD_TESTS=OFF -Ddacoexec_INSTALL=ON
cmake -DSOURCE_DIR="$PWD" -DBUILD_DIR="$PWD/out/core" -DGENERATOR=Ninja \
  -P test/cmake/run_install_consumer.cmake
```

This checks the header-only core with CLI, execution, fuzzing and
benchmarks disabled. Native regressions use the `unixlike-clang-debug`
and `unixlike-gcc-debug` presets with tests, installation and CLI enabled
and the matching `test-` presets. Keep `unixlike-clang-fuzz` separate.
Use cached copies of the dependencies pinned in Dependencies.cmake for
offline builds. None is needed by a core-only consumer.

### Provenance

The tracked history lists Jan Aleksander Górski, Jan Górski and Template
Janitor. Authorship alone does not establish ownership or permissions.
There is no tracked project license at the reference revision. Confirm
terms for the library and fixtures with the owner before redistribution.

The [DRL1 vectors](../test/fixtures/rle/README.md) were hand-packed with
Python. Raw DEFLATE examples are hand-packed in the inflate tests.
The [zlib](../test/fixtures/zlib/README.md) and
[gzip](../test/fixtures/gzip/README.md) vectors were generated with
CPython 3.13.13 (PSF license) and zlib 1.3.2 (zlib license). The linked
records include generation instructions. These tool licenses do not
establish redistribution terms for the repository or its test data.
