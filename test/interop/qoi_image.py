"""Hand-checked QOI packets and independent cross-reading with upstream qoi.h."""

import os
from pathlib import Path
import random
import shlex
import struct
import subprocess
import sys
import tempfile


END = bytes(7) + b"\1"


def header(width, height, channels=4, space=0):
    return struct.pack(">4sIIBB", b"qoif", width, height, channels, space)


def seeds():
    return {
        "black": header(1, 1) + b"\xc0" + END,
        "packets": header(9, 1) + bytes.fromhex("c0 fe010203 7f a188 ff10203040 c1 35 00") + END,
    }


def main():
    cli = Path(sys.argv[1]).resolve()
    include = os.environ.get("QOI_INCLUDE_DIR")
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        reference = root / "reference"
        independent = root / "independent.qoi"
        wire = root / "image.qoi"
        source = root / "pixels"
        dest = root / "decoded"
        if include:
            adapter = Path(__file__).with_name("qoi_reference.c")
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run([*compiler, "-std=c99", "-I", include, adapter, "-o", reference], check=True)

        def run(*args, success=True):
            result = subprocess.run([cli, *args], cwd=root, capture_output=True, timeout=15)
            assert result.returncode == (0 if success else 1), (args, result.stderr)

        def read(file, expected, *args):
            wire.write_bytes(file)
            dest.write_bytes(b"untouched")
            before = set(root.iterdir())
            run("qoi-read", wire, dest, "--force", *args, success=expected is not None)
            assert dest.read_bytes() == (expected if expected is not None else b"untouched")
            assert set(root.iterdir()) == before

        black = bytes.fromhex("000000ff")
        rgba = bytes.fromhex("10203040")
        expected = black + bytes.fromhex("010203ff 020304ff 030405ff") + rgba * 3 + bytes.fromhex("030405ff") + bytes(4)
        read(seeds()["packets"], expected)
        read(seeds()["black"], black, "--max-output-size", "4")
        read(seeds()["black"], None, "--max-output-size", "3")
        read(header(1, 1, 3) + b"\x00" + END, bytes(4), "--channels", "rgba")
        read(header(1, 1, 3) + b"\xc0" + END, black[:3])
        # DIFF wraps in both directions. LUMA adds -32 and residuals -8, +7.
        read(header(3, 1, 3) + bytes.fromhex("55 7f 800f") + END, bytes.fromhex("ffffff 000000 d8e0e7"))
        # Runs at 62 and 63 pixels cross ordinary row boundaries.
        read(header(7, 9) + bytes.fromhex("fd c0") + END, black * 63)
        for broken in [
            b"", b"bad!" + seeds()["black"][4:], seeds()["black"] + b"x",
            seeds()["black"][:-1] + b"\x00", header(0, 1) + b"\xc0" + END,
            header(1, 0) + b"\xc0" + END, header(1, 1, 2) + b"\xc0" + END,
            header(1, 1, 4, 2) + b"\xc0" + END, header(1, 1) + b"\xc1" + END,
            header(2, 1) + b"\xc0" + END, header(1, 1) + b"\xc0\xc0" + END,
            header(1, 1) + b"\xffabc", header(1, 1) + b"\xfeab", header(1, 1) + b"\x80",
            header(0xffffffff, 0xffffffff) + END,
        ]:
            read(broken, None)

        # Exact deterministic opcodes for the initial run, modular DIFF,
        # INDEX, an RGB literal, LUMA and finally an alpha change.
        source.write_bytes(black + bytes.fromhex("ffffffff") + black
                           + bytes.fromhex("202020ff 3f3f3fff 3f3f3f80"))
        run("qoi-create", source, wire, "--channels", "rgba", "--width", "3", "--height", "2", "--force")
        literal = header(3, 2) + bytes.fromhex("c0 55 35 fe202020 bf88 ff3f3f3f80") + END
        assert wire.read_bytes() == literal
        read(literal, source.read_bytes())
        if include:
            assert subprocess.check_output([reference, wire, independent]) == source.read_bytes()
            read(independent.read_bytes(), source.read_bytes())

        rng = random.Random(0x67BD0D8A)
        for channels, order in [(3, "rgb"), (4, "rgba")]:
            for space in (0, 1):
                for width, height in [(1, 1), (63, 2), (23, 17), (117, 41)]:
                    pixels = rng.randbytes(width * height * channels)
                    if width == 63:
                        pixels = black[:channels] * (width * height)
                    source.write_bytes(pixels)
                    options = ["--width", width, "--height", height, "--channels", order,
                               "--colorspace", "linear" if space else "srgb", "--force"]
                    options = [str(option) for option in options]
                    run("qoi-create", source, wire, *options)
                    data = wire.read_bytes()
                    assert data[:14] == header(width, height, channels, space) and data[-8:] == END
                    if width == 63:
                        assert data[14:-8] == bytes.fromhex("fd fd c1")
                    run("qoi-create", source, wire, *options)
                    assert data == wire.read_bytes()
                    read(data, pixels)
                    converted = b"".join((pixels[pos:pos + 3] + (b"\xff" if channels == 3 else b""))
                                         for pos in range(0, len(pixels), channels))
                    read(data, converted, "--channels", "rgba" if channels == 3 else "rgb")
                    if include:
                        assert subprocess.check_output([reference, wire, independent]) == pixels
                        other = independent.read_bytes()
                        assert other[:14] == data[:14] and other[-8:] == END
                        read(other, pixels)
                    read(data[:-1] + b"\x02", None)

        source.write_bytes(b"abc")
        for size in (0, 1, 4):
            wire.write_bytes(b"original")
            run("qoi-create", source, wire, "--width", "1", "--height", "1",
                "--max-output-size", str(size), "--force", success=False)
            assert wire.read_bytes() == b"original"
        source.write_bytes(b"ab")
        run("qoi-create", source, wire, "--width", "1", "--height", "1", "--force", success=False)
        assert wire.read_bytes() == b"original"


if __name__ == "__main__":
    main()
