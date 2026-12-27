# rct1-sw

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Nintendo%20Switch%20%7C%20PC-e60012?style=for-the-badge&logo=nintendoswitch&logoColor=white" alt="Platform: Nintendo Switch & PC" />
  <img src="https://img.shields.io/badge/Paradigm-Static%20Recomp%20(No%20Emulator)-2ea44f?style=for-the-badge" alt="Static Recompilation" />
  <img src="https://img.shields.io/badge/Milestone-M7%20Optimisation-0969da?style=for-the-badge" alt="Milestone M7" />
  <img src="https://img.shields.io/badge/Target-Xbox%204947002E%20(XDK%205233)-107c10?style=for-the-badge&logo=xbox&logoColor=white" alt="Xbox Title ID 4947002E" />
  <img src="https://img.shields.io/badge/Oracle%20Parity-0%20Divergences-brightgreen?style=for-the-badge" alt="Oracle Parity" />
  <img src="https://img.shields.io/badge/License-MIT-blue?style=for-the-badge" alt="License: MIT" />
</p>

**RollerCoaster Tycoon** (Original Xbox, Title ID `4947002E`, XDK `5233`) on
**Nintendo Switch** (`libnx` NRO / standalone NSP) and **PC** (Windows/Linux),
statically recompiled from the original Xbox executable to C with
[xboxrecomp](https://github.com/sp00nznet/xboxrecomp) — **no emulator**.

The game's original x86 machine code (including Chris Sawyer's hand-written
`CODESEG` assembly core) is mechanically lifted to C over a virtual 64 MB Xbox
memory map and linked against a custom runtime for the Xbox kernel, Direct3D 8
/ NV2A presentation (GLES2 on Tegra X1, Vulkan / D3D11 on PC), MCPX APU /
DirectSound audio, and OHCI USB controller input.

> [!IMPORTANT]
> **Bring your own copy of the game.** No game data or copyrighted material is
> ever included in this repository or its releases. You must supply your own
> legally owned original Xbox disc (`Rollercoaster Tycoon.iso` or extracted
> files). Generated C (`gen/`), game assets, RAM dumps, and `.nro`/`.nsp`
> binaries linked with lifted game code must never be committed or distributed.

---

## Showcase

<p align="center">
  <img src="docs/media/showcase.gif" alt="rct1-sw live title (Press +), Joy-Con tutorial, and Forest Frontiers gameplay" width="640" />
</p>

| Tutorial (Clean-Room Joy-Con Preview) | Forest Frontiers Gameplay & Ride UI |
| :---: | :---: |
| ![Joy-Con Tutorial Preview](docs/media/tutorial_joycon.png) | ![Forest Frontiers Gameplay](docs/media/gameplay_forest_frontiers.png) |

<p align="center">
  <img src="docs/media/overlay_menu.gif" alt="rct1-sw Nintendo Switch in-game settings overlay menu (L+ZL+R+ZR) over Blackpool Pleasure Beach" width="640" />
</p>

<sub>Captured directly on Nintendo Switch hardware &amp; <code>rct1sw</code> with Switch enhancements enabled (<code>RCT1SW_SWITCH_LABELS=1</code>, <code>RCT1SW_JOYCON_PREVIEW=1</code>, <code>RCT1SW_FPS_HUD=1</code>, and the integrated <code>L+ZL+R+ZR</code> overlay menu); with all flags OFF, simulation RAM matches xemu with 0 divergences.</sub>

---

## Features & Optional Enhancements

All enhancements are strictly **A/B gated** and default to **OFF** so that
simulation state remains bit-identical to the original Xbox oracle (Gate G9).
Enable them via environment variables on PC or
`sdmc:/switch/rct1sw/rct1sw_env.txt` on Switch (see
[switch/rct1sw_env.txt.example](switch/rct1sw_env.txt.example)):

| Flag | Values | Description |
|---|---|---|
| `RCT1SW_WIDESCREEN` | `off` (default), `720p`, `1080p` | 16:9 presentation (handheld 1280×720 / docked 1920×1080) without HUD distortion |
| `RCT1SW_SWITCH_LABELS` | `0` (default), `1` | Switch button wording (`+`/`-`/`A`/`B`/`X`/`Y`) and neutral storage prompts |
| `RCT1SW_JOYCON_PREVIEW` | `0` (default), `1` | Clean-room Joy-Con Grip tutorial preview graphic (presentation-only) |
| `RCT1SW_TOUCH_CURSOR` | `0` (default), `1` | Handheld touchscreen cursor mapped to virtual stick + tap A / two-finger B |
| `RCT1SW_FAST_FORWARD` | `1` (default), `2`–`4` | Exact-tick simulation speed multiplier |
| `RCT1SW_UNCAPPED_FPS` | `0` (default), `1` | Disable presentation VSync (simulation tick stays exact) |
| `RCT1SW_FPS_HUD` | `0` (default), `1` | On-screen current and 5-second rolling average FPS overlay |
| `RCT1SW_CPU_BOOST` | `0` (default), `1` | Optional Switch CPU Boost Mode (`1020 -> 1785 MHz`, toggleable live in-game) |
| `RCT1SW_RENDERER` | `gles2` (Switch default), `cpu` | Select hardware Tegra X1 GLES2 renderer or software fallback |

> [!TIP]
> On Nintendo Switch, press **`L + ZL + R + ZR`** at any time in-game to open the
> integrated **Settings Overlay Menu**, toggle options live (including FPS HUD,
> CPU Boost, Widescreen, Touch Cursor, Fast Forward, and Uncapped FPS), and save
> directly to `sdmc:/switch/rct1sw/rct1sw_env.txt`.

---

## Controls

### Nintendo Switch (Joy-Con / Pro Controller)

Switch face buttons are mapped by **printed label** (`A` = Confirm, `B` =
Cancel, `X` = X, `Y` = Y) so they match on-screen Switch prompts, the virtual
keyboard, and the Joy-Con tutorial preview.

| Switch Input | Original Xbox Input | In-Game Action |
|---|---|---|
| **Left Stick** | Left Thumbstick | Move cursor |
| **Right Stick** | Right Thumbstick | Pan / scroll park camera |
| **D-Pad** | D-Pad | Menu navigation / nudge cursor |
| **A** (Right) | A | Select / confirm / click |
| **B** (Bottom) | B | Cancel / back |
| **X** (Top) | X | Secondary action / inspect |
| **Y** (Left) | Y | Tertiary action / tool shortcut |
| **L** | Black | Xbox Black button |
| **R** | White | Close active window / Xbox White button |
| **ZL / ZR** | Left / Right Trigger | Rotate camera / zoom |
| **+** / **-** | Start / Back | Pause / resume / take control in tutorial |
| **L3 / R3** | Left / Right Stick Click | Stick click actions |
| **L + ZL + R + ZR** | *(Switch overlay)* | Open / close integrated Settings Menu (`D-Pad` move, `A`/`←→` change, `B` close) |

### Handheld Touchscreen (`RCT1SW_TOUCH_CURSOR=1`)

| Gesture | Action |
|---|---|
| **Touch / Drag** | Steers the cursor smoothly toward your finger (physical Left Stick overrides when deflected) |
| **Single Tap / Hold** | Presses / holds **A** (select, place, or drag windows) |
| **Two-Finger Tap** | Presses **B** (cancel / back) |

### PC Host

- **Gamepad:** Any XInput (Windows) or SDL2 GameController (Linux) pad works
  out of the box.
- **Keyboard & Mouse:** Supported via `xboxrecomp`'s keyboard/mouse bridge
  (`RECOMP_KEYBOARD=1` / `mkb.ini`) and pointer-to-cursor mode when
  `RCT1SW_TOUCH_CURSOR=1`.

---

## Building & Installing

### Prerequisites

- A legally owned dump of *RollerCoaster Tycoon* (Original Xbox,
  `rct_american.xbe` + extracted game folders) placed locally in `work/`
  (gitignored).
- Python 3.10+ (with `capstone` for lifting), `ffmpeg` (for icon extraction),
  and CMake 3.20+.
- **For Nintendo Switch:** `devkitA64`, `libnx`, and `switch-sdl2`
  (`dkp-pacman -S switch-dev switch-sdl2`) natively, in WSL2, or via
  `devkitpro/devkita64` Docker.
- **For standalone `.nsp`:** your own console `prod.keys` (kept strictly local,
  never committed).

### 1. Lift the Xbox executable locally

```bash
python tools/regen.py --xbe "work/Rollercoaster Tycoon/rct_american.xbe"
```

This deterministically generates C sources in `gen/` (gitignored; never
hand-edited).

### 2. Build for PC (Windows / Linux)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

### 3. Build for Nintendo Switch (`.nro` and standalone `.nsp`)

Extract the original Xbox title icon (`$$XTIMAGE`) locally to
`build-switch/icon.jpg` (256×256 Switch-compliant JPEG, gitignored):

```bash
python tools/extract_xbox_icon.py
```

Build the **NRO** (`build-switch/rct1sw.nro`, embeds `build-switch/icon.jpg`
automatically if present):

```bash
# Linux / macOS / WSL2 / Docker
bash switch/build_switch.sh
```

```powershell
# Windows PowerShell (auto-detects native devkitPro, WSL2, or Docker)
.\switch\build_switch.ps1
```

Build the **standalone NSP** (`build-switch/rct1sw.nsp`, Title ID
`01004947002E0000`, with the original Xbox icon for the Switch HOME Menu):

```bash
# Linux / WSL2 (set PROD_KEYS=/path/to/prod.keys if not in work/)
bash switch/build_nsp.sh
```

```powershell
# Windows PowerShell (auto-detects WSL2 distro with devkitPro)
.\switch\build_nsp.ps1
```

### 4. Install on Nintendo Switch SD Card

Copy your extracted retail game files to `sdmc:/switch/rct1sw/`:

```text
sdmc:/switch/rct1sw/
├── rct1sw.nro              (if launching via hbmenu; optional when using NSP)
├── rct1sw_env.txt          (optional — copy from switch/rct1sw_env.txt.example)
├── rct_american.xbe        (your retail dump)
├── Data/                   (your retail dump)
├── FooData/                (your retail dump)
├── Scenarios/              (your retail dump)
├── Tracks/                 (your retail dump)
├── Cursors/                (your retail dump)
└── partitions/             (created automatically for UDATA/TDATA/Z: cache)
```

- **Using the standalone NSP:** Install `build-switch/rct1sw.nsp` with your
  preferred installer (e.g. DBI / Tinfoil / Goldleaf) and launch directly from
  the Switch HOME Menu — full application memory is granted automatically.
- **Using the NRO:** Hold **R** while launching an installed Switch title to
  enter hbmenu in **Title Takeover mode** (applet mode does not have enough
  memory for 64 MB guest RAM + NV2A + SDL2/audren).

See [switch/README.md](switch/README.md) for Horizon safety details and
`rct1sw.log` / `crash.log` paths.

---

## Project Status & Architecture

Current milestone: **M7 — Console-Guided Optimisation & Multi-Language Support**
(see [config/project.json](config/project.json) and
[docs/milestones.md](docs/milestones.md)).

- **Paradigm:** Tier 2 — Static Binary Recompilation (AOT). Game logic is never
  rewritten by hand; bugs are fixed in the lifter, kernel HLE, NV2A/APU layer,
  or a verified override registered in `config/overrides.json`.
- **Primary target:** `rct_american.xbe` (base `0x00010000`, entry `0x001910C2`,
  XDK 1.0.5233, SHA-256 pinned in [docs/binary-manifest.json](docs/binary-manifest.json)).
  Other regional XBEs (`rct_english`, `french`, `german`, `italian`, `spanish`)
  are planned per-SHA256 profiles in M7.
- **Switch Horizon layer:** `svcCreateCodeMemory` + `0x80000000` aliasing,
  64 KB static `.bss` IPC bounce buffer for `fs` reads/writes, AArch64
  unaligned-atomic spinlock fallback, `audren` audio thread at priority `0x2B`,
  core 0–2 thread spreading, and RAM-buffered async logging.
- **Verification:** Oracle-backed quality gates (`G0`–`G11`) run via
  `python tools/gates/run_gates.py`.

## Documentation

| Document | Purpose |
|---|---|
| [AGENTS.md](AGENTS.md) | Non-negotiable rules for coding agents and contributors |
| [CHANGELOG.md](CHANGELOG.md) | Release history and milestone highlights |
| [LICENSE](LICENSE) | MIT License |
| [switch/README.md](switch/README.md) | Nintendo Switch NRO & NSP build, SD layout, Horizon safety |
| [docs/architecture.md](docs/architecture.md) | System architecture, memory model, `CODESEG` asm risks, Switch layer |
| [docs/quality-gates.md](docs/quality-gates.md) | Gate definitions (G0–G11), tiers, and enforcement scripts |
| [docs/oracle.md](docs/oracle.md) | Multi-layer oracle design (x86 silicon, xemu/Unicorn, golden digests) |
| [docs/milestones.md](docs/milestones.md) | Phased roadmap (M0–M7) with concrete exit criteria |
| [docs/notes/rct1-notes.md](docs/notes/rct1-notes.md) | Engineering log with addresses, REA evidence IDs, and test citations |
| [docs/binary-manifest.json](docs/binary-manifest.json) | Pinned SHA-256 / SHA-1 hashes of input disc and XBEs |

## Quick Check (Static Quality Gates)

```bash
python tools/gates/run_gates.py --tier static
```

## Legal & Clean-Room Hygiene

See [AGENTS.md § 6](AGENTS.md#6-keeping-it-clean-legal-hygiene). Never commit
or distribute disc images, `.xbe` files, `.xpr`/`.sc4`/`.td4`/`.tp4`/`.dat`
assets, lifted C (`gen/`), compiled NROs/NSPs, or raw RAM/frame/audio dumps.
Addresses, sizes, hashes, and original analysis are fine.

---

<sub>RollerCoaster Tycoon is a trademark of Chris Sawyer / Atari. This is an
unofficial, non-commercial fan project not affiliated with or endorsed by
Atari, Chris Sawyer, Infogrames, Microsoft, or Nintendo.</sub>
