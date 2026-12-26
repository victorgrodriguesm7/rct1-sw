# Milestones & Roadmap

Work proceeds strictly one milestone at a time. Do not begin a later milestone
unless it directly unblocks the current one. Update `current_milestone` in
[config/project.json](../config/project.json) only when **every** exit
criterion and quality gate for the current milestone passes.

```mermaid
flowchart LR
    M0["M0: Pinning & Binary Survey"] --> M1["M1: Lifter & CODESEG Conformance"]
    M1 --> M2["M2: Headless Boot & RAM Oracle"]
    M2 --> M3["M3: PC Playable (NV2A Vulkan + Input)"]
    M3 --> M4["M4: Audio, Saves & Full Parity"]
    M4 --> M5["M5: Enhancements (A/B Gated)"]
    M5 --> M6["M6: Nintendo Switch Port (NRO)"]
    M6 --> M7["M7: Optimisation & Multi-Language"]
```

---

## M0 — Input Pinning, Hygiene & Binary Survey
**Goal:** Establish an airtight repository, pin all disc/XBE inputs, and
complete static reconnaissance of `rct_american.xbe` using REA — **zero
gameplay or lifted code written yet**.

**Deliverables:**
- `docs/binary-manifest.json` with SHA-256/SHA-1 of ISO and all 7 XBEs.
- Static quality gates (G0, G1, G2) running and green (`run_gates.py --tier static`).
- REA static inspection of `rct_american.xbe` recorded in `docs/notes/rct1-notes.md`
  with Evidence IDs:
  1. Confirm `CODESEG` (`0x1AA760–0x39AF80`) calling conventions, flag-return
     patterns, and entry-point structure.
  2. Map kernel import table (`0x3D3660`) — list every `xboxkrnl` ordinal used.
  3. Identify D3D8, DSOUND, and XPP/XInput boundaries and confirm non-LTCG
     signatures.
  4. Locate primary simulation RAM structures in `.data` BSS (`0x4D66C0–0x89F810`)
     needed for `config/oracle/ram-regions.json` (tick counter, RNG state,
     park finance, entity/peep/ride tables).

**Exit criteria:**
- Gates **G0, G1, G2** green.
- `config/oracle/ram-regions.json` populated with address-backed regions
  (each citing REA Evidence ID).

---

## M1 — Toolkit Integration, Lifter & `CODESEG` Conformance
**Goal:** Bring in `xboxrecomp`, lift `rct_american.xbe` cleanly to `gen/`
(local only), and prove instruction/function fidelity — especially for
`CODESEG` hand-written assembly — against host x86 silicon.

**Deliverables:**
- Pinned `third_party/xboxrecomp/` (MIT) + deterministic `tools/regen.py` /
  `tools/regen.sh`.
- `config/seed_functions.json` seeded with initial entry points, thread starts,
  and jump-table targets (each with evidence note).
- `tests/isa/` conformance cases covering `CODESEG` idioms (flags across `ret`,
  register calling conventions, 8/16-bit partial regs, string ops, x87 PC=53).
- Any required lifter fixes implemented in `xboxrecomp` and proven by G4.
- CMake PC build compiling `gen/` with `-fno-strict-aliasing` and strict FPU.

**Exit criteria:**
- Gates **G0–G5** green (`run_gates.py --tier lift`).
- `tools.conformance --xbe work/.../rct_american.xbe` reports **0 mismatches**
  and **0 silent unlifted comments** across all comparable functions.

---

## M2 — Headless Boot & Simulation Oracle Lockstep (PC)
**Goal:** Boot `rct_american.xbe` headless on PC through kernel HLE, reach the
title screen and load a scenario, and achieve **0-divergence lockstep** against
the xemu reference oracle before spending time on GPU shaders or Switch.

**Deliverables:**
- `tools/oracle/xemu_capture.py` + golden digests committed in `tests/golden/`
  for `boot_to_title` and `forest_frontiers_idle` (600+ ticks).
- Headless `--verify <scenario>` mode in the PC build.
- Kernel HLE fixes for every syscall `rct_american.xbe` actually calls (files,
  threads, timers, contiguous memory, `GAME.CFG`, `csg1.zip`/`csg1i.dat`,
  `.SC4` loading).
- Zero unregistered indirect calls (`ICALL` ring buffer + `seed_from_log`
  workflow).

**Exit criteria:**
- Gates **G0–G6** green (`run_gates.py --tier oracle`).
- `boot_to_title` (300 ticks) and `forest_frontiers_idle` (600 ticks) match
  oracle SHA-256 digests with **0 divergences**.

---

## M3 — PC Playable: NV2A Rendering & Controller Input
**Goal:** Full visual presentation and interactive gameplay on PC (Windows /
Linux) using Vulkan (and CPU presenter for reference comparison).

**Deliverables:**
- NV2A pushbuffer execution rendering RCT1's 2D isometric viewport, cursor
  sprites, and Xbox XPR UI overlays (`font.xpr`, `keybTextures.xpr`,
  `bumperTextures.xpr`, `mbox.xpr`, `tutTextures.xpr`).
- OHCI USB pad emulation mapped to SDL2 gamepad + keyboard dev controls.
- `ride_build_and_test` oracle scenario passing both RAM digest (G6) and
  frame comparison (G7) with clean Vulkan validation layers.

**Exit criteria:**
- Gates **G0–G7** green.
- First scenario playable end-to-end on PC with zero Vulkan validation errors.

---

## M4 — Audio, Saves & Full Parity
**Goal:** Complete Xbox feature parity on PC: DirectSound / MCPX APU audio,
music (`css*.dat`), `UDATA` save/load, and stability over extended play.

**Deliverables:**
- MCPX APU / DirectSound audio output via SDL2 (`RECOMP_AUDIO_DUMP` verified).
- `UDATA` save creation, enumeration, loading, and directory handle cleanup
  (`xbox_dir_forget` on `NtClose` verified with zero leaked fds).
- `save_and_reload` and `audio_park_ambient` oracle scenarios green.

**Exit criteria:**
- Gates **G0–G8** green.
- 30-minute soak test on PC with zero crashes, zero fd leaks, and clean audio.

---

## M5 — Enhancements (Strictly A/B Gated)
**Goal:** Add quality-of-life and Switch-friendly enhancements behind explicit
flags, proving zero simulation drift when disabled.

**Candidate enhancements (all behind `RCT1SW_*` flags):**
- Widescreen 16:9 presentation (1280×720 handheld / 1920×1080 docked) without
  distorting HUD or simulation.
- Switch button labels/wording (`+`/`-`, `A`/`B`/`X`/`Y`, neutral storage text).
- Optional Joy-Con controller preview in the tutorial (swapping the original
  Xbox controller preview graphic in `tutTextures.xpr` at presentation time
  using clean-room artwork, with zero simulation impact).
- Optional touch-screen cursor support on Switch handheld mode (maps cleanly
  to virtual cursor input without altering simulation logic).
- Optional fast-forward / uncapped frame pacing (simulation tick stays exact).

**Exit criteria:**
- Gate **G9** green: with all flags OFF, `enhancement_ab_off` produces
  bit-identical RAM digests to M2 golden.

---

## M6 — Nintendo Switch Port (`rct1sw.nro`)
**Goal:** Build and verify the native AArch64 `libnx` NRO on Switch emulator
and **real Switch hardware** (title takeover mode).

**Deliverables:**
- `switch/` CMake toolchain + build script (`devkitA64`, `switch-sdl2`,
  Vulkan/NVK via `mesa-switch` + `glslang`, or OpenGL fallback if needed).
- `src/platform/switch_nx.c`: RAM-buffered `log:` devoptab, `rct1sw_env.txt`
  loader, exception handler, loading screen, core 0–2 thread spreading.
- Horizon safety checklist verified on real hardware:
  - Guest RAM via `svcCreateCodeMemory` + aliasing (`svcMapProcessMemory` or
    `XBOX_PTR` fold).
  - Host `.bss` bounce buffer for all `NtReadFile`/`NtWriteFile` IPC calls.
  - Unaligned atomic spinlock fallback on AArch64.
  - Audio thread priority `0x2B` for `audren` stability.
  - Zero `ams.mitm` directory handle leaks.

**Exit criteria:**
- Gates **G0–G10** green (`run_gates.py --tier switch`), confirmed on real
  Nintendo Switch hardware.

---

## M7 — Console-Guided Optimisation & Multi-Language Support
**Goal:** Profile on real Switch hardware, optimise only proven bottlenecks,
and optionally add per-SHA256 profiles for European XBEs (`rct_english`,
`french`, `german`, `italian`, `spanish`).

**Deliverables:**
- Console sampling profile (`prof.bin` via `RECOMP_NX_PROFILE`).
- Any `native` hot-function override gated by real console profile +
  `RECOMP_NATIVE_CHECK=1` (G11).
- Per-XBE seed/override profiles for remaining disc languages (if desired).

**Exit criteria:**
- Gate **G11** green; sustained playable frame rate and clean audio on stock
  Switch clocks in handheld and docked modes.
