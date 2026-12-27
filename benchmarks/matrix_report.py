"""Validate the full phase-two sample inventory and render the median tables."""
import argparse
from collections import defaultdict
from hashlib import sha256
from itertools import product
import json
from math import isclose, isfinite
from pathlib import Path
import re
from statistics import median

ROOT = Path(__file__).resolve().parents[1]
MIB = 1 << 20
COUNT = 32768
BYTES = "constant periodic skewed uniform text".split()
WORDS = "constant monotone clustered entropy".split()
ARCHIVES = ("huffman adaptive-huffman rans rans4 tans arithmetic adaptive-range binary "
            "context-binary rle lz77 lzss lz78 lzw bwt-rle range1 range2 ppm-c ppm-d ppm fse")
GROUPS = {
    "archive": ("Native archives", ARCHIVES, BYTES),
    "raw": ("Raw RFC 1951 stream", "deflate", BYTES),
    "stream": ("External streams", "zlib gzip lz4 snappy bzip2", BYTES),
    "block": ("Independent raw blocks", "lzf lz4 snappy", BYTES),
    "transform": ("Byte transforms", "bwt mtf", BYTES),
    "integer": ("Unsigned words", "uleb128 fibonacci omega exp-golomb pack for simple8b", WORDS),
    "signed": ("Signed words", "sleb128 zigzag", WORDS),
    "numeric": ("Numeric transforms", "difference second xor byte-shuffle bit-shuffle", WORDS),
    "timeseries": ("Timestamp and value pairs", "gorilla", ["repeated", "changing"]),
}
DIRECTIONS = ("encode", "decode")
SUFFIX = "/iterations:1/real_time"


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def check_header_inventory():
    root = ROOT / "include/dacoexec"
    public = {path.relative_to(root).as_posix() for path in root.rglob("*.hpp")
              if "detail" not in path.relative_to(root).parts}
    cmake = (ROOT / "CMakeLists.txt").read_text()
    codec_list = re.search(r"set\(DACOEXEC_CODECS\s+([^)]*)\)", cmake)
    require(codec_list, "CMake codec list")
    codecs = codec_list.group(1).split()
    installed = []
    for path in re.findall(r'include/dacoexec/([^"]+\.hpp)"', cmake):
        if "${codec}" in path:
            installed.extend(path.replace("${codec}", name) for name in codecs)
        elif not path.startswith("detail/"):
            installed.append(path)
    require(sorted(public) == sorted(installed), "Public CMake headers")

    def includes(header):
        return set(re.findall(r'#include <dacoexec/([^>]+\.hpp)>', (root / header).read_text()))

    for name in codecs:
        require(includes(f"{name}.hpp") == {f"{name}/decoder.hpp", f"{name}/encoder.hpp"},
                f"{name} umbrella includes")
        require(includes(f"{name}_decoder.hpp") == {f"{name}/decoder.hpp"}, f"{name} decoder forwarding")

    # Protocol headers can be reached through codecs. Compatibility paths and
    # optional execution are deliberately absent from the aggregate header.
    seen = set()
    pending = {"dacoexec.hpp"}
    while pending:
        header = pending.pop()
        seen.add(header)
        pending.update(includes(header) - seen)
    excluded = {"execution.hpp"} | {f"{name}_decoder.hpp" for name in codecs}
    require(public - excluded == seen & public, "Umbrella includes")


def check_inventory(directory):
    hashes = {}
    manifest = ROOT / "benchmarks/matrix-inputs.sha256"
    phase_one = (ROOT / "docs/codec-matrix.md").read_text(encoding="utf-8")
    for line in manifest.read_text().splitlines():
        digest, name = line.split()
        require(name not in hashes and len(digest) == 64, line)
        hashes[name] = digest
        if name in BYTES:
            require(digest in phase_one, f"Changed phase-one input {name}")
        if directory:
            require(sha256((directory / name).read_bytes()).hexdigest() == digest, name)
    expected = {*BYTES, "repeated", "changing"} | {
        f"{prefix}-{name}" for prefix, name in product(("u64", "i64"), WORDS)}
    require(hashes.keys() == expected, "Fixture inventory")
    if directory:
        require({item.name for item in directory.iterdir()} == expected, "Export inventory")
    check_header_inventory()
    selectors = re.findall(r'^dacoexec compress --algorithm (\S+)', (ROOT / "README.md").read_text(), re.M)
    expected_cli = set((ARCHIVES + " deflate " + GROUPS["stream"][1]).split())
    expected_cli -= {"binary", "adaptive-range", "context-binary"}
    require(sorted(expected_cli) == sorted(selectors), "README selector inventory")
    return hashes


def expected_rows():
    for group, (_, names, data) in GROUPS.items():
        for dataset, name, direction in product(data, names.split(), DIRECTIONS):
            yield f"{group}/{name}/{dataset}/{direction}"


def validate_sample(key, sample):
    group, name, dataset, _ = key.split("/")
    typed = group in {"numeric", "integer", "signed", "timeseries"}
    size = COUNT * (16 if group == "timeseries" else 8) if typed else MIB
    require(sample["threads"] == sample["iterations"] == 1 and sample["time_unit"] == "ns", key)
    seconds = sample["real_time"] * 1e-9
    require(isfinite(seconds) and seconds > 0 and sample["input_bytes"] == size, key)
    require(isclose(sample["bytes_per_second"], size / seconds), key)
    require(sample["peak_bytes"] >= 0 and int(sample["peak_bytes"]) == sample["peak_bytes"], key)
    if typed:
        require(sample["count"] == COUNT and isclose(sample["items_per_second"], COUNT / seconds), key)
    else:
        expected = {"stream/lz4": 65536, "stream/bzip2": 900000}.get(f"{group}/{name}", 32768)
        require(sample["block_bytes"] == expected, key)
    if group not in {"numeric", "transform"}:
        require(sample["encoded_bytes"] > 0 and sample["ratio"] == sample["encoded_bytes"] / size, key)
    if name == "pack":
        require(sample["width"] == dict(constant=1, monotone=16, clustered=20, entropy=60)[dataset], key)
    if name in {"uleb128", "fibonacci", "omega", "exp-golomb", "sleb128", "zigzag"}:
        require(0 <= sample["padding_bits"] < 8, key)
    if group == "archive" or (group == "stream" and name in {"lz4", "snappy"}):
        blocks = size / sample["block_bytes"]
        require(0 <= sample["raw_rate"] <= 1 and (sample["raw_rate"] * blocks).is_integer(), key)
    else:
        require("raw_rate" not in sample, key)


def validate(document):
    rows = defaultdict(dict)
    expected = set(expected_rows())
    for sample in document["benchmarks"]:
        key = sample["run_name"].removesuffix(SUFFIX)
        require(key in expected and sample["run_name"] == key + SUFFIX, key)
        require(sample["repetitions"] == 5 and not sample.get("error_occurred"), key)
        if sample["run_type"] == "iteration":
            index = sample["repetition_index"]
            require(sample["name"] == sample["run_name"], key)
            validate_sample(key, sample)
        else:
            require(sample["run_type"] == "aggregate", key)
            index = sample["aggregate_name"]
            require(sample["name"] == sample["run_name"] + "_" + index, key)
        require(index not in rows[key], f"Duplicate {key} {index}")
        rows[key][index] = sample
    require(rows.keys() == expected, f"Missing {expected - rows.keys()}")
    results = {}
    for key, row in rows.items():
        require(row.keys() == {*range(5), "mean", "median", "stddev", "cv"}, f"Missing sample in {key}")
        result = {}
        for counter in ("bytes_per_second", "peak_bytes", "items_per_second", "encoded_bytes",
                        "ratio", "raw_rate", "block_bytes", "count", "padding_bits", "width"):
            if counter not in row[0]:
                continue
            values = [row[i][counter] for i in range(5)]
            result[counter] = median(values)
            require(isclose(result[counter], row["median"][counter]), f"{key} median {counter}")
            if counter not in {"bytes_per_second", "items_per_second", "peak_bytes"}:
                require(len(set(values)) == 1, f"{key} inconsistent {counter}")
        results[key] = result
    return results


def render(results):
    lines = []
    for group, (title, names, data) in GROUPS.items():
        typed = group in {"numeric", "integer", "signed", "timeseries"}
        transform = group in {"numeric", "transform"}
        raw = group in {"archive", "stream"}
        headers = ["Input", "Operation", "Encode MiB/s", "Decode MiB/s", "Encode peak B", "Decode peak B"]
        if not transform:
            headers += ["Ratio"]
        if raw:
            headers += ["RAW %"]
        if typed:
            headers += ["Encode M/s", "Decode M/s"]
            if not transform:
                headers += ["Bits/sample" if group == "timeseries" else "Bits/value"]
        lines += [f"### {title}", "", "| " + " | ".join(headers) + " |",
                  "| --- | --- |" + " ---: |" * (len(headers) - 2)]
        for dataset, name in product(data, names.split()):
            key = f"{group}/{name}/{dataset}"
            pair = [results[key + "/" + direction] for direction in DIRECTIONS]
            first, second = pair
            for field in ("raw_rate", "encoded_bytes", "ratio", "padding_bits", "width"):
                require(first.get(field) == second.get(field), f"{key} mismatched {field}")
            fields = [dataset, name]
            fields += [f"{row['bytes_per_second'] / MIB:.2f}" for row in pair]
            fields += [f"{row['peak_bytes']:,.0f}" for row in pair]
            if not transform:
                fields += [f"{first['ratio']:.6f}"]
            if raw:
                fields += [f"{100 * first['raw_rate']:.3f}" if "raw_rate" in first else "—"]
            if typed:
                fields += [f"{row['items_per_second'] / 1e6:.3f}" for row in pair]
                if not transform:
                    fields += [f"{8 * first['encoded_bytes'] / COUNT:.4f}"]
            lines.append("| " + " | ".join(fields) + " |")
        lines.append("")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("json", type=Path)
    parser.add_argument("--inputs", type=Path)
    parser.add_argument("--check", type=Path, help="Compare generated tables with published Markdown")
    args = parser.parse_args()
    hashes = check_inventory(args.inputs)
    document = json.loads(args.json.read_text())
    text = render(validate(document))
    if args.check:
        report = args.check.read_text(encoding="utf-8")
        require(report.split("## Measurements\n\n", 1)[1] == text, "Published rows differ")
        require(sha256(args.json.read_bytes()).hexdigest() in report, "JSON checksum")
        require(document["context"]["revision"] in report, "Revision")
        require(all(value in report for value in hashes.values()), "Fixture hash")
    else:
        print(text, end="")


if __name__ == "__main__":
    main()
