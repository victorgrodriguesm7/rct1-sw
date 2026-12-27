# Changelog

All notable changes to **rct1-sw** are documented in this file.

Versioning follows `CMakeLists.txt` (`0.7.0` corresponds to Milestone M7).

## [0.7.0] — 2026-12-26

First public release of **rct1-sw**: *RollerCoaster Tycoon* (Original Xbox,
Title ID `4947002E`, XDK `1.0.5233`, `rct_american.xbe`) statically recompiled
to C and running natively on **Nintendo Switch** (`.nro` and standalone `.nsp`)
and **PC** (Windows / Linux) with zero game logic rewritten by hand.

### Highlights & Milestones Included (M0–M7)

- **Static Recompilation & Conformance (M0–M1):**
  - Pinned disc/XBE manifest (`docs/binary-manifest.json`), `xboxrecomp` (MIT)
    integration, deterministic `tools/regen.py` pipeline, and full `CODESEG`
    hand-written x86 assembly conformance verified against host x86 silicon
    (including `LOOP` address-size handling, word-sized immediate pushes,
    plain `bt` carry-flag snapshots, `CLI`/`STI` interrupt shadow, and
    ESP-unwind slots).
  - Lifter optimizations for AArch64/Switch: local GPR/base shadowing and
    non-volatile game-core RAM access across pure single-threaded chunks.
- **Headless Boot & Oracle Lockstep (M2):**
  - Full Xbox kernel HLE (retail handles, launch stack, guest critical
    sections, `DEVICE_OBJECT`, XDVDFS read-only metadata, fixed UTC RTC epoch,
    OHCI USB XID controller).
  - 0-divergence RAM digest lockstep against the xemu reference oracle on
    `boot_to_title` and `forest_frontiers_idle`.
- **NV2A Rendering, Input, Audio & Saves (M3–M4):**
  - Vulkan NV2A backend on PC and hardware Tegra X1 GLES2 backend on Switch
    (with CPU fallback), including NV2A `0x1D70` semaphore handling.
  - MCPX APU / DirectSound audio output (`audren` on Switch at priority `0x2B`,
    XAudio2/SDL2 on PC) with deterministic virtual-clock stepping for oracle
    verification.
  - `UDATA` save/reload parity and directory handle cleanup on `NtClose`
    (verified with 0 leaked directory contexts and 60s soak test).
- **Optional A/B-Gated Enhancements (M5):**
  - All enhancements default to OFF (bit-exact oracle parity verified by Gate
    G9): `RCT1SW_WIDESCREEN` (`720p`/`1080p`), `RCT1SW_SWITCH_LABELS`,
    `RCT1SW_JOYCON_PREVIEW` (clean-room procedural Joy-Con Grip tutorial
    preview), `RCT1SW_TOUCH_CURSOR` (tap-to-click A / two-finger B),
    `RCT1SW_FAST_FORWARD` (`2`–`4`×), `RCT1SW_UNCAPPED_FPS`, and
    `RCT1SW_FPS_HUD`.
- **Nintendo Switch Port & Packaging (M6–M7):**
  - Horizon platform layer (`src/platform/switch_nx.c`): `svcCreateCodeMemory`
    + `0x80000000` aliasing, 64 KB static `.bss` IPC bounce buffer, AArch64
    unaligned-atomic spinlock fallback, core 0–2 thread spreading, RAM-buffered
    async `rct1sw.log`, crash handler, and 1 kHz sampling profiler (`prof.bin`).
  - Switch label-accurate `A`/`B`/`X`/`Y` button mapping matching on-screen
    prompts and virtual keyboard icons.
  - Local original Xbox `$$XTIMAGE` icon extractor
    (`tools/extract_xbox_icon.py`) and standalone Switch `.nsp` packaging
    (`switch/build_nsp.sh`, `switch/build_nsp.ps1`, `switch/rct1sw.npdm.json`,
    Title ID `01004947002E0000`), verified on real Nintendo Switch hardware.
- **Documentation & Hygiene:**
  - Upgraded `README.md` with badges, showcase media (`Press +` title loop,
    clean-room Joy-Con tutorial, Forest Frontiers gameplay), full
    Switch/touchscreen/PC controls, and NRO/NSP build & install guides.
  - Quality gates `G0`–`G11` wired and passing (`tools/gates/run_gates.py`).

### Legal Notice

This release is **source-only** and contains **no** copyrighted game data,
`.xbe` files, assets, lifted C (`gen/`), or pre-built `.nro`/`.nsp` binaries.
Users must build locally using their own legally owned original Xbox disc.
