#!/bin/sh
# Run from the repository root with the pinned checkout at out/fse-reference.
set -eu
lib=out/fse-reference/lib
(cd "$lib" && sha256sum --check ../../../test/fixtures/fse/sources.sha256)
"${CC:-cc}" -std=c99 -O2 -I"$lib" test/interop/fse/reference.c \
  "$lib"/fse_compress.c "$lib"/fse_decompress.c "$lib"/hist.c \
  "$lib"/entropy_common.c -o out/fse-tool
