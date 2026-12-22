# rct1-sw Engineering Notes

Append-only engineering log. Every finding must cite **exact addresses**,
**evidence** (REA Evidence ID, XBE offset, or runtime log), and the **test or
gate** that verifies it. Do not write prose summaries of game logic to code
from — this log records infrastructure, binary layout, bug root causes, and
verification results.

## Entry template

```markdown
## YYYY-MM-DD — <short title>
- **Milestone / Gate:** Mx / Gx
- **Target:** `rct_american.xbe` (`f572a3cf...`)
- **Addresses:** `0x00XXXXXX`–`0x00YYYYYY`
- **Evidence:** REA `<evidence_id>` / tool output / oracle run `<id>`
- **Finding:** <concise factual observation>
- **Action / Fix:** <what changed and at which layer>
- **Verification:** <gate/test command + observed counts > 0>
```

---

## 2026-12-22 — Initial disc inventory and XBE header survey
- **Milestone / Gate:** Pre-M0 / G0
- **Target:** `Rollercoaster Tycoon.iso` (`8c21c2b4...`), `default.xbe`,
  `rct_american.xbe`, `rct_english.xbe`, `rct_french.xbe`, `rct_german.xbe`,
  `rct_italian.xbe`, `rct_spanish.xbe`
- **Addresses:** Base `0x00010000`, Entry `0x001910C2` (`rct_american.xbe`),
  Kernel Thunk `0x003D3660`
- **Evidence:** `tools/xbe/inspect_xbe.py` & `tools/manifest/generate_manifest.py`
  recorded in `docs/binary-manifest.json`
- **Finding:**
  - The disc contains 282 extracted files (~242.5 MB): `default.xbe` (60 KB
    language launcher) plus 6 language-specific game XBEs (~5.26 MB each).
  - `rct_american.xbe` and `rct_english.xbe` have identical `CODESEG` virtual
    size (`0x1F0820`), `DATASEG` (`0x2D0`), and `.rdata` (`0x103044`), but
    differ in `.text` size (`0x199750` vs `0x199290`), shifting all downstream
    section VAs by `0x4C0`. Therefore addresses are strictly per-XBE.
  - All XDK libraries are `1.0.5233` (`XAPILIB`, `DSOUND`, `XBOXKRNL`,
    `LIBCMT`, `D3D8`, `D3DX8`, `XGRAPHC`). `D3D8` is **not** LTCG.
  - Presence of `CODESEG` (`0x001AA760`, 2,033,696 bytes, executable) and
    `DATASEG` (`0x0089F820`, 720 bytes) strongly suggests the original MASM
    x86 assembly core of RCT1 is linked directly alongside the C/C++ Xbox
    shell in `.text`. Must be confirmed in M0 via REA disassembly.
  - Xbox-specific UI/audio assets live in `FooData/` (`.xpr` textures,
    `dsstdfx.bin`, `font.abc`, crash screen BMPs) while core RCT1 data lives
    in `Data/` (`csg1.zip`, `csg1i.dat`, `css*.dat`, `GAME.CFG`), `Scenarios/`
    (`.SC4`), `Tracks/` (`.TD4`/`.TP4`), and `Cursors/`.
- **Action / Fix:** Pinned all hashes in `docs/binary-manifest.json`; selected
  `rct_american.xbe` as the primary target (ADR-0002).
- **Verification:** `python tools/gates/run_gates.py --tier static`

## 2026-12-22 — M0 static survey: MASM assembly extent, kernel imports, and `.data` RAM bands
- **Milestone / Gate:** M0 / G0, G1, G2, G3
- **Target:** `rct_american.xbe` (`f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
- **Addresses:**
  - `.text` MASM core: `0x00011000`–`0x0018FFFF` (0 `push ebp; mov ebp, esp` prologues, 281 `call -> jb/jae` sites)
  - `.text` C/C++ Xbox shell & CRT: `0x00190000`–`0x001AA750` (149 `push ebp; mov ebp, esp` prologues, 0 `call -> jb/jae` sites; retail entry `0x001910C2`)
  - `CODESEG` MASM core: `0x001AA760`–`0x0039AF80` (2,033,696 bytes, 0 `push ebp; mov ebp, esp` prologues, embedded 32-bit jump table at `0x001AA760`, 90 `call -> jae` sites)
  - Kernel thunk table: `0x003D3660`–`0x003D3820` (113 `xboxkrnl` ordinals)
  - `.data` BSS + `DATASEG`: `0x004D66C0`–`0x0089F810` + `0x0089F820`–`0x0089FAF0`
- **Evidence:** `tools/xbe/inspect_imports.py` + GNU `objdump 2.44` (`-D -b binary -m i386 -M intel`) over `.text` and `CODESEG`
- **Finding:**
  1. **MASM assembly hypothesis confirmed — and larger than expected:** Not only
     is `CODESEG` (`0x001AA760–0x0039AF80`) hand-written x86 assembly, but
     `.text` from `0x00011000` to `0x0018FFFF` (~1.5 MB) is also MASM assembly
     (0 standard C prologues, heavy `call -> jb/jae` carry-flag returns). Only
     the final ~105 KB of `.text` (`0x00190000–0x001AA750`) is C/C++ wrapper +
     CRT. Total hand-written x86 asm is ~3.5 MB.
  2. **Confirmed lifter hazards in `CODESEG` (sample `0x001F28D0`–`0x001F295E`):**
     - Embedded 32-bit pointer jump tables inside executable sections
       (`0x001AA760`: `0x001AA840`, `0x001AA8B0`, `0x001AA8C0`...; also
       `0x00036128` in `.text`).
     - Boolean return in Carry Flag across `call`/`ret`: `0x001F28F5: call
       DWORD PTR [ebp*4+0x36128]` followed immediately by `0x001F28FC: jae
       0x1f2900` (`jnc`).
     - Register-based calling conventions: `0x001F2906` passes arguments in
       `ax`, `edi`, `ebp` to `call 0x0001B92C`.
     - Partial 8/16-bit register writes preserving upper bits: `0x001F2921`
       loads `eax = 0xFFFFFFFF`, writes `ax`, shifts `ax`, writes `ah`, then
       stores full 32-bit `eax`.
     - Special instructions present in `CODESEG`: `stc` (179), `clc` (98),
       `cmc` (61), `lahf` (43), `sahf` (51), `pusha` (114), `popa` (50),
       `xchg` (746), `repz`/`repnz` (170), plus minimal x87 (`fld`/`fadd`/`fmul`
       ~15–24 each).
  3. **Kernel import table (`0x003D3660`, 113 imports, 0 unknowns):**
     - Standard Xbox XDK 5233 surface: `Ke*` (20), `Nt*` (20, including
       `NtQueryDirectoryFile` ord 207 → Watch for `ams.mitm` dir handle leaks
       on Switch!), `Mm*` (14), `Rtl*` (11), `Io*`/`Iof*` (10), `Hal*` (8),
       `Av*` (4: `AvGetSavedDataAddress`, `AvSendTVEncoderOption`,
       `AvSetDisplayMode`, `AvSetSavedDataAddress`), `Ex*` (4), `Xc*` (4:
       SHA1 + PKCS1 save signing), `Ps*` (3), `Xe*` (3), `Kf*` (2), `DbgPrint`,
       `IdexChannelObject`, `LaunchDataPage`.
  4. **Xbox scratch partition `Z:\` and `T:\` usage:**
     `.rdata` strings (`0x004D4C03`–`0x004D4F88`) show the Xbox shell unpacks
     archives (`D:\Data\csg1.zip`, `install.zip`) to the scratch cache
     partition `Z:\` (`Z:\FooData\mbox.xpr`, `Z:\FooData\tutTextures.xpr`,
     `Z:\FooData\tut.dat`, `Z:\SaveImage.xbx`) and uses `T:\CSS0.DAT`
     (`TDATA`) plus `\Device\Harddisk0\partition1\UDATA` for saves. Kernel HLE
     in M2 must mount `D:\`, `T:\`, `U:\`, and writable `Z:\`.
  5. **`.data` BSS density map:** Partitioned 100% of `.data` (`0x004D66C0`–
     `0x0089F810`) + `DATASEG` (`0x0089F820`–`0x0089FAF0`) into 7 address-backed
     regions in `config/oracle/ram-regions.json`, highlighting the hottest
     simulation/state block at `0x0085D000`–`0x0089F810` (>145,000 static refs).
- **Action / Fix:** Added `tools/xbe/inspect_imports.py`, populated
  `config/oracle/ram-regions.json`, and advanced `config/project.json` to `M1`.
- **Verification:** `python tools/gates/run_gates.py --tier static` (4/4 pass)
  and `python tools/xbe/inspect_imports.py "work/Rollercoaster Tycoon/rct_american.xbe"` (113/113 ordinals resolved).
