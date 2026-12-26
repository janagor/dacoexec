"""GIF87a, GIF89a, animation and optional independent Pillow interoperability."""

import io
from pathlib import Path
import random
import subprocess
import sys
import tempfile

try:
    from PIL import Image, ImageSequence
except ImportError:
    Image = None


def seeds():
    yield "single", bytes.fromhex("47494638376101000100800000000000ffffff2c00000000010001000002024401003b")
    if Image is None:
        return
    image = Image.frombytes("P", (64, 64), random.Random(741).randbytes(64 * 64))
    image.putpalette([x for x in range(256) for _ in range(3)])
    raw = io.BytesIO()
    image.save(raw, format="GIF", interlace=True, optimize=False)
    yield "interlace", raw.getvalue()
    other = image.copy()
    other.paste(1, (8, 8, 56, 56))
    raw = io.BytesIO()
    image.save(raw, format="GIF", save_all=True, append_images=[other, image], loop=2,
               duration=[10, 20, 30], disposal=[1, 3, 2], transparency=0)
    yield "animation", raw.getvalue()


def saturated():
    # 4092 alternating literals trigger all nine width changes. Slot 4095 expands
    # white, black. Use it twice after saturation, then clear before EOI.
    width, pending, bits = 3, 0, 0
    data = bytearray()

    def code(value):
        nonlocal pending, bits
        pending |= value << bits
        bits += width
        while bits >= 8:
            data.extend((1, pending & 255))
            pending >>= 8
            bits -= 8

    code(4)
    code(4)
    for index in range(4092):
        code(index % 2)
        if width < 12 and index + 6 == 1 << width:
            width += 1
    code(4095)
    code(4095)
    code(4)
    width = 3
    code(0)
    code(5)
    if bits:
        data.extend((1, pending))
    base = bytearray(next(seeds())[1][:30])
    base[6:8] = base[24:26] = (4097).to_bytes(2, "little")
    black = bytes((0, 0, 0, 255))
    white = bytes([255]) * 4
    expected = (black + white) * 2046 + (white + black) * 2 + black
    return base + data + bytes((0, 59)), expected


def reference(wire):
    colors = bytearray()
    timing = []
    with Image.open(io.BytesIO(wire)) as animation:
        repeat = animation.info.get("loop")
        for index, frame in enumerate(ImageSequence.Iterator(animation)):
            colors.extend(frame.convert("RGBA").tobytes())
            timing.append(f"{index}\t{frame.info.get('duration', 0) // 10}\t{frame.disposal_method}")
    return colors, timing, repeat


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        file = work / "image.gif"
        output = work / "out.rgba"

        def run(*args, fail=False):
            result = subprocess.run([cli, *args], cwd=work, capture_output=True, timeout=30)
            if result.returncode != int(fail):
                raise AssertionError((args, result))
            return result.stdout.decode().splitlines()

        read = ["gif-read", file.name, output.name, "--timing", "--force"]
        fixtures = Path(__file__).resolve().parents[2] / "fuzz_test" / "corpus" / "gif_decoder"
        for name in ("single", "interlace", "animation"):
            wire = (fixtures / name).read_bytes()
            file.write_bytes(wire)
            timing = run(*read)
            if name == "single":
                assert output.read_bytes() == bytes((0, 0, 0, 255))
            if name == "animation":
                assert timing == ["0\t1\t1", "1\t2\t3", "2\t3\t2"]
            if Image:
                expected, delays, _ = reference(wire)
                assert output.read_bytes() == expected
                assert timing == delays
        before = output.read_bytes()
        for suffix in (["--max-output-size", str(len(before)-1)], ["--max-frames", "2"]):
            run(*read, *suffix, fail=True)
            assert output.read_bytes() == before
        for bad in (wire[:-1], wire + b"\x00", wire[:-1] + b"\x00"):
            file.write_bytes(bad)
            run(*read, fail=True)
            assert output.read_bytes() == before

        saturated_wire, expected = saturated()
        file.write_bytes(saturated_wire)
        run(*read)
        assert output.read_bytes() == expected
        if Image:
            assert reference(saturated_wire)[0] == expected

        palette = bytes(c for x in range(256) for c in (x, x, x))
        (work / "palette").write_bytes(palette)
        create = ["gif-create", "indices", file.name, "--force", "--palette", "palette"]
        # Each frame fits the height limit, even though the sum of heights exceeds it.
        height, count = 65535, 17
        (work / "indices").write_bytes(b"".join(bytes([i]) * height for i in range(count)))
        run(*create, "--width", "1", "--height", str(height))
        assert run(*read) == [f"{i}\t0\t0" for i in range(count)]
        assert output.read_bytes() == b"".join(bytes((i, i, i, 255)) * height for i in range(count))
        for size in (2, 4, 8, 16, 32, 64, 128, 256):
            (work / "palette").write_bytes(palette[:size*3])
            # Uniform data at all widths, including enough symbols for 4096 live entries.
            indices = bytes(x % size for x in random.Random(81).randbytes(257*137))
            (work / "indices").write_bytes(indices)
            run(*create, "--width", "257", "--height", "137", "--interlace", "--sub-block-size", "1")
            expected = bytes(c for x in indices for c in (x, x, x, 255))
            run(*read)
            assert output.read_bytes() == expected
            if Image:
                assert reference(file.read_bytes())[0] == expected
        (work / "indices").write_bytes(bytes((1, 0, 0, 2, 3, 0)))
        run(*create, "--width", "2", "--height", "1", "--transparent", "0", "--delay", "7",
            "--loop", "2", "--disposal", "3")
        timing = run(*read)
        assert timing == [f"{i}\t7\t3" for i in range(3)]
        if Image:
            expected, delays, repeat = reference(file.read_bytes())
            assert repeat == 2 and delays == timing
            assert output.read_bytes() == expected
        before = file.read_bytes()
        (work / "palette").write_bytes(palette[:6])
        run(*create, "--width", "2", "--height", "1", fail=True)
        assert file.read_bytes() == before
        run(*create, "--width", "2", "--height", "1", "--max-output-size", "1", fail=True)
        assert file.read_bytes() == before
        assert not list(work.glob("*.tmp.*"))
    print("Pillow checks passed" if Image else "Pillow unavailable, checked committed seeds and wire boundaries")


if __name__ == "__main__":
    main()
