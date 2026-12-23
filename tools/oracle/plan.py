"""Shared M2 configuration, golden validation and host plan serialization."""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CONFIG = ROOT / "config" / "oracle"
OUT = ROOT / "work" / "oracle_out"
FINAL = {"boot_to_title": 300, "forest_frontiers_idle": 600}
BOUNDARY = 0x195790
COUNTER = 0x89F440


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Plan:
    def __init__(self, name):
        self.name = name
        cfg = read_json(CONFIG / "scenarios.json")
        ram = read_json(CONFIG / "ram-regions.json")
        target = read_json(ROOT / "config/project.json")["primary_target"]
        self.xbe = ROOT / "work/Rollercoaster Tycoon" / target["filename"]
        self.xbe_sha = target["sha256"]
        require(cfg["xbe_sha256"] == ram["xbe_sha256"] == self.xbe_sha, "XBE mismatch")
        rows = [s for s in cfg["scenarios"] if s["id"] == name and s["milestone"] == "M2"]
        require(name in FINAL and len(rows) == 1, "Expected exactly one M2 scenario")
        scenario = rows[0]
        self.ticks = scenario["checkpoint_ticks"]
        require(len(self.ticks) == 4 and self.ticks == sorted(set(self.ticks))
                and all(type(t) is int for t in self.ticks)
                and self.ticks[0] == 0 and self.ticks[-1] == FINAL[name], "Invalid checkpoints")
        self.golden = ROOT / "tests/golden" / f"{name}.golden.json"
        require(ROOT / scenario["golden_file"] == self.golden, "Unexpected golden path")
        self.epoch = cfg["rtc_epoch_utc"]
        dt = datetime.strptime(self.epoch, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc)
        self.filetime = (int(dt.timestamp()) + 11644473600) * 10000000
        self.regions = {}
        cursor = 0x4D66C0
        for index, r in enumerate(ram["regions"]):
            key, va, size = r["id"], int(r["va"], 16), int(r["size"], 16)
            require(re.fullmatch("[a-z0-9_]{1,63}", key) and key not in self.regions,
                    "Invalid or duplicate region")
            if index == 6:
                require(cursor == 0x89F810, "Wrong .data extent")
                cursor = 0x89F820
            require(va == cursor and size > 0, f"Gap or overlap at {key}")
            self.regions[key] = (va, size)
            cursor += size
        require(len(self.regions) == 7 and cursor == 0x89FAF0, "Wrong DATASEG extent")
        script = scenario["input_script"]
        require(script == f"config/oracle/{name}.input.json", f"{name}: no validated input script")
        raw = (ROOT / script).read_bytes()
        inputs = json.loads(raw)
        self.start = inputs.get("start_tick", 0)
        require(type(self.start) is int and 0 <= self.start <= 10000, "Bad start tick")
        self.steps = inputs["steps"]
        require(0 < len(self.steps) <= 256, "Invalid input count")
        last = -1
        for step in self.steps:
            tick = step["tick"]
            require(type(tick) is int and last < tick <= self.start
                    and re.fullmatch("[0-9a-f]{36}", step["payload"]), "Invalid XID step")
            last = tick
        require(self.steps[0]["tick"] == 0 and int(self.steps[0]["payload"], 16) == 0,
                "Expected neutral initial input")
        require(int(self.steps[-1]["payload"], 16) == 0, "Expected idle input")
        self.metadata = dict(scenario_id=name, xbe_sha256=self.xbe_sha,
                             input_sha256=sha(raw), rtc_epoch_utc=self.epoch,
                             regions_sha256=sha(json.dumps(self.regions, sort_keys=True).encode()),
                             boundary_va=f"0x{BOUNDARY:08X}", oracle_tool="xemu")

    def reference(self):
        require(self.golden.is_file(), f"{self.name}: missing {self.golden.name} from xemu")
        data = read_json(self.golden)
        require(all(data[k] == v for k, v in self.metadata.items()), "Stale oracle metadata")
        require(data["oracle_version"] and data["timestamp"], "Missing capture provenance")
        checks = data["checkpoints"]
        require([p["tick"] for p in checks] == self.ticks, "Missing or unordered checkpoints")
        for p in checks:
            hashes = p["sha256"]
            require(hashes.keys() == self.regions.keys() and
                    all(re.fullmatch("[0-9a-f]{64}", h) for h in hashes.values()),
                    f"Invalid oracle regions at tick {p['tick']}")
        return checks

    def emit(self, probe):
        checks = None if probe else self.reference()
        print(self.xbe_sha, self.filetime, len(self.steps), self.start)
        for step in self.steps:
            print(step["tick"], step["payload"])
        for key, (va, size) in self.regions.items():
            print(key, f"{va:x}", f"{size:x}")
        for i, tick in enumerate(self.ticks):
            print(tick)
            if checks:
                for key in self.regions:
                    print(checks[i]["sha256"][key])


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("scenario", choices=FINAL)
    ap.add_argument("--probe", action="store_true")
    args = ap.parse_args()
    try:
        Plan(args.scenario).emit(args.probe)
    except (KeyError, ValueError, TypeError, OSError) as exc:
        sys.exit(f"Oracle plan: {exc}")
