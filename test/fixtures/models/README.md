# DCR1 and DPC1 reference frames

The [generator](generate.py) adapts the independent DPP1 fixture code
from repository revision `c9d2e9ca7fb33e83e595537c136180cbcee9f9c5`.
It uses map counts, exclusion sets and an arbitrary-precision lower
endpoint. It writes one big-endian integer per range payload. The source
and fixtures are repository material under the same terms as the project.
The source digest below pins this version. Run from the repository root
with CPython 3.13.13 (PSF license) and zlib 1.3.2 (zlib license) without
interpreter flags.

```sh
python3 test/fixtures/models/generate.py
sha256sum test/fixtures/models/{generate.py,*.bin}
```

Empty archives have only the header and END. RAW contains ASCII Z.
Each compressed archive stores eight repetitions of ASCII
`ABXCBYABZABYABXABZ`. The generator also writes decoder seeds with both
tags, unknown tag 03, four-byte initializations and surplus range bytes.
The models round-trip seed is the same plaintext. The CLI smoke test uses
the printed 32-A frame followed by a RAW tag. The other printed lengths
are exact ties with the range payload for runs of A.

Expected archive bytes in hex

```text
context_range-empty.bin 4443523100000000ff000000000000000000000000
context_range-raw.bin 44435231000000000001000000010000006757bc595aff000000000000000000000000
ppm-c.bin 445043310000000001900000001a000000976f2c7e0041a0f689118d5d6d0f55372d29859958f174b6af9f5586288bff000000000000000000000000
ppm-d.bin 4450433100000000029000000019000000976f2c7e0041a0f689119ff7bfcd5ad10ae2efdba27690d0b40408a700ff000000000000000000000000
ppm3-empty.bin 4450433100000000ff000000000000000000000000
ppm3-raw.bin 44504331000000000001000000010000006757bc595aff000000000000000000000000
range1.bin 4443523100000000019000000061000000976f2c7e00414258020001a418beeac254b62dec3051b6ca455010c44c9183fd2aa06126e62ed15d885b73486e7fd7d557e29e4ba4f4faab3791cb2edbd49bfe7851616eec3aed705c079519be6c9767a5bd78420e1d30871b7b4b9eef509b3f2f2d1194d4ff000000000000000000000000
range2.bin 444352310000000002900000006a000000976f2c7e00414258020000fe0001a519a1f46def50b997b1ef964a9acdfb21e6793f47d19d134860c5d9554a74da57e5640e11ac8bde4811671206d989b49394dfa20b05f67e0fb2ce2ea4ab5c53a7f402bb714b1eb8a2691129225b94626e0809ffd737581552b555d63d403c00ff000000000000000000000000
```

```text
44f713a6205bbf2f893f6cef9804c333c30383f513e11025768d28432007d488  test/fixtures/models/generate.py
30347c46f201f95448187c6a61123c746a9c2896814438ee72336bc215e90d4d  test/fixtures/models/context_range-empty.bin
7876d360c07b380b273161369ec99135918c8d9148095674e0c05d22bed4064e  test/fixtures/models/context_range-raw.bin
1d56b6aad7e967244dcd8967f4553a09dd586d2c29abb9810b6fe15eeed0ef4f  test/fixtures/models/ppm-c.bin
00c988de4d68bda48418fc55c97122dd77b96d3871279f6d0753da9a84ec170a  test/fixtures/models/ppm-d.bin
ead0f59ace2ae884ff7c25d9b13364dbc16a223406db403793708dcfd1dde826  test/fixtures/models/ppm3-empty.bin
e9d6cbf0510cc8aec8a6e89628752f2af681a45a17c08d8d1fd42bd08dd8f411  test/fixtures/models/ppm3-raw.bin
67cb4e4fa7fda5185ef9e38058e3365d657660739a05460536a470bf885d3c2f  test/fixtures/models/range1.bin
6c6939c3783d6f79120434ee3250260b13983340fb4cbb488739dafe10597ad9  test/fixtures/models/range2.bin
```
