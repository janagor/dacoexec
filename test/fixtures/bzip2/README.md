# bzip2 reference fixtures

Generated with the [Julian Seward bzip2 1.0.8 release](https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz)
(bzip2 license, see LICENSE in the tarball), Clang 22.1.5 on Linux and
CPython 3.13.13 (PSF license). The generator requires the reference
executable and Python bz2 to produce identical bytes and checks the
plaintext with Python. Offline C++ tests use just the resulting files.

```sh
curl -fsSL https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz -o out/pr32.tar.gz
echo 'ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269  out/pr32.tar.gz' | sha256sum --check
tar -xzf out/pr32.tar.gz -C out
make -C out/bzip2-1.0.8 bzip2 CC=clang CFLAGS=-O2
python3 test/fixtures/bzip2/generate.py out/bzip2-1.0.8/bzip2
```

All offsets are zero-based bits. The [wire profile](../../../docs/bzip2.md)
defines the fields.

* `empty` has only BZh9 and the end record. `single` encodes one ASCII A
  at level 1. The block starts at 32 with CRC 81b02d8b at 80, randomized
  flag zero at 112 and primary row zero at 113. Both alphabet masks
  occupy bits 137–168 together. Two groups at 169 and one selector at
  172 precede the unary zero at 187. Both tables (188 and 198) encode
  lengths 2,2,1. At 208, bits 100 select RUNA and EOB. The end record
  starts at 211 and repeats the CRC. Five pad bits follow.
* `level1` through `level9` each expand to four ascending 0–255 cycles.
  Primary row 3, four groups at 409, sixteen selectors and end bit
  offset 4379 exercise a changing model.
* `multi` expands to 70000 copies of abc. Three level-1 blocks start at
  32, 298 and 564 with primary rows 33326, 33326 and 3345. The end
  marker starts at 812.
* `runs` expands to 255001 copies of Z, with primary row 1000 and end
  offset 267. `concat` is two repetitions of empty followed by single,
  yielding AA.

```text
d3dda84eb03b9738d118eb2be78e246106900493c0ae07819ad60815134a8058  test/fixtures/bzip2/empty.bz2
7e4a4b1dc389021cbc608b83cd7f585351d600fe95cfd37289da4ab52313e91f  test/fixtures/bzip2/single.bz2
c56a01cc73b3406fa37c731431a3589738b4b97d2274a773b9b73b886ab52430  test/fixtures/bzip2/runs.bz2
7ac9245a9ae9477ca623bc8821b9b86b9b82e0a90c077550ef3b1ad017373558  test/fixtures/bzip2/multi.bz2
e3f2041864dfe342dbbc2ba65449edaf37223e509b94dce5365f4efc933daae2  test/fixtures/bzip2/level1.bz2
d001d351f76ae6fdaccb90e235a63001a0e5afd8f36ed265fd681dbffbb67103  test/fixtures/bzip2/level2.bz2
03fb67003c1a99261786a93d8a84affa5a9f6bc360ad49c71e5c424c0776160c  test/fixtures/bzip2/level3.bz2
ac0f2465b377a76adb9b4b75f1c223926fc925d5c922a38ef0208ec746a8bea7  test/fixtures/bzip2/level4.bz2
462bd38b94b1eef25cce31902011b0690a4bc81d13d587260e5c2c50028a4aa2  test/fixtures/bzip2/level5.bz2
49707967fbbb0b5cc730d7c77277f776c3d44cd4b5ef3f8089909bd1e39f640f  test/fixtures/bzip2/level6.bz2
9c2c8a7a89bf20eec1f9e368fcc48a85a93688bea1880492bbbf8c2d7a1fe2d1  test/fixtures/bzip2/level7.bz2
ae858189d926e8742e4e2cae5049a00c63b39ae93eee6e37b37a364b83af7f46  test/fixtures/bzip2/level8.bz2
a416c3bcb491efb1aa4a239f19d1fd62e88017c921c4e0bf82a64515b2101d55  test/fixtures/bzip2/level9.bz2
cdb4dcdf985a5d1386b049cfa21e4aa791c49d2cd556b600f11e4bf9f93bdced  test/fixtures/bzip2/concat.bz2
```
