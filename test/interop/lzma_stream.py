"""Cross-read LZMA1 streams with Python liblzma and the 7-Zip SDK decoder."""

import lzma
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile


def samples():
    yield "empty", b""
    yield "abc", b"abc"
    yield "repeat", b"ABCD" * 130
    yield "ring", bytes(range(256)) * 25


def properties(dictionary=4096, lc=3, lp=0, pb=2):
    return [dict(id=lzma.FILTER_LZMA1, dict_size=dictionary, lc=lc, lp=lp, pb=pb)]


def seeds():
    for name, plain in samples():
        encoded = lzma.compress(plain, lzma.FORMAT_ALONE, filters=properties())
        yield name, encoded
        if name == "repeat":
            yield "raw", encoded[13:]


def main():
    cli = Path(sys.argv[1]).resolve()
    reference = shutil.which("7zz")
    corpus = Path(__file__).resolve().parents[2] / "fuzz_test/corpus/lzma_decoder"
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        wire = work / "file.lzma"
        plain = work / "plain"
        decoded = work / "output"

        def run(*args, fail=False):
            result = subprocess.run([cli, *args], cwd=work, capture_output=True, timeout=60)
            if result.returncode != int(fail):
                raise AssertionError((args, result.stderr))
            return result.stderr

        def read(data, expected, raw=False):
            wire.write_bytes(data)
            profile = "lzma-raw" if raw else "lzma"
            run("decompress", "--format", profile, "--max-output-size", str(len(expected)),
                "--force", wire.name, decoded.name)
            assert decoded.read_bytes() == expected

        def reject(data, limit=1 << 20):
            previous = set(work.iterdir())
            before = decoded.read_bytes()
            wire.write_bytes(data)
            error = run("decompress", "--format", "lzma", "--max-output-size", str(limit),
                        "--force", wire.name, decoded.name, fail=True)
            assert decoded.read_bytes() == before and set(work.iterdir()) == previous
            return error

        defaults = properties(8 << 20)
        for name, data in samples():
            read((corpus / name).read_bytes(), data)
        read((corpus / "raw").read_bytes(), b"ABCD" * 130, raw=True)

        data = random.Random(574).randbytes(4097)
        match = lzma.compress(data * 2, lzma.FORMAT_ALONE, filters=properties(8192))
        # The second copy refers to history 4097 bytes back.
        read(match[:1] + (4097).to_bytes(4, "little") + match[5:], data * 2)
        reject(match[:1] + (4096).to_bytes(4, "little") + match[5:])

        diverse = bytes(random.Random(971).choices(range(13), k=30000))
        for lc, lp, pb in [(0, 0, 0), (0, 4, 4), (1, 3, 1), (2, 1, 3), (4, 0, 2)]:
            encoded = lzma.compress(diverse, lzma.FORMAT_ALONE, filters=properties(4096, lc, lp, pb))
            read(encoded, diverse)
            # Known size with the same explicit end marker.
            read(encoded[:5] + len(diverse).to_bytes(8, "little") + encoded[13:], diverse)

        for sample in [*(data for _, data in samples()), diverse, random.Random(303).randbytes(131074)]:
            plain.write_bytes(sample)
            read(lzma.compress(sample, lzma.FORMAT_RAW, filters=defaults), sample, raw=True)
            for block in (257, 65536):
                run("compress", "--algorithm", "lzma", "--block-size", str(block), "--force", plain.name, wire.name)
                encoded = wire.read_bytes()
                assert encoded[:13] == bytes.fromhex("5d00008000") + b"\xff" * 8
                reader = lzma.LZMADecompressor(lzma.FORMAT_ALONE)
                assert reader.decompress(encoded) == sample and reader.eof and not reader.unused_data
                if reference:
                    result = subprocess.run([reference, "x", "-so", "-tlzma", wire.name], cwd=work,
                                            capture_output=True, timeout=60, check=True)
                    assert result.stdout == sample
                run("compress", "--algorithm", "lzma-raw", "--block-size", str(block),
                    "--force", plain.name, wire.name)
                raw = wire.read_bytes()
                assert raw == encoded[13:]
                assert lzma.decompress(raw, lzma.FORMAT_RAW, filters=defaults) == sample

        frame = (corpus / "repeat").read_bytes()
        reject(frame, 519)
        reject(frame + b"\x00")
        reject(frame[:-1] + b"\x01")
        reject(frame[:5] + (521).to_bytes(8, "little") + frame[13:])
        reject(frame[:5] + (519).to_bytes(8, "little") + frame[13:])
        assert b"dictionary" in reject(frame[:1] + (1 << 24).to_bytes(4, "little") + frame[5:])
        for end in range(len(frame)):
            reject(frame[:end])
    print("LZMA interoperability passed with Python liblzma" + (" and 7-Zip" if reference else ""))


if __name__ == "__main__":
    main()
