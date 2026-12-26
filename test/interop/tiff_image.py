"""Cross-read deterministic raster data with libtiff and Pillow."""

from itertools import product
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile


def main():
    try:
        from PIL import Image
    except ImportError:
        return 77
    if not shutil.which("tiffcp"):
        return 77
    cli = Path(sys.argv[1]).resolve()

    def run(*args):
        return subprocess.run(args, check=True, stdout=subprocess.PIPE).stdout

    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        original, copied, created, restored = (root / f"{name}.tif" for name in ("source", "ref", "wire", "restored"))
        pixels, decoded = root / "pixels", root / "decoded"
        methods = {"none": "raw", "packbits": "packbits", "lzw": "lzw", "zip": "deflate"}
        modes = [("RGB", 3, "rgb"), ("L", 1, "gray"), ("I;16", 2, "gray"), ("RGBA", 4, "rgba")]
        width, height = 37, 35
        for mode, sample_bytes, channels in modes:
            plain = random.Random(23).randbytes(width * height * sample_bytes)
            Image.frombytes(mode, (width, height), plain).save(original)
            expected = plain
            depth = 8
            if mode == "I;16":
                expected = b"".join(plain[i:i+2][::-1] for i in range(0, len(plain), 2))
                depth = 16
            pixels.write_bytes(expected)
            for i, (wide, big, tiled, separate) in enumerate(product((False, True), repeat=4)):
                if separate and channels == "gray":
                    continue
                method = list(methods)[(i + sample_bytes + int(tiled) + int(wide)) % 4]
                predicted = method in ("zip", "lzw") and (big != tiled)
                reference_args = ["-B" if big else "-L", "-p", "separate" if separate else "contig",
                                  "-c", method + (":2" if predicted else "")]
                args = ["--width", str(width), "--height", str(height), "--channels", channels,
                        "--depth", str(depth), "--compression", methods[method], "--force"]
                if tiled:
                    reference_args.extend(["-t", "-l", "16", "-w", "32"])
                    args.extend(["--tile-width", "32", "--rows", "16"])
                else:
                    reference_args.extend(["-s", "-r", "15"])
                    args.extend(["--rows", "15"])
                if wide:
                    reference_args.append("-8")
                    args.append("--bigtiff")
                if big:
                    args.append("--big-endian")
                if separate:
                    args.append("--planar")
                if predicted:
                    args.append("--predictor")

                run("tiffcp", *reference_args, original, copied)
                run(cli, "tiff-read", copied, decoded, "--force", "--max-output-size", str(len(expected)))
                assert decoded.read_bytes() == expected, (mode, reference_args)

                run(cli, "tiff-create", pixels, created, *args)
                magic = (b"MM" if big else b"II") + (43 if wide else 42).to_bytes(2, "big" if big else "little")
                assert created.read_bytes().startswith(magic)
                # libtiff decodes the wire first. Pillow reads the resulting native samples.
                run("tiffcp", "-L", "-c", "none", created, restored)
                with Image.open(restored) as image:
                    assert image.size == (width, height)
                    result = image.convert("I;16").tobytes() if mode == "I;16" else image.tobytes()
                    assert result == plain, (mode, args)

        # The next code after 254 distinct literals crosses the first early-change boundary.
        for count in (253, 254, 255, 256, 20000):
            plain = random.Random(44).randbytes(count) if count > 256 else bytes(range(count))
            pixels.write_bytes(plain)
            Image.frombytes("L", (count, 1), plain).save(original)
            run("tiffcp", "-c", "lzw", original, copied)
            run(cli, "tiff-read", copied, decoded, "--force")
            assert decoded.read_bytes() == plain
            run(cli, "tiff-create", pixels, created, "--width", str(count), "--height", "1",
                "--channels", "gray", "--compression", "lzw", "--force")
            run("tiffcp", "-c", "none", created, restored)
            with Image.open(restored) as image:
                assert image.tobytes() == plain

        images = [Image.new("L", (7, 9), 39), Image.new("RGB", (2, 1), (12, 88, 17))]
        images[0].save(original, save_all=True, append_images=images[1:])
        assert run(cli, "tiff-list", original).splitlines() == [b"0\t7\t9\t1\t8\t1", b"1\t2\t1\t3\t8\t1"]
        run(cli, "tiff-read", original, decoded, "--page", "1", "--max-output-size", "6", "--force")
        assert decoded.read_bytes() == images[1].tobytes()
        created.write_bytes(created.read_bytes()[:-1])
        decoded.write_bytes(b"previous")
        before = set(root.iterdir())
        for archive, options in [(original, ["--page", "2"]), (original, ["--page", "1", "--max-output-size", "5"]),
                                 (created, [])]:
            failure = subprocess.run([cli, "tiff-read", archive, decoded, "--force", *options], capture_output=True)
            assert failure.returncode == 1 and decoded.read_bytes() == b"previous" and set(root.iterdir()) == before
    return 0


if __name__ == "__main__":
    sys.exit(main())
