# Changelog

All notable changes to **rct1-sw** are documented in this file.

Versioning follows `CMakeLists.txt` (NACP metadata).

## [0.8.1] — 2026-12-29

Hotfix release fixing two missing indirect-dispatch seeds affecting both PC and
Nintendo Switch builds — 100% bit-exact to the xemu reference oracle (Gate G6
`112/112` comparisons, `0` divergences).

### Fixed

- **Guests window rendering artifact (`0x00045188`–`0x0004530F`):**
  - Added the missing bounded seed for the Guests window
    invalidate/paint/scrollpaint dispatcher passed in `ebp` to
    `window_create_auto_pos` (`sub_0018B184`) at `0x00044CC0`. Previously, the
    window existed and clipped underlying viewports (freezing the previous frame
    inside its bounds) while its paint callback never ran.
- **Launch Speed / Brake Speed spinners showing label text (`0x00061C10`–`0x00061C4C`, `0x00061B7A`–`0x00061B8A`):**
  - Added the missing bounded seed for `format_string` code `0x87`
    (`{VELOCITY}`, jump table `0x00061A0C` entry 12 at `0x00061A3C`) and its
    shared unit-suffix copy tail (`0x00061B7A`), restoring proper `mph` / `km/h`
    formatting instead of leaving the previous label string in the shared format
    buffer.

## [0.8.0] — 2026-12-27

Major Nintendo Switch performance, audio stability, and usability release —
still 100% bit-exact to the xemu reference oracle when all enhancement flags
are OFF (Gate G6 `112/112` comparisons, `0` divergences).

### Highlights

- **Consolidated `RecompRegFile` TLS (`third_party/xboxrecomp`):**
  - Packed x86 GPRs + `ebp`/`seh_ebp`/`eflags` into a single 40-byte TLS
    register file (`include/xbox/recomp_regs.h`), cutting AArch64 TLS address
    materialization overhead across all lifted functions.
- **Bit-Exact Native Paint & Blitter Overrides (`src/overrides/`):**
  - Added 8 Switch-profiled, oracle-verified `native` overrides (selectable via
    `RECOMP_NATIVE=0`, differentially verified via `RECOMP_NATIVE_CHECK=1` with
    844,612 calls and 0 mismatches, audited by Gate G11):
    - Zoom-1 & Zoom-0 RLE sprite blitters (`sub_0002F079`, `sub_0002D735`)
    - Zoom-1 & Zoom-0 raw-bitmap sprite blitters (`sub_0002ECFD`, `sub_0002D485`)
    - `paint_session_arrange` isometric topological sorter (`sub_00037AD2`)
    - `paint_add_image_as_parent` rotation-0 leaf routines (`sub_00035F93`, `sub_0003664B`)
    - Multithreaded 2-core `paint_draw_structs` pipeline (`sub_00037D40`) with
      per-strip Y-culling across Switch Cores 0–1 (keeping Core 2 dedicated to
      audio and Core 3 untouched).
  - Wired deterministic, idempotent override renaming in `tools/regen.py`
    (`--apply-overrides-only`).
- **Integrated In-Game Switch Overlay Menu (`L + ZL + R + ZR`):**
  - Crisp GLES2 on-screen settings menu toggled with **`L + ZL + R + ZR`**
    (D-Pad Up/Down to navigate, `A` or Left/Right to change, `B` to close;
    suppresses guest gamepad input while open).
  - Live toggles for `FPS HUD`, `CPU Boost (1785 MHz)` (`appletSetCpuBoostMode`),
    `Widescreen (OFF/720p/1080p)`, `Touch Cursor`, `Fast Forward (1x–4x)`,
    `Uncapped FPS`, and `Save to rct1sw_env.txt` (Horizon IPC-safe `.bss` write,
    preserving custom `RECOMP_*` flags).
  - Added real Nintendo Switch hardware overlay menu showcase GIF
    (`docs/media/overlay_menu.gif`) to `README.md`.
- **Audio Stability Fixes (Merry-Go-Round Stream):**
  - Default `RECOMP_APU_SSL_ADVANCE=1` and `RECOMP_APU_ADPCM_GUARD=1` on Switch
    (both OFF by default on PC/oracle for G6/G8 parity) to prevent finished or
    corrupted streaming ADPCM blocks from producing end-of-track static.
  - Rate-limited routine `[READ]` stderr logging on Switch in `kernel_bridge.c`
    to eliminate synchronous SD card stalls during audio streaming.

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
