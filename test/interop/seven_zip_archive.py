"""Independent 7-Zip archives, non-solid writes and checked publication."""

from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib


def seeds(root):
    root = root.resolve()
    with tempfile.TemporaryDirectory() as work:
        source = Path(work)
        plain = bytes((i * 73 + 31) % 256 for i in range(1027))
        (root / "seven_zip_round_trip" / "sample").write_bytes(plain)
        (source / "first").write_bytes(plain)
        (source / "second").write_bytes(plain[:71])
        (source / "empty").touch()
        (source / "folder").mkdir()
        for name, options in [
            ("copy", ["-m0=Copy", "-mhc=off"]),
            ("solid", ["-m0=LZMA", "-ms=on", "-mhc=off"]),
            ("encoded", ["-m0=LZMA2", "-ms=on", "-mhc=on"]),
            ("filtered", ["-m0=ARM", "-m1=Delta:3", "-m2=LZMA2", "-mhc=off"]),
        ]:
            subprocess.run(["7zz", "a", "-t7z", "-mtm=off", "-mta=off", "-mtc=off", "-mtr=off",
                            *options, "archive.7z", "first", "second", "empty", "folder"], cwd=work, check=True,
                           stdout=subprocess.DEVNULL)
            path = source / "archive.7z"
            (root / "seven_zip_decoder" / name).write_bytes(path.read_bytes())
            path.unlink()


def archive(body, header):
    fields = struct.pack("<QQI", len(body), len(header), zlib.crc32(header))
    return bytes.fromhex("377abcaf271c0004") + struct.pack("<I", zlib.crc32(fields)) + fields + body + header


def main():
    reference = shutil.which("7zz") or shutil.which("7z")
    if not reference:
        return 77
    cli = Path(sys.argv[1]).resolve()

    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        wire = root / "reference.7z"
        created = root / "created.7z"
        restored = root / "restored"
        folder = root / "folder"
        folder.mkdir()
        files = {
            "first": random.Random(9847).randbytes(65629),
            "second": (bytes.fromhex("123456eb48000001") * 1201) + b"end",
            "empty": b"",
        }
        for name, data in files.items():
            (root / name).write_bytes(data)

        def run(*args):
            return subprocess.run(args, cwd=root, check=True, stdout=subprocess.PIPE).stdout

        def reject(*args):
            restored.write_bytes(b"previous")
            before = set(root.iterdir())
            result = subprocess.run([cli, *args, "--force"], cwd=root, capture_output=True)
            assert result.returncode == 1, (args, result.stderr)
            assert restored.read_bytes() == b"previous" and set(root.iterdir()) == before
            return result.stderr

        cases = [
            ["-m0=Copy", "-mhc=off"],
            ["-m0=LZMA", "-ms=off", "-mhc=off"],
            ["-m0=LZMA", "-ms=on", "-mhc=on"],
            ["-m0=LZMA2", "-ms=on", "-mhc=on"],
            ["-m0=ARM", "-m1=Delta:3", "-m2=LZMA2", "-ms=on", "-mhc=off"],
            ["-m0=PPC", "-m1=LZMA", "-ms=on", "-mhc=off"],
        ]
        for options in cases:
            wire.unlink(missing_ok=True)
            run(reference, "a", *options, wire, *files, "folder")
            data = wire.read_bytes()
            offset = 32 + int.from_bytes(data[12:20], "little")
            if "-mhc=on" in options:
                assert data[offset] == 23
            rows = run(cli, "7z-list", wire).splitlines()
            assert len(rows) == 4
            found = set()
            for expected, line in enumerate(rows):
                index, size, kind, raw_name = line.split(b"\t")
                name = raw_name.decode("ascii")
                index = index.decode("ascii")
                size = size.decode("ascii")
                assert int(index) == expected
                found.add(name)
                if name == "folder":
                    assert (size, kind) == ("0", b"dir")
                    reject("7z-read", wire, index, restored)
                    continue
                assert int(size) == len(files[name]) and kind == b"file"
                run(cli, "7z-read", wire, index, restored, "--force", "--max-output-size", size)
                assert restored.read_bytes() == files[name], (options, name)
                if name == "second" and "-ms=on" in options:
                    reject("7z-read", wire, index, restored, "--max-folder-size", size)
            assert found == set(files) | {"folder"}
            reject("7z-read", wire, "4", restored)
            wire.write_bytes(data[:-1])
            reject("7z-read", wire, "2", restored)

        for filters in ([], ["--delta", "7"], ["--branch", "arm"], ["--branch", "powerpc", "--delta", "3"]):
            run(cli, "7z-create", created, "--copy", "folder", "empty", "first", "--lzma", "second",
                "--lzma2", "first", *filters, "--force")
            run(reference, "t", created)
            details = run(reference, "l", "-ba", "-slt", created).splitlines()
            names = [b"folder", b"empty", b"first", b"second", b"first"]
            assert [line[7:] for line in details if line.startswith(b"Path = ")] == names
            assert [int(line[7:]) for line in details if line.startswith(b"Size = ")] == [
                0, 0, len(files["first"]), len(files["second"]), len(files["first"])]
            assert [line[8:] for line in details if line.startswith(b"Block = ") and line[8:]] == [b"0", b"1", b"2"]
            assert run(reference, "x", "-so", created, "second") == files["second"]
            assert run(reference, "x", "-so", created, "first") == files["first"] * 2
            listing = run(cli, "7z-list", created).splitlines()
            assert [row.split(b"\t")[-1] for row in listing] == names
            for index in ("2", "4"):
                run(cli, "7z-read", created, index, restored, "--force")
                assert restored.read_bytes() == files["first"]

        run(cli, "7z-create", created, "--force")
        run(reference, "t", created)
        assert not run(cli, "7z-list", created)
        reject("7z-create", restored, "--lzma2", "second", "--max-input-size", "0")
        reject("7z-create", restored, "--copy", "first", "--max-output-size", "32")
        reject("7z-create", restored, "--copy", restored)

        # A plain Copy folder with two file CRCs. The second file can invalidate
        # an already emitted prefix when only the first file was requested.
        streams = bytes.fromhex("01 04 06 00 01 09 03 00 07 0b 01 00 01 01 00 0c 03 00")
        files_info = bytes.fromhex("05 02 11 09 00 61 00 00 00 62 00 00 00 00 00")
        substreams = bytes.fromhex("08 0d 02 09 01 0a 01 43beb7e8 382ba9c2 00 00")
        header = streams + substreams + files_info
        wire.write_bytes(archive(b"abc", header))
        run(reference, "t", wire)
        run(cli, "7z-read", wire, "0", restored, "--max-output-size", "1", "--force")
        assert restored.read_bytes() == b"a"
        wire.write_bytes(archive(b"abd", header))
        reject("7z-read", wire, "0", restored)
        # Packed checksums apply even when no plaintext checksum is present.
        packed = streams[:7] + bytes.fromhex("0a 01 c2412435") + streams[7:] + bytes.fromhex("08 0d 02 09 01 00 00")
        wire.write_bytes(archive(b"abc", packed + files_info))
        run(cli, "7z-read", wire, "1", restored, "--force")
        assert restored.read_bytes() == b"bc"
        wire.write_bytes(archive(b"abd", packed + files_info))
        reject("7z-read", wire, "1", restored)
        # Unsupported encrypted and multi-input graphs must fail during listing.
        for coder in ("04 06 f1 07 01", "11 00 02 01", "04 03 03 01 1b"):
            unsupported = streams[:13] + bytes.fromhex(coder) + streams[15:]
            wire.write_bytes(archive(b"abc", unsupported + substreams + files_info))
            error = reject("7z-read", wire, "0", restored)
            assert b"unencrypted single-volume" in error

        # Real split volumes have an incomplete range in the first part.
        run(reference, "a", "-v8k", "-m0=Copy", "parts.7z", "first")
        reject("7z-read", "parts.7z.001", "0", restored)

        # Multi-byte counts and sizes, plus independent substream tables
        # across 65 separate solid folders with compressed directory data.
        for index in range(130):
            name = f"record-{index:03d}"
            (root / name).write_bytes(name.encode("ascii") * 14 + b"x")
        run(reference, "a", "-ms=2f", "-mhc=on", "-m0=LZMA2", "mixed.7z", "record-*")
        rows = run(cli, "7z-list", "mixed.7z").splitlines()
        assert len(rows) == 130
        for index in (0, 1, 2, 63, 64, 127, 128, 129):
            name = rows[index].split(b"\t")[-1].decode("ascii")
            run(cli, "7z-read", "mixed.7z", str(index), restored, "--force")
            assert restored.read_bytes() == (root / name).read_bytes()

        empty_files = ["empty"] * 1024
        run(cli, "7z-create", created, "--force", "--copy", *empty_files)
        run(reference, "t", created)
        assert len(run(cli, "7z-list", created).splitlines()) == len(empty_files)
        reject("7z-create", restored, "--copy", *empty_files, "empty")
    return 0


if __name__ == "__main__":
    sys.exit(main())
