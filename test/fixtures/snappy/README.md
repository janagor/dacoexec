# Go Snappy fixtures

Generated with Go 1.27.3 on Linux amd64 using
[Go Snappy v1.0.0](https://github.com/golang/snappy/tree/43d5d4cd4e0e3390b0b645d5c3ef1187642403d8)
(BSD 3-Clause). The module hash is
`h1:Oy607GVXHs7RtbggtPBnr2RmDArIsAefDwvrdWvRhGs=`.
The pinned dependency is needed only for regeneration and live comparisons.

For 100 repetitions of ASCII `abc`, the raw block is

```text
ac 02 08 61 62 63 fe 03 00 fe 03 00 fe 03 00 fe 03 00 a2 03 00
```

The framed form prepends these bytes to that block.

```text
ff 06 00 00 73 4e 61 50 70 59 00 19 00 00 cc cf 89 c7
```

From the repository root in Bash, regenerate both fixtures and fuzz seeds.

```bash
mkdir -p out
(cd test/interop/snappy && go build -mod=readonly -trimpath -o ../../../out/pr26-go .)
for mode in frame encode; do
  printf 'abc%.0s' {1..100} | out/pr26-go "$mode" >test/fixtures/snappy/"$mode".bin
done
cp test/fixtures/snappy/encode.bin fuzz_test/corpus/snappy_decoder/valid
cp test/fixtures/snappy/frame.bin fuzz_test/corpus/snappy_frame_decoder/valid
printf '\005\000A\001\000' >fuzz_test/corpus/snappy_decoder/offset
printf '\377\377\377\377\020' >fuzz_test/corpus/snappy_decoder/size
printf '\377\006\000\000sNaPpY\376\001\000\000' >fuzz_test/corpus/snappy_frame_decoder/padding
printf '\377\006\000\000sNaPpY\001\004\000\000\000\000\000\000' >fuzz_test/corpus/snappy_frame_decoder/checksum
for target in snappy_round_trip snappy_frame_round_trip; do printf 'abc%.0s' {1..100} >fuzz_test/corpus/$target/repeat; done
```

Configure CMake with `-Ddacoexec_BUILD_TESTS=ON -Ddacoexec_TEST_GO_SNAPPY=ON`
on Linux. Build `dacoexec_snappy_interop` and run
`ctest --test-dir build -R '^interop[.]snappy$' --no-tests=error` in the
chosen build tree. This tests each decoder against the other encoder.
Go's writer emits no bytes if closed without data. For empty framed input
the check runs only from dacoexec to Go, with the identifier alone.

```text
11a8f34fce1afbc8f2ca8a848edc1939a000eab388fce41cda77f5138f924c9b  test/fixtures/snappy/encode.bin
a38d4bcf616b36d7a9ce745ec384b96be3031f887b060a2a543dd0550a92fceb  test/fixtures/snappy/frame.bin
4557a22aa18efd438048278d167c56518b35108ae1c5d925a2bb40241b4893ea  test/interop/snappy/go.sum
833c16cb52964a799bb92f4b4dffa71d5860fbdc4912b714b9a45cbc13274bb8  test/interop/snappy/main.go
```
