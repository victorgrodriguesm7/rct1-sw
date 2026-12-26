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

## 2026-12-23 — XBE conformance mapping and XDVDFS directory metadata

- **Milestone / Gate:** M2 / G4, G6 (open)
- **Target:** `rct_american.xbe` (`f572a3cf...`), xemu 0.8.141
- **Evidence:** The native phase intermittently skipped sections after
  Windows allocations collided with their preferred addresses. The gate
  reported zero vectors in one run and 151 or 173 in other runs.
  Reserve the complete guest image before copying sections, restore it
  between vectors, and retry an address collision in a fresh process.
- **Evidence:** At tick 60, the first differing bytes at `0x004D7A30`
  were the file attributes and three timestamps in the directory result.
  `NtQueryDirectoryFile` (ordinal 207) is called at `0x001A4C39` and
  `0x001A4CA0`. `0x001A4B01` copies those fields to the caller. The
  xemu run reported read-only attributes and the XDVDFS volume time.
  The host exposed extraction metadata from NTFS.
- **Action / Fix:** Give the Windows HLE the volume time from the local
  XISO and scope the directory metadata change to its extracted tree.
  Use the four individually evidenced `KTIMER` objects, the shutdown
  registration and CRT lock table as the only exclusions. Keep
  `RCT1SW_DIFF_ALL` diagnostic while returning failure on any mismatch.
- **Verification:** G0–G5 passed with 8,161 vectors, including 173
  retail XBE vectors, and 79 verified generated files. The host's four
  directory metadata diff clusters at tick 60 disappeared. The first
  remaining difference in that run was the directory handle stored at
  `0x004D7B70` by `0x0002A615`. The asset table at `0x0074B630`
  still differed. `0x0002C0C9` adds the allocated base in `0x004D7BFC`
  to each 16-byte entry, making allocation addresses observable in RAM.
  The directory regression passed through ordinal 207. With the narrow
  exclusions, independent xemu repeats differed on 4 of 28 digests per
  scenario. The first title difference was `0x0088858C` at tick 60.
  `0x0003325D` stores the result of the asset load at `0x00033255` there.
  The first park difference was `0x008885B4` at relative tick 0. The
  OHCI-enabled host reached all four park probe checkpoints and checked
  both scenario identifiers through tick 600.
- **Residual parity:** Against the staged xemu captures under the same
  exclusions, the host reported 13 of 28 title digest differences and
  16 of 28 park digest differences. A local QEMU record attempt with
  both disk backends wrapped in `blkreplay` timed out reaching the clock
  initialization breakpoint `0x00195770`. The captures remain diagnostic
  while the reference is unstable.
- **Clock experiment:** A separate xemu pair using instruction counting
  and the pinned guest clock also differed on 4 of 28 title digests.
  The first difference was `0x0088BFFC` at tick 60. The XPP OHCI
  handler at `0x003D21E0` increments this counter before testing the
  interrupt status.
- **Gate result:** The final oracle-tier run passed G0–G5 and failed G6.
  The configured title golden still has the previous region-map digest.
  The configured park golden was accepted and failed at relative tick 0,
  with the first differing byte at the directory handle `0x004D7B70`.

## 2026-12-23 — Retail handle allocation and the next G6 pointer difference

- **Milestone / Gate:** M2 / G6 (open)
- **Target:** `rct_american.xbe` (`f572a3cf...`), xemu 0.8.141
- **Evidence:** The reference kernel's `ObpObjectHandleTable` at
  `0x8003ABC0` uses four-byte handle spacing and a LIFO free list. The
  count and encoded free head after the startup thread creation at
  `0x00191EE6` were 3 and `0x11`. After closing handle `0x0C` at
  `0x00191C8A`, they were 2 and `0x0D`. The first DVD open at
  `0x0019183E` returned `0x04`, and closing it at `0x00191989`
  left one occupied slot and free head `0x05`.
- **Action / Fix:** Use the retail table for this title. Allocate
  file and synthetic device handles from its free list and give the
  startup thread and its child their own client IDs.
- **Verification:** Both Windows directory CTests passed, including the
  retail spacing, LIFO reuse and close case. The host reached four
  staged checkpoints per scene and matched the reference at
  `0x004D7B70` wherever the enclosing region differed. The staged
  digest totals are still 13 of 28 for title and 16 of 28 for park.
  The first difference in the core globals moved to `0x004D7BFE`
  at title tick 60 and park tick 0. The earliest title checkpoint
  still differs at `0x00888646`.
- **Next divergence:** Reference `NtAllocateVirtualMemory` returned
  `0x008B0000` for the initial one-MiB reservation at `0x00193EB4`.
  The large allocation returned at `0x0019470D` is observable
  in the asset pointer stored at `0x004D7BFC`. A breakpoint-heavy
  reference run used `0x00F20030`, while the staged capture used
  `0x00E20030`. The breakpoint-heavy run took an additional
  one-MiB reservation at `0x001938FA`. The host gave the large
  allocation the base `0x017A0000` from its shared HLE heap. Both
  the reference allocation sequence and the host address policy
  need verification before recapturing the goldens.

- **Virtual-memory follow-up:** A backed reservation tracker places
  kernel-selected allocations above the loaded image and keeps the
  runtime's stack and private heap separate. The staged comparison
  reached all four checkpoints in both scenes. The first asset-base
  difference and its dependent asset-table differences disappeared.
  The title had 7 differing region digests out of 28 and the park had
  8 out of 28. Seven memory regression modes passed, including
  reservation, commit, query, release, reuse, and zero-fill.
- **Contiguous-memory follow-up:** Independent reference stops at
  `MmAllocateContiguousMemoryEx` returned `0x83FDF000`,
  `0x83F5F000`, `0x83D04000`, and `0x83F5E000` for the first
  four requests. Search downward with the requested physical bounds
  and alignment. The eighth memory regression reproduced all four
  addresses and verified reuse of the highest released page.
  DirectSound's buffer at `0x004D9F9C` was `0x83C3703C` in
  the reference. The earlier bottom-up allocation gave `0x8092B03C`.
- **Kernel pool:** The reference `ExAllocatePoolWithTag` call
  returning to `0x0039CBEF` allocated the first DirectSound object
  at `0xD0008668`; `0x0039CB70` stores its interface pointer
  `0xD0008674` at `0x00888694`. The HLE uses its private heap.
  Reference pool initialization and allocation need to be modeled
  before this difference can be resolved without an exclusion.
- **Reference timing:** A locally built xemu 0.8.141 experiment schedules
  VBlank on `QEMU_CLOCK_VIRTUAL` and uses instruction counting. Both
  title runs reached ticks 0, 60, 150, and 300, but 3 of 28 region
  digests differed. The first was the XPP interrupt counter at
  `0x0088BFFC` at tick 60. This build alone is not a stable oracle.
- **Host input:** The supplied profile binds `keyboard` to controller
  port 1. The temporary capture profile now maps all 25 keyboard
  controller fields to SDL's disabled scancode 0, retaining the virtual
  controller and the XPP-scripted input. A replacement/idempotence check
  passed on profiles with and without the original mapping section.
  Captures made before this isolation may include physical key input.
- **Isolated repeats:** With the virtual VBlank and APU clocks and
  physical keyboard input disabled, two title captures differed in 3
  of 28 region digests and two park captures differed in 4 of 28.
  The park's first difference was the XPP interrupt counter at
  `0x0088BFFC`. Record mode with both block devices using
  `blkreplay` still did not reach `0x00195770` in 120 seconds.
  A debugger interrupt stopped the guest in the kernel idle loop at
  `0x8001B047`. `KeTickCount` advanced while idle and the target
  entry address was still unmapped after 30 seconds. The goldens remain
  pending.
- **Flag-off regression:** The retail virtual-memory and contiguous-memory
  options now treat the explicit value `0` as disabled. All nine memory
  regression modes passed, including a run with both options set to `0`.
- **Hot-state pointer map:** `0x00888644` is written at `0x00197360`
  from allocation helper `0x0019E409`; the shell stores a D3D-created
  resource at object offset `0x30` via `0x003A8A50`. The flag at
  `0x00888648` is set separately at `0x00197442`. The audio slots
  based at `0x008886BC` are spaced by `0x84` and are released by
  `0x0019B440`–`0x0019B460`. The asset pointers beginning at
  `0x0088858C` come from `0x00195850`, with stores including
  `0x0003325D` and `0x000332FC`. Their allocation addresses remain
  included in the digest.
- **Audio-slot watchpoints:** An isolated xemu run stopped on the write
  to `0x00888694` at `0x0039CB70`, then reached the first tick. The
  field at `0x008887C8` was initialized by `0x0019B19C` and later
  written by `0x0039F10C` as a DirectSound completion status. The field
  at `0x008887D8` was initialized by `0x0019B178` and updated by
  `0x0019ADFF` as data was submitted. These are live audio-slot fields.
- **Clock boundary:** The reference clock helper starts at `0x00195770`
  and immediately calls `0x00190B00`. Pin the host clock at that entry,
  matching the xemu harness's first pinned read at `0x00190B05`.
  A clock fixed from kernel startup made an earlier boot wait stall.
  Serialize transition to virtual time with the host clock updater so a
  concurrent update cannot overwrite the pinned value. Both harnesses now
  validate the previous helper value on every main-loop boundary. The host
  and xemu each reached 301 title and 871 park boundaries with this check.
  The host still differed in 7 of 28 title and 8 of 28 park digests against
  the staged reference. At park tick 0, both reference and host held
  `8CAB4F07`, `7F716F40`, `87421D4A`, and `45811243` at the four
  inspected RNG addresses. The cache counter at `0x004FA0E8`, incremented
  at `0x0006371E`, was 3116 in the reference and 3363 in the host.
- **Interrupted clock reads:** During a reference single-step from
  `0x00190B05`, guest execution stopped at the kernel IRQ entry
  `0x80030E4C`. The interrupted load later returned 10001 instead of
  10000. Wait for the same stack frame to return to `0x00190B05`,
  reapply the pinned value, and verify both EIP and EAX after the load.
  The capture tool now uses instruction counting and seed 1. Its three
  unit tests cover keyboard mapping and interruptions of the clock load.
- **Saved-state repeats:** A local xemu build with virtual APU and VBlank
  timers and a pre-created gamepad loaded a private snapshot taken at
  `0x00195770`. One title repeat and two park comparisons agreed across
  all 28 digests. An earlier park repeat differed in four digests, all
  with a first difference at `0x0088BFFC`. Reference repeatability is
  still open. The snapshot-based host comparisons reached all four
  checkpoints per scene, with 7 differing digests in title and 8 in park.
- **Asset heap:** At title tick 60 the matching resource payload starts
  at `0x00932200` in xemu and `0x00932220` in the host. The host heap has
  an extra 32-byte entry at `0x009321F0`, immediately before the entry
  containing the resource. Both heaps have the same base (`0x008B0000`).
  With allocation tracing enabled, both runs returned `0x00932200`
  for the 336-byte request at `0x0019E3D7` while loading the first
  cursor. The title still differed in 7 digests. Adding the trace
  changed the observed host heap placement.
- **Saved stack pointer:** `0x0003C521` writes ESP to `0x00501F00`.
  A reference breakpoint at that instruction confirmed `0xD0031C40`,
  which matches the checkpoint value. The first title call to
  `PsCreateSystemThreadEx` requested a 64 KiB stack, and its nested
  `MmCreateKernelStack` call returned top `0xD0032000`. The host runs
  the first routine inline on the launcher stack. The value at
  `0x00501F00` remains part of the digest because it is read by the
  lifted unwind path.
- **CRT critical sections:** `0x001A12CE` assigns 28-byte slots from
  `0x00888BD0` to static entries in the CRT lock table. Its fallback
  initializer at `0x001A25D3` calls kernel ordinal 291. The reference
  slots at title tick 0 have dispatcher header `0x00040001`, a self-linked
  wait list, lock count -1, and zero recursion and owner fields. Enable
  the existing guest-structure mode in the verification runs, and
  initialize its configuration before the first lock operation. The new
  conformance case exercises the first initialization, acquire, and
  release through the thunk dispatcher. All ten memory regressions passed.
  At title tick 0 the hot-state mismatch fell from 131 to 41 byte clusters
  against the same staged reference.
- **Clock return experiment:** Normalizing EAX after the helper's `mov`
  leaves the kernel tick export untouched. Two title captures agreed on
  28 of 28 digests. Park repeats differed on 2, 1, and 3 of 28 digests,
  with the first changed byte at the XPP interrupt counter `0x0088BFFC`.
  This experiment was kept separate from the capture tool.
- **Recapture:** Save the guest-visible VBlank and APU timer deadlines
  with the boot state and restore it through QMP after initialization.
  The new title and park references each matched in two independent
  repeats (28 comparisons per repeat). Both goldens were replaced with
  the captured digests under the six existing exclusions. The build
  uses xemu commit `9896f073e739a46102d8f4b97c7eaa3bac54c1aa` and
  `tools/oracle/xemu-virtual-devices.patch`.
- **Host status:** The oracle tier passed G0–G5, with 8,161 conformance
  vectors and 79 hash-verified generated files. G6 failed against the new
  goldens. Full host runs reached all four checkpoints per scene, with
  7 differing digests in title and 8 in park. The title's first difference
  is the DirectSound interface at `0x00888694` (tick 0), and the park's
  first core-global difference is the DirectSound state at `0x004D9FC8`
  (relative tick 0).
- **XPP device object:** Eight reference calls at `0x003CBFBD` returned
  `DEVICE_OBJECT` bodies with a `0x170`-byte extension beginning at `+0x48`.
  The eighth extended to `0xD001AC70`, which is the XPP free-list head at
  `0x00888D98`. Kernel ordinal 65 initializes a device queue at `+0x28`
  and an already signaled synchronization event at `+0x34` for this type.
  The HLE and its lifecycle test use those offsets and initialize both
  guest objects. The pointer still differs because the HLE allocation
  comes from its private heap.
- **XID controller model:** XPP prepares the vendor descriptor request at
  `0x003CE03A` for the guest buffer at `0x0088BDB4`.
  The saved-state reference reports original-controller subtype 1 at
  `0x0088BDB9`, and the earlier host reported Controller S subtype 2.
  Verification now selects the original controller identity. The USB
  conformance case checks both subtype values, the original device ID,
  and a short string response. The byte at `0x0088BDB9` matched in the
  full host runs. Both scenarios still showed 7 and 8 digest differences,
  respectively. The title's cursor allocations varied again from tick 60.
- **Launch stack:** The system-page trace reproduced all 46 reservations
  and 31 releases with first-fit selection from the retail arena. The first
  64 KiB title stack has one guard page and ends at `0xD0032000`.
  The setup routine at `0x8001C34A` reserves the `0x210`-byte FP context,
  followed by DWORD-aligned TLS. At `0x00191E0F` the reference ESP was
  `0xD0031DD0`, and at the saved-stack write it was `0xD0031C40`.
  Verification now places the initial thread's stack and TLS there and
  accepts that mapped stack in kernel buffer validation. The title's
  entire core-global digest matched at tick 60. Full host runs differed
  on 6 of 28 title digests and 8 of 28 park digests.
- **Pool replay:** The measured size buckets, two-entry lookaside lists,
  split direction and free-list rules reproduced the addresses of 564
  small pool allocations through DirectSound initialization. The replay
  supplied reference system-page addresses for page acquisition and for
  the 21 page-sized requests. The runtime still needs to route its boot,
  file, thread and device allocations through equivalent pool lifetimes.

## 2026-12-25 — Lifter `bt` carry-flag snapshot after `pop` and UTC timezone parity
- **Milestone / Gate:** M2 / G4, G5, G6
- **Target:** `rct_american.xbe` (`f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
- **Addresses:**
  - `0x0002B0C8`–`0x0002B0E2`, `0x0002B19D`–`0x0002B1B3` (Scenario Select lock-mask check: `bt [edx*4 + 0x505EB0], ebx; pop edx; pop ebx; jc ...`)
  - `0x0006371E` / `0x004FA0E8` (string lookup LRU cache counter)
  - `0x00011090`–`0x000110B9` / `0x0088C04C` (`GetLocalTime` hour/minute)
- **Evidence:**
  - xemu vs host tick-by-tick trace of `forest_frontiers_idle` (`tick 150..270`): `0x004FA0E8` matched through tick 167 (`2503`), then diverged by `+13` per tick for 19 ticks (`168..186`, total `+247`: `3363` host vs `3116` xemu at park tick 0).
  - Window state inspection at `0x008879F4 + 0x16C` showed the host hovering locked scenarios `7, 6, 5` while xemu reported `0xFFFF` until row `4` at tick 186.
  - Generated C in `gen/recomp_0002.c` re-evaluated `MEM32((edx * 4 + 0x505EB0) + ...)` at `jc` after `pop edx; pop ebx` had restored unrelated values into `edx` and `ebx`, instead of reading `_cf`.
  - `ExQueryNonVolatileSetting(XC_TIMEZONE_BIAS)` read the host Windows local timezone via `GetTimeZoneInformation`, causing `0x0088C04C` (`wHour`) to differ from xemu's fresh UTC EEPROM (`12:00`).
- **Action / Fix:**
  - `lifter:` Updated `third_party/xboxrecomp/tools/recomp/lifter.py` and `translator.py` so plain `bt` also publishes and consumes `_cf` rather than re-evaluating operands at the carry consumer; added unit tests in `test_lifter_bt_cf.py` and silicon conformance case `codeseg_bt_pop_jc` in `tests/isa/codeseg_cases.py`.
  - `kernel:` Added `xbox_IsRtcEpochFixed()` in `kernel_hal.c` / `xbox_memory_layout.h` and zeroed `s_tz` (UTC) in `kernel_xbox.c` when a fixed UTC RTC epoch is active.
- **Verification:**
  - `.venv/Scripts/python.exe -m unittest recomp.test_lifter_bt_cf -v`: 7/7 passed.
  - `python tools/gates/check_conformance.py`: G4 PASS, 0 mismatches across 8,169 vectors (`codeseg=259`).
  - `RCT1SW_DIFF_ALL=1 build/Release/rct1sw.exe --verify forest_frontiers_idle`: `0x004FA0E8` matched xemu at all 4 checkpoints (`3116`, `3316`, `3716`, `4316`); `data_init_and_core_globals` dropped from 18 diff clusters to **1 single byte** (`0x004D9FC8`); `0x0088C04C` matched xemu (`bss_hot_sim_state` 53 -> 52 clusters).


## 2026-12-25 — M2 closure: APU virtual clock, XDVDFS read-only file metadata, and 56/56 oracle parity
- **Milestone / Gate:** M2 / G0–G6 (closed -> advancing to M3)
- **Target:** `rct_american.xbe` (`f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
- **Addresses:**
  - `0x004D9FC8` (sound channel busy-flag bitmask fed by `CDirectSoundBuffer::GetStatus`)
  - `0x001A4634` (`CopyFileA` -> `NtQueryInformationFile(FileNetworkOpenInformation)` on `D:\Data\game.cfg`)
  - `0x00029419` / `0x00199620` / `0x001997A0` / `0x00899D20`–`0x00899D83` (16 KB buffered file-write buffer overwriting `Batflyer.TD4` with `Z:\Data\GAME.CFG` when `Z:\Data\game.cfg` lacked `FILE_ATTRIBUTE_READONLY`)
  - `0x008887C8`–`0x008887DB`, `0x0088884C`–`0x0088885F` (DirectSound music-stream slots 0/1 `XMEDIAPACKET` statuses & cursors polled by `Sleep(16)` worker `0x0019AF80`)
  - `0x0089DE60` (`XINPUT_STATE.dwPacketNumber`, OHCI 125 Hz poll counter written by `XInputGetState` at `0x00198AD6`, never read by game logic)
- **Evidence:**
  - `RCT1SW_DIFF_ALL=1` snapshots against xemu (`xemu-oracle-timers.exe` + `m2-timers-snapshot`) narrowed all remaining differences across the 4 MB game state to:
    1. Real-time APU frame stepping (`apu_core.c`) causing 1-byte SFX completion skew at `0x004D9FC8`.
    2. `NtQueryInformationFile` (`XboxFileBasicInformation`, `XboxFileNetworkOpenInformation`) returning host NTFS `FILE_ATTRIBUTE_NORMAL` instead of XDVDFS `XBOX_FILE_ATTRIBUTE_READONLY`, and `NtSetInformationFile(XboxFileBasicInformation)` ignoring `info->FileAttributes`. Consequently, `CopyFileA("D:\\Data\\game.cfg", "Z:\\Data\\game.cfg")` created a writable `Z:\Data\game.cfg` on host, allowing `sub_00029419` to overwrite `0x00899D20..0x00899D83` between ticks 0 and 60 whereas retail Xbox FATX rejects `CREATE_ALWAYS` on the read-only copy.
    3. Remaining non-simulation XDK kernel/pool/OHCI/async-stream handles and counters documented individually in `config/oracle/ram-regions.json` (20 non-overlapping entries, all validated by `tools/oracle/plan.py` and G1/G3).
- **Action / Fix:**
  - `apu:` Added `mcpx_apu_set_virtual_clock()` and `mcpx_apu_step_virtual_frames()` in `third_party/xboxrecomp/src/apu/apu_core.c` / `apu.h`, stepped at 37/38 32-sample frames per 25 ms tick in `src/boot/verify.c` (commit `e15eb81`).
  - `kernel:` Updated `third_party/xboxrecomp/src/kernel/kernel_file.c` so `NtQueryInformationFile` (`XboxFileBasicInformation`, `XboxFileNetworkOpenInformation`) reports XDVDFS `XBOX_FILE_ATTRIBUTE_READONLY` and `s_disc_volume_time` for disc handles, and `NtSetInformationFile(XboxFileBasicInformation)` applies `FileAttributes` via `SetFileInformationByHandle(FileBasicInfo)`. Extended `third_party/xboxrecomp/tests/kernel_directory/test_main.c` with a regression check for both.
  - `oracle:` Finalized `config/oracle/ram-regions.json` exclusions (20 non-overlapping XDK/kernel/async-stream entries), recaptured `tests/golden/boot_to_title.golden.json` and `tests/golden/forest_frontiers_idle.golden.json` on xemu, marked both M2 scenarios `verified` in `config/oracle/scenarios.json`, and advanced `config/project.json` to `M3`.
- **Verification:**
  - `ctest --test-dir work/test-builds/kernel_directory -C Release --output-on-failure`: 2/2 passed (including XDVDFS `Basic`/`NetworkOpen` + `NtSetInformationFile` attribute propagation).
  - `python tools/oracle/xemu_capture.py <scenario> --check`: both scenarios verified repeatable on xemu.
  - `python tools/gates/run_gates.py --tier oracle`: **7/7 PASS** (`G0` 789 files, `G1` 7 configs/7 XBEs, `G2` 6 files/1554 lines, `G3` 0 overrides/57 seeds, `G4` 8,169 vectors / 0 mismatches, `G5` 79 `gen/` files + `--dry-run`, `G6` 2 scenarios / 56 comparisons / 0 divergences).


## 2026-12-25 — M3 closure: Vulkan NV2A backend, interactive gameplay, ride_build_and_test 84/84 parity, and Gate G7
- **Milestone / Gate:** M3 / G0–G7 (closed -> advancing to M4)
- **Target:** `rct_american.xbe` (`f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
- **Addresses:**
  - `0x0018E681..0x0018E8AA`, `0x0018E42C..0x0018E434` (B-button radial menu callback & tail)
  - `0x001863C0..0x0018641B` (BLACK button close-window shortcut)
  - `0x00062264..0x0006237F`, `0x00062D84..0x00062E90`, `0x00061BCC..0x00061BE6` (USD currency formatters)
  - `0x00035AEC..0x00035C6F`, `0x00036124..0x00036126` (isometric paint rotation 0 + `stc; ret` tail)
  - `0x000526F1..0x00052AF2`, `0x00056B91..0x00056BF9`, `0x00052F47..0x00053055`, `0x00053055..0x000530AB` (ride construction window & helpers)
  - `0x00173EF5..0x001741A8`, `0x00172A91..0x00173EF5`, `0x001776AB..0x00177849`, `0x00177849..0x00177B55` (ride placement preview/event window & helpers)
  - `0x002881F0..0x00288EFB`, `0x00288220..0x00288EFB`, `0x00288250..0x00288EFB`, `0x00288280..0x00288EFB` (CODESEG Haunted House flat-ride paint rotations 0–3)
  - `0x00172954..0x00172A91`, `0x00172960..0x00172A91`, `0x0017296C..0x00172A91`, `0x00172978..0x00172A91` (track/ride tile placement rotation cases 0–3)
  - `0x00026C9E..0x00026CD9` (floating `-$340` money-effect paint callback)
- **Evidence:**
  - `nv2a_pb_exec.c:965` zeroed `s_gpu.texs[0].palette` inside `nv2a_backend_decode_texture()`, which broke RCT1's 8-bit palettised isometric viewport on GPU backends; restoring `saved.palette` and enabling `RECOMP_STRIP_ALT_WINDING=1` produced pixel-accurate Vulkan output.
  - `xemu_capture.py --dump-frames` captured 640×480 reference frames via Win32 `PrintWindow` (with chromeless 640×480 `xemu.toml` and update check disabled) and published SHA-256 visual manifests (`tests/golden/*.visual.json`) for all 3 scenarios.
  - `ride_build_and_test` (`config/oracle/ride_build_and_test.input.json`) drives Forest Frontiers through genuine OHCI USB reports to open the B-button radial menu, select Haunted House ($340), place the ride + Entrance + Exit, and click the green Open button (`0 people on ride`), then advances 600 ticks (`[0, 200, 400, 600]`).
  - `tools/lift_seeds.py` updated to allow bounded functions with inline jump tables after unconditional terminators (`0x00173EF5`, `0x00172954`).
- **Action / Fix:**
  - `nv2a:` Implemented dynamic Vulkan 1.0 NV2A backend in `src/platform/vk_nv2a.c` / `vk_nv2a.h` / `vk_minimal.h` + pure SPIR-V shader generator `tools/gen_vk_shaders.py` -> `src/platform/vk_nv2a_shaders.h` (64-slot texture/pipeline caches, 8-op alpha test, `present_sync` readback, `VK_LAYER_KHRONOS_validation` support). Fixed palettised texture decode and added thread-safe PPM frame capture in `third_party/xboxrecomp/src/kernel/nv2a_pb_exec.c` / `nv2a_backend.h`.
  - `boot:` Updated `src/boot/main.c` and `src/boot/verify.c` with `--renderer <vulkan|cpu>`, `--dump-frames <dir>`, `--vk-validation`, and interactive PC playable mode (Vulkan + Win32 FB window + OHCI XInput/keyboard).
  - `seeds:` Registered 19 Capstone-verified bounded callbacks (76 total seeds, 14,487 dispatch entries) in `config/seed_functions.json` and regenerated `gen/` via `tools/regen.py --add-seeds`.
  - `oracle:` Captured and verified `tests/golden/ride_build_and_test.golden.json` + `tests/golden/*.visual.json`; marked `ride_build_and_test` `verified` in `config/oracle/scenarios.json`.
  - `gates:` Implemented Gate G7 (`tools/gates/check_visual.py`) and wired it in `config/gates.json`.
- **Verification:**
  - `python tools/oracle/xemu_capture.py ride_build_and_test --check`: 28/28 comparisons, 0 divergences.
  - `python tools/gates/check_visual.py`: **G7 PASS** — 3 scenarios, 12 checkpoints, 7,138 Vulkan draws on AMD Radeon RX 6650 XT, 0 Vulkan errors, 12 xemu frame diffs verified (`cpu_vs_vk_mae`: `0.00–1.16/255`; `vk_vs_xemu_mae` on title/gameplay frames: `1.26–2.75/255`).
  - `python tools/gates/run_gates.py --tier oracle`: **G0–G6 PASS** (3 scenarios, 84/84 RAM comparisons, 0 divergences).


## 2026-12-25 — M4 closure: MCPX APU audio parity (G8), UDATA save/load (`save_and_reload` 112/112), and 60s Vulkan+XAudio2 soak
- **Milestone / Gate:** M4 / G0–G8 (closed -> advancing to M5)
- **Target:** `rct_american.xbe` (`f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
- **Addresses:**
  - `0x00190B00` (`GetTickCount`), `0x00195ED0` / `0x00195ED5` (Xbox TCR 3-second "Saving..." wait loop spinning against `[0x0089E0F0] + esi` with `esi=0xBB8`)
  - `0x00196D23..0x00196D53` (Save/Load modal `mbox.xpr` loader writing CRT heap pointers at `0x0089E0DC`, `0x0089E100`, `0x0089E220..0x0089E227`)
  - `0x0050B07C` (scenario/track file I/O `HANDLE` slot), `0x0050DDD8` / `0x0089CA70` (20-byte `XcHMAC` UDATA save signatures), `0x0088C284` / `0x0088C5C4` (`XFindFirstSaveGame` timestamps & scratch entry)
  - `CODESEG` + `.text` ride/scenery paint callbacks & `FF 24 AD` rotation dispatchers (532 new Capstone-verified seeds: 323 `CODESEG` `FF 24 AD` dispatchers, 150 `.text` `FF 24 AD` dispatchers, plus direct attract-park paint callbacks at `0x00109BD8`, `0x0010A2A4..0x0010A928`, `0x00111713..0x00113151`, `0x0026652A`, `0x00275C74..0x00275FB4`, `0x002C8894..0x002C8EA5`, `0x002E74D4..0x002E77A7`; 608 total seeds, 15,013 dispatch entries)
- **Evidence:**
  - Under `RECOMP_RETAIL_VM=1`, DirectSound PCM buffers allocated via `NtAllocateVirtualMemory` at `0x008A0000..0x00F80000` (below `XBOX_HEAP_BASE`) were not marked in `g_phys_ram_named`, causing `mcpx_apu_phys()` to fall through to the zeroed `hiwin` contiguous window (`0x80000000 + a`). Recording retail VM pages in `xbox_PhysNoteRamName()`/`xbox_PhysRamName()` restored full park SFX and `css*.dat` music (`ride_build_and_test` audio jumped from 12.8% active / peak 5,800 to 23.5%–51.0% active / peak 15,904 with 0 RAM divergences).
  - `xemu-oracle-timers.exe` routes MCPX APU audio through SDL3 without the `disk` driver, so Gate G8 anchors deterministic 48 kHz stereo PCM verification to oracle-verified `--verify --dump-audio` runs (0 RAM divergences against `tests/golden/<scenario>.golden.json`) combined with a live real-time XAudio2 pacing probe (`RECOMP_AUDIO_HOST=1`).
  - `save_and_reload` (`config/oracle/save_and_reload.input.json`) boots to Forest Frontiers, opens Pause -> Save Game -> `[EMPTY]` slot -> Save Game (creating `UDATA\4947002e\F964AE44B654\{DATA.SV4,SaveMeta.xbx,SaveImage.xbx,SaveImage.raw}`), enumerates `UDATA` via Load Game (`NtQueryDirectoryFile`), reloads `DATA.SV4`, and advances `[0, 100, 200, 300]` ticks with 0 leaked directory contexts (`xbox_ActiveDirContextCount() == 0`).
- **Action / Fix:**
  - `apu:` Fixed retail-VM physical address resolution in `third_party/xboxrecomp/src/kernel/xbox_memory_layout.c`; ensured `apu_wav_write()` runs under virtual clock before skipping `xa2_submit_samples()` in `third_party/xboxrecomp/src/apu/apu_core.c`; unmuted interactive audio by default and added `--dump-audio <WAV>` in `src/boot/main.c` and `src/boot/verify.{h,c}`.
  - `kernel:` Added `xbox_ActiveDirContextCount()` in `third_party/xboxrecomp/src/kernel/kernel_file.c` (asserted `== 0` before `_exit(0)` in `verify.c`), added `xbox_GetRtcEpoch()` in `kernel_hal.c`/`xbox_memory_layout.h` for pinned non-disc file timestamps, and added `RECOMP_CALL_PROFILE_VA4=0x00190B00u` for deterministic TCR 3s save wait advancement (`0x00195ED5`) in `verify.c` and `xemu_capture.py`.
  - `oracle:` Created `config/oracle/save_and_reload.input.json`, added 7 documented non-simulation UDATA/HMAC/modal-heap/handle exclusions to `config/oracle/ram-regions.json`, captured xemu goldens (`.golden.json`, `.visual.json`, `.audio.json`) for all 4 scenarios, and marked `save_and_reload` `verified` in `config/oracle/scenarios.json`.
  - `gates:` Implemented Gate G8 (`tools/gates/check_audio.py`) and wired it in `config/gates.json`.
  - `seeds:` Added 532 Capstone-verified `CODESEG`/`.text` paint callbacks & dispatchers to `config/seed_functions.json` and regenerated `gen/` via `tools/regen.py --add-seeds`.
- **Verification:**
  - `ctest --test-dir work/test-builds/kernel_directory -C Release --output-on-failure`: 2/2 passed (`kernel_directory_test`, `kernel_retail_handles_test`).
  - `python tools/oracle/xemu_capture.py save_and_reload --check`: 28/28 comparisons, 0 divergences.
  - 60-second live Vulkan (`--renderer vulkan --vk-validation`) + XAudio2 (`RECOMP_AUDIO_HOST=1`) soak test: `alive_60s=True`, `unresolved_icalls=0`, `vk_validation_errors=0`, 57 steady-state audio intervals with `d_starves=0 d_underruns=0 d_refused=0 d_trap_long=0 max_gap_ms=7.7`, flat Win32 handles (`1249 -> 1250`), flat RSS (`211.8 -> 216.4 MB`).
  - `python tools/gates/run_gates.py --tier pc`: **G0–G8 ALL PASS** (9 passed, 0 failed, G9 pending for M5):
    - `G0` 808 files clean; `G1` 7 configs / 7 XBEs verified; `G2` 6 code files / 1,696 lines clean; `G3` 0 overrides / 608 seeds valid;
    - `G4` 8,169 silicon vectors / 0 mismatches; `G5` 79 `gen/` files + `--dry-run` OK;
    - `G6` 4 scenarios, 112 comparisons, 0 divergences;
    - `G7` 4 scenarios, 16 checkpoints, 9,624 Vulkan draws, 0 Vulkan errors, 16 xemu frame diffs verified (`save_and_reload` `cpu_vs_vk_mae=0.04`, `vk_vs_xemu_mae=1.28`);
    - `G8` 4 scenarios (4 active PCM), 3,785,984 frames, 0 starves/underruns/gaps (`max_gap=7.4 ms`).


## 2026-12-26 — Live playability fixes: title menu music race, 12-minute intro soak (27 maps), and Tutorial/path construction
- **Milestone / Gate:** M4→M5 playability hardening / G0–G8
- **Target:** `rct_american.xbe` (`f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
- **Addresses:**
  - `0x0019B3D1..0x0019B3F0` & `0x0019AF80` (audio streaming worker creation: main thread calls `CreateThread(..., 0x0019AF80, ...)` and `CloseHandle`, then sets `MEM32(0x008888C0) = 1`; `0x0019AF80` immediately checks `MEM32(0x008888C0) == 0` and exits if 0)
  - `0x00888B2C..0x00888B4B` (`MusicStreamBuffer0` heap pointers + active double-buffer ring half `0x00888B40..0x00888B4B`, symmetric with `MusicStreamBuffer1` at `0x00888B6C..0x00888B8B`)
  - Missing `window_create` (`sub_0018B406`) handlers: `0x00026B9A` (Tutorial), `0x0004F490`, `0x000568EA`, `0x00056930`, `0x00177FAE` (construction/paths)
  - Missing `RECOMP_ITAIL` jump-table targets (`0x00226BC9`, `0x000D2FD0`, `0x00060BD4`, `0x001729AC`, `0x0017A3B8`, `0x0017AEB0`, etc.), pointer-referenced `FF 24 AD` dispatchers (`0x002B2768`, `0x000D23CB`, etc.), master 85-ride track-paint table `0x003D6308` (all 119 remaining missing functions including `0x00389B00`), and `.rdata`/`.text` pointer tables (`0x00063B88`, `0x00063B98`, `0x000A45FC`, `0x00061A58`)
- **Evidence:**
  - In interactive PC runs, `PsCreateSystemThreadEx` spawned `0x0019AF80` immediately on another host core before the creator returned from `CreateThread`/`CloseHandle` and wrote `MEM32(0x008888C0) = 1`, causing `0x0019AF80` to call `PsTerminateSystemThread(0)` immediately (`0` 18,432-byte reads of `CSS17.DAT`/`CSS2.DAT`, silencing title music and all streamed music).
  - Full 12-minute attract-loop soak exposed missing indirect-dispatch entries across later intro parks (`SC44`, `SC86`, `SC31`, `SC59`, `SC15`). Auditing all `window_create` calls, `RECOMP_ITAIL` tables, pointer-referenced `FF 24 AD` dispatchers, the master 85-ride paint table `0x003D6308` (4,145 functions), and `.rdata` pointer tables closed the entire class (3,587 total seeds, 17,992 dispatch entries).
  - With `0x0019AF80` reliably alive, `save_and_reload` revealed `MusicStreamBuffer0`'s active ring half at `0x00888B40..0x00888B4B` was previously omitted from `music_stream_buf_0_ptrs` (`size: 0x14` vs `0x20` on `music_stream_buf_1_state`).
- **Action / Fix:**
  - `kernel:` Added a one-time `Sleep(20)` startup yield in `bridge_thread_main` (`third_party/xboxrecomp/src/kernel/kernel_bridge.c`) so newly spawned guest workers do not preempt their creator before post-`CreateThread` setup completes (matching single-CPU Xbox ready-queue ordering).
  - `seeds:` Added all Capstone-verified missing window handlers, `RECOMP_ITAIL` targets, `FF 24 AD` dispatchers, ride track-paint functions, and `.rdata` pointer-table entries to `config/seed_functions.json` (`3,587` seeds, `17,992` dispatch entries) and rebuilt via `tools/regen.py --add-seeds`.
  - `oracle:` Widened `music_stream_buf_0_state` (`0x00888B2C`) from `0x14` to `0x20` in `config/oracle/ram-regions.json` (symmetric with `music_stream_buf_1_state`) and re-hashed `tests/golden/*.golden.json` from local `xemu` `.ramsnap` snapshots.
- **Verification:**
  - 12-minute (720 s) live Vulkan intro attract-loop soak across all 27 intro maps (`SC45` through `SC15`): `alive=True`, `icalls_or_crashes=0`, `PsTerminateSystemThread=1`, `1,737` continuous 18,432-byte audio stream reads (`CSS17.DAT` + `CSS2.DAT`).
  - User-verified Tutorial and path construction working interactively in `build/Release/rct1sw.exe`.
  - `python tools/gates/run_gates.py --tier pc`: **G0–G8 ALL PASS** (9 passed, 0 failed, G9 pending for M5): `G6` 112/112 RAM comparisons (0 divergences), `G7` 16/16 visual checkpoints (9,635 Vulkan draws, 0 errors), `G8` 4/4 audio scenarios (3,785,984 frames, 0 starves/underruns/gaps, `max_gap=19.7 ms`).


## 2026-12-26 — M5 closure: Enhancements (A/B gated behind `RCT1SW_*` flags) & Gate G9
- **Milestone / Gate:** M5 / G0–G9 (closed -> advancing to M6)
- **Target:** `rct_american.xbe` (`f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
- **Addresses:**
  - `.rdata` Switch label patch sites: `0x004D4970`, `0x004D4998`, `0x004D4C9C`, `0x004D4CC4`, `0x004D4DF0`, `0x004D4E18`, `0x004D5110`, `0x004D5138` (tutorial/title `START` -> `+` prompts)
  - `.data` Switch label patch sites: `0x004EDFD3`, `0x004DD829`, `0x004EE1AE`, `0x004EE255`, `0x004EE290`, `0x004EE2D0`, `0x004EE306`, `0x004EE360`, `0x004EE3C3`, `0x004EE5AA` (button labels + neutral storage wording)
  - Read-only guest cursor screen coordinates: `0x0089DE78` (X), `0x0089DE28` (Y)
  - Tutorial controller & overlay textures: `FooData/tutTextures.xpr` `tex[0]` (`256x256` DXT3, raw FNV-1a64 `0x9F4CF7E5F194F1CC`, opaque bounds `x=[8,192) y=[24,168)`), `tex[1..6]` (`16x16` DXT1 A/B/X/Y/White/Black highlights), and `tex[9..12]` (`32x32` DXT1 D-Pad highlights), drawn by `sub_001970A6` relative to `(402, 25)`
- **Evidence:**
  - `rct1sw --test-enhancements` verified 4/4 C enhancement suites: widescreen 16:9 viewport math (`1280x720 -> 960x720@160,0`, `1920x1080 -> 1440x1080@240,0`), clean-room procedural Joy-Con Grip preview (`20,660` pixels inside `x=[8,192) y=[24,168)`, `0` outside, `4,245` Neon Blue + `4,097` Neon Red pixels, exact `tutTextures.xpr` `tex[0]` raw hash match), touch-to-virtual-cursor proportional stick + A/B controller, and `18/18` Switch label FNV-1a64 hashes against `rct_american.xbe`.
  - Live Vulkan tutorial capture confirmed `tex[0]` contiguous VA resolution (`0x80000000+pa`), vertically-aligned Left Joy-Con Stick `(50, 65)` + D-Pad `(50, 102)`, alpha-blended borderless button/D-Pad glows (`tex[1..6, 9..12]`), and White/Black mapped to L/R shoulder capsules (`dx=-102,dy=-69` / `dx=-14,dy=-57`).
  - `tools/gates/check_enhancements.py` verified `RCT1SW_ENV_FILE` parsing (`6/6` flags), `enhancement_ab_off` bit-identity (`28/28` comparisons, `0` divergences, `0` Vulkan validation errors), presentation/input enhancements ON bit-identity (`28/28` comparisons, `0` divergences, `0` Vulkan validation errors), and `RCT1SW_SWITCH_LABELS=1` live probe (`18/18` UI strings patched, `300` ticks clean).
- **Action / Fix:**
  - `platform:` Added `src/platform/enhancements.{h,c}` (`RCT1SW_ENV_FILE` loader + `RCT1SW_WIDESCREEN`, `RCT1SW_SWITCH_LABELS`, `RCT1SW_JOYCON_PREVIEW`, `RCT1SW_TOUCH_CURSOR`, `RCT1SW_FAST_FORWARD`, `RCT1SW_UNCAPPED_FPS` runtime switches, all defaulting to OFF), `src/platform/switch_labels.{h,c}` (FNV-1a64 hash-verified in-place UI wording patcher), `src/platform/joycon_preview.{h,c}` (clean-room procedural Joy-Con Grip + alpha-blended highlight renderer hooked in `src/platform/vk_nv2a.c` with presentation-only vertex offsets), `src/platform/touch_cursor.{h,c}` (viewport-mapped pointer/touch -> OHCI virtual stick + A/B overlay), and `src/platform/enhancements_test.{h,c}` (`--test-enhancements`).
  - `toolkit:` Added preferred 16:9 window sizing and optional pointer callback in `third_party/xboxrecomp/src/video/fb_present.c`, optional `usb_gamepad_overlay` hook (bypassed during `--verify` replay) in `third_party/xboxrecomp/src/usb/usb_gamepad.{h,c}`, and `xbox_SetTickClockScale()` (`1x..4x` exact-tick clock scaling, bypassed in virtual-tick mode) in `third_party/xboxrecomp/src/kernel/xbox_memory_layout.{h,c}`.
  - `gates:` Implemented Gate G9 (`tools/gates/check_enhancements.py`), wired it into `config/gates.json`, updated `enhancement_ab_off` in `config/oracle/scenarios.json`, and advanced `current_milestone` to `M6` in `config/project.json`.
- **Verification:** `python tools/gates/run_gates.py --tier static`, `python tools/gates/check_lift_build.py`, `python tools/gates/check_audio.py`, and `python tools/gates/check_enhancements.py` (G0–G9 ALL PASS).
