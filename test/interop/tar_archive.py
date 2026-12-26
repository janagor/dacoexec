"""Cross-check POSIX TAR against Python tarfile and available GNU tar."""

import bz2
import gzip
import io
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile


def fixture():
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.PAX_FORMAT) as writer:
        for index, name in enumerate(("folder/", "name", "name", "x" * 140, "../outside", "line\nbreak")):
            item = tarfile.TarInfo(name)
            item.mtime = 123456789.5
            if index == 0:
                item.type = tarfile.DIRTYPE
            if index == 1:
                item.pax_headers["SCHILY.xattr.user.sample"] = "a\0b"
            plain = bytes([index]) * (257 * index)
            item.size = len(plain)
            writer.addfile(item, io.BytesIO(plain))
    return raw.getvalue()


def main():
    cli = Path(sys.argv[1]).resolve()
    tar = shutil.which("tar")
    if tar and b"GNU tar" not in subprocess.run([tar, "--version"], capture_output=True).stdout:
        tar = None
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        work = root / "work"
        work.mkdir()
        destination = work / "output"
        archive = work / "archive"

        def run(*args, fail=False):
            result = subprocess.run([cli, *args], cwd=work, capture_output=True, timeout=30)
            if result.returncode != int(fail):
                raise AssertionError((args, result))
            return result.stdout.replace(b"\r\n", b"\n")

        def reject(*args):
            before = set(work.iterdir())
            destination.write_bytes(b"keep")
            run("tar-read", "archive", "1", "output", "--force", *args, fail=True)
            assert destination.read_bytes() == b"keep"
            assert set(work.iterdir()) == before | {destination}

        raw = fixture()
        files = [f"file-{size}" for size in (0, 1, 511, 512, 513, 16384)]
        for name in files:
            (work / name).write_bytes(b"Z" * int(name.split("-")[1]))
        (work / "dir").mkdir()
        for compression, compress, mode in (("none", bytes, ""), ("gzip", gzip.compress, "gz"),
                                            ("bzip2", bz2.compress, "bz2")):
            opts = ["--compression", compression]
            wire = compress(raw)
            archive.write_bytes(wire)
            listing = run("tar-list", "archive", *opts).splitlines()
            assert listing[0] == b"0\t0\tdir\tfolder/"
            assert listing[3] == b"3\t771\tfile\t" + b"x" * 140
            assert listing[5].endswith(b"line\\x0abreak")
            for index in range(1, 6):
                run("tar-read", "archive", str(index), "output", "--force", *opts)
                assert destination.read_bytes() == bytes([index]) * (257 * index)
            assert not (root / "outside").exists()
            for index in ("0", "6"):
                run("tar-read", "archive", index, "output", "--force", *opts, fail=True)
            run("tar-read", "archive", "1", "archive", "--force", *opts, fail=True)
            assert archive.read_bytes() == wire
            reject(*opts, "--max-output-size", "256")
            archive.write_bytes(wire[:-1])
            reject(*opts)
            if mode:
                # The outer checksum follows the complete selected file and both TAR end blocks.
                damaged = bytearray(wire)
                damaged[-8 if mode == "gz" else -3] ^= 1
                archive.write_bytes(damaged)
                reject(*opts)
                archive.write_bytes(compress(raw[:515]) + compress(raw[515:]))
                run("tar-read", "archive", "2", "output", "--force", *opts)
                assert destination.read_bytes() == b"\x02" * 514
            archive.write_bytes(compress(raw + b"\x01" + bytes(511)))
            reject(*opts)

            run("tar-create", "archive", "--force", *opts, "--file", *files, "dir")
            with tarfile.open(archive, "r:" + mode) as reader:
                assert reader.getnames() == files + ["dir"]
                assert reader.getmember("dir").isdir()
                for name in files:
                    assert reader.extractfile(name).read() == (work / name).read_bytes()
            run("tar-read", "archive", "5", "output", "--force", *opts)
            assert destination.read_bytes() == b"Z" * 16384
            if tar:
                # Explicit decompression keeps this check independent of GNU tar's optional helper programs.
                plain = {"gz": gzip.decompress, "bz2": bz2.decompress, "": bytes}[mode](archive.read_bytes())
                extracted = subprocess.check_output([tar, "-xOf", "-", files[4]], input=plain, cwd=work)
                assert extracted == b"Z" * 513
        if tar:
            for profile in ("ustar", "pax"):
                subprocess.run([tar, "--format=" + profile, "-cf", "archive", *files, "dir"], check=True, cwd=work)
                run("tar-read", "archive", "4", "output", "--force")
                assert destination.read_bytes() == b"Z" * 513
        long_name = "N" * 120
        (work / long_name).write_bytes(b"long")
        before = archive.read_bytes()
        run("tar-create", "archive", "--force", "--file", long_name, fail=True)
        run("tar-create", "archive", "--force", "--file", "archive", fail=True)
        assert archive.read_bytes() == before
        run("tar-create", "archive", "--force", "--pax", "--file", long_name)
        with tarfile.open(archive) as reader:
            assert reader.extractfile(long_name).read() == b"long"
        run("tar-create", "empty")
        assert (work / "empty").read_bytes() == bytes(1024)
        assert run("tar-list", "empty") == b""
        print("Python tarfile passed,", "GNU tar passed" if tar else "GNU tar unavailable")


if __name__ == "__main__":
    main()
