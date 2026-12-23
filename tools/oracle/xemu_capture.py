"""Capture the retail main loop through xemu's local i386 GDB stub."""
from __future__ import annotations

import argparse
from contextlib import contextmanager
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from plan import BOUNDARY, COUNTER, FINAL, OUT, ROOT, Plan, hash_region, read_json, require, sha


class Remote:
    """Acknowledged GDB remote packets. Request only hex-encoded replies."""

    def __init__(self, sock):
        self.sock = sock
        self.reader = sock.makefile("rb")

    def byte(self):
        b = self.reader.read(1)
        if not b:
            raise ConnectionError("xemu closed the GDB socket")
        return b

    def request(self, text):
        message = text.encode("ascii")
        self.sock.sendall(b"$" + message + b"#%02x" % (sum(message) & 255))
        require(self.byte() == b"+", "GDB command not acknowledged")
        require(self.byte() == b"$", "Missing GDB packet")
        reply = bytearray()
        while (b := self.byte()) != b"#":
            require(len(reply) < 65536, "Oversize GDB packet")
            reply.extend(b)
        require(int(self.reader.read(2), 16) == sum(reply) & 255, "Bad GDB checksum")
        self.sock.sendall(b"+")
        require(reply and not reply.startswith(b"E"), f"GDB request {text} failed")
        return reply.decode("ascii")

    def read(self, va, size):
        result = bytearray()
        while len(result) < size:
            n = min(1024, size - len(result))
            chunk = bytes.fromhex(self.request(f"m{va + len(result):x},{n:x}"))
            require(len(chunk) == n, f"Short read at 0x{va + len(result):08X}")
            result.extend(chunk)
        return result

    def breakpoint(self, install, va=BOUNDARY):
        cmd = "Z1" if install else "z1"
        require(self.request(f"{cmd},{va:x},1") == "OK", "Breakpoint rejected")

    def resume(self, cmd):
        require(self.request(cmd).startswith(("T05", "S05")), "Unexpected guest stop")

    def stop(self, va):
        self.breakpoint(True, va)
        self.resume("c")
        self.breakpoint(False, va)
        regs = bytes.fromhex(self.request("g"))
        require(int.from_bytes(regs[32:36], "little") == va, f"Expected stop at 0x{va:08X}")
        return regs

    def word(self, va):
        return int.from_bytes(self.read(va, 4), "little")

    def advance(self, tick, payload):
        # Break on return first so the next continue cannot hit the same entry.
        self.stop(0x11015)
        require(self.word(COUNTER) == tick + 1, f"Missing helper return at {tick}")
        if payload is None:
            return
        # At the XPP copy, ESI is the report, EDX its length. Only feed a
        # validated port-one handle, never the guest's output buffer.
        regs = self.stop(0x3CCDB1)
        src = int.from_bytes(regs[24:28], "little")
        length = int.from_bytes(regs[8:12], "little")
        esp = int.from_bytes(regs[16:20], "little")
        caller = self.word(esp + 12)
        handles = {0x197ADB: 0x89E0C0, 0x198A63: 0x506E04}
        require(caller in handles and length == 18 and src == self.word(handles[caller]) + 20
                and src == self.word(esp + 16) + 20 and 0x80000000 <= src <= 0x83FFFFEE,
                f"Unexpected XPP report at tick {tick}, caller=0x{caller:X}, size={length}")
        require(self.request(f"M{src:x},12:{payload}") == "OK", "XID write failed")


def local_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def connect(proc, port):
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline and proc.poll() is None:
        try:
            return socket.create_connection(("127.0.0.1", port), timeout=120)
        except ConnectionRefusedError:
            time.sleep(0.1)
    raise ConnectionError(f"xemu did not open port {port}, status={proc.poll()}")


@contextmanager
def launch(exe, config, iso, epoch, trace=None):
    # A disposable config, snapshot disk and private loopback ports keep the
    # capture separate from an existing interactive emulator session.
    with tempfile.TemporaryDirectory(dir=OUT) as tmp:
        cfg = Path(tmp) / "xemu.toml"
        shutil.copyfile(config, cfg)
        gdb, qmp = local_port(), local_port()
        require(gdb != qmp, "Port collision, retry capture")
        cmd = [str(exe), "-config_path", str(cfg), "-snapshot", "-S",
               "-dvd_path", str(iso), "-rtc", f"base={epoch[:-1]},clock=vm",
               "-gdb", f"tcp:127.0.0.1:{gdb}",
               "-qmp", f"tcp:127.0.0.1:{qmp},server=on,wait=off"]
        if trace:
            cmd.extend(["-d", "in_asm", "-dfilter", "0x11000..0x3d3660", "-D", str(trace)])
        with (OUT / "xemu.log").open("wb") as log:
            env = dict(os.environ, SDL_AUDIODRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
                       TMP=tmp, TEMP=tmp)
            proc = subprocess.Popen(cmd, cwd=tmp, env=env, stdout=log, stderr=log)
            try:
                with connect(proc, qmp) as control, control.makefile("rb") as stream:
                    info = json.loads(stream.readline())["QMP"]["version"]
                    version = info["qemu"]
                    version_id = ".".join(str(version[k]) for k in ("major", "minor", "micro"))
                    with connect(proc, gdb) as sock:
                        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                        remote = Remote(sock)
                        with remote.reader:
                            yield remote, version_id
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()


def capture(plan, remote, xbe, snapshots, expected):
    checks = []
    inputs = {step["tick"]: step["payload"] for step in plan.steps}
    payload = None
    print("[xemu] Waiting for first main-loop entry", flush=True)
    for absolute in range(plan.start + plan.ticks[-1] + 1):
        if absolute:
            remote.advance(absolute - 1, payload)
        remote.stop(BOUNDARY)
        require(remote.word(COUNTER) == remote.word(0x50AE08) == absolute,
                f"Unexpected main-loop counters at tick {absolute}")
        if absolute == 0:
            # Compare the whole clock helper against the local pinned .text
            # image. No guest instruction bytes go in the reference file.
            offset = BOUNDARY - 0x11000 + 0x1000
            require(remote.read(BOUNDARY, 40) == xbe[offset:offset + 40], "Wrong guest code")
            offset = 0x3CCD60 - 0x3CBD40 + 0x3B6000
            require(remote.read(0x3CCD60, 108) == xbe[offset:offset + 108], "Wrong XPP code")
        elif absolute in inputs:
            payload = inputs[absolute]
        tick = absolute - plan.start
        if tick not in plan.ticks:
            continue
        if plan.name == "forest_frontiers_idle":
            require(remote.read(0x5024A4, 7).lower() == b"sc0.sc4"
                    and remote.read(0x6F6978, 16).lower() == b"forest frontiers",
                    f"Forest Frontiers not loaded at tick {tick}")
        hashes = {}
        for key, (va, size) in plan.regions.items():
            buf = remote.read(va, size)
            excl = plan.region_exclusions[key]
            hashes[key] = hash_region(buf, excl)
            path = OUT / plan.name / str(tick) / f"{key}.ramsnap"
            if snapshots:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(buf)
            elif expected:
                ref = expected[len(checks)]["sha256"][key]
                if hashes[key] != ref and path.is_file():
                    old = path.read_bytes()
                    if len(old) == size and hash_region(old, excl) == ref:
                        skip = [False] * size
                        for off, esize in excl:
                            skip[off:off + esize] = [True] * esize
                        offset = next(i for i in range(size) if not skip[i] and old[i] != buf[i])
                        print(f"[xemu] tick={tick} region={key} first_va=0x{va + offset:08X}")
        checks.append(dict(tick=tick, sha256=hashes))
        print(f"[xemu] {plan.name} tick={tick} regions={len(hashes)}", flush=True)
    return checks


def file_digest(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenario", choices=FINAL)
    parser.add_argument("--xemu", default=shutil.which("xemu"))
    parser.add_argument("--config", type=Path, help="Local xemu config with clean HDD and neutral pad")
    parser.add_argument("--trace-blocks", action="store_true",
                        help="Save private TCG translation logs under work/oracle_out")
    options = parser.add_mutually_exclusive_group()
    options.add_argument("--snapshots", action="store_true")
    options.add_argument("--check", action="store_true",
                         help="Compare another xemu run without replacing the golden or snapshots")
    args = parser.parse_args()
    plan = Plan(args.scenario)
    require(args.xemu and Path(args.xemu).is_file(), "xemu missing, supply --xemu")
    require(args.config and args.config.is_file(), "Supply --config with a clean xemu profile")
    expected = plan.reference() if args.check else None
    xbe = plan.xbe.read_bytes()
    require(sha(xbe) == plan.xbe_sha, "Wrong XBE")
    OUT.mkdir(parents=True, exist_ok=True)
    disc = read_json(ROOT / "docs/binary-manifest.json")["disc_image"]
    iso = ROOT / disc["local_relpath"]
    require(file_digest(iso) == disc["sha256"], "Wrong disc image")
    exe = Path(args.xemu).resolve()
    trace = OUT / f"{plan.name}.tcg" if args.trace_blocks else None
    with launch(exe, args.config, iso, plan.epoch, trace) as (remote, version):
        checks = capture(plan, remote, xbe, args.snapshots, expected)
    if expected is not None:
        mismatches = [(a["tick"], key) for a, b in zip(expected, checks)
                      for key in plan.regions if a["sha256"][key] != b["sha256"][key]]
        count = len(plan.ticks) * len(plan.regions)
        print(f"[xemu] comparisons={count} divergences={len(mismatches)}")
        if mismatches:
            tick, key = mismatches[0]
            sys.exit(f"Unstable reference at tick={tick} region={key}")
        return
    # Publish only after every stop and RAM read has completed.
    with (OUT / "xemu.log").open("rb") as log:
        build = log.readline().decode("ascii").strip()
    require(build.startswith("xemu_version: "), "Missing xemu version")
    result = dict(plan.metadata, oracle_version=f"{build}, QEMU {version}, sha256 {file_digest(exe)}",
                  timestamp=datetime.now(timezone.utc).isoformat(), checkpoints=checks)
    pending = OUT / f"{plan.name}.pending.json"
    pending.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    os.replace(pending, plan.golden)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, TypeError, KeyError, subprocess.SubprocessError) as exc:
        sys.exit(f"Capture failed: {exc}")
