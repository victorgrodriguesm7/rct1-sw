# tools/oracle/

Reference oracle harnesses and digest comparers (Milestone M2, Gate G6).

- Captures per-tick RAM region SHA-256 digests from the original
  `rct_american.xbe` running in `xemu` (via GDB stub / QMP) over deterministic
  input scripts defined in `config/oracle/scenarios.json`.
- Writes non-reversible SHA-256 golden digests to `tests/golden/`, keeping
  optional raw snapshots strictly in `work/oracle_out/` (gitignored).
