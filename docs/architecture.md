# Architecture

## 1. Paradigm choice: Tier 2 (Static Binary Recompilation)

Following the 4-tier taxonomy for reverse-engineering ports:

| Tier | Approach | Fit for RCT1 Xbox → Switch |
|---|---|---|
| Tier 1 | Native loader + API hooks | Impossible on Switch (x86 guest vs AArch64 host) |
| **Tier 2** | **Static AOT recompilation (`xboxrecomp`)** | **Chosen.** Mechanical 1:1 translation of x86 → C, compiled natively for PC and AArch64 Switch |
| Tier 3 | Hybrid engine (Godot/Unity + lifted core) | Unnecessary overhead; RCT1 already has a self-contained renderer and UI |
| Tier 4 | Pure manual rewrite | Rejected: extreme LLM/human drift risk on hand-written x86 asm simulation |

See [ADR-0001](adr/0001-tier2-static-recomp.md).

## 2. Target binary anatomy (`rct_american.xbe`)

Verified from the retail XBE header (`docs/binary-manifest.json`):

- **Title ID:** `4947002E` (`Rollercoaster Tycoon`)
- **Base / Image Size:** `0x00010000` / `0x0089A480` (~8.6 MB virtual)
- **Retail Entry Point:** `0x001910C2`
- **Kernel Thunk Table:** `0x003D3660` (inside `.rdata`)
- **XDK Version:** `1.0.5233` across all linked libraries (`XAPILIB`, `DSOUND`,
  `XBOXKRNL`, `LIBCMT`, `D3D8`, `D3DX8`, `XGRAPHC`). Notably, `D3D8` is
  **not** LTCG, which simplifies signature recovery and hook points compared
  to later LTCG titles.

### Code & data sections

| Section | VA | Virtual Size | Raw Size | Notes |
|---|---|---|---|---|
| `.text` | `0x00011000` | `0x00199750` | `0x00199750` | C/C++ Xbox port shell + CRT + XDK libs |
| `CODESEG` | `0x001AA760` | `0x001F0820` | `0x001F0820` | ~2.0 MB executable; MASM default segment name |
| `DSOUND` | `0x0039AF80` | `0x0000BEEC` | `0x0000BCA4` | DirectSound XDK section (MMIO-heavy) |
| `D3D` | `0x003A6E80` | `0x00011368` | `0x0000DF08` | Direct3D 8 XDK section |
| `D3DX` | `0x003B8200` | `0x00008D40` | `0x00008D38` | D3DX8 math/helpers |
| `XGRPH` | `0x003C0F40` | `0x0000ADF8` | `0x000067A4` | XGraphics |
| `XPP` | `0x003CBD40` | `0x00007910` | `0x00007910` | XInput / OHCI USB stack (MMIO-heavy) |
| `.rdata` | `0x003D3660` | `0x00103044` | `0x00103044` | Read-only data, kernel thunk table |
| `.data` | `0x004D66C0` | `0x003C9150` | `0x000346E8` | Initialised globals + ~3.6 MB BSS (game state) |
| `DATASEG` | `0x0089F820` | `0x000002D0` | `0x000002C8` | MASM default data segment |
| `DOLBY` | `0x0089FB00` | `0x00007180` | `0x0000716C` | Dolby Digital encoder/DSP data |

### Critical risk: `CODESEG` hand-written x86 assembly

RCT1 was originally written almost entirely in x86 assembly (MASM) by Chris
Sawyer, and Frontier Developments ported it to Xbox by wrapping that core in a
C/C++ Xbox shell. The `CODESEG` (~2 MB) and `DATASEG` sections are strong
evidence that the hand-written assembly core is linked directly into the XBE
(to be verified in M0 with REA).

Hand-written x86 assembly violates assumptions that C-oriented static
recompilers (`xboxrecomp`) normally rely on:

1. **Custom register-based calling conventions** — arguments passed in
   `eax`/`ebx`/`ecx`/`edx`/`esi`/`edi`/`ebp` and returned in arbitrary
   registers, not `__cdecl`.
2. **Flags live across `call` / `ret`** — routines returning boolean status in
   `CF` (`stc`/`clc`) or `ZF` and callers branching immediately with `jc`/`jz`.
   The lifter must preserve architectural flags across calls in `CODESEG` (or
   globally when live).
3. **Non-standard control flow** — shared function tails, jumps into the middle
   of other procedures, fall-through between routines, and jump tables embedded
   in code.
4. **Strict 8/16-bit partial register arithmetic** — heavy use of `al`/`ah`,
   `bl`/`bh`, `ax`/`dx` and string instructions (`rep movsb/stosb`).
5. **Global register model** — `xboxrecomp`'s global register model (`g_eax`..
   `g_edi`, `g_esp`) is naturally well-suited to custom calling conventions
   *provided* function boundaries, tail calls, and flag liveness are handled
   correctly.

Addressing `CODESEG` lifting fidelity is therefore a first-class gate (G2/G3)
and milestone (M1) before any graphics or Switch work begins.

## 3. System layers

```mermaid
flowchart TD
    XBE["rct_american.xbe (pinned, local only)"] --> Lift["xboxrecomp pipeline (disasm -> func_id -> abi -> lift)"]
    Lift --> Gen["gen/ lifted C (never committed, never hand-edited)"]
    Gen --> Runtime["src/runtime + xboxrecomp runtime"]
    Overrides["src/overrides/ (registered in config/overrides.json)"] --> Runtime
    Runtime --> Kernel["Xbox Kernel HLE (threads, files, memory, IRQL, OHCI)"]
    Runtime --> NV2A["NV2A Pushbuffer Executor -> Vulkan (NVK/PC) or OpenGL"]
    Runtime --> APU["MCPX APU / DirectSound -> SDL2 Audio"]
    Kernel --> HostPC["PC Host (Windows / Linux) — Oracle & Dev"]
    Kernel --> HostNX["Nintendo Switch (libnx / Horizon) — Primary Target"]
    NV2A --> HostPC
    NV2A --> HostNX
    APU --> HostPC
    APU --> HostNX
```

## 4. Memory model & aliasing

- Xbox has 64 MB unified RAM reachable at `0x00000000–0x03FFFFFF` and via the
  contiguous physical alias window `0x80000000–0x83FFFFFF`.
- **Windows:** `CreateFileMapping` + `MapViewOfFileEx` for true physical
  aliasing.
- **Linux:** `memfd_create` / `shm_open` + `mmap` aliases.
- **Nintendo Switch (Horizon):** `svcCreateCodeMemory` +
  `svcControlCodeMemory` (primary), with `svcMapProcessMemory` for alias views
  or explicit address folding in `XBOX_PTR` if refused (learned from
  `nfsu2-sw`). Never pass guest RAM directly to Horizon IPC buffers (use a
  host `.bss` bounce buffer for `NtReadFile`/`NtWriteFile`).

## 5. Compilation discipline

Lifted C (`gen/`) MUST be compiled with:
- `-fno-strict-aliasing` (GCC/Clang) — guest memory accesses alias arbitrarily.
- Strict floating-point semantics (`-ffp-contract=off`, `-fno-fast-math`,
  `/fp:strict` on MSVC) — no FMA contraction or reassociation unless gated and
  census-verified.
- Explicit width-preserving integer semantics; no UB-dependent host tricks.
- On AArch64 (Switch): unaligned atomic fallback spinlock for x86 `lock` ops.

## 6. Graphics & Audio expectations for RCT1

Unlike 3D titles such as NFSU2 or GTA V, RCT1 on Xbox is primarily a 2D
isometric software-rendered engine (8-bit palettised framebuffer / blits
composited via D3D8 onto the NV2A backbuffer, plus Xbox-specific XPR UI
textures `font.xpr`, `keybTextures.xpr`, `bumperTextures.xpr`, `mbox.xpr`,
`tutTextures.xpr`).

- **Rendering target:** Vulkan (NVK on Switch, native/lavapipe on PC) via
  `xboxrecomp`'s NV2A pushbuffer executor, with an optional CPU framebuffer
  presenter for headless oracle comparison (M2/M3).
- **Audio:** DirectSound (`DSOUND`) + `DOLBY` section + `Data/css*.dat` sound
  banks through `xboxrecomp`'s MCPX APU → SDL2 (`audren` on Switch with
  elevated audio thread priority `0x2B` to prevent audren underruns).

## 7. Repository directory structure

```
rct1-sw/
├── AGENTS.md                   # Agent rules (source of truth)
├── CLAUDE.md                   # Pointer to AGENTS.md
├── README.md
├── config/
│   ├── project.json            # Current milestone, active target XBE
│   ├── gates.json              # Machine-readable quality gates
│   ├── overrides.json          # Registry of every lifted-function override
│   ├── seed_functions.json     # Static-pass entry seeds (each with evidence)
│   └── oracle/
│       ├── scenarios.json      # Deterministic oracle test scenarios
│       └── ram-regions.json    # Guest RAM regions hashed by the oracle
├── docs/
│   ├── architecture.md
│   ├── quality-gates.md
│   ├── oracle.md
│   ├── milestones.md
│   ├── binary-manifest.json    # Pinned hashes of retail disc & XBEs
│   ├── adr/                    # Architecture Decision Records
│   └── notes/
│       └── rct1-notes.md       # Append-only engineering log
├── src/                        # Port code (M1+): boot, overrides, platform
├── tests/
│   ├── isa/                    # Custom ISA/CODESEG conformance cases
│   └── golden/                 # Committed oracle digests (never raw dumps)
├── third_party/                # Pinned toolkit (xboxrecomp, added in M1)
├── tools/
│   ├── gates/                  # Quality gate runner & static checks
│   ├── manifest/               # Manifest generator & verifier
│   ├── xbe/                    # XBE header/section/import inspector
│   └── oracle/                 # Oracle harness & digest comparer (M2)
└── work/                       # GITIGNORED: ISO, extracted files, traces
```
