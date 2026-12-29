#!/usr/bin/env python3
"""Check imported names against the selected Android arm64 kernel's KMI."""
import argparse
from pathlib import Path
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument("common", type=Path, help="Android common source")
parser.add_argument("dist", type=Path, help="directory with the external .ko files")
parser.add_argument("--raw", type=Path, help="use a release abi_symbollist.raw instead")
args = parser.parse_args()
if args.raw:
    allowed = set(args.raw.read_text().split())
else:
    build = (args.common / "BUILD.bazel").read_text()
    lists = set(re.findall(r'"(gki/aarch64/symbols/[\w.-]+)"', build))
    if "gki/aarch64/symbols/base" not in lists or len(lists) < 2:
        sys.exit("Cannot identify the GKI symbol lists")
    allowed = set()
    for path in lists:
        for line in (args.common / path).read_text().splitlines():
            symbol = line.split("#")[0].strip()
            if symbol and not symbol.startswith("["):
                allowed.add(symbol)

modules = sorted(args.dist.rglob("*.ko"))
if not modules or not allowed:
    sys.exit("Missing modules or empty KMI")
exports = set()
imports = {}
for path in modules:
    undefined = set()
    for line in subprocess.check_output(["llvm-nm", "-P", path], text=True).splitlines():
        fields = line.split()
        if len(fields) < 2:
            continue
        name, kind = fields[:2]
        if kind == "U":
            undefined.add(name)
        elif name.startswith("__ksymtab_"):
            exports.add(name.removeprefix("__ksymtab_"))
    imports[path] = undefined
missing = set()
for path, names in imports.items():
    diff = names - allowed - exports
    if diff:
        print(path.name, *sorted(diff))
        missing.update(diff)
print(f"{len(modules)} modules, {len(allowed)} KMI names, {len(missing)} outside KMI")
sys.exit(bool(missing))
