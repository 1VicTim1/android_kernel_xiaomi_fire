#!/usr/bin/env python3
"""Check Fire libperfmgr node references and first-active-value arbitration."""
import json
import re
import subprocess
from pathlib import Path

cfg = json.loads((Path(__file__).resolve().parents[1] / "configs/powerhint.json").read_text())
nodes = {n["Name"]: n for n in cfg["Nodes"]}
assert len(nodes) == len(cfg["Nodes"]) == len({n["Path"] for n in nodes.values()})
actions = {}
for n in nodes.values():
    values = n["Values"]
    assert values and len(set(values)) == len(values)
    default = n.get("DefaultIndex", len(values) - 1)
    assert 0 <= default < len(values)
    if n.get("Type") == "Property":
        assert values[default] == ("0" if n["Name"] == "FireGame" else "")
    else:
        assert all(values)
for a in cfg["Actions"]:
    node = a["Node"]
    hint = actions.setdefault(a["PowerHint"], {})
    assert node not in hint and a["Value"] in nodes[node]["Values"]
    assert isinstance(a["Duration"], int) and a["Duration"] >= 0
    hint[node] = (a["Value"], a["Duration"])


def select(node, active, elapsed=0):
    values = nodes[node]["Values"]
    votes = [actions[h][node] for h in active if node in actions[h]]
    live = [values.index(v) for v, ms in votes if not ms or elapsed < ms]
    return values[min(live, default=nodes[node].get("DefaultIndex", len(values) - 1))]


assert select("DoubleTapWake", ["DOUBLE_TAP_TO_WAKE"], 3600000) == "1"
assert select("DoubleTapWake", []) == "0"
assert actions["GAME"] == {"TAUclampMin": ("25", 0), "FireGame": ("1", 0)}
assert select("FireGame", ["GAME"], 60000) == "1"
assert select("FireGame", ["GAME_LOADING"]) == select("FireGame", []) == "0"
assert all(0 < ms <= 3000 for _, ms in actions["GAME_LOADING"].values())
game = ["GAME", "GAME_LOADING"]
assert select("TAUclampMin", game) == "50"
assert select("TAUclampMin", game + ["LAUNCH", "INTERACTION"]) == "100"
assert select("CPUBigMinFreq", game + ["INTERACTION"]) == "1710000"
assert select("GPUBoostOpp", game + ["LAUNCH"]) == "13"
assert select("TAUclampMin", game, 3000) == "25"
assert select("TAUclampMin", []) == "0"
for node in ("CPULittleMinFreq", "CPUBigMinFreq", "GPUBoostOpp", "DRAMMinFreq"):
    assert select(node, game, 3000) == select(node, [])
assert nodes["CPULittleMinFreq"]["Values"][0] == "1700000"
for mode in ("LAUNCH", "DISPLAY_CHANGE"):
    assert select("CPULittleMinFreq", [mode]) == "1700000"
assert select("CPULittleMinFreq", game) == "1500000"
assert nodes["CPUBigMinFreq"]["Values"][0] == "2000000"
assert "1800000" in nodes["CPUBigMinFreq"]["Values"]
# Execute the exact Soong sed expression and check the whole output.
root = Path(__file__).resolve().parents[1]
rule = (root / "Android.bp").read_text().split('name: "fire_powerhint_g75_json"', 1)[1]
expr = re.search(r"cmd: \"sed '([^']+)'", rule)[1].replace(r'\"', '"')
g75 = json.loads(subprocess.check_output(["sed", expr, root / "configs/powerhint.json"]))
nodes["CPULittleMinFreq"]["Values"][0] = "1800000"
for a in cfg["Actions"]:
    if a["Node"] == "CPULittleMinFreq" and a["PowerHint"] in ("LAUNCH", "DISPLAY_CHANGE"):
        a["Value"] = "1800000"
assert g75 == cfg, "G75 must only change the LITTLE peak and its two votes"
print(f"OK: {len(nodes)} nodes, {len(actions)} hints, MT6768 and G75 floors, game overlap and release")
