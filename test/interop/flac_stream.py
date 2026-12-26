"""Cross-decode synthetic signed PCM with the flake's FLAC command line."""
import hashlib
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile


def seeds():
    yield "ramp", b"".join((i // 2 - 256).to_bytes(2, "little", signed=True) for i in range(512))
    yield "silence", bytes(64)
    yield "noise", bytes((i * 177) % 256 for i in range(256))


def reference(source, wire, channels=2, depth=16, rate=44100, level=8, metadata=False):
    flags = [] if metadata else ["--no-padding", "--no-seektable"]
    subprocess.run(["flac", f"-{level}", "-s", "--force-raw-format", "--endian=little",
                    "--sign=signed", f"--channels={channels}", f"--bps={depth}",
                    f"--sample-rate={rate}", *flags, "-f", "-o", wire, source], check=True)


def samples():
    for _, plain in seeds():
        yield 2, 16, 44100, plain
    random_bytes = random.Random(606)
    for channels in range(1, 9):
        for depth in (8, 16, 24, 32):
            rate = [8000, 12345, 48000, 96000][channels % 4]
            width = depth // 8
            bound = 1 << (depth - 1)
            data = bytearray()
            for index in range(4283):
                for channel in range(channels):
                    if index < 3:
                        value = (-bound, 0, bound - 1)[(channel + index) % 3]
                    elif index < 4096:
                        value = ((index * index // 16 + channel) % (bound // 8)
                                 + random_bytes.randrange(-2, 3)) * 4
                    else:
                        value = random_bytes.randrange(-bound, bound)
                    data.extend(value.to_bytes(width, "little", signed=True))
            yield channels, depth, rate, bytes(data)


def main():
    if not shutil.which("flac"):
        print("FLAC interoperability needs nix develop .#flac-reference")
        return 77
    cli = Path(sys.argv[1]).resolve()
    corpus = Path(__file__).resolve().parents[2] / "fuzz_test/corpus/flac_decoder"
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        wire = root / "stream.flac"
        source = root / "source.raw"
        output = root / "output.raw"

        def run(*args, fail=False):
            result = subprocess.run([cli, *args], cwd=root, capture_output=True, timeout=60)
            if bool(result.returncode) != fail:
                raise AssertionError((args, result.stderr))
            return result.stderr

        def decode(data, expected):
            wire.write_bytes(data)
            run("decompress", "--format", "flac", "--max-output-size", str(len(expected)),
                "--force", wire.name, output.name)
            assert output.read_bytes() == expected

        def reject(data, limit=1 << 20):
            wire.write_bytes(data)
            previous = set(root.iterdir())
            before = output.read_bytes()
            error = run("decompress", "--format", "flac", "--max-output-size", str(limit),
                        "--force", wire.name, output.name, fail=True)
            assert output.read_bytes() == before and set(root.iterdir()) == previous
            return error

        for name, plain in seeds():
            decode((corpus / name).read_bytes(), plain)

        for index, (channels, depth, rate, plain) in enumerate(samples()):
            source.write_bytes(plain)
            count = len(plain) // (channels * (depth // 8))
            fields = (rate << 44) | ((channels - 1) << 41) | ((depth - 1) << 36)
            for level in (0, 5, 8):
                reference(source, wire, channels, depth, rate, level, metadata=level == 5)
                data = wire.read_bytes()
                assert int.from_bytes(data[18:26], "big") == fields | count
                assert data[26:42] == hashlib.md5(plain, usedforsecurity=False).digest()
                decode(data, plain)
            reject(data, len(plain) - 1)
            # Fixed numbering above 127 and a final partial block.
            for block in (16, 257, 4096):
                run("compress", "--algorithm", "flac", "--channels", str(channels),
                    "--bits-per-sample", str(depth), "--sample-rate", str(rate),
                    "--block-size", str(block), "--force", source.name, wire.name)
                encoded = wire.read_bytes()
                assert encoded[:8] == b"fLaC\x80\0\0\x22"
                assert encoded[8:12] == block.to_bytes(2, "big") * 2
                assert int.from_bytes(encoded[18:26], "big") == fields
                assert encoded[26:42] == bytes(16)
                actual = subprocess.check_output(["flac", "-d", "-c", "--totally-silent", "--force-raw-format",
                                                  "--endian=little", "--sign=signed", wire])
                assert actual == plain, (index, channels, depth, block)
                decode(encoded, plain)

        # The reference raw file interface only writes byte widths. For every
        # significant bit depth, populate the unknown count and checksum in
        # STREAMINFO and let flac -t verify its own reconstruction against them.
        for depth in range(4, 33):
            bound = 1 << (depth - 1)
            width = (depth + 7) // 8
            values = [0, -1, -bound, bound - 1] * 85
            plain = b"".join(v.to_bytes(width, "little", signed=True) for v in values)
            source.write_bytes(plain)
            run("compress", "--algorithm", "flac", "--bits-per-sample", str(depth), "--block-size", "16",
                "--force", source.name, wire.name)
            encoded = bytearray(wire.read_bytes())
            assert encoded[25:42] == bytes(17)
            encoded[25] = len(values) // 2
            encoded[26:42] = hashlib.md5(plain, usedforsecurity=False).digest()
            subprocess.run(["flac", "-t", "--totally-silent", "-"], input=encoded, check=True)
            decode(encoded, plain)

        # Exact channel, rate, block and depth maxima occupy all frame scratch.
        plain = bytes.fromhex("ffffff7f00000080") * 4 * 65535
        source.write_bytes(plain)
        run("compress", "--algorithm", "flac", "--channels", "8", "--bits-per-sample", "32",
            "--sample-rate", "1048575", "--block-size", "65535", "--force", source.name, wire.name)
        encoded = bytearray(wire.read_bytes())
        assert encoded[8:12] == bytes([255]) * 4
        encoded[24:26] = (65535).to_bytes(2, "big")
        encoded[26:42] = hashlib.md5(plain, usedforsecurity=False).digest()
        subprocess.run(["flac", "-t", "--totally-silent", "-"], input=encoded, check=True)
        decode(encoded, plain)
        reject(encoded, len(plain) - 1)

        # A reference ramp with fixed residuals and no ancillary padding.
        data = (corpus / "ramp").read_bytes()
        for length in range(len(data)):
            reject(data[:length])
        for offset in (0, 4, 7, 26, 42, 87, 91, len(data) - 1):
            damaged = bytearray(data)
            damaged[offset] ^= 1
            reject(damaged)
        reject(data + b"\0")
        reject(data + data)
        zero_rate = bytearray(data)
        zero_rate[18:20] = bytes(2)
        zero_rate[20] &= 15
        assert b"FLAC" in reject(zero_rate)

        for args in (["--channels", "9"], ["--bits-per-sample", "3"], ["--sample-rate", "0"],
                     ["--block-size", "15"], ["--block-size", "65536"]):
            run("compress", "--algorithm", "flac", *args, "--force", source.name, wire.name, fail=True)
        run("compress", "--algorithm", "gzip", "--channels", "2", "--force", source.name, wire.name, fail=True)
        source.write_bytes(b"\0")
        previous = wire.read_bytes()
        run("compress", "--algorithm", "flac", "--force", source.name, wire.name, fail=True)
        assert wire.read_bytes() == previous
        source.write_bytes(b"")
        run("compress", "--algorithm", "flac", "--force", source.name, wire.name)
        assert len(wire.read_bytes()) == 42
        decode(wire.read_bytes(), b"")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
