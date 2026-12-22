# tests/isa/

Custom x86-32 ISA and `CODESEG` conformance test cases (Milestone M1, Gate G4).

Focuses on hand-written MASM assembly idioms observed in `rct_american.xbe`:
- Carry/zero flags live across `call` / `ret`
- Register-based calling conventions
- Partial 8/16-bit register writes (`al`/`ah`/`ax`)
- String instructions (`rep movsb/stosb`, `DF` flag)
- x87 FPU stack depth and PC=53 double rounding
