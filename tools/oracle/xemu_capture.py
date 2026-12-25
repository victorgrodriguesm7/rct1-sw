"""Capture the retail main loop through xemu's local i386 GDB stub."""
from __future__ import annotations

import argparse
from contextlib import contextmanager
import ctypes
from ctypes import wintypes
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from plan import BOUNDARY, COUNTER, FINAL, OUT, ROOT, Plan, hash_region, read_json, require, sha

ICOUNT = "shift=1,sleep=off"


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

    def write_word(self, va, value):
        data = (value & 0xFFFFFFFF).to_bytes(4, "little").hex()
        require(self.request(f"M{va:x},4:{data}") == "OK", f"Word write failed at 0x{va:08X}")

    def pin_clock_read(self, ke_tick_va, virtual_ms):
        """Execute the clock load after any interrupt that preempts its step."""
        read_va = 0x00190B05
        registers = bytes.fromhex(self.request("g"))
        require(int.from_bytes(registers[32:36], "little") == read_va,
                "Clock pin requested away from the clock load")
        expected_esp = int.from_bytes(registers[16:20], "little")
        for _ in range(1024):
            self.write_word(ke_tick_va, virtual_ms)
            self.resume("s")
            registers = bytes.fromhex(self.request("g"))
            eip = int.from_bytes(registers[32:36], "little")
            if eip == read_va + 2:
                require(int.from_bytes(registers[0:4], "little") == virtual_ms,
                        "Clock load returned an unexpected value")
                return
            registers = self.stop(read_va)
            require(int.from_bytes(registers[16:20], "little") == expected_esp,
                    "Nested clock call interrupted the pinned load")
        raise RuntimeError("Clock load repeatedly interrupted")

    def advance(self, tick, payload, ke_tick_va, virtual_ms):
        # Step through the entire main-loop body (0x00195790 .. 0x00011024)
        # while pinning every GetTickCount() read at 0x00190B05 (mov eax,[eax])
        # to virtual_ms via single-step so xemu's PIT cannot inject +-1 ms
        # jitter into frame deltas or scenario RNG seeding.
        GET_TICK_READ = 0x00190B05
        TICK_BODY_END = 0x00011024
        XPP_COPY = 0x003CCDB1
        self.breakpoint(True, GET_TICK_READ)
        self.breakpoint(True, TICK_BODY_END)
        xpp_armed = payload is not None
        if xpp_armed:
            self.breakpoint(True, XPP_COPY)
        try:
            while True:
                self.resume("c")
                regs = bytes.fromhex(self.request("g"))
                eip = int.from_bytes(regs[32:36], "little")
                if eip == GET_TICK_READ:
                    self.breakpoint(False, GET_TICK_READ)
                    esp = int.from_bytes(regs[16:20], "little")
                    if self.word(esp) == 0x00195ED5:
                        t0 = self.word(0x0089E0F0)
                        esi = int.from_bytes(regs[24:28], "little")
                        self.pin_clock_read(ke_tick_va, (t0 + esi) & 0xFFFFFFFF)
                    else:
                        self.pin_clock_read(ke_tick_va, virtual_ms)
                    self.breakpoint(True, GET_TICK_READ)
                elif xpp_armed and eip == XPP_COPY:
                    src = int.from_bytes(regs[24:28], "little")
                    length = int.from_bytes(regs[8:12], "little")
                    esp = int.from_bytes(regs[16:20], "little")
                    caller = self.word(esp + 12)
                    handles = {0x197ADB: 0x89E0C0, 0x198A63: 0x506E04}
                    require(caller in handles and length == 18 and src == self.word(handles[caller]) + 20
                            and src == self.word(esp + 16) + 20 and 0x80000000 <= src <= 0x83FFFFEE,
                            f"Unexpected XPP report at tick {tick}, caller=0x{caller:X}, size={length}")
                    require(self.request(f"M{src:x},12:{payload}") == "OK", "XID write failed")
                    self.breakpoint(False, XPP_COPY)
                    xpp_armed = False
                elif eip == TICK_BODY_END:
                    require(self.word(COUNTER) == tick + 1, f"Missing helper return at {tick}")
                    break
                else:
                    raise RuntimeError(f"Unexpected stop at 0x{eip:08X} during tick {tick}")
        finally:
            self.breakpoint(False, GET_TICK_READ)
            self.breakpoint(False, TICK_BODY_END)
            if xpp_armed:
                self.breakpoint(False, XPP_COPY)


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


def neutral_keyboard(config):
    """Keep the emulated controller connected while ignoring physical keys."""
    fields = ("a", "b", "x", "y", "back", "guide", "start", "lstick_btn",
              "rstick_btn", "white", "black", "dpad_up", "dpad_down",
              "dpad_left", "dpad_right", "lstick_up", "lstick_left",
              "lstick_right", "lstick_down", "ltrigger", "rstick_up",
              "rstick_left", "rstick_right", "rstick_down", "rtrigger")
    # SDL scancode 0 is UNKNOWN. xemu accepts it and it cannot be pressed.
    section = "[input.keyboard_controller_scancode_map]\n"
    section += "".join(f"{field} = 0\n" for field in fields)
    pattern = r"(?ms)^\[input\.keyboard_controller_scancode_map\][^\n]*(?:\n|\Z).*?(?=^\[|\Z)"
    config, count = re.subn(pattern, section, config)
    require(count <= 1, "Duplicate keyboard controller sections")
    return config if count else config.rstrip() + "\n\n" + section


def clock_state_profile(config, eeprom):
    for key, path in (("hdd_path", ""), ("eeprom_path", eeprom)):
        value = json.dumps(str(path), ensure_ascii=False)
        pattern = rf"(?m)^[ \t]*{key}[ \t]*=[^\n]*$"
        config, count = re.subn(pattern, lambda _: f"{key} = {value}", config)
        require(count == 1, f"The disposable xemu profile needs one {key} field")
    return config


def capture_profile(config):
    """Configure xemu for an exact 640x480 clean client capture without UI chrome."""
    config = re.sub(r"(?ms)^\[display(?:\.[^\]]+)?\][^\n]*(?:\n|\Z).*?(?=^\[|\Z)", "", config)
    config = re.sub(r"(?ms)^\[general\.updates\][^\n]*(?:\n|\Z).*?(?=^\[|\Z)", "", config)
    section = (
        "\n[general.updates]\n"
        "check = false\n\n"
        "[display]\n"
        "filtering = 'nearest'\n\n"
        "[display.window]\n"
        "startup_size = '640x480'\n"
        "last_width = 640\n"
        "last_height = 480\n\n"
        "[display.ui]\n"
        "show_menubar = false\n"
        "show_notifications = false\n"
        "hide_cursor = true\n"
        "fit = 'stretch'\n"
    )
    return config.rstrip() + "\n" + section


def capture_window_ppm(pid: int, path: Path):
    """Capture the exact client-area pixels of xemu's top-level window as P6 PPM."""
    user32 = ctypes.windll.user32
    gdi32 = ctypes.windll.gdi32
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def enum_cb(hwnd, _lp):
        if not user32.IsWindowVisible(hwnd):
            return True
        wpid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(wpid))
        if wpid.value == pid:
            rect = wintypes.RECT()
            if user32.GetClientRect(hwnd, ctypes.byref(rect)):
                w = rect.right - rect.left
                h = rect.bottom - rect.top
                if w >= 320 and h >= 240:
                    found.append((hwnd, w, h))
        return True

    user32.EnumWindows(enum_cb, 0)
    require(found, f"Could not find visible xemu window for PID {pid}")
    hwnd, w, h = found[0]

    hdc_win = user32.GetDC(hwnd)
    hdc_mem = gdi32.CreateCompatibleDC(hdc_win)
    hbmp = gdi32.CreateCompatibleBitmap(hdc_win, w, h)
    old = gdi32.SelectObject(hdc_mem, hbmp)
    try:
        # PW_CLIENTONLY (1) | PW_RENDERFULLCONTENT (2) captures GPU-accelerated surfaces.
        ok = user32.PrintWindow(hwnd, hdc_mem, 3)
        require(ok, "Win32 PrintWindow failed on xemu window")

        class BITMAPINFOHEADER(ctypes.Structure):
            _fields_ = [
                ("biSize", wintypes.DWORD),
                ("biWidth", wintypes.LONG),
                ("biHeight", wintypes.LONG),
                ("biPlanes", wintypes.WORD),
                ("biBitCount", wintypes.WORD),
                ("biCompression", wintypes.DWORD),
                ("biSizeImage", wintypes.DWORD),
                ("biXPelsPerMeter", wintypes.LONG),
                ("biYPelsPerMeter", wintypes.LONG),
                ("biClrUsed", wintypes.DWORD),
                ("biClrImportant", wintypes.DWORD),
            ]

        bmi = BITMAPINFOHEADER()
        bmi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
        bmi.biWidth = w
        bmi.biHeight = -h  # top-down DIB
        bmi.biPlanes = 1
        bmi.biBitCount = 32
        bmi.biCompression = 0  # BI_RGB
        buf = ctypes.create_string_buffer(w * h * 4)
        lines = gdi32.GetDIBits(hdc_mem, hbmp, 0, h, buf, ctypes.byref(bmi), 0)
        require(lines == h, f"GetDIBits returned {lines} != {h}")
    finally:
        gdi32.SelectObject(hdc_mem, old)
        gdi32.DeleteObject(hbmp)
        gdi32.DeleteDC(hdc_mem)
        user32.ReleaseDC(hwnd, hdc_win)

    raw = buf.raw
    rgb = bytearray(w * h * 3)
    rgb[0::3] = raw[2::4]  # R
    rgb[1::3] = raw[1::4]  # G
    rgb[2::3] = raw[0::4]  # B
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(f"P6\n{w} {h}\n255\n".encode("ascii") + bytes(rgb))


class QmpClient:
    """Minimal synchronous QMP client for snapshot restore."""

    def __init__(self, control, stream, pid: int):
        self.control = control
        self.stream = stream
        self.pid = pid
        self._ready = False
        self._seq = 0

    def ensure_ready(self):
        if not self._ready:
            self.request("qmp_capabilities")
            self._ready = True

    def request(self, command, arguments=None):
        self._seq += 1
        req_id = f"{command}_{self._seq}"
        packet = {"execute": command, "id": req_id}
        if arguments is not None:
            packet["arguments"] = arguments
        self.control.sendall(json.dumps(packet).encode("utf-8") + b"\n")
        while line := self.stream.readline():
            response = json.loads(line)
            if response.get("id") == req_id:
                require("return" in response, f"QMP {command} failed: {response.get('error')}")
                return response["return"]
        raise ConnectionError(f"xemu closed QMP while running {command}")

    def screendump(self, path: Path):
        time.sleep(0.05)  # allow xemu's display thread to present the paused frame
        capture_window_ppm(self.pid, path)


def load_clock_state(qmp: QmpClient):
    qmp.ensure_ready()
    deadline = time.monotonic() + 30
    while True:
        devices = qmp.request("human-monitor-command", {"command-line": "info usb"})
        if "Xbox" in devices or "Gamepad" in devices:
            break
        require(time.monotonic() < deadline, "The snapshot gamepad did not initialize")
        time.sleep(0.25)
    result = qmp.request("human-monitor-command", {"command-line": "loadvm m2clock"})
    require(not result, f"Could not restore m2clock: {result}")


@contextmanager
def launch(exe, config, iso, epoch, trace=None, clock_state=None, dump_frames=False):
    # A disposable config, snapshot disk and private loopback ports keep the
    # capture separate from an existing interactive emulator session.
    with tempfile.TemporaryDirectory(dir=OUT) as tmp:
        cfg = Path(tmp) / "xemu.toml"
        profile = neutral_keyboard(config.read_text(encoding="utf-8"))
        if dump_frames:
            profile = capture_profile(profile)
        if clock_state is not None:
            disk = Path(tmp) / "boot.qcow2"
            eeprom = Path(tmp) / "boot.eeprom"
            shutil.copyfile(clock_state / disk.name, disk)
            shutil.copyfile(clock_state / eeprom.name, eeprom)
            profile = clock_state_profile(profile, eeprom)
        cfg.write_text(profile, encoding="utf-8")
        gdb, qmp = local_port(), local_port()
        require(gdb != qmp, "Port collision, retry capture")
        cmd = [str(exe), "-config_path", str(cfg), "-S",
               "-dvd_path", str(iso), "-rtc", f"base={epoch[:-1]},clock=vm",
               "-gdb", f"tcp:127.0.0.1:{gdb}",
               "-qmp", f"tcp:127.0.0.1:{qmp},server=on,wait=off"]
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
                   TMP=tmp, TEMP=tmp)
        if clock_state is None:
            cmd.extend(["-snapshot", "-icount", ICOUNT, "-seed", "1"])
        else:
            disk_option = str(disk).replace(",", ",,")
            cmd.extend(["-drive", f"index=0,media=disk,file={disk_option}",
                        "-icount", ICOUNT, "-audio", "none", "-seed", "1",
                        "-machine", "xbox,short-animation=on",
                        "-device", "usb-hub,id=oracle_hub,port=1.3,ports=3",
                        "-device", "usb-xbox-gamepad,id=gamepad_0,index=0,port=1.3.1"])
            env.update(XEMU_ORACLE_CLOCK="1", XEMU_ORACLE_APU="1",
                       XEMU_ORACLE_INPUT="1", XEMU_ORACLE_STATIC_INPUT="1")
        if trace:
            cmd.extend(["-d", "in_asm", "-dfilter", "0x11000..0x3d3660", "-D", str(trace)])
        with (OUT / "xemu.log").open("wb") as log:
            proc = subprocess.Popen(cmd, cwd=tmp, env=env, stdout=log, stderr=log)
            try:
                with connect(proc, qmp) as control, control.makefile("rb") as stream:
                    info = json.loads(stream.readline())["QMP"]["version"]
                    version = info["qemu"]
                    version_id = ".".join(str(version[k]) for k in ("major", "minor", "micro"))
                    qmp_client = QmpClient(control, stream, proc.pid)
                    with connect(proc, gdb) as sock:
                        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                        remote = Remote(sock)
                        with remote.reader:
                            if clock_state is not None:
                                load_clock_state(qmp_client)
                                print("[xemu] Restored m2clock after controller initialization", flush=True)
                            yield remote, qmp_client, version_id
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()


def parse_ppm_header(data: bytes):
    require(data.startswith(b"P6\n") or data.startswith(b"P6 "), "Not a binary P6 PPM")
    idx = 2
    tokens = []
    while len(tokens) < 3:
        while idx < len(data) and data[idx] in b" \t\r\n":
            idx += 1
        if idx < len(data) and data[idx:idx + 1] == b"#":
            idx = data.index(b"\n", idx) + 1
            continue
        start = idx
        while idx < len(data) and data[idx] not in b" \t\r\n":
            idx += 1
        tokens.append(int(data[start:idx]))
    w, h, maxval = tokens
    require(w > 0 and h > 0 and maxval == 255, f"Invalid PPM header {tokens}")
    return w, h


def capture(plan, remote, qmp_client, xbe, snapshots, expected, dump_frames=False):
    checks = []
    frame_checks = []
    inputs = {step["tick"]: step["payload"] for step in plan.steps}
    payload = None
    # Pin KeTickCount (kernel ordinal 156, thunk slot 0x003D3668) to a
    # deterministic 40 Hz (25 ms/tick) virtual clock starting at 10000 ms so
    # frame deltas and scenario RNG seeding do not drift with host wall time.
    VIRTUAL_TICK_BASE = 10000
    VIRTUAL_TICK_STEP = 25
    print("[xemu] Waiting for clock init (0x00195770)", flush=True)
    remote.stop(0x00195770)
    remote.stop(0x00190B05)
    ke_tick_va = remote.word(0x003D3668)
    require(0x80000000 <= ke_tick_va <= 0x83FFFFFC,
            f"Unexpected KeTickCount address 0x{ke_tick_va:08X}")
    remote.pin_clock_read(ke_tick_va, VIRTUAL_TICK_BASE)
    print("[xemu] Waiting for first main-loop entry", flush=True)
    for absolute in range(plan.start + plan.ticks[-1] + 1):
        if absolute:
            remote.advance(absolute - 1, payload, ke_tick_va,
                           VIRTUAL_TICK_BASE + (absolute - 1) * VIRTUAL_TICK_STEP)
        remote.stop(BOUNDARY)
        require(remote.word(COUNTER) == remote.word(0x50AE08) == absolute,
                f"Unexpected main-loop counters at tick {absolute}")
        expected_previous_ms = VIRTUAL_TICK_BASE + max(absolute - 1, 0) * VIRTUAL_TICK_STEP
        previous_ms = remote.word(0x89F138)
        require(previous_ms == expected_previous_ms,
                f"Unexpected clock helper state at tick {absolute}: "
                f"{previous_ms}, expected {expected_previous_ms}")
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
        if plan.name in ("forest_frontiers_idle", "ride_build_and_test", "save_and_reload"):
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
        if dump_frames:
            fpath = OUT / plan.name / str(tick) / "xemu_frame.ppm"
            qmp_client.screendump(fpath)
            fdata = fpath.read_bytes()
            fw, fh = parse_ppm_header(fdata)
            frame_checks.append(dict(tick=tick, width=fw, height=fh, xemu_ppm_sha256=sha(fdata)))
            print(f"[xemu] {plan.name} tick={tick} frame={fw}x{fh} sha256={frame_checks[-1]['xemu_ppm_sha256'][:12]}", flush=True)
        print(f"[xemu] {plan.name} tick={tick} regions={len(hashes)}", flush=True)
    return checks, frame_checks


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
    parser.add_argument("--restore-clock-state", type=Path,
                        help="Restore m2clock from a local boot.qcow2 and boot.eeprom pair")
    parser.add_argument("--trace-blocks", action="store_true",
                        help="Save private TCG translation logs under work/oracle_out")
    parser.add_argument("--dump-frames", action="store_true",
                        help="Capture xemu QMP screendump PPMs under work/oracle_out and publish .visual.json")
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
    with launch(exe, args.config, iso, plan.epoch, trace,
                clock_state=args.restore_clock_state, dump_frames=args.dump_frames) as (remote, qmp_client, version):
        checks, frame_checks = capture(plan, remote, qmp_client, xbe, args.snapshots, expected,
                                       dump_frames=args.dump_frames)
    with (OUT / "xemu.log").open("rb") as log:
        build = log.readline().decode("ascii").strip()
    require(build.startswith("xemu_version: "), "Missing xemu version")
    oracle_ver = (f"{build}, QEMU {version}, sha256 {file_digest(exe)}, "
                  f"icount {ICOUNT}, seed 1")
    if args.dump_frames and frame_checks:
        visual_path = ROOT / "tests/golden" / f"{plan.name}.visual.json"
        visual_doc = dict(plan.metadata, oracle_version=oracle_ver,
                          timestamp=datetime.now(timezone.utc).isoformat(),
                          frames=frame_checks)
        pending_v = OUT / f"{plan.name}.visual.pending.json"
        pending_v.write_text(json.dumps(visual_doc, indent=2) + "\n", encoding="utf-8")
        os.replace(pending_v, visual_path)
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
    result = dict(plan.metadata, oracle_version=oracle_ver,
                  timestamp=datetime.now(timezone.utc).isoformat(), checkpoints=checks)
    pending = OUT / f"{plan.name}.pending.json"
    pending.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    os.replace(pending, plan.golden)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, TypeError, KeyError, subprocess.SubprocessError) as exc:
        sys.exit(f"Capture failed: {exc}")
