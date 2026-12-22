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
