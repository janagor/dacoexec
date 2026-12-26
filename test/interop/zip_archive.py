"""ZIP cross-reader checks. All data is generated locally by this script."""

import io
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import warnings
import zipfile
import zlib


class ForwardOnly(io.BytesIO):
    def seek(self, *args):
        raise io.UnsupportedOperation


def fixture():
    # 0..33 Store, 34..69 raw DEFLATE, 70..163 directory, 164..185 end.
    output = io.BytesIO()
    with zipfile.ZipFile(output, "w") as archive:
        for name, data, method in [("a", b"abc", 0), ("b", b"xyz", 8)]:
            item = zipfile.ZipInfo(name)
            item.create_system = 3  # Pin the Unix creator field even on Windows.
            archive.writestr(item, data, compress_type=method)
    data = output.getvalue()
    assert data[31:34] == b"abc"
    assert data[65:70] == bytes.fromhex("aba8ac0200")
    assert zlib.decompress(data[65:70], -15) == b"xyz"
    assert data[70:74] == b"PK\1\2" and data[164:168] == b"PK\5\6"
    return data


def main():
    cli = Path(sys.argv[1]).resolve()
    data = fixture()
    seed = Path(__file__).resolve().parents[2] / "fuzz_test/corpus/zip_decoder/two.zip"
    assert seed.read_bytes() == data

    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        wire = root / "test.zip"
        output = root / "out.bin"

        def run(*arguments, success=True):
            result = subprocess.run([cli, *arguments], capture_output=True, cwd=root)
            assert result.returncode == (0 if success else 1), (arguments, result)
            return result.stdout

        def read(index, expected, *options):
            output.write_bytes(b"untouched")
            before = set(root.iterdir())
            run("zip-read", wire, str(index), output, "--force", *options, success=expected is not None)
            assert output.read_bytes() == (expected if expected is not None else b"untouched")
            assert before == set(root.iterdir())

        wire.write_bytes(data)
        assert run("zip-list", wire).splitlines() == [b"0\t3\tfile\ta", b"1\t3\tfile\tb"]
        read(1, b"xyz", "--max-output-size", "3")
        read(1, None, "--max-output-size", "2")
        read(0, b"abc")
        read(2, None)
        for offset in (34, 40, 42, 48, 52, 56, 64, 65):
            damaged = bytearray(data)
            damaged[offset] ^= 1
            wire.write_bytes(damaged)
            read(0, b"abc")
            read(1, None)

        # Deflate sees exactly its declared range. A suffix *inside* it fails.
        damaged = bytearray(data[:70] + b"!" + data[70:])
        struct.pack_into("<I", damaged, 52, 6)
        struct.pack_into("<I", damaged, 118 + 20, 6)
        struct.pack_into("<I", damaged, 165 + 16, 71)
        wire.write_bytes(damaged)
        read(1, None)
        for cut in (data[:120] + data[164:], data[:-1], data + b"!"):
            wire.write_bytes(cut)
            run("zip-list", wire, success=False)

        # Same invalid CRC in local and central records. Only the late
        # plaintext check can reject the file after the temporary write.
        large = bytes(range(256)) * 831
        with zipfile.ZipFile(wire, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("a", large)
        read(0, large)
        damaged = bytearray(wire.read_bytes())
        damaged[14] ^= 1
        damaged[-22 - 47 + 16] ^= 1
        wire.write_bytes(damaged)
        read(0, None)

        with zipfile.ZipFile(wire, "w") as archive:
            archive.writestr("folder/", b"")
            with warnings.catch_warnings():
                warnings.filterwarnings("ignore", message="Duplicate name")
                archive.writestr("dup", b"first")
                archive.writestr("dup", b"second", compress_type=8)
            archive.comment = b"PK\5\6" + bytes(65531)
        read(2, b"second")
        read(1, b"first")
        read(0, None)
        assert len(run("zip-list", wire).splitlines()) == 3

        for method in (0, 8):
            for wide in (False, True):
                output_stream = ForwardOnly()
                # Its real CRC32 equals the optional descriptor signature.
                plain = bytes.fromhex("ac0a7ad5")
                assert zlib.crc32(plain) == 0x08074B50
                with zipfile.ZipFile(output_stream, "w", method) as archive:
                    with archive.open("d", "w", force_zip64=wide) as item:
                        item.write(plain)
                signed = output_stream.getvalue()
                wire.write_bytes(signed)
                read(0, plain)
                pos = signed.index(b"PK\7\10PK\7\10")
                unsigned = bytearray(signed[:pos] + signed[pos + 4 :])
                struct.pack_into("<I", unsigned, len(unsigned) - 6, pos + (20 if wide else 12))
                wire.write_bytes(unsigned)
                read(0, plain)
                unsigned[pos + 4] ^= 1
                wire.write_bytes(unsigned)
                read(0, None)

        # Exercise the native writer at the maximum ZIP32 entry count.
        if len(sys.argv) > 2:
            subprocess.run([Path(sys.argv[2]).resolve(), wire], check=True)
            assert wire.read_bytes()[-42:-38] != b"PK\6\7"
            with zipfile.ZipFile(wire) as archive:
                assert len(archive.infolist()) == 65535
                assert archive.read("0") == archive.read("65534") == b""

        # A ZIP32 entry count of exactly 65535 is also a ZIP64 sentinel.
        # Python emits a classic end for that count and a locator at 65536.
        with zipfile.ZipFile(wire, "w") as archive:
            for number in range(65535):
                archive.writestr(str(number), b"")
        assert wire.read_bytes()[-42:-38] != b"PK\6\7"
        read(65534, b"")
        with zipfile.ZipFile(wire, "a") as archive:
            archive.writestr("wide", b"ZIP64")
        assert wire.read_bytes()[-42:-38] == b"PK\6\7"
        read(65535, b"ZIP64")

        # A valid Deflate body abuts the next local header with no gap.
        with zipfile.ZipFile(wire, "w") as archive:
            archive.writestr("first", b"xyz", compress_type=8)
            archive.writestr("second", b"abc")
            archive.comment = struct.pack("<4s4H2IH", b"PK\5\6", 0, 0, 1, 1, 0, 204, 0)
        read(0, b"xyz")
        read(1, b"abc")

        # Sparse prefix forces a real ZIP64 locator and 64-bit local offset.
        with wire.open("wb") as stream:
            stream.seek(2**32 + 64)
            with zipfile.ZipFile(stream, "w") as archive:
                archive.writestr("high", b"offset")
        read(0, b"offset")
        with wire.open("r+b") as stream:
            stream.seek(-34, 2)
            stream.write(b"\0" * 8)
        read(0, None)

        (root / "plain").write_bytes(b"store")
        (root / "packed").write_bytes(large)
        for options in ([], ["--zip64"]):
            run("zip-create", wire, "--force", *options)
            assert run("zip-list", wire) == b""
            with zipfile.ZipFile(wire) as archive:
                assert not archive.infolist()
            run("zip-create", wire, "--store", "plain", "--deflate", "packed", "--force", *options)
            with zipfile.ZipFile(wire) as archive:
                assert [info.compress_type for info in archive.infolist()] == [0, 8]
                assert archive.read("plain") == b"store" and archive.read("packed") == large
            if unzip := shutil.which("unzip"):
                subprocess.run([unzip, "-t", wire], capture_output=True, check=True)
            read(1, large)
            read(0, b"store")
        if tool := shutil.which("zip"):
            wire.unlink()
            subprocess.run([tool, wire, "plain", "packed"], cwd=root, capture_output=True, check=True)
            read(1, large)
            read(0, b"store")
        previous = wire.read_bytes()
        run("zip-create", wire, "--store", "missing", "--force", success=False)
        assert wire.read_bytes() == previous


if __name__ == "__main__":
    main()
