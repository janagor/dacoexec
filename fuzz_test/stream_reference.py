"""Replay bounded DEFLATE-family fuzz inputs against Python's zlib."""

import subprocess
import sys
import zlib
from collections import Counter
from pathlib import Path

LIMIT = 64 * 1024
WINDOWS = {"inflate": -15, "zlib": 15, "gzip": 31}


def reference(codec, wire):
    """Return exact plaintext or None for malformed, incomplete or over-limit data."""
    plain = bytearray()
    while wire:
        stream = zlib.decompressobj(WINDOWS[codec])
        try:
            plain.extend(stream.decompress(wire, LIMIT + 1 - len(plain)))
        except zlib.error as error:
            # RFC 1951 allows HDIST up to 32. Default zlib rejects counts
            # over 30 even when the reserved symbols are never used.
            if "too many length or distance symbols" in str(error):
                return NotImplemented
            return None
        if len(plain) > LIMIT or not stream.eof or stream.unconsumed_tail:
            return None
        if not stream.unused_data:
            return plain
        if codec != "gzip":
            return None
        wire = stream.unused_data
    return None


def strict(executable, codec, wire):
    result = subprocess.run([executable, codec], input=wire, stdout=subprocess.PIPE, timeout=5)
    if result.returncode not in (0, 2, 3, 4):
        raise AssertionError(f"strict replay failed with status {result.returncode}")
    return result.returncode, result.stdout


def compare(executable, codec, wire):
    expected = reference(codec, wire)
    code, actual = strict(executable, codec, wire)
    if expected is NotImplemented:
        return "unsupported tree count" if code == 0 else "rejected"
    if expected is None:
        if code == 0:
            raise AssertionError("strict decoder accepted a damaged or oversized stream")
        return "rejected"
    if code == 0:
        if actual != expected:
            raise AssertionError("strict plaintext differs from zlib")
        return "matched"
    if code == 3:
        # Only extension 31 on length symbol 284 is noncanonical.
        bit = int(actual)
        word = int.from_bytes(wire[bit // 8:bit // 8 + 2], "little")
        if bit + 5 <= len(wire) * 8 and (word >> (bit % 8)) & 31 == 31:
            return "noncanonical length"
    if code == 4 and codec == "zlib" and wire[0] >> 4 < 7:
        # Some zlib builds ignore the advertised window. Changing only
        # CMF/FLG to permit 32 KiB must restore the exact plaintext.
        if strict(executable, codec, b"\x78\x9c" + wire[2:]) == (0, expected):
            return "narrow window"
    raise AssertionError(f"strict decoder rejected a shared valid stream (status {code})")


def encode(codec, plain):
    encoder = zlib.compressobj(wbits=WINDOWS[codec])
    return encoder.compress(plain) + encoder.flush()


def check_boundaries(executable, codec):
    exact = encode(codec, bytes(LIMIT))
    if compare(executable, codec, exact) != "matched":
        raise AssertionError("exact output cap did not pass")
    if compare(executable, codec, encode(codec, bytes(LIMIT + 1))) != "rejected":
        raise AssertionError("oversized output passed")
    if codec == "inflate":
        wire = bytes.fromhex("731cf90000")
        if compare(executable, codec, wire) != "noncanonical length":
            raise AssertionError("accepted alternate length 258 encoding")
    if codec == "zlib":
        # Stored zeros followed by a fixed distance 257 in a 256-byte window.
        wire = bytes.fromhex("081d000101fefe") + bytes(257) + bytes.fromhex("0306000001040001")
        if compare(executable, codec, wire) not in ("narrow window", "rejected"):
            raise AssertionError("accepted an out-of-window distance")
    if codec == "gzip":
        if compare(executable, codec, exact + encode(codec, b"")) != "matched":
            raise AssertionError("rejected empty final gzip member")


def run(executable, codec, *folders):
    check_boundaries(executable, codec)
    counts = Counter()
    for folder in folders:
        for path in sorted(Path(folder).iterdir()):
            if not path.is_file():
                continue
            with path.open("rb") as source:
                wire = source.read(LIMIT + 1)
            if len(wire) > LIMIT:
                raise AssertionError(f"oversized corpus input {path}")
            try:
                counts[compare(executable, codec, wire)] += 1
                # Most mutations are damaged. Reuse each as plaintext for an
                # independently encoded valid case, leaving room for framing.
                plain = wire[:LIMIT - 128]
                if strict(executable, codec, encode(codec, plain)) != (0, plain):
                    raise AssertionError("zlib-generated stream failed to round trip")
                counts["generated"] += 1
            except (AssertionError, subprocess.TimeoutExpired) as error:
                raise AssertionError(f"{path}: {error}") from error
    if not counts["matched"] or not counts["rejected"]:
        raise AssertionError(f"missing valid or damaged {codec} corpus inputs")
    print(f"{codec} vs zlib {zlib.ZLIB_RUNTIME_VERSION}: {dict(counts)}")


if __name__ == "__main__":
    run(*sys.argv[1:])
