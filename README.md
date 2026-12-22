# rct1-sw

**RollerCoaster Tycoon** (original Xbox, Title ID `4947002E`, XDK `5233`)
statically recompiled to C with [xboxrecomp](https://github.com/sp00nznet/xboxrecomp)
and built for **Nintendo Switch** (`libnx` NRO), with a PC host build
(Windows/Linux) as the intermediate and oracle-verification platform.

> [!IMPORTANT]
> **No game data is included, ever.** You must provide your own legally-owned
> original Xbox disc (`Rollercoaster Tycoon.iso` or extracted files). Generated
> C (`gen/`), game assets, shaders, RAM dumps, and NRO binaries linked with
> game code must never be committed or distributed.

## Architecture at a glance

- **Paradigm:** Tier 2 — Static Binary Recompilation (AOT). The original x86
  machine code is mechanically lifted to C over a virtual 64 MB Xbox memory
  map. Game logic is never rewritten by hand.
- **Primary target:** `rct_american.xbe` (base `0x00010000`, entry
  `0x001910C2`, XDK 1.0.5233). Other regional XBEs (`rct_english`, `french`,
  `german`, `italian`, `spanish`) are deferred until the primary target reaches
  full parity.
- **Verification:** Oracle-backed quality gates (`python tools/gates/run_gates.py`).
  Every claim of parity is verified against independent execution (host x86
  silicon for instruction/function conformance, and an Xbox emulator oracle for
  full-system RAM/frame/audio digests).

## Documentation

| Document | Purpose |
|---|---|
| [AGENTS.md](AGENTS.md) | Non-negotiable rules for coding agents and contributors |
| [docs/architecture.md](docs/architecture.md) | System architecture, memory model, `CODESEG` asm risks, Switch layer |
| [docs/quality-gates.md](docs/quality-gates.md) | Gate definitions (G0–G11), tiers, and enforcement scripts |
| [docs/oracle.md](docs/oracle.md) | Multi-layer oracle design (x86 silicon, xemu/Unicorn, golden digests) |
| [docs/milestones.md](docs/milestones.md) | Phased roadmap (M0–M7) with concrete exit criteria |
| [docs/notes/rct1-notes.md](docs/notes/rct1-notes.md) | Engineering log with addresses, REA evidence IDs, and test citations |
| [docs/binary-manifest.json](docs/binary-manifest.json) | Pinned SHA-256 / SHA-1 hashes of input disc and XBEs |

## Quick check (Static Quality Gates)

```bash
python tools/gates/run_gates.py --tier static
```

## Keeping it clean

See [AGENTS.md § 6](AGENTS.md#6-keeping-it-clean-legal-hygiene). In short:
never commit disc images, `.xbe` files, `.xpr`/`.sc4`/`.td4`/`.tp4`/`.dat`
assets, lifted C (`gen/`), compiled NROs, or raw RAM/frame/audio dumps.
Addresses, sizes, hashes, and original analysis are fine.

---

<sub>RollerCoaster Tycoon is a trademark of Chris Sawyer / Atari. This is an
unofficial, non-commercial fan project not affiliated with or endorsed by
Atari, Chris Sawyer, Infogrames, Microsoft, or Nintendo.</sub>
