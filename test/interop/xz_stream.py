"""Exchange raw LZMA2 and XZ with Python liblzma and XZ Utils."""

import lzma
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile


def properties(size=4096):
    return dict(id=lzma.FILTER_LZMA2, dict_size=size)


def seeds():
    samples = [("empty", b""), ("stored", b"abc"), ("compressed", b"Hello" * 200)]
    for name, plain in samples:
        yield "lzma2", name, plain, lzma.compress(plain, lzma.FORMAT_RAW, filters=[properties()])
        yield "xz", name, plain, lzma.compress(plain, filters=[properties()])
    # Insert 16 stored As in a two-chunk stream without changing model state.
    mixed = (bytes.fromhex("e0003f00065d0020ee5600000002000f") + b"A" * 16
             + bytes.fromhex("80003f000500dc8e47476000"))
    yield "lzma2", "preserved", b"A" * 144, mixed
    plain = b"\xff\xff\xff\xeb" * 500 + b"xyz"
    filters = [dict(id=lzma.FILTER_ARM), dict(id=lzma.FILTER_DELTA, dist=2), properties()]
    yield "xz", "filters", plain, lzma.compress(plain, filters=filters)


def main():
    cli, writer = (Path(arg).resolve() for arg in sys.argv[1:3])
    reference = shutil.which("xz")
    corpus = Path(__file__).resolve().parents[2] / "fuzz_test/corpus"
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        wire = work / "file"
        plain = work / "plain"
        decoded = work / "output"

        def run(*args, fail=False):
            result = subprocess.run([cli, *args], cwd=work, capture_output=True, timeout=60)
            if result.returncode != int(fail):
                raise AssertionError((args, result.stderr))
            return result.stderr

        def read(profile, data, expected):
            wire.write_bytes(data)
            run("decompress", "--format", profile, "--max-output-size", str(len(expected)),
                "--force", wire.name, decoded.name)
            assert decoded.read_bytes() == expected

        def reject(profile, data, limit=1 << 20):
            previous = set(work.iterdir())
            before = decoded.read_bytes()
            wire.write_bytes(data)
            error = run("decompress", "--format", profile, "--max-output-size", str(limit),
                        "--force", wire.name, decoded.name, fail=True)
            assert decoded.read_bytes() == before and set(work.iterdir()) == previous
            return error

        def exchange(profile, data, expected, size=8 << 20):
            if profile == "xz":
                decoder = lzma.LZMADecompressor(lzma.FORMAT_XZ)
                args = ["--format=xz"]
            else:
                decoder = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[properties(size)])
                args = ["--format=raw", f"--lzma2=dict={size}"]
            assert decoder.decompress(data) == expected and decoder.eof and not decoder.unused_data
            if reference:
                result = subprocess.run([reference, *args, "-dc"], cwd=work, input=data,
                                        capture_output=True, check=True, timeout=60)
                assert result.stdout == expected
            read(profile, data, expected)

        for profile, name, data, _ in seeds():
            exchange(profile, (corpus / (profile + "_decoder") / name).read_bytes(), data, 4096)

        # A zero tail and a position divisible by 16 preserve the initial
        # literal and position contexts when joining two independent bodies.
        first = lzma.compress(b"\0" * 64, lzma.FORMAT_RAW, filters=[properties()])
        for control in (0xA0, 0xC0, 0xE0):
            props = properties()
            if control != 0xA0:
                props.update(lc=1, lp=3, pb=4)
            second = lzma.compress(b"XYZ" * 300, lzma.FORMAT_RAW, filters=[props])
            # A0 resets state and reuses the first chunk's properties.
            start = 6 if control == 0xA0 else 5
            joined = first[:-1] + bytes([control]) + second[1:5] + second[start:]
            exchange("lzma2", joined, b"\0" * 64 + b"XYZ" * 300, 4096)

        noise = random.Random(331).randbytes(65536)
        mixed = noise + b"A" * 131072 + noise + b"B" * 65536
        for data in [b"", b"abc", b"Hello" * 200, mixed]:
            plain.write_bytes(data)
            for profile in ("lzma2", "xz"):
                for block in (257, 65536):
                    run("compress", "--algorithm", profile, "--block-size", str(block),
                        "--force", plain.name, wire.name)
                    exchange(profile, wire.read_bytes(), data)

        # liblzma produces chunks with nonzero high bits in the plain length.
        for data in [mixed, b"xyz" * 800000]:
            read("lzma2", lzma.compress(data, lzma.FORMAT_RAW, filters=[properties()]), data)
            read("xz", lzma.compress(data), data)

        source = b"\xff\xff\xff\xeb\x48\x00\x00\x01" * 2500 + noise[:1028] + b"xyz"
        (work / "branches").write_bytes(source)
        subprocess.run([writer], cwd=work, check=True, timeout=60)
        for i in range(3):
            exchange("xz", (work / f"{i}.xz").read_bytes(), source)
            exchange("lzma2", (work / f"{i}.raw").read_bytes(), source, 4096)

        for check in [lzma.CHECK_NONE, lzma.CHECK_CRC32, lzma.CHECK_CRC64]:
            for branch in [None, lzma.FILTER_ARM, lzma.FILTER_POWERPC]:
                for distance in [0, 3, 256]:
                    filters = [dict(id=branch, start_offset=0xfffffff4)] if branch else []
                    if distance:
                        filters.append(dict(id=lzma.FILTER_DELTA, dist=distance))
                    data = lzma.compress(source, check=check, filters=[*filters, properties()])
                    read("xz", data, source)

        if reference:
            result = subprocess.run([reference, "-c", "--block-size=8191", "--check=crc32"],
                                    input=source, cwd=work, capture_output=True, check=True, timeout=60)
            read("xz", result.stdout, source)
        frame = (corpus / "xz_decoder/stored").read_bytes()
        raw = (corpus / "lzma2_decoder/compressed").read_bytes()
        read("xz", frame + b"\0" * 16 + frame + b"\0" * 4, b"abcabc")
        reject("xz", frame + frame[:-1] + b"\0")
        reject("xz", frame + frame, 5)
        reject("xz", frame + b"\0" * 3)
        reject("lzma2", raw + b"\0")
        reject("lzma2", raw, 999)
        for profile, data in [("lzma2", raw), ("xz", frame)]:
            for end in range(len(data)):
                reject(profile, data[:end])
        if lzma.is_check_supported(lzma.CHECK_SHA256):
            assert b"Unsupported XZ" in reject("xz", lzma.compress(b"a", check=lzma.CHECK_SHA256))
        chain = [dict(id=lzma.FILTER_X86), properties()]
        assert b"Unsupported XZ" in reject("xz", lzma.compress(source, filters=chain))
        assert b"dictionary" in reject("xz", lzma.compress(b"a", filters=[properties(16 << 20)]))

    print("LZMA2 and XZ interoperability passed with Python liblzma" + (" and XZ Utils" if reference else ""))


if __name__ == "__main__":
    main()
