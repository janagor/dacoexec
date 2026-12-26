"""Independent PNG packing and scanline filters, plus libpng via ImageMagick."""

from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

MAGIC = b"\x89PNG\r\n\x1a\n"
ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4),
         (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]


def chunk(tag, data=b""):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def header(width, height, color, depth=8, interlace=0):
    return MAGIC + chunk(b"IHDR", struct.pack(">2I5B", width, height, depth, color, 0, 0, interlace))


def seeds():
    return {
        "rgb": header(1, 1, 2) + chunk(b"IDAT", zlib.compress(b"\0abc")) + chunk(b"IEND"),
        "rgba": header(2, 2, 6) + chunk(b"IDAT", zlib.compress(b"\x01abcdefgh\x04ijklmnop")) + chunk(b"IEND"),
        "indexed": (header(2, 2, 3, 1, 1) + chunk(b"PLTE", bytes(range(6))) + chunk(b"tRNS", b"\0")
                    + chunk(b"IDAT", zlib.compress(b"\0\x80\0\0\0\x80")) + chunk(b"IEND")),
    }


def predict(mode, left, up, corner):
    if mode == 4:
        estimate = left + up - corner
        return min((left, up, corner), key=lambda x: abs(x - estimate))
    return [0, left, up, (left + up) // 2][mode]


def filtered(data, width, height, bpp, interlace, mode):
    body = bytearray()
    for x, y, dx, dy in ADAM7 if interlace else [(0, 0, 1, 1)]:
        if width <= x or height <= y:
            continue
        previous = bytes(width * bpp)
        for row in range(y, height, dy):
            line = b"".join(data[(row * width + col) * bpp : (row * width + col + 1) * bpp]
                            for col in range(x, width, dx))
            body.append(mode)
            for i, current in enumerate(line):
                left = line[i - bpp] if i >= bpp else 0
                corner = previous[i - bpp] if i >= bpp else 0
                body.append((current - predict(mode, left, previous[i], corner)) % 256)
            previous = line
    return bytes(body)


def packed_rows(samples, depth, interlace):
    """Emit filter None and zero the unused low bits of every pass row."""
    body = bytearray()
    for x, y, dx, dy in ADAM7 if interlace else [(0, 0, 1, 1)]:
        for line in samples[y::dy]:
            values = line[x::dx]
            if not values:
                continue
            body.append(0)
            for start in range(0, len(values), 8 // depth):
                group = values[start : start + 8 // depth]
                body.append(sum(value << (8 - depth * (i + 1)) for i, value in enumerate(group)))
    return bytes(body)


def verify(wire, prefix, plain, limit):
    assert wire.startswith(prefix)
    offset = len(prefix)
    compressed = bytearray()
    while wire[offset + 4 : offset + 8] == b"IDAT":
        size = struct.unpack_from(">I", wire, offset)[0]
        assert 0 < size <= limit
        data = wire[offset + 8 : offset + 8 + size]
        assert wire[offset : offset + size + 12] == chunk(b"IDAT", data)
        compressed.extend(data)
        offset += size + 12
    assert wire[offset:] == chunk(b"IEND")
    stream = zlib.decompressobj()
    assert stream.decompress(compressed) == plain
    assert stream.eof and not stream.unused_data


def main():
    cli = Path(sys.argv[1]).resolve()
    magick = shutil.which("magick")
    rng = random.Random(0xF9BA0821)
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        wire = root / "image.png"
        source = root / "pixels"
        target = root / "decoded"

        def run(*args, success=True):
            result = subprocess.run([cli, *args], cwd=root, capture_output=True, timeout=15)
            assert result.returncode == (0 if success else 1), (args, result.stderr)

        def read(data, expected, *args):
            wire.write_bytes(data)
            target.write_bytes(b"untouched")
            before = set(root.iterdir())
            run("png-read", wire, target, "--force", *args, success=expected is not None)
            assert target.read_bytes() == (expected if expected is not None else b"untouched")
            assert set(root.iterdir()) == before

        for order, color, channels in [("rgb", 2, 3), ("rgba", 6, 4), ("gray", 0, 1), ("gray-alpha", 4, 2)]:
            for depth in (8, 16):
                for interlace in (0, 1):
                    width, height = 11, 9
                    bpp = channels * depth // 8
                    data = rng.randbytes(width * height * bpp)
                    source.write_bytes(data)
                    prefix = header(width, height, color, depth, interlace)
                    options = ["--interlace"] if interlace else []
                    for mode in range(5):
                        body = filtered(data, width, height, bpp, interlace, mode)
                        run("png-create", source, wire, "--channels", order, "--width", "11", "--height", "9",
                            "--depth", str(depth), "--filter", str(mode), "--chunk-size", "7", "--force", *options)
                        verify(wire.read_bytes(), prefix, body, 7)
                        if magick and color in (2, 6) and mode == 4:
                            raw = f"{order}:-"
                            result = subprocess.check_output([magick, wire, "-depth", str(depth), "-endian", "MSB", raw])
                            assert result == data
                            subprocess.run([magick, "-size", "11x9", "-depth", str(depth), "-endian", "MSB",
                                            f"{order}:{source}", "-strip", "-define", f"png:color-type={color}",
                                            "-interlace", "PNG" if interlace else "none", wire], check=True)
                            read(wire.read_bytes(), data)
                        # Fragment every zlib byte, including header and Adler trailer.
                        stream = b"".join(chunk(b"IDAT", bytes([byte])) for byte in zlib.compress(body))
                        read(prefix + chunk(b"IDAT") + stream + chunk(b"IDAT") + chunk(b"IEND"), data)

        # Odd dimensions leave unused bits in ordinary rows and all Adam7 passes.
        for depth in (1, 2, 4, 8):
            samples = [[rng.randrange(1 << depth) for _ in range(11)] for _ in range(9)]
            data = b"".join(packed_rows([line], depth, False)[1:] for line in samples)
            source.write_bytes(data)
            for interlace in (0, 1):
                prefix = header(11, 9, 0, depth, interlace)
                body = packed_rows(samples, depth, interlace)
                run("png-create", source, wire, "--channels", "gray", "--width", "11", "--height", "9",
                    "--depth", str(depth), "--filter", "0", "--force", *(["--interlace"] if interlace else []))
                verify(wire.read_bytes(), prefix, body, 32768)
                end = chunk(b"IDAT", zlib.compress(body)) + chunk(b"IEND")
                read(prefix + chunk(b"tRNS", b"\0\1") + end, data)
                palette = chunk(b"PLTE", rng.randbytes(3 << depth)) + chunk(b"tRNS", b"\0")
                read(header(11, 9, 3, depth, interlace) + palette + end, data)

        read(seeds()["indexed"], b"\x80\x80")
        read(seeds()["rgb"], b"abc", "--max-output-size", "3")
        read(seeds()["rgb"], None, "--max-output-size", "2")
        prefix = header(1, 1, 2)
        zdata = zlib.compress(b"\0abc")
        body = chunk(b"IDAT", zdata)
        end = chunk(b"IEND")
        for extra in [chunk(b"abCD"), chunk(b"tEXt", b"note\0ok")]:
            read(prefix + extra + body + end, b"abc")
            read(prefix + body + extra + end, b"abc")
        for broken in [
            prefix + body + end + b"x",
            prefix + body + end[:-1] + b"\0",
            prefix + body + chunk(b"IEND", b"!"),
            prefix + body + chunk(b"PLTE", b"abc") + end,
            prefix + body + chunk(b"tEXt") + chunk(b"IDAT") + end,
            prefix + body + body + end,
            prefix + chunk(b"IDAT", zdata[:-1] + bytes([zdata[-1] ^ 1])) + end,
            prefix + chunk(b"IDAT", zlib.compress(b"\0abcd")) + end,
            prefix + chunk(b"IDAT", zlib.compress(b"\0ab")) + end,
            prefix + chunk(b"IDAT", zlib.compress(b"\x05abc")) + end,
            prefix + chunk(b"IDAT") + end,
            prefix + chunk(b"ABCD") + body + end,
            prefix + chunk(b"abcd") + body + end,
            prefix + chunk(b"acTL", bytes(8)) + body + end,
            prefix + prefix[8:] + body + end,
            prefix + end,
            header(1, 1, 3) + body + end,
            header(1, 1, 3) + chunk(b"PLTE", b"abc") + chunk(b"IDAT", zlib.compress(b"\0\1")) + end,
            header(1, 1, 3, 1) + chunk(b"PLTE", bytes(9)) + body + end,
            header(1, 1, 3) + chunk(b"tRNS", b"\0") + chunk(b"PLTE", b"abc") + body + end,
            header(1, 1, 0, 1) + chunk(b"tRNS", b"\0\2") + body + end,
            prefix + chunk(b"tRNS", bytes(6)) * 2 + body + end,
            header(1, 1, 6) + chunk(b"tRNS", bytes(6)) + body + end,
            header(1, 1, 2, 4) + body + end,
            header(0, 1, 2) + body + end,
        ]:
            read(broken, None)

        # A late CRC failure after several provisional output pages.
        plain = b"x" * 12300
        packed = chunk(b"IDAT", zlib.compress(b"\0" + plain))
        large = header(4100, 1, 2)
        read(large + packed + end, plain)
        read(large + packed[:-1] + bytes([packed[-1] ^ 1]) + end, None)
        source.write_bytes(b"ab")
        wire.write_bytes(b"keep")
        run("png-create", source, wire, "--width", "1", "--height", "1", "--force", success=False)
        assert wire.read_bytes() == b"keep"


if __name__ == "__main__":
    main()
