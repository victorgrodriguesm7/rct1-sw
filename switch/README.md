# Nintendo Switch Port (`rct1sw.nro`)

## Prerequisites

- **devkitA64**, **libnx**, and **switch-sdl2** (from devkitPro pacman:
  `dkp-pacman -S switch-dev switch-sdl2`).
- Local lifted C generated in `gen/` via `python tools/regen.py` (never committed).
- Your own legally dumped files from *RollerCoaster Tycoon* (Original Xbox,
  Title ID `4947002E`).

## Building `rct1sw.nro`

From Linux / macOS / WSL2 / `devkitpro/devkita64` Docker:

```bash
bash switch/build_switch.sh
```

From Windows PowerShell (auto-detects native devkitPro, WSL2, or Docker):

```powershell
.\switch\build_switch.ps1
```

Output: `build-switch/rct1sw.nro` (gitignored per Gate G0).

## Building Standalone NSP (`rct1sw.nsp`) with Xbox OG Icon

Extract the original Xbox title icon (`$$XTIMAGE`, 128×128 DXT1) locally to a
Switch-compliant 256×256 JPEG (`build-switch/icon.jpg`, gitignored):

```bash
python tools/extract_xbox_icon.py
```

Package `build-switch/rct1sw.elf` into a standalone installable NSP
(`build-switch/rct1sw.nsp`, Title ID `01004947002E0000`, using
[switch/rct1sw.npdm.json](rct1sw.npdm.json)) and refresh `rct1sw.nro` with the
same icon:

```bash
# Linux / WSL2 (set PROD_KEYS=/path/to/prod.keys if not in work/)
bash switch/build_nsp.sh
```

```powershell
# Windows PowerShell
.\switch\build_nsp.ps1
```

Outputs: `build-switch/rct1sw.nsp` and `build-switch/rct1sw.nro` (both
gitignored per Gate G0 — never distribute). When launched as an installed NSP
from the Switch HOME Menu, full application memory is granted automatically
without needing Title Takeover.

## SD Card Layout

Place the built NRO and your extracted retail game files on your Switch SD card:

```text
sdmc:/switch/rct1sw/
├── rct1sw.nro
├── rct1sw_env.txt          (optional — copy from switch/rct1sw_env.txt.example)
├── rct_american.xbe        (your retail dump)
├── Data/                   (your retail dump)
├── FooData/                (your retail dump)
├── Scenarios/              (your retail dump)
├── Tracks/                 (your retail dump)
├── Cursors/                (your retail dump)
└── partitions/             (created automatically for UDATA/TDATA/Z: cache)
```

## Launching (Title Takeover Required)

Hold **R** while launching an installed Switch title to enter hbmenu in
**Title Takeover mode** (applet mode does not have enough memory for 64 MB
guest RAM + NV2A + SDL2/audren).

Logs are buffered in RAM and flushed asynchronously to
`sdmc:/switch/rct1sw/rct1sw.log`. Any Horizon exception is written to
`sdmc:/switch/rct1sw/crash.log`.

## Horizon Safety Architecture

1. **Guest RAM:** Allocated via `svcCreateCodeMemory` + `svcControlCodeMemory`
   (`Perm_Rw`) with `svcMapMemory` aliasing for the `0x80000000` contiguous window.
2. **IPC Bounce Buffer:** All `NtReadFile` / `NtWriteFile` calls route through a
   page-aligned 64 KB static `.bss` bounce buffer so guest memory is never passed
   to Horizon `fs` IPC.
3. **AArch64 Unaligned Atomics:** `RECOMP_ATOMIC_*` and `Interlocked*` fast-path
   aligned addresses and fall back to a shared spinlock + byte-safe `memcpy` on
   unaligned addresses to prevent hardware Alignment Faults.
4. **Audio Priority:** MCPX APU frame thread runs at Horizon priority `0x2B` on
   core 2 for `audren` stability.
5. **Thread Affinity:** All worker threads spread across cores 0–2 and never
   schedule on OS-reserved core 3.
6. **Directory Handle Cleanup:** `NtClose` drops directory contexts and closes
   `DIR *` handles to prevent `ams.mitm` handle exhaustion.
