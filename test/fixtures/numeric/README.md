# Numeric shuffle fixtures

These three 18-byte blocks follow the [worked example](../../../docs/numeric.md).
The source is hand-authored for dacoexec at baseline
`e0ff897389bf8972578694f0404c07c30dc7d516`. No external code or data is
required. The bytes and generation snippet use the same terms as the rest
of the dacoexec tests. No third-party license applies.

Run in this directory with CPython 3.13.13 and no extra flags. The hex
literals are the exact expected bytes for nine two-byte elements.

```sh
python3 - <<'PY'
from pathlib import Path
Path('words.bin').write_bytes(bytes.fromhex('01 81 00 00 01 02 00 00 00 00 00 00 00 02 00 00 aa bb'))
Path('bytes.bin').write_bytes(bytes.fromhex('01 00 01 00 00 00 00 00 aa 81 00 02 00 00 00 02 00 bb'))
Path('bits.bin').write_bytes(bytes.fromhex('05 00 00 00 00 00 00 00 01 44 00 00 00 00 00 01 aa bb'))
PY
sha256sum *.bin
```

```text
447794391f8a19b128231cc29420190f294afa0af2a2b937a865b5b9c76e8b83  bits.bin
60b53bd48f6ab8d3494a6cd7506da09fcfec5e78de7f11e1f80aba9d7deeae5a  bytes.bin
fb2588e0e412e4c26db6bee08d3603f497668dc126911fed6ca4e8a07186987b  words.bin
```
