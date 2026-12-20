# Simple-8b numeric reference

[InfluxDB v1.8.10](https://github.com/influxdata/influxdb/blob/688e697c51fd5353725da078555adbeff0363d01/pkg/encoding/simple8b/encoding.go)
is MIT licensed. The pinned module hash is
`h1:a4wLNWRE9ooQnq0jCfKtowX1SWtQsxYp4hW3QHEXaTA=`
and the SHA-256 of `encoding.go` is
`f8bf0d666a4c4df71c6d6f239bb27a06a47c257edc0b72b7d8d31a88dc92528e`.

`selectors.txt` has one record per selector in ascending order. Each
line gives an input count, that many unsigned values, an output count
and the decimal numeric word from `simple8b.EncodeAll`. For example,
the first two expected words are 0 and 1152921504606846976. The expected
bytes are eight zeros and `00 00 00 00 00 00 00 10` respectively.
The offline tests compare numbers first and then verify the little-endian
bytes independently. In the fixed and frame tests the expected bytes are
computed bit by bit or written explicitly in `test/packing_tests.cpp`.

Generated with Go 1.27.3 on Linux amd64. From the repository root run

```sh
(cd test/interop/simple8b && go run -mod=readonly .) >test/fixtures/packing/selectors.txt
```

For the live Linux comparison configure with `-Ddacoexec_BUILD_TESTS=ON`
and `-Ddacoexec_TEST_GO_SIMPLE8B=ON`. Build `dacoexec_simple8b_interop`
and run `ctest --test-dir build -R '^interop[.]simple8b$' --no-tests=error`
using your build directory. This also covers mixed runs and seeded
multiword cases for each input width from 1 through 60.

Recreate the fuzz seeds with Python 3.13 from the repository root.

```python
from pathlib import Path
directory = Path("fuzz_test/corpus/packing_decoder")
for name, data in {
    "fixed": "03 03 00 d1 01",
    "padding": "03 03 00 d1 81",
    "zero-limit": "00 01 20",
    "frame": "00 03 00 01 01 00 00 00 00 00 00 02 32",
    "overflow": "00 02 00 ff ff ff ff ff ff ff ff 01 02",
    "ones": "00 f0 00 00 00 00 00 00 00 00 00",
    "unused": "00 08 00 00 00 00 00 00 00 00 81",
}.items():
    (directory/name).write_bytes(bytes.fromhex(data))
directory = directory.with_name("packing_round_trip")
(directory/"runs").write_bytes(b"\x01" + (1).to_bytes(8, "big")*361)
(directory/"full").write_bytes(b"\x40" + bytes(range(256))*5)
```

```text
3181548e2b3d32cfbbb0615285e745a87943fb6a63dae6befb72516cc1fea1b8  test/fixtures/packing/selectors.txt
9445f8cc2856cf5775c1d58dfcd8aee06c6887c4b4819862cf3ae9910fea8568  test/interop/simple8b/go.mod
8723cbcae29ae30bbd89b30b0ebc761a5fd3ad264f843b7aee45cf52803ab379  test/interop/simple8b/go.sum
2d413cdf18d870cb09f973657bdd32a2782e5a9f64f76456079f4a44784fb63f  test/interop/simple8b/main.go
```
