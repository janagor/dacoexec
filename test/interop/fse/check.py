"""Cross-decode independent FSE blocks and extracted DFE1 bodies."""
import sys
from pathlib import Path
from struct import unpack_from
from subprocess import run
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "fixtures" / "fse"))
from generate import archive, compress, sample


def check(cli, log, work):
    data = sample(log)
    source = work / "plain"
    encoded = work / "encoded"
    restored = work / "restored"
    extracted = work / "body"
    source.write_bytes(data)
    encoded.write_bytes(archive(data, compress(data, log)))
    run([cli, "decompress", "--force", encoded, restored], check=True)
    assert restored.read_bytes() == data

    run([cli, "compress", "--algorithm", "fse", "--force", source, encoded], check=True)
    wire = encoded.read_bytes()
    tag, count, size = unpack_from("<BII", wire, 8)
    assert tag == 1 and count == len(data) and len(wire) == size + 34
    body = wire[21:21 + size]
    assert (body[0] & 15) == 5  # fixed log 10
    extracted.write_bytes(body)
    run(["out/fse-tool", "verify", source, extracted], check=True)
    print(f"Cross-decoded log {log}, {len(data)} bytes")


with TemporaryDirectory() as directory:
    for precision in range(5, 13):
        check(sys.argv[1], precision, Path(directory))
