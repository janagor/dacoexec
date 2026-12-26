"""Cross-read RFC 7932 streams using the optional flake's Google Brotli binding."""

from pathlib import Path
import random
import subprocess
import sys
import tempfile

try:
    import brotli
except ImportError:
    print("Brotli interoperability needs nix develop .#brotli-reference")
    raise SystemExit(77)


def samples():
    yield "empty", b""
    yield "stored", b"abc"
    yield "compressed", b"hello world" * 1000
    yield "words", b"compression dictionary test the solution for everything"
    yield "binary", bytes(range(256)) * 8


def seeds():
    for name, plain in samples():
        yield name, brotli.compress(plain)


def pack(*fields):
    value = size = 0
    for part, width in fields:
        assert 0 <= part < 1 << width
        value |= part << size
        size += width
    return value.to_bytes((size + 7) // 8, "little")


def dictionary_word(transform, index=0):
    # A final meta-block with three singleton trees. Command 193 inserts
    # nothing and copies a length-12 word. NDBITS[12] is 10. Let the
    # reference decide the transformed size, including affixes and omissions.
    distance = 1 + transform * 1024 + index
    width = (distance + 3).bit_length() - 2
    prefix = (distance + 3) >> width
    symbol = 16 + (width - 1) * 2 + (prefix & 1)
    extra = (distance + 3) % (1 << width)
    for count in range(3, 26):
        stream = pack((2, 5), (count - 1, 16), (0, 13), (1, 4), (0, 8),
                      (1, 4), (193, 10), (1, 4), (symbol, 6), (0, 1), (extra, width))
        try:
            return stream, brotli.decompress(stream)
        except brotli.error:
            continue
    raise AssertionError((transform, index))


def distance_case(postfix, direct):
    # A stored block supplies ten bytes of history. Command 130 in the
    # final block copies four bytes at distance nine, directly or with
    # low bits in the symbol and high bits in the extra field.
    prefix = bytes.fromhex("900010") + b"ABCDEFGHIJ"
    width = extra = 0
    if direct:
        symbol = 24
    else:
        quotient, low = divmod(8, 1 << postfix)
        value = quotient + 4
        width = value.bit_length() - 2
        high, extra = divmod(value, 1 << width)
        symbol = 16 + (((width - 1) * 2 + (high & 1)) << postfix) + low
    bits = (15 + ((48 + direct) << postfix)).bit_length()
    return prefix + pack((1, 4), (3, 16), (0, 3), (postfix, 2), (direct, 4), (0, 4),
                         (1, 4), (0, 8), (1, 4), (130, 10), (1, 4), (symbol, bits), (extra, width))


def main():
    cli = Path(sys.argv[1]).resolve()
    corpus = Path(__file__).resolve().parents[2] / "fuzz_test/corpus/brotli_decoder"
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        wire = work / "file.br"
        plain = work / "plain"
        decoded = work / "output"

        def run(*args, fail=False):
            result = subprocess.run([cli, *args], cwd=work, capture_output=True, timeout=60)
            if result.returncode != int(fail):
                raise AssertionError((args, result.stderr))
            return result.stderr

        def read(data, expected):
            wire.write_bytes(data)
            run("decompress", "--format", "brotli", "--max-output-size", str(len(expected)),
                "--force", wire.name, decoded.name)
            assert decoded.read_bytes() == expected

        def reject(data, limit=1 << 20):
            previous = set(work.iterdir())
            before = decoded.read_bytes()
            wire.write_bytes(data)
            error = run("decompress", "--format", "brotli", "--max-output-size", str(limit),
                        "--force", wire.name, decoded.name, fail=True)
            assert decoded.read_bytes() == before and set(work.iterdir()) == previous
            return error

        for name, data in samples():
            read((corpus / name).read_bytes(), data)
        for transform in range(121):
            read(*dictionary_word(transform, transform * 61 % 1024))

        # A singleton context alphabet emits rank 1 without consuming
        # bits. Inverse MTF alternates literal trees 1 and 0.
        alternating = bytes.fromhex("220000002116421114100400")
        assert brotli.decompress(alternating) == b"AB"
        read(alternating, b"AB")
        # WBITS 10 retains 1008 of 1009 stored bytes. Distance 1009
        # selects dictionary index zero despite a larger caller budget.
        wrapped = bytes.fromhex("21c00f04") + bytes(1009) + bytes.fromhex("31000000022004898f1e")
        assert brotli.decompress(wrapped) == bytes(1009) + b"time"
        read(wrapped, bytes(1009) + b"time")

        for postfix in range(4):
            for direct in (0, 15):
                stream = distance_case(postfix, direct)
                assert brotli.decompress(stream) == b"ABCDEFGHIJBCDE"
                read(stream, b"ABCDEFGHIJBCDE")

        noise = random.Random(574).randbytes(131074)
        diverse = bytes(random.Random(971).choices(range(13), k=30000))
        mixed = diverse + b" another dictionary reference" * 512 + noise + diverse
        for bits in range(10, 25):
            read(brotli.compress(mixed, lgwin=bits, quality=(bits - 10) % 12), mixed)
        for mode in [brotli.MODE_GENERIC, brotli.MODE_TEXT, brotli.MODE_FONT]:
            encoder = brotli.Compressor(mode=mode, quality=9, lgwin=16)
            chunks = [encoder.process(x) + encoder.flush() for x in (diverse, noise, mixed)]
            read(b"".join(chunks) + encoder.finish(), diverse + noise + mixed)

        # Cross both MLEN width changes and the 24-bit block boundary.
        for size in (65536, 65537, 1 << 20, (1 << 20) + 1, 1 << 24, (1 << 24) + 1):
            data = (b"abc" * ((size + 2) // 3))[:size]
            encoded = brotli.compress(data, quality=9, lgwin=24, lgblock=24)
            read(encoded, data)
            reject(encoded, size - 1)
        read(brotli.compress(b""), b"")

        for sample in [*(data for _, data in samples()), diverse, noise, mixed]:
            plain.write_bytes(sample)
            for block in (257, 65536):
                run("compress", "--algorithm", "brotli", "--block-size", str(block), "--force", plain.name, wire.name)
                encoded = wire.read_bytes()
                assert brotli.decompress(encoded) == sample
                if sample == b"hello world" * 1000:
                    assert len(encoded) < len(sample) // 2

        frame = (corpus / "compressed").read_bytes()
        reject(frame, 10999)
        reject(frame + b"\x00")
        reject(b"\x86")
        assert b"window extension" in reject(b"\x11")
        for end in range(len(frame)):
            reject(frame[:end])
    print("Brotli interoperability passed against Google Brotli", brotli.__version__)


if __name__ == "__main__":
    main()
