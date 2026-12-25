"""Verify that the CLI discards a partially written native archive."""

from pathlib import Path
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
        # No adjacent runs. The raw frame payload exceeds both stdio buffering and the limit.
        (work / "plain.bin").write_bytes(bytes(range(256)) * 1024)
        destination = work / "keep.drl"
        destination.write_bytes(b"previous")
        before = set(work.iterdir())
        for algorithm in ("rle", "huffman"):
            failure = subprocess.run(
                [
                    cli,
                    "compress",
                    "--algorithm",
                    algorithm,
                    "--force",
                    "plain.bin",
                    "keep.drl",
                ],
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
    return 0


if __name__ == "__main__":
    sys.exit(main())
