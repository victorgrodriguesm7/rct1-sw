# AGENTS.md — rules for coding agents working on rct1-sw

RollerCoaster Tycoon (original Xbox, title ID `4947002E`, XDK 5233) statically
recompiled to C with [xboxrecomp](https://github.com/sp00nznet/xboxrecomp) and
built for Nintendo Switch (libnx NRO), with a PC host build (Linux/Windows) as
the intermediate and verification platform.

**Paradigm: Tier 2 — static recompilation (AOT).** The game's machine code is
translated *mechanically*. Agents build the infrastructure around the binary
(lifter fixes, kernel HLE, NV2A/APU translation, platform layer, oracles,
tooling). Agents never re-implement game logic.

Read before working: [docs/architecture.md](docs/architecture.md),
[docs/quality-gates.md](docs/quality-gates.md), [docs/oracle.md](docs/oracle.md),
[docs/milestones.md](docs/milestones.md). The current milestone is in
[config/project.json](config/project.json).

---

## 1. Prime directives (non-negotiable)

1. **Never rewrite game logic by hand.** No physics, peep AI, ride ratings,
   finance, pathfinding, scenario objectives or UI behaviour written from a
   description. If the lifted code is wrong, fix the **lifter** or the **HLE**,
   not the game.
2. **Never hand-edit generated code** (`gen/`). It is rebuilt by
   `tools/regen`. A change that only lives in `gen/` does not exist.
3. **Expected values come only from the oracle.** A test whose expected value
   was written by the same agent that wrote the code under test is a
   tautology and is rejected. Parity tests must load an oracle digest
   (`tests/golden/`). See [docs/oracle.md](docs/oracle.md).
4. **No prose-to-code.** Never implement from a Markdown summary of what a
   routine "does". Read the instructions (REA / disassembly), cover 100% of
   the function's byte range, and verify against the oracle.
5. **No provenance theatre.** An address comment (`@guest 0x...`) is a claim;
   it must be backed by an entry in `config/overrides.json` with evidence and
   an oracle verification id. A comment without verification is a defect.
6. **Game data never enters git** — not even for one commit. See section 6.
7. **Every enhancement is behind a flag**, and with the flag OFF the simulation
   state digest is bit-identical to the oracle (gate G9).
8. **Ask before `git push`, before running on real hardware, and before any
   action outside this repository** (Switch SD card, emulator configs).

## 2. Project facts (verified 2026-12-22, see `docs/binary-manifest.json`)

| Item | Value |
|---|---|
| Disc | `Rollercoaster Tycoon.iso` (XISO), 282 files extracted |
| Launcher | `default.xbe` (60 KB): language selector, **not ported** |
| Primary target | `rct_american.xbe` — sha256 `f572a3cf…4999d` |
| Other targets (later) | `rct_english/french/german/italian/spanish.xbe` (addresses differ per XBE) |
| Base / entry | `0x00010000` / `0x001910C2` (retail key) |
| XDK libs | XAPILIB, DSOUND, XBOXKRNL, LIBCMT, D3D8, D3DX8, XGRAPHC — all 1.0.5233 (D3D8 is **not** LTCG) |
| Code sections | `.text` 0x199750 B (C/C++ Xbox shell + XDK), `CODESEG` 0x1F0820 B (executable) |
| Data | `.data` vsize 0x3C9150 (raw 0x346E8: ~3.6 MB BSS), `DATASEG` 0x2D0 |

`CODESEG`/`DATASEG` are MASM default segment names. **Working hypothesis
(verify in M0):** they hold the original hand-written x86 assembly game core.
Hand-written asm breaks compiler assumptions: register-based calling
conventions, results returned in **flags (CF/ZF) across `ret`**, shared tails,
jumps into the middle of other routines, data in code. Never assume `__cdecl`
or prologue-delimited functions there.

## 3. Repository map

| Path | What |
|---|---|
| `AGENTS.md` | this file |
| `docs/` | architecture, gates, oracle, milestones, ADRs, notes |
| `docs/notes/rct1-notes.md` | **engineering log**: every finding, with address + evidence + test |
| `docs/binary-manifest.json` | pinned hashes of every input file (hashes are not game data) |
| `config/project.json` | current milestone, primary target |
| `config/gates.json` | machine-readable gate list (source of truth for `run_gates.py`) |
| `config/overrides.json` | registry of every hand-written override of a lifted function |
| `config/seed_functions.json` | entry points the static pass cannot see (each with a note) |
| `config/oracle/` | oracle scenarios, RAM region maps, input scripts (our analysis only) |
| `src/` | port code: boot, overrides, platform layers |
| `third_party/xboxrecomp/` | the toolkit (pinned, see ADR-0003) |
| `tools/gates/` | quality-gate checks |
| `tools/manifest/`, `tools/xbe/` | input pinning, XBE inspection |
| `tools/oracle/` | reference harnesses and comparers (M2) |
| `tests/golden/` | committed oracle **digests** (sha256 per tick/frame), never raw dumps |
| `work/` (ignored) | game files, ISO, snapshots, traces — local only |

## 4. How to work

### Before you start
- `python tools/gates/run_gates.py --tier static` must be green.
- Read the milestone you are in (docs/milestones.md); do not start work that
  belongs to a later milestone unless it unblocks the current one.

### Fixing a bug (the only accepted loop)
1. **Reproduce against the oracle.** Find the *first* divergence (tick,
   region, address) — not the visible symptom.
2. **Locate with evidence.** Use REA (`open_binary`, `analyze_function`,
   `xrefs`, `read_bytes`) or the toolkit's `dis`/trace tools. Cite addresses
   and REA Evidence IDs in the note.
3. **Fix at the right layer**, in this order of preference:
   lifter/translator → kernel HLE / runtime → NV2A / APU → platform layer →
   (last resort) a registered override.
4. **Add the regression**: a conformance case (`tests/isa` / toolkit
   `tools/conformance/cases.py`), a function differential, or a golden digest.
5. **Log it** in `docs/notes/rct1-notes.md` (template at the top of that file).
6. Re-run the gates for your tier.

### Overrides (hand-written replacements of lifted functions)
- Allowed kinds: `wrap` (call the lifted original, observe/adjust I/O),
  `replace` (new body, must be bit-exact), `native` (faster equivalent,
  bit-exact, keep the lifted one selectable with `RECOMP_NATIVE=0`, and
  `RECOMP_NATIVE_CHECK=1` runs both).
- Every override has an entry in `config/overrides.json` (`check_overrides.py`
  enforces it) with: XBE sha256, address, kind, reason, evidence, verification.
- Post-lift patches are applied by a deterministic script that **checks the
  exact original instruction bytes** before patching and fails otherwise.

### Things that are forbidden in `src/` simulation/override code
Wall-clock time, host RNG, float `delta_time` integration, per-scenario
`if` hacks without a proven address, engine-side "approximations". The drift
linter (`tools/gates/check_no_drift.py`) enforces this. Host time is legal
only in `src/platform/` (presentation, audio pacing, logging). Suppress a
false positive with `drift-ok: <reason>` on the same line — reviewers read
every one.

## 5. Platform rules learned by previous Xbox→Switch ports (nfsu2-sw)

These are known traps; treat them as defaults until our own evidence says
otherwise, and log any deviation.
- Guest RAM on Horizon: code memory (`svcCreateCodeMemory` +
  `svcControlCodeMemory`) — shared memory may fail/kill the process. The
  Xbox reaches RAM at 0x0 and at the 0x80000000 window: plan for aliasing.
- **Never pass guest memory to a Horizon IPC buffer** (fs reads/writes go
  through a host bounce buffer).
- AArch64 atomics fault on unaligned addresses; x86 `lock` ops do not.
- libnx threads default to priority 59 / core 0: spread over cores 0-2,
  never core 3.
- Close directory handles on `NtClose` (leaks abort `ams.mitm`).
- Log to RAM and flush on a thread; SD writes per line are a boot bottleneck.
- Launch with title takeover (applet mode has too little memory).
- Eden (emulator) does not model unaligned-atomic faults; hardware is truth.

## 6. Keeping it clean (legal hygiene)

Never commit, upload, attach or link: the ISO, extracted files, any `.xbe`,
`.xpr`, scenario/track/save files, **generated C** (`gen/`), the NRO with the
game linked in, RAM snapshots, oracle traces with guest memory, frame dumps,
PCM captures, logs that contain guest memory. Addresses, sizes, hashes and
our own analysis are fine. Code copied from a disassembly or from `gen/` is
not. Do not use leaked source code of any kind. OpenRCT2 (GPLv3) and
nfsmw-nx (GPLv3) are **reference only — ideas, not files**; nfsu2-sw has no
licence file at its root, so its `src/` is not copyable (its vendored
`xboxrecomp/` is MIT).

`tools/gates/check_game_data.py` blocks the common cases (magic bytes,
extensions, manifest hashes, generated-code signatures). It is a net, not a
licence to be careless.

## 7. Conventions

- Language of code, comments, commits, docs: **English**.
- Commits: small, imperative subject (`kernel: close dir handle on NtClose`),
  body says *why* and which gate/test proves it. Prefix with the area:
  `lifter:`, `kernel:`, `nv2a:`, `apu:`, `input:`, `nx:`, `oracle:`,
  `gates:`, `docs:`, `tools:`.
- One oracle/test run at a time on a host (runs share output dirs).
- Always kill test processes you start, by PID.
- Debug switches are environment variables `RCT1SW_*` (port) or `RECOMP_*`
  (toolkit); on Switch they go in `sdmc:/switch/rct1sw/rct1sw_env.txt`.
- Rate-limit logging (first N, then every Kth).

## 8. Definition of done (any task)

- Gates of the current tier pass; no new `drift-ok` without a reason.
- The change is proven by an oracle-backed test or a conformance case, and
  the run that proves it was **reached** (counts > 0) is cited.
- `docs/notes/rct1-notes.md` updated if anything was learned.
- No game-derived bytes staged (`git diff --cached --stat` reviewed).
