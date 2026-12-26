"""Cross-check native frames with the independent zstd CLI."""
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile


def samples():
    yield "empty", b""
    yield "literal", b"abc"
    yield "sequence", b"ABCD" * 130
    yield "entropy", bytes(random.Random(371).choices(range(77), k=4000))
    yield "interleaved", bytes(random.Random(429).choices(range(6), k=8000))


def seeds(zstd):
    for name, data in samples():
        encoded = subprocess.run([zstd, "-q", "--check", "-c", "--stream-size=" + str(len(data))],
                                 input=data, capture_output=True, check=True).stdout
        yield name, encoded


def blocks(wire):
    # The native writer uses an unknown content size and a 128 KiB window.
    assert wire[:6] == bytes.fromhex("28b52ffd0438")
    pos = 6
    while True:
        tag = int.from_bytes(wire[pos:pos + 3], "little")
        pos += 3
        size, kind = tag >> 3, (tag >> 1) & 3
        assert size <= 131072 and kind <= 2
        stored = 1 if kind == 1 else size
        yield kind, wire[pos:pos + stored]
        pos += stored
        if tag & 1:
            assert pos + 4 == len(wire)
            return


def main():
    cli = Path(sys.argv[1]).resolve()
    zstd = shutil.which("zstd")
    fixtures = Path(__file__).resolve().parents[2] / "fuzz_test" / "corpus" / "zstd_decoder"
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        plain = work / "plain"
        wire = work / "frame.zst"
        output = work / "decoded"

        def run(*args, fail=False):
            result = subprocess.run([cli, *args], cwd=work, capture_output=True, timeout=60)
            if result.returncode != int(fail):
                raise AssertionError((args, result))
            return result.stderr

        create = ["compress", "--algorithm", "zstd", "--force", plain.name, wire.name]
        read = ["decompress", "--format", "zstd", "--force", wire.name, output.name]
        for name, data in samples():
            wire.write_bytes((fixtures / name).read_bytes())
            run(*read, "--max-output-size", str(len(data)))
            assert output.read_bytes() == data

        def cross(data, size=131072):
            plain.write_bytes(data)
            run(*create, "--block-size", str(size))
            encoded = wire.read_bytes()
            run(*read)
            assert output.read_bytes() == data
            if zstd:
                decoded = subprocess.run([zstd, "-d", "-q", "-c"], input=encoded,
                                         capture_output=True, check=True).stdout
                assert decoded == data
            return list(blocks(encoded))

        assert cross(b"") == [(0, b"")]
        assert cross(b"abc") == [(0, b"abc")]
        assert cross(b"\xff" * 8000) == [(1, b"\xff")]
        assert cross(b"ABCD" * 300)[0][0] == 2
        # A small alphabet and a short literal-only block choose the Huffman path.
        for length in (224, 12000):
            data = bytes(random.Random(439).choices(range(32), k=length))
            kind, body = cross(data)[0]
            assert kind == 2 and body[0] & 3 == 2
            assert bool(body[0] & 12) == (length > 1023)
        prefix = random.Random(18).randbytes(8192)
        first, second = cross(prefix * 2, len(prefix))
        assert first[0] == 0 and second[0] == 2 and len(second[1]) < 32
        cross(random.Random(66).randbytes(131072) * 2)

        if zstd:
            # Unknown and known sizes, distinct compression levels and checksum policies.
            data = bytes(random.Random(302).choices(range(11), k=280000))
            for level in ("-1", "-7", "-16"):
                for options in (["--check"], ["--no-check", f"--stream-size={len(data)}"]):
                    reference = subprocess.run([zstd, "-q", "-c", level, *options],
                                               input=data, capture_output=True, check=True).stdout
                    wire.write_bytes(reference)
                    run(*read)
                    assert output.read_bytes() == data

        frame = (fixtures / "sequence").read_bytes()
        skip = bytes.fromhex("5f2a4d1804000000") + b"meta"
        wire.write_bytes(skip + frame + frame + skip)
        run(*read, "--max-output-size", "1040")
        before = output.read_bytes()
        assert before == b"ABCD" * 260
        run(*read, "--max-output-size", "1039", fail=True)
        for bad in (frame[:-1], frame + frame[:-1] + bytes([frame[-1] ^ 1]),
                    skip[:-1], frame + b"x", bytes.fromhex("28b52ffd00ff010000")):
            wire.write_bytes(bad)
            run(*read, fail=True)
            assert output.read_bytes() == before
        wire.write_bytes(bytes.fromhex("28b52ffd210100010000"))
        assert b"dictionaries" in run(*read, fail=True)
        assert output.read_bytes() == before
        assert not list(work.glob("*.tmp.*"))
    print("Zstandard reference checks passed" if zstd else "Checked committed libzstd seeds and native wire fields")


if __name__ == "__main__":
    main()
