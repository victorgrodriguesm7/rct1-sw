# Oracle Design & Verification Strategy

> **Golden rule:** Expected values must **always** come from the original
> binary executing on an independent reference. When an agent writes both the
> implementation and the expected test value, drift is guaranteed.

Because *RollerCoaster Tycoon* (Xbox) is an **x86-32** binary with a
hand-written assembly simulation core (`CODESEG`), we have an unusually strong
three-layer oracle stack.

---

## Layer 1: Host x86 Silicon Oracle (Instructions & Functions — M1)

**Reference:** Actual x86-32 CPU silicon via `xboxrecomp/tools/conformance`
(plus Unicorn x86-32 emulator as a portable fallback on non-x86 or Linux
hosts where MSVC 32-bit inline asm is unavailable).

1. **ISA Snippets (`cases.py` + `tests/isa/`):**
   Tests individual x86 instruction families and `CODESEG`-specific idioms:
   - Carry/zero flags live across `call` / `ret` (`stc`/`clc`/`cmc` + `ret` + `jc`)
   - Partial register writes (`al`/`ah`/`ax` preserving upper bits of `eax`)
   - Width-aware signed/unsigned flags (`jb`/`ja` vs `jl`/`jg`, `js`/`jns` at 8/16/32-bit)
   - String ops (`rep movsb/movsw/movsd`, `rep stosb`, `repe cmpsb`, `DF` flag)
   - Bit manipulation (`bt`/`bts`/`btr`/`btc`, `bsf`/`bsr`, `shld`/`shrd`)
   - x87 FPU stack depth (`g_fp_top`, `fnstsw ax` C0/C2/C3/TOP, PC=53 double rounding)
   - SSE1 full 128-bit lane fidelity
2. **Compiled Corpus (`corpus.py`):**
   C functions compiled with `/O2 /GS- /arch:IA32` (Pentium III, no SSE2/SSE3),
   linked at a fixed base, lifted with `FunctionTranslator`, and executed
   side-by-side against native silicon.
3. **Direct Retail XBE Function Differential (`--xbe rct_american.xbe`):**
   Maps the retail XBE image in a 32-bit x86 harness, executes eligible pure
   and scratch-buffer functions natively on the host CPU, runs the lifted C
   over identical register/stack/buffer inputs, and compares all outputs
   (registers + scratch buffer + flags) bit-for-bit.

**Gate:** G4 — 0 mismatches, 0 silent unlifted comments.

---

## Layer 2: Full-System Headless Simulation Oracle (Ticks & RAM — M2)

**Reference:** Original `rct_american.xbe` running inside **xemu** (original
Xbox emulator) with deterministic boot + scripted controller inputs + GDB
stub / QMP memory inspection.

### Why xemu + deterministic scripts?
- RCT1's simulation is tick-driven (integer / fixed-point state in `.data`
  BSS and contiguous heap). Once a scenario loads, identical controller inputs
  at identical tick boundaries produce deterministic simulation state.
- xemu exposes a GDB stub (`-s` / TCP 1234) and QMP monitor, allowing our
  local harness (`tools/oracle/xemu_capture.py`) to:
  1. Launch `Rollercoaster Tycoon.iso` (or a local test XISO booting
     `rct_american.xbe` directly) with fixed RTC epoch and zeroed save state.
  2. Feed a deterministic input script from `config/oracle/scenarios.json`
     (frame/tick-stamped pad button masks and stick positions).
  3. Pause at designated tick checkpoints (e.g., tick 0, 100, 300, 600, 1200).
  4. Read the mapped RAM regions defined in `config/oracle/ram-regions.json`
     (e.g., RNG seed, game date/tick counter, park cash/loan/rating, peep
     array, ride array, map tile array, sprite/entity pool).
  5. Compute **SHA-256 digests per region and per tick** and write a compact
     golden digest file to `tests/golden/<scenario>.golden.json`.

### Legal hygiene for oracle outputs
- **NEVER commit raw RAM dumps, `.ramsnap`, `.oracle.jsonl` with guest bytes,
  framebuffer BMPs, or PCM captures.** They stay in `work/oracle_out/`
  (gitignored).
- **DO commit** `tests/golden/<scenario>.golden.json`, which contains **only**:
  - `xbe_sha256`, `scenario_id`, `oracle_tool` + version, `timestamp`
  - Input script hash
  - Per-checkpoint tick numbers and **SHA-256 digests** of each named RAM
    region (hashes are non-reversible fingerprints, not game data).

### Lockstep verification (`--verify`)
The PC host build of `rct1-sw` implements a headless `--verify <scenario>`
mode (M2) that:
1. Boots `rct_american.xbe` with the exact same fixed RTC epoch and input
   script.
2. At each checkpoint tick, hashes the exact same guest RAM regions from
   virtual Xbox memory.
3. Compares each region's SHA-256 against `tests/golden/<scenario>.golden.json`.
4. On the **first** mismatched tick and region, prints the region name,
   expected vs actual digest, and (when a local raw snapshot exists in
   `work/oracle_out/`) diffs the exact guest addresses and byte offsets that
   diverged first.

---

## Layer 3: Visual & Audio Differential Oracles (M3–M5)

1. **CPU Presenter vs GPU Renderer (Vulkan):**
   Before trusting Vulkan shaders/blits, compare frames presented by
   `xboxrecomp`'s CPU framebuffer presenter against the Vulkan backend on the
   same checkpoint frames (and against xemu screenshots).
2. **RenderDoc Frame Diffs:**
   Every visual defect is diagnosed by capturing a frame in RenderDoc
   (PC Vulkan vs xemu / Switch emulator) and inspecting the exact draw call
   and state before changing renderer code (learned from `gtav-nx`).
3. **Audio PCM & Voice Census:**
   Record 48 kHz s16 stereo PCM (`RECOMP_AUDIO_DUMP`) on fixed title/park
   windows and verify zero APU ring-voice stale samples, zero audren device
   gaps, and RMS/spectral agreement with xemu audio capture.
4. **Native Override Self-Check (`RECOMP_NATIVE_CHECK=1`):**
   Any `native` performance override (M6) must run *both* the lifted function
   and the native C function in lockstep during PC verification and report
   **0 differences** with `calls > 0` before it may be enabled on Switch.

---

## Planned Oracle Scenarios (`config/oracle/scenarios.json`)

| Scenario ID | What it exercises | Target Milestone |
|---|---|---|
| `boot_to_title` | XBE init, kernel HLE, file I/O (`Data/`, `FooData/`), title attract loop (300 ticks) | M2 |
| `forest_frontiers_idle` | Load first scenario (`sc0.sc4`), advance 600 ticks with zero player input (tests RNG, peep spawn, pathfinding, weather, finance) | M2 |
| `ride_build_and_test` | Scripted pad inputs: open build menu, place a gentle ride + queue + entrance/exit, open ride, advance 600 ticks | M3 |
| `save_and_reload` | Save park to `UDATA`, reload save, verify RAM digest matches pre-save checkpoint | M4 |
| `audio_park_ambient` | 15-second audio capture in active park with rides + peeps + music | M4 |
| `enhancement_ab_off` | Re-run `forest_frontiers_idle` with all enhancements built in but toggled OFF (bit-exact to M2 golden) | M5 |

## Running the Windows M2 harness

Run at the repository root with Python on PATH, a Release build and the
local pinned disc and extracted XBE. Use a disposable xemu profile with
a clean HDD, local EEPROM, absolute paths, muted audio and a single
neutral controller bound to port 1. For a keyboard binding the temporary
capture config maps the controller buttons and axes to the disabled SDL
scancode, so physical keys cannot change the emulated controller report.
The capture launches its own process with a temporary config, disk snapshot,
fixed RTC base and loopback-only GDB/QMP sockets. It checks both input file
hashes before launching. It uses instruction counting with
`shift=1,sleep=off` and seeds the emulator's random source with 1.

The M2 goldens were captured with xemu at commit
`9896f073e739a46102d8f4b97c7eaa3bac54c1aa` and
[`xemu-virtual-devices.patch`](../tools/oracle/xemu-virtual-devices.patch).
The patch schedules VBlank and APU frames on the emulated clock and saves
their timer deadlines. The restored `m2clock` state was saved on entry to
the clock helper at `0x00195770`, with the static controller topology used
by the capture tool. Keep the `boot.qcow2` and `boot.eeprom` pair in a local
ignored directory. The capture tool copies the pair before restoring it
through QMP, after the controller and display have initialized.

```powershell
$xemu = 'work/xemu-toolchain/xemu-oracle-timers.exe'
$config = 'work/xemu/fresh.toml'
$clockState = 'work/oracle_out/m2-timers-snapshot'
python tools/oracle/xemu_capture.py boot_to_title --xemu $xemu --config $config --restore-clock-state $clockState --check
python tools/oracle/xemu_capture.py forest_frontiers_idle --xemu $xemu --config $config --restore-clock-state $clockState --check
build/Release/rct1sw.exe --verify boot_to_title
build/Release/rct1sw.exe --verify forest_frontiers_idle
python tools/gates/run_gates.py --tier oracle
```

Capture replaces a golden only after the entire run succeeds. Optional
`--snapshots` writes diagnostic RAM under `work/oracle_out/`. Use
`--check` to measure xemu repeatability without replacing either file
set. A local snapshot is used for a byte offset only if its hash matches
the selected golden. For a fresh boot, omit `--restore-clock-state` and
check repeatability before using any resulting digest as a baseline.
Both capture and verification hash the seven regions with the exclusions
listed in `config/oracle/ram-regions.json`.
The host defaults to `RECOMP_CS_MODE=guest` during verification so the
hashed critical sections contain the Xbox dispatcher headers and lock state.

A tick is entry to the helper at `0x00195790` from `0x00011010`, before
incrementing the guest counter. Both counters must agree at every stop.
The harness sets `KeTickCount` for the clock helper and checks the
value it loaded. If an interrupt preempts the single step, the harness
waits for the same call to resume and pins the clock again. The host and
xemu also check the helper's previous timestamp at every loop boundary.
Input events are absolute main-loop ticks and hold an 18-byte XID report
until the next event. The xemu driver feeds the report at the XPP copy
after checking its caller, length and controller handle. The PC feeds
reports via the virtual USB controller. Boot stays neutral. The park
script finishes navigation before its relative tick zero at entry 270.
The xemu driver checks the scenario file and park name at each checkpoint.
The host's `--probe` mode is diagnostic. The boot probe can run without
OHCI. Both verification scenarios and the park probe enable OHCI.

### Indirect callbacks during M2

Use `--check --trace-blocks` to keep a private TCG log under
`work/oracle_out/<scenario>.tcg`. TCG block starts can also be ordinary
branch targets. Before registering a missing callback, locate the call or
pointer slot and disassemble the entire candidate including shared exits.

For a bounded entry, record the start, exclusive end and evidence in
`config/seed_functions.json`. With a verified base build,
`python tools/regen.py --add-seeds` regenerates all bounded callbacks
and the dispatch table. Rebuild the executable afterwards. This mode
checks the base manifest and refuses changes to the unbounded seeds.
For a targeted lifter experiment, `--relift-chunk N` also rebuilds a
whole translation unit. Use a full `python tools/regen.py` after changes
to the base analysis or ABI. It uses the same bounded lift as its last
stage. Both paths keep the generated C under `gen/`.
