"""Verify CLI publication on short writes and buffered output errors."""

from pathlib import Path
import random
import signal
import subprocess
import sys
import tempfile


def main():
    if sys.platform != "linux" or not hasattr(signal, "SIGXFSZ"):
        return 77
    try:
        import resource
    except ImportError:
        return 77
    if not hasattr(resource, "RLIMIT_FSIZE"):
        return 77

    def limit_output():
        # Ignore the signal so the CLI sees the failed write and must clean up.
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (1024, 1024))

    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        destination = work / "keep.bin"
        destination.write_bytes(b"previous")
        # No adjacent runs. A small write can stay buffered until flush.
        # The larger RAW payload exceeds both stdio buffering and the limit.
        for copies in (8, 1024):
            (work / "plain.bin").write_bytes(bytes(range(256)) * copies)
            # The repeating byte sequence compresses below the limit with Zstandard and LZMA.
            (work / "noise.bin").write_bytes(random.Random(334).randbytes(256 * copies))
            for algorithm in ("rle", "huffman", "zstd", "lzma", "lzma-raw", "lzma2", "brotli", "flac", "xz"):
                source = "noise.bin" if algorithm in ("zstd", "lzma", "lzma-raw", "lzma2", "brotli", "flac", "xz") else "plain.bin"
                encode = ["compress", "--algorithm", algorithm, "--force", source]
                subprocess.run([cli, *encode, "wire.bin"], cwd=work, check=True)
                before = set(work.iterdir())
                format_args = ["--format", algorithm] if algorithm in ("zstd", "lzma", "lzma-raw", "lzma2", "brotli", "flac", "xz") else []
                for operation in (encode, ["decompress", *format_args, "--force", "wire.bin"]):
                    failure = subprocess.run(
                        [cli, *operation, destination.name],
                        cwd=work,
                        capture_output=True,
                        preexec_fn=limit_output,
                    )
                    if destination.read_bytes() != b"previous":
                        raise AssertionError("CLI replaced the destination after a short write")
                    if set(work.iterdir()) != before:
                        raise AssertionError("CLI left a temporary file after a short write")
                    if (
                        failure.returncode != 1
                        or failure.stderr.strip() != b"dacoexec [dacoexec:10]: I/O error"
                    ):
                        raise AssertionError(failure)
            for codec, flag in (("zip", "--store"), ("tar", "--file"), ("7z", "--copy")):
                create = [f"{codec}-create", f"wire.{codec}", flag, "plain.bin", "--force"]
                subprocess.run([cli, *create], cwd=work, check=True)
                before = set(work.iterdir())
                for operation in ([f"{codec}-create", destination.name, flag, "plain.bin", "--force"],
                                  [f"{codec}-read", f"wire.{codec}", "0", destination.name, "--force"]):
                    failure = subprocess.run([cli, *operation], cwd=work, capture_output=True, preexec_fn=limit_output)
                    if (failure.returncode != 1 or b"I/O error" not in failure.stderr
                            or destination.read_bytes() != b"previous" or set(work.iterdir()) != before):
                        raise AssertionError(failure)
        (work / "pixels").write_bytes(random.Random(42).randbytes(1536))
        (work / "palette").write_bytes(bytes(range(256)) * 3)
        for codec in ("png", "qoi", "gif", "tiff"):
            options = ["--width", "512", "--height", "1", "--force"]
            if codec == "gif":
                options.extend(["--palette", "palette"])
            image = f"image.{codec}"
            subprocess.run([cli, f"{codec}-create", "pixels", image, *options], cwd=work, check=True)
            before = set(work.iterdir())
            for operation in ([f"{codec}-create", "pixels", destination.name, *options],
                              [f"{codec}-read", image, destination.name, "--force"]):
                failure = subprocess.run([cli, *operation], cwd=work, capture_output=True, preexec_fn=limit_output)
                if (failure.returncode != 1 or b"I/O error" not in failure.stderr
                        or destination.read_bytes() != b"previous" or set(work.iterdir()) != before):
                    raise AssertionError(failure)
    return 0


if __name__ == "__main__":
    sys.exit(main())
