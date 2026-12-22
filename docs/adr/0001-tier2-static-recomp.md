# ADR-0001: Tier 2 Static Binary Recompilation (AOT)

- **Date:** 2026-12-22
- **Status:** Accepted

## Context

We are porting *RollerCoaster Tycoon* (original Xbox, x86 Pentium III, XDK
5233) to Nintendo Switch (AArch64, Horizon OS / libnx), with PC
(Windows/Linux) as an intermediate verification platform.

RCT1's core simulation, pathfinding, ride physics, and isometric software
renderer were written in hand-crafted x86 assembly (~2 MB in `CODESEG`). Any
manual or LLM-assisted rewrite from disassembly or prose summaries carries a
high risk of silent semantic drift, truncated function tails, and tautological
tests (documented in Akita's 2026 post-mortem on AI-assisted recompilation).

## Decision

Adopt **Tier 2 — Static Binary Recompilation (AOT)**:
- Mechanically lift 100% of executable x86 instructions in `rct_american.xbe`
  to portable C over a virtual 64 MB Xbox memory map.
- Never rewrite game logic (simulation, physics, AI, economy, UI logic) by
  hand.
- Focus all engineering and agent work on infrastructure around the lifted
  binary: lifter correctness, kernel HLE, NV2A/APU translation, Switch
  platform layer, oracle harnesses, and strictly gated enhancements.

## Consequences

- **Positive:** 1:1 gameplay fidelity is structural rather than aspirational;
  bugs are fixed once in the lifter/HLE rather than patched per-scenario.
- **Negative:** Requires solving hand-written assembly lifting challenges in
  `CODESEG` (register calling conventions, flags live across `ret`, shared
  tails) up front in M1.
- **Legal:** Generated C (`gen/`) is a derivative of the retail XBE and must
  never enter git or releases. Users build from their own disc.
