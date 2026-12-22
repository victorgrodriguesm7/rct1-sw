# ADR-0002: Primary Target `rct_american.xbe`

- **Date:** 2026-12-22
- **Status:** Accepted

## Context

The retail disc contains `default.xbe` (60 KB, XAPILIB + LIBCMT only — a
language selector that launches one of six language binaries) and six full
game executables: `rct_american.xbe`, `rct_english.xbe`, `rct_french.xbe`,
`rct_german.xbe`, `rct_italian.xbe`, and `rct_spanish.xbe`.

Inspection shows `rct_american.xbe` and `rct_english.xbe` differ in `.text`
size by `0x4C0` bytes, shifting all subsequent section VAs (`CODESEG`, `D3D`,
`.rdata`, `.data`). Supporting multiple XBEs simultaneously during bring-up
would multiply seed lists, overrides, and RAM-map maintenance by 6x.

## Decision

1. Do **not** port `default.xbe` (the launcher).
2. Pin `rct_american.xbe` (`sha256: f572a3cf277cbd27dfc6c30603bd415638bf9820d036517e1f4e1e6965e4999d`)
   as the sole primary target for Milestones M0–M6.
3. Require every entry in `config/overrides.json` and `config/oracle/ram-regions.json`
   to record the exact `xbe_sha256` it applies to, so multi-language support
   can be added cleanly in M7+ without address confusion.

## Consequences

- Single canonical address space throughout bring-up and oracle verification.
- Clean path to add European language XBEs later via per-SHA256 profiles.
