# tests/golden/

Committed oracle **SHA-256 digests** (Milestone M2+, Gate G6).

- Allowed: `<scenario>.golden.json` containing only scenario metadata, tick
  numbers, and SHA-256 hashes of mapped guest RAM regions.
- **Forbidden:** raw RAM snapshots (`.ramsnap`), raw traces (`.oracle.jsonl`),
  frame dumps (`.bmp`/`.png`), or PCM audio captures. Keep all raw oracle
  outputs in `work/oracle_out/` (gitignored).
