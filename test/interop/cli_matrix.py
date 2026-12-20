"""Reconcile the published file examples with CLI help and native magic."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def selectors(cli, command, option):
    help_text = subprocess.check_output([cli, command, "--help"], text=True)
    match = re.search(rf"--{option} TEXT:{{([^}}]+)}}", help_text)
    if not match:
        raise AssertionError(help_text)
    return match[1].split(",")


def check(cli, work):
    algorithms = selectors(cli, "compress", "algorithm")
    formats = selectors(cli, "decompress", "format")
    data = bytes(range(256)) + b"ab" * 2048
    (work / "input.bin").write_bytes(data)
    examples = (ROOT / "README.md").read_text(encoding="utf-8").split("## CLI\n")[1]
    commands = examples.split("```sh\n")[1].split("```")[0].splitlines()
    registry = (ROOT / "docs/archive-formats.md").read_text(encoding="utf-8")
    native = {}
    for row in registry.splitlines():
        if row.startswith("| [D"):
            magic = row[3:7]
            for name in re.findall(r"`([a-z0-9-]+)`", row.split("|")[-2]):
                native[name] = magic.encode("ascii")

    if len(commands) != 2 * len(algorithms) or sorted(algorithms) != sorted([*native, *formats]):
        raise AssertionError("Mismatched CLI help, registry or example count")
    for start in range(0, len(commands), 2):
        encode, decode = (line.split() for line in commands[start:start + 2])
        name = encode[3]
        if (encode[:3] != ["dacoexec", "compress", "--algorithm"]
                or decode[:2] != ["dacoexec", "decompress"] or encode[-1] != decode[-2]
                or encode[-2] != "input.bin"):
            raise AssertionError((encode, decode))
        algorithms.remove(name)
        if name in formats:
            if decode[2:4] != ["--format", name]:
                raise AssertionError(decode)
            formats.remove(name)
        for args in (encode, decode):
            subprocess.run([cli, *args[1:]], cwd=work, check=True)
        if (work / decode[-1]).read_bytes() != data:
            raise AssertionError(name)
        if name in native and (work / encode[-1]).read_bytes()[:4] != native[name]:
            raise AssertionError(name)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory))
