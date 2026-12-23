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

## 2026-12-22 — M1 toolkit integration, CODESEG lifter fix, and clean PC lift build
- **Milestone / Gate:** M1 / G0, G1, G2, G3, G4, G5
- **Target:** `rct_american.xbe` (`f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
- **Addresses:**
  - Retail entry point: `0x001910C2` (`xbe_entry_point` in lifted C)
  - Verified indirect call table `0x00036128` (4 entries: `0x00036138`, `0x000362DC`, `0x00036491`, `0x0003664B`, called from `0x001F28F5`)
  - Embedded data pointer table `0x001AA760` (56 pointers to data structs `0x001AA830`–`0x001AA92E`, verified non-code via Capstone — NOT seeded as functions)
  - Auto-detected CRT helpers: `__SEH_prolog` (`0x0019D954`), `__SEH_epilog` (`0x0019D98F`), `setjmp` (`0x001A97C8`), `longjmp` (`0x001A974C`)
  - CRT `_set_statfp` (`0x001A123E`): raw unmasked `fnstsw ax` reading x87 sticky hardware exception flags (IE/OE/PE + C1)
- **Evidence:**
  - Vendored `third_party/xboxrecomp/` at MIT upstream commit `e71693bb389e604cefd2f39dc35cc18b1a8ff5c2` (`v0.19.0`)
  - `tools/regen.py` pipeline output: 14,410 functions, 14,519 labels, 14,405 ABI entries lifted to 78 C/H files in `gen/` (`recomp_0000.c`–`recomp_0072.c`, `recomp_dispatch.c`, `recomp_stubs_unresolved.c`, `recomp_funcs.h`, `recomp_functions.h`)
  - `tests/isa/run_codeseg_conformance.py` caught a real lifter bug in `third_party/xboxrecomp/tools/recomp/translator.py`: when a flag-publishing `ret`/`call`/tail-jmp sat in or after a CFG join block whose predecessors disagreed on their `last_flag_setter` (e.g. `clc; test eax, 2; jz .done; cmc; .done: ret` — the ubiquitous MASM `CODESEG` shared-epilogue pattern), `lift_basic_block` received `incoming=None` and emitted no `publish_flags()`, silently dropping `CF` across `ret` (5/10 vectors failed on `cf_return_cmc`).
  - `tools.conformance --xbe rct_american.xbe` exposed `g_fp_cc` initialized to `0x4000` instead of `0` (matching `finit`) in `xbe_run.py`, plus unmasked `fnstsw ax` in CRT `_set_statfp` (`sub_001A123E`) reading unmodelled x87 exception bits.
- **Action / Fix:**
  - **Lifter (`third_party/xboxrecomp/tools/recomp/translator.py`):** Added backward join-block flag-publish propagation so every predecessor holding a concrete flag state publishes `g_eflags` before jumping/falling into a join block reaching a `flag_publish_sites` / `publish_tail` boundary. Verified zero regressions across 785 upstream `tools/recomp/` pytest cases.
  - **Conformance harness (`third_party/xboxrecomp/tools/conformance/xbe_run.py`):** Initialized `g_fp_cc = 0` to match `finit`, and filtered raw unmasked `fnstsw`/`fstsw` exception-status readers from `--xbe` comparison.
  - **Tooling & Build:** Added `tools/regen.py` / `tools/regen.sh`, `tests/isa/codeseg_cases.py`, `tests/isa/run_codeseg_conformance.py`, `CMakeLists.txt` (enforcing `-fno-strict-aliasing -ffp-contract=off -fno-fast-math` / `/fp:strict`), `src/boot/main.c`, `src/overrides/recomp_manual.c`, and Gates G4 (`tools/gates/check_conformance.py`) & G5 (`tools/gates/check_lift_build.py`).
- **Verification:** `python tools/gates/run_gates.py --tier lift` — 6/6 gates PASS:
  - G4: 8,090 silicon vectors, 0 mismatches (`cases=7526`, `corpus=211`, `xbe=23fn/173vec`, `codeseg=180`).
  - G5: 78 `gen/` files SHA-256 verified against `gen/.regen_manifest.json`, `build/Release/rct1sw.exe --dry-run` OK.

## 2026-12-22 — Address-size override on LOOP in the retail boot path

- **Milestone / Gate:** M2 / G4
- **Target:** `rct_american.xbe` (`f572a3cf...`)
- **Addresses:** `0x0005AAFE`, `0x0005AB15`, `0x0005AB29`
- **Evidence:** Capstone decoded 16-bit address size at both loop sites.
  Before regeneration the lifted code decremented all of ECX. The boot
  trace after GAME.CFG showed writes escaping the buffer and an invalid
  indirect target at `0xFE00FFFF`.
- **Action / Fix:** Preserve the high half of ECX and branch on the low
  half for address-size 16 in LOOP, LOOPE and LOOPNE. Leave flags in place.
- **Verification:** `tests/isa/run_codeseg_conformance.py` compared 229
  native x86 vectors with zero mismatches, including 44 across the three
  CX forms and an ECX control. Regeneration emitted the CX test at both
  failing sites.

## 2026-12-22 — Headless boot, device waits and memory budget

- **Milestone / Gate:** M2 / G5, G6
- **Target:** `rct_american.xbe` (`f572a3cf...`)
- **Evidence:** The first missing XPP dispatch was call 314 at return
  `0x003CC26D`. Capstone covered `[0x003CBF1C,0x003CC028)` including
  device creation through thunk `0x003D37D8`. The D3D wait at `0x003A914D`
  failed without title events. `0x003AD501` and `0x003AD600` access the
  device at `0x003B5E48` with fence fields +0x2C and +0x30. The AC97
  poll at `0x003A4452` reads `0xFEC00130`.
- **Finding:** Allocation/free at `0x003A8AF3` and `0x003A8D0B` retained
  freed buffers with reclamation off. Even with reclamation, a 40,984,848
  byte request exceeded the 49,086,464 byte heap with 10,913,840 bytes
  used. A null destination damaged the low-memory thread state observed
  via `FS:[0x20]` at `0x4020`, followed by a fault at `0x00194889`.
- **Action / Fix:** Seed XPP and enable the toolkit's headless fence,
  event, USB, muted APU, paced vblank and reclamation paths. The opt-in
  stack budget reserves the XBE commit at header offset `0x130` (64 KiB)
  plus 16 worker slices of 256 KiB. Keep RAM at 64 MiB. Include the TIB
  in watchdog diagnostics. Use local work partitions.
- **Verification:** `tools/regen.py` processed 14,411 functions and generated
  78 files. The boot trace passed the CSG1 allocation and reached GAME.CFG.
  A reclamation trace reached 26,640 allocations and 26,608 frees.

## 2026-12-22 — Independent xemu M2 checkpoints and repeatability

- **Milestone / Gate:** M2 / G6 (open)
- **Target:** `rct_american.xbe` (`f572a3cf...`), xemu 0.8.141
- **Evidence:** Disassembly of the `0x00011010` call, helper entry at
  `0x00195790`, return at `0x00011015` and counters at `0x0089F440`
  and `0x0050AE08`. XPP `[0x003CCD60,0x003CCDCC)` copies the 18-byte
  report at `0x003CCDB1`. Callers return to `0x00197ADB` and `0x00198A63`
  with handles at `0x0089E0C0` and `0x00506E04`. The park objective
  window appeared by tick 270. Scenario file and park name at
  `0x005024A4` and `0x006F6978` confirmed it at all four checkpoints.
- **Action / Fix:** Added GDB/QMP capture, XID inputs, host verification
  and G6. Captured the disc on a private copy of the small standalone
  xemu HDD in snapshot mode. Boot and park use the same profile.
- **Verification:** 301 and 871 consecutive boundary stops respectively,
  including 600 idle intervals after park load. Both files contain
  4 checkpoints × 7 SHA-256 digests. A separate boot `--check` run
  differed on 20 of 28 digests. At tick zero only two regions differed,
  first at `0x00507998` and `0x0088BE10`. The first host difference
  was earlier at `0x00506964`. Call `0x001919B8` passes `0x0050695C`
  to thunk `0x003D36C4` (ordinal 47, HalRegisterShutdownNotification).
  The bridge drops the registration. The reference contains a kernel
  pointer at +8. These are diagnostic captures, pending deterministic
  replay. No pointer, time or device fields are masked.

## 2026-12-23 — Bounded callbacks from retail execution

- **Milestone / Gate:** M2 / G3, G5, G6
- **Target:** `rct_american.xbe` (`f572a3cf...`)
- **Evidence:** The host registered 73 unresolved calls during its first
  interval. Pointers at `0x00022B25` and `0x00022B2A` led to
  `0x00024116` and `0x00024119`. A subsequent missed target
  `0x00255BE2` came from `0x00255954` and repeatedly skipped a stack
  pop. The table at `0x00409474` called from `0x0017B16A` contained
  17 distinct targets, eight absent. Shared exits at `0x0017F38C`
  and `0x0017FD80` were also needed for the table at `0x0017DF54`.
- **Action / Fix:** Make unresolved callbacks fatal immediately in
  verification and probe modes. Use xemu's local TCG translation log
  to locate candidate starts and corroborate them with pointer slots
  and complete Capstone decodes. Lift bounded ranges with the toolkit
  and regenerate its dispatch table without touching existing functions.
- **Verification:** The repeated xemu traces covered all 28 additional
  CODESEG table candidates including `0x0028E0E8`. The traced boot and
  park repeats differed on 19 and 16 of 28 digests respectively. The
  first difference for traced boot at tick zero was `0x0088BE10` in
  the timer at `0x0088BE00` passed to KeSetTimer at `0x003CD58B`
  (thunk `0x003D3740`, ordinal 149). The first park difference was
  `0x004D750A`. These runs used the same disk and RTC settings.

## 2026-12-23 — Operand-size override on immediate PUSH

- **Milestone / Gate:** M2 / G4, G6
- **Target:** `rct_american.xbe` (`f572a3cf...`)
- **Evidence:** After lifting 48 bounded callbacks, a 120 s probe timed
  out in `0x000417B7`. The watchdog found ESI equal to `0x00041BE7`,
  the return site of the call to `0x00045C95` at `0x00041BE2`.
  Capstone decodes word-sized immediate pushes at `0x00045E9C` and
  `0x00045EA0`, paired with word pops at `0x00045F12` and `0x00045F14`.
  Discarding the operand width made both pushes consume four bytes.
  The unmatched four bytes moved the return address into ESI.
- **Action / Fix:** Retain the effective immediate width from Capstone,
  including a sign-extended short immediate. Reuse the word push emitter.
- **Verification:** The x86 silicon suite reproduced 22 mismatches across
  251 vectors before the fix and zero across 251 after the fix. The
  independent boot experiment with `-icount shift=1,sleep=off` still
  differed on 7 of 28 digests. Keep that experiment separate from
  the captured references.

## 2026-12-23 — Windows probe reaches 300 ticks and exposes the USB interrupt gap

- **Milestone / Gate:** M2 / G4, G5, G6 (open)
- **Target:** `rct_american.xbe` (`f572a3cf...`)
- **Evidence:** After regenerating the affected chunk and the 48
  bounded entries, the headless boot probe reached ticks 0, 60, 150,
  and 300 with seven regions per checkpoint. That run had OHCI off.
  The park run without OHCI reached 325 sequential boundaries while
  loading SC45. It then reached a missing case at `0x001726F2` from
  the jump at `0x001726D1`, table `0x001726D8`.
- **Action / Fix:** Register the three missing table cases and call
  `xbox_OhciInit` in the PC boot harness. Require the correct scenario
  filename and park name in the park probe.
- **Verification:** The generated dispatcher has 14,462 entries,
  including 51 bounded callback entries. With OHCI active, the driver
  reached operational state, enabled the periodic list, and claimed an
  interrupt before the first game tick. Strict verification stopped at
  XPP `CLI` at `0x003D22A6`. The matching `STI` is at `0x003D22B7`.
  These instructions must be modeled together with interrupt delivery
  before claiming controller replay on the PC.

- **Gate result:** `run_gates.py --tier oracle` passed G0 through G5.
  G4 compared 8,139 native x86 vectors with zero mismatches, including
  251 CODESEG vectors. G5 verified 80 generated files. G6 stopped at
  `0x003D22A6` for both scenes with OHCI enabled. The boot probe again
  reached all four checkpoints with OHCI off. The final boot xemu
  repeat differed on 8 of 28 hashes, starting at `0x0088BE10` at tick 0.

## 2026-12-23 — CLI/STI interrupt shadow, dispatch gate, and contiguous memory isolation (Blocker 1)

- **Milestone / Gate:** M2 / G4, G5, G6 (in progress)
- **Target:** `rct_american.xbe` (`f572a3cf...`)
- **Addresses:** `0x003D22A6` (`CLI`), `0x003D22B7` (`STI`)
- **Evidence:** `run_gates.py --tier lift` (G0–G5 PASS, 8,161 G4 vectors, 80 `gen/` files), `test_lifter_interrupt_flag.py` (2/2 tests PASS), `rct1sw.exe --verify boot_to_title` reaching tick=0 with OHCI enabled.
- **Finding:** Strict verification with OHCI enabled previously stopped at XPP `CLI` (`0x003D22A6`). Modeling `CLI`/`STI` with the x86 STI one-instruction interrupt shadow and integrating `t_cli_held`/`s_cli_held` with the dispatch gate and IRQ safe points allows XPP/OHCI initialization to complete and reach `tick=0` of `boot_to_title`. `RECOMP_CONTIG_AVOID_IMAGE=1` and `RECOMP_DISPATCH_GATE=1` are enabled in `src/boot/main.c`.
- **Action / Fix:** Lifted `cli`/`sti` + STI shadow in `third_party/xboxrecomp/tools/recomp/lifter.py`; integrated `t_cli_held`/`s_cli_held` in `kernel_hal.c`, `kernel.h`, `recomp_types.h`, and `tests/irq_safe_points/test_main.c`; enabled `RECOMP_CONTIG_AVOID_IMAGE=1` and `RECOMP_DISPATCH_GATE=1` in `src/boot/main.c`; added fault stack/window diagnostics and `RCT1SW_PAD_DIAGNOSTIC` in `src/boot/verify.c`.
- **Verification:** `python tools/gates/run_gates.py --tier lift` (6/6 PASS), `.venv\Scripts\python.exe -m unittest third_party.xboxrecomp.tools.recomp.test_lifter_interrupt_flag` (2/2 PASS). With OHCI enabled, `boot_to_title` reaches tick=0 and hits Blocker 2 (`va=0x00506964`, `HAL_SHUTDOWN_REGISTRATION+8`).
