"""Rebuild strict and native encoding probes against disposable single-site mutants, twice."""

from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
MANIFEST = Path(__file__).with_name("manifest.json")
PROBES = {
    "strict": ROOT / "test/cmake/strict/main.cpp",
    "encoder": Path(__file__).with_name("encoder.cpp"),
}


def snapshot():
    paths = [
        "include",
        "test/cmake/strict",
        "test/mutation",
        "test/support",
        "test/fixtures",
        "fuzz_test/corpus",
    ]
    return {
        path: sha256(path.read_bytes()).digest()
        for folder in paths
        for path in (ROOT / folder).rglob("*")
        if path.is_file()
    }


def probe(target, case=None):
    with tempfile.TemporaryDirectory() as temporary:
        stage = Path(temporary)
        headers = shutil.copytree(ROOT / "include", stage / "include")
        if case:
            path = headers / "dacoexec" / case["header"]
            if not path.resolve().is_relative_to(headers):
                raise ValueError(f"Header outside staging directory: {path}")
            original = path.read_text()
            patched, count = re.subn(case["pattern"], case["replacement"], original)
            if count != 1 or patched == original:
                print(f"{path}: expected one changed site, got {count} matches")
                return "invalid"
            path.write_text(patched)

        binary = stage / target
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        flags = ["-std=c++20", "-I", headers]
        if target == "strict":
            flags.extend(["-fno-exceptions", "-DDACOEXEC_TEST_NO_EXCEPTIONS"])
        try:
            build = subprocess.run([*compiler, *flags, PROBES[target], "-o", binary], timeout=90)
            if build.returncode:
                return "invalid"
            status = subprocess.run([binary], timeout=10).returncode
        except subprocess.TimeoutExpired:
            return "timed out"
        if case is None:
            return "passed" if status == 0 else f"failed ({status})"
        if status == case["assertion"]:
            return "killed"
        if status == 0:
            # Equivalence requires a documented analysis in the manifest.
            return "equivalent" if case.get("equivalent_reason") else "survived"
        return f"unexpected exit ({status})"


def campaign(cases):
    for target in PROBES:
        baseline = probe(target)
        if baseline != "passed":
            raise RuntimeError(f"Clean {target} baseline {baseline}")
    results = []
    for case in cases:
        outcome = probe(case.get("probe", "strict"), case)
        print(f"{case['name']}: {outcome}", flush=True)
        results.append(outcome)
    return results


def main():
    cases = json.loads(MANIFEST.read_text())
    if not cases or any(not 0 < case["assertion"] < 126 for case in cases):
        raise ValueError("Expected designated nonzero assertion exit codes")
    before = snapshot()
    try:
        first = campaign(cases)
        second = campaign(cases)
        if first != second or set(first) - {"killed", "equivalent"}:
            raise SystemExit("Inconsistent or unexplained mutation results")
    finally:
        if snapshot() != before:
            raise RuntimeError("Source or fixture changed during the campaign")


if __name__ == "__main__":
    main()
