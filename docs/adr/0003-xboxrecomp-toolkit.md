# ADR-0003: Toolkit Choice — `xboxrecomp`

- **Date:** 2026-12-22
- **Status:** Accepted

## Context

`rct1-sw` targets original Xbox (x86-32 + NV2A + MCPX APU + XDK 5233) on
Nintendo Switch (`libnx` + Vulkan/NVK or OpenGL). Two reference Switch ports
were evaluated:
- `gtav-nx` (Xbox 360 PowerPC → ReXGlue + Renut/deko3d) — wrong source ISA
  and GPU, but strong methodology for census-driven optimisation, difftests,
  and legal hygiene.
- `nfsu2-sw` (Original Xbox x86 → `xboxrecomp` + NV2A Vulkan/OpenGL + MCPX
  APU + Switch `libnx` layer) — exact same source hardware and target console.

`xboxrecomp` (MIT license) already provides:
- XBE parser, Capstone disassembler, function identifier, ABI analyser, and
  x86-to-C lifter with a global register model.
- Built-in 3-phase x86 silicon conformance suite (`tools/conformance`:
  snippets, compiled corpus, and direct retail XBE function comparison).
- Xbox kernel HLE, OHCI USB pad emulation, MCPX APU audio, and NV2A
  pushbuffer executor (OpenGL and Vulkan backends).

## Decision

1. Use `xboxrecomp` (MIT) pinned under `third_party/xboxrecomp/` (submodule or
   pinned vendored commit, added in M1).
2. Keep port-specific code cleanly separated in `src/`, `config/`, and
   `tools/` so upstream `xboxrecomp` improvements can be tracked.
3. **Licensing boundary:** Do **not** copy files from `nfsu2-sw/src/` (no
   root license file) or `gtav-nx/` / `nfsmw-nx/` / `OpenRCT2/` (GPLv3). Only
   MIT-licensed `xboxrecomp` code and clean-room implementations of documented
   platform lessons may enter this repository.

## Consequences

- Fast path to M1 lifting and M2 conformance testing using host x86 silicon.
- Lifter extensions needed for `CODESEG` hand-written asm (flags across `ret`,
  non-prologue entries, shared tails) will be developed with conformance tests
  so they can be upstreamed to `xboxrecomp`.
