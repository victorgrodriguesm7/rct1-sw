# Quality Gates

Quality gates are **mechanical, automated pass/fail checks** that prevent
legal contamination, LLM semantic drift, tautological tests, unverified
overrides, and silent regressions. No milestone is complete until every gate
active for its tier passes with **observed counts > 0** (a gate that ran zero
checks is a failure, not a pass).

Machine-readable registry: [config/gates.json](../config/gates.json).
Runner: `python tools/gates/run_gates.py --tier <static|lift|oracle|pc|switch>`.

---

## Gate catalogue

| ID | Name | Tier | What it enforces | Blocking from |
|---|---|---|---|---|
| **G0** | Hygiene & Legal Boundary | `static` | Zero game data, ISO, `.xbe`, `.xpr`, `.sc4`/`.td4`/`.tp4`, `gen/`, NROs, raw RAM dumps, or manifest-hashed files tracked or staged in git; `.gitignore` covers all forbidden patterns. | Pre-M0 (always on) |
| **G1** | Manifest & Config Integrity | `static` | `docs/binary-manifest.json`, `config/project.json`, `config/gates.json`, `config/overrides.json`, `config/seed_functions.json`, and `config/oracle/*.json` parse cleanly, match schemas, and (when local `work/` exists) match pinned SHA-256 hashes. | M0 |
| **G2** | Anti-Drift & Anti-Theatre Linter | `static` | Scans `src/` (excluding `src/platform/`) and `tests/` for forbidden patterns: wall-clock timers, host RNG, float `delta_time` integration, unbacked `@guest`/`@rom` provenance comments, and parity tests that do not load an oracle golden digest (`tests/golden/`). | M0 |
| **G3** | Override & Seed Provenance | `static` | Every hand-written override in `src/overrides/` has a matching entry in `config/overrides.json` with `xbe_sha256`, `address`, `kind`, `reason`, `evidence`, and `verification`; every `native` override supports `RECOMP_NATIVE=0` and `RECOMP_NATIVE_CHECK=1`. Every seed in `config/seed_functions.json` has a non-empty `note` and valid VA inside an executable section. | M1 |
| **G4** | Lifter & `CODESEG` Conformance | `lift` | Runs `xboxrecomp` 3-phase x86 silicon conformance (`cases.py`, `corpus.py`, and `--xbe rct_american.xbe`) plus `tests/isa/` `CODESEG` cases (flags across `ret`, register calling conventions, partial 8/16-bit regs, `rep movsb/stosb`, x87 PC=53). Requires **0 mismatches** and **0 unlifted comments** in tested functions. | M1 |
| **G5** | Clean Build & Compiler Discipline | `lift` | Lifted C compiles cleanly with `-fno-strict-aliasing` and strict FPU flags (`-ffp-contract=off` / `/fp:strict`); zero hand-edits in `gen/` (verified by deterministic regeneration hash); zero unresolved direct calls or unregistered built-pointer callbacks. | M1 |
| **G6** | Headless Simulation Oracle Parity | `oracle` | Runs deterministic input scripts (`config/oracle/scenarios.json`) in headless PC build and compares per-tick SHA-256 digests of mapped RAM regions (`config/oracle/ram-regions.json`) against golden digests in `tests/golden/`. Requires **0 divergences** across all active scenarios. | M2 |
| **G7** | Visual & Framebuffer Parity | `pc` | Compares presented frames (CPU presenter and Vulkan renderer) on deterministic checkpoints against oracle reference frames (SSIM / pixel-diff budget, zero Vulkan validation errors, zero RenderDoc-unexplained missing draws). | M3 |
| **G8** | Audio & APU Pacing Parity | `pc` | Captures PCM (`RECOMP_AUDIO_DUMP`) on deterministic title/park scenes: verifies zero ring-voice stale runs above threshold, zero device gaps, and spectral/RMS parity against oracle PCM digest. | M4 |
| **G9** | Enhancement A/B Bit-Identity | `pc` | Every enhancement flag (widescreen, render scale, FPS unlock, UI text patch, controller shortcuts) tested with **flag OFF**: simulation RAM digest must remain **bit-identical** to G6 oracle digest. | M5 |
| **G10** | Switch Hardware & Horizon Safety | `switch` | Verified on Switch (first in emulator for smoke, then **real hardware** as truth): zero unaligned-atomic faults, zero Horizon IPC guest-memory transfers (bounce buffer enforced), zero leaked directory handles on `NtClose`, thread mask restricted to cores 0–2, RAM-buffered logging, target FPS & audio pacing met. | M6 |
| **G11** | Performance Census & Native Verify | `switch` | Any hot-function native replacement or non-exact compiler/FPU switch requires (a) real console profile justification, (b) PC census showing 0 harmful hits, and (c) `RECOMP_NATIVE_CHECK=1` passing with **0 differences** and execution count > 0. | M6 |

---

## Gate tiers

Gates are grouped into cumulative tiers so fast checks run on every commit
while heavier checks run at milestone boundaries:

1. **`static`** (G0, G1, G2, G3) — Pure Python, < 2 seconds, no game binary
   required (manifest hash check runs automatically if `work/` is present,
   or skips file-existence check in CI with `--ci`). **Must pass before every
   commit.**
2. **`lift`** (`static` + G4, G5) — Requires local `rct_american.xbe` and
   `third_party/xboxrecomp/`. Runs after any lifter, seed, or override change.
3. **`oracle`** (`lift` + G6) — Runs headless lockstep simulation parity
   against `tests/golden/` digests.
4. **`pc`** (`oracle` + G7, G8, G9) — Full PC host visual, audio, and A/B
   enhancement verification.
5. **`switch`** (`pc` + G10, G11) — Nintendo Switch NRO build, Horizon safety
   audit, and real-hardware telemetry verification.

---

## Rules for suppressions and whitelists

Borrowed from `ps3recomp` / `xboxrecomp` conformance methodology:
- **Zero-noise baseline:** Every known, justified divergence (e.g. x87
  transcendental 1-ULP tolerance, or a legitimate `drift-ok` timing log) is
  explicitly whitelisted with a reason so that any *new* divergence immediately
  fails the gate.
- **`drift-ok` comments:** In `src/`, a false positive in G2 may be suppressed
  only with `drift-ok: <specific reason>` on the exact offending line. Bare
  `drift-ok` without a reason fails G2.
- **No tautological tests:** A test file matching `*parity*`, `*oracle*`, or
  `*golden*` that does not reference `tests/golden/` or an oracle digest fails
  G2 automatically.
