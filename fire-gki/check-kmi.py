#!/usr/bin/env python3
"""Check imported names against the selected Android arm64 kernel's KMI."""
import argparse
from graphlib import CycleError, TopologicalSorter
from pathlib import Path
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument("common", type=Path, help="Android common source")
parser.add_argument("dist", type=Path, help="directory with the external .ko files")
parser.add_argument("--raw", type=Path, help="use a release abi_symbollist.raw instead")
parser.add_argument("--objects", action="store_true",
                    help="check linked .o files from modules.order before modpost")
parser.add_argument("--abi", type=Path,
                    help="verify imported CRCs against Google abi.stg using kmod")
args = parser.parse_args()
if args.abi and args.objects:
    parser.error("CRC checks require final .ko files")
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

if args.objects:
    order = (args.dist / "modules.order").read_text().splitlines()
    modules = [args.dist / name for name in order]
    if any(p.suffix != ".o" or not p.is_file() for p in modules):
        sys.exit("Expected linked objects listed by Linux 6.12 modules.order")
    print("Preliminary object check only. No CRC or module load verification.")
else:
    modules = sorted(args.dist.rglob("*.ko"))
if not modules or not allowed:
    sys.exit("Missing modules or empty KMI")
exports = {}
prefix = "__export_symbol_" if args.objects else "__ksymtab_"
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
        elif name.startswith(prefix):
            symbol = name.removeprefix(prefix)
            owner = exports.setdefault(symbol, path)
            if owner != path:
                sys.exit(f"Duplicate export {symbol} in {owner} and {path}")
    if args.objects:
        # modpost generates this definition in each module's .mod.c.
        undefined.discard("__this_module")
    imports[path] = undefined
deps = {path: {exports[n] for n in names if n in exports}
        for path, names in imports.items()}
try:
    TopologicalSorter(deps).prepare()
except CycleError as error:
    sys.exit("Circular dependency: " + " -> ".join(p.name for p in error.args[1]))

missing = set()
for path, names in imports.items():
    diff = names - allowed - exports.keys()
    if diff:
        print(path.name, *sorted(diff))
        missing.update(diff)
print(f"{len(modules)} modules, {len(allowed)} KMI names, {len(missing)} outside KMI")
if missing:
    sys.exit(1)
if args.abi:
    reference = {}
    for block in re.findall(r"^elf_symbol \{\n(.*?)^\}", args.abi.read_text(), re.M | re.S):
        name = re.search(r'^  name: "([^"]+)"$', block, re.M)
        crc = re.search(r"^  crc: (0x[0-9a-fA-F]+)$", block, re.M)
        if name and crc:
            reference[name[1]] = int(crc[1], 16)
    if "module_layout" not in reference:
        sys.exit("Missing module_layout CRC in reference ABI")
    checked = set()
    mismatches = set()
    for path, names in imports.items():
        output = subprocess.check_output(
            ["modprobe", "--show-modversions", str(path.resolve())], text=True)
        versions = {name: int(crc, 16) for crc, name in
                    (line.split() for line in output.splitlines())}
        for name in sorted((names - exports.keys()) | {"module_layout"}):
            if name not in reference or versions.get(name) != reference[name]:
                print(path.name, name, "CRC mismatch or absent")
                mismatches.add(name)
            checked.add(name)
    print(f"{len(checked)} GKI symbol CRCs checked, {len(mismatches)} mismatches")
    sys.exit(bool(mismatches))
