"""Offline baseline and targeted external-format failures for the release matrix."""
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
import tempfile
import zlib


ROOT = Path(__file__).resolve().parents[2]


def baseline():
    for line in (ROOT / "test/fixtures/native-v1.sha256").read_text().splitlines():
        digest, name = line.split()
        if sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            raise AssertionError(f"Native fixture changed since e0ff897: {name}")


def check(cli, work):
    source, target = work / "wire", work / "plain"
    plain = b"RFC 1951" * 1000
    target.write_bytes(plain)

    def reject(wire, fmt):
        source.write_bytes(wire)
        proc = subprocess.run([cli, "decompress", "--force", "--format", fmt, source, target],
                              capture_output=True)
        if proc.returncode <= 0 or target.read_bytes() != plain or b"[dacoexec:" not in proc.stderr:
            raise AssertionError((fmt, proc.stderr))

    # These specific wrapper headers cannot start these other streams. Raw
    # streams in general need not reject bytes produced by another encoder.
    for fmt in ("deflate", "zlib", "gzip"):
        subprocess.run([cli, "compress", "--force", "--algorithm", fmt, target, source], check=True)
        wire = source.read_bytes()
        for other in {"deflate", "zlib", "gzip"} - {fmt}:
            reject(wire, other)
        if fmt == "gzip":
            if wire[-8:-4] != zlib.crc32(plain).to_bytes(4, "little"):
                raise AssertionError("Wrong gzip checksum")
            body = wire[10:-8]
        elif fmt == "zlib":
            if wire[-4:] != zlib.adler32(plain).to_bytes(4, "big"):
                raise AssertionError("Wrong zlib checksum")
            body = wire[2:-4]
        else:
            body = wire
        decoder = zlib.decompressobj(-15)
        if decoder.decompress(body) != plain or decoder.unused_data or not decoder.eof:
            raise AssertionError(fmt)
    # Legacy LZ4 magic, invalid stream identifier, reserved BZh level.
    reject(bytes.fromhex("02214c18"), "lz4")
    reject(b"\xff\x06\0\0sNaPp!", "snappy")
    reject(b"BZh0", "bzip2")


if __name__ == "__main__":
    baseline()
    with tempfile.TemporaryDirectory() as directory:
        check(sys.argv[1], Path(directory))
