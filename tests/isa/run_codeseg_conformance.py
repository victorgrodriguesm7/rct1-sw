#!/usr/bin/env python3
"""CODESEG ISA & Multi-Function Silicon Conformance Runner (Gate G4).

Part A: Single-function CODESEG ISA snippets (codeseg_cases.py) executed on
        real x86-32 silicon via MSVC 32-bit vs lifted C.
Part B: Multi-function CODESEG idioms (CF/ZF live across direct & indirect
        call/ret, custom register calling conventions) assembled with NASM
        (or MSVC), lifted via xboxrecomp's real FunctionTranslator +
        flag-liveness analysis, and compared bit-for-bit against real x86-32
        silicon.

Exit code 0 iff 0 mismatches AND 0 silent unlifted comments / RECOMP_UNIMPL.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
TOOLKIT_DIR = REPO_ROOT / "third_party" / "xboxrecomp"
if str(TOOLKIT_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLKIT_DIR))
if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from codeseg_cases import CODESEG_CASES
from tools.conformance import __main__ as conf_main
from tools.conformance.harness import harness_source, native_source
from tools.recomp import config as recomp_config
from tools.recomp.disasm import Disassembler
from tools.recomp.translator import FunctionTranslator


def _run_part_a(vcvars: str, runtime_inc: str) -> tuple[int, int]:
    """Run single-function CODESEG_CASES on real x86-32 silicon."""
    with tempfile.TemporaryDirectory(prefix="rct1_codeseg_a_") as workdir:
        nat_c = os.path.join(workdir, "native.c")
        with open(nat_c, "w", encoding="utf-8") as fh:
            fh.write(native_source(CODESEG_CASES, dialect="masm"))

        r = conf_main._cl(vcvars, workdir, "/c /FAc /Fanative.cod /Od /GS- native.c")
        if r.returncode != 0:
            print("Part A native compile failed:\n" + r.stdout + r.stderr, file=sys.stderr)
            return 0, 1

        with open(os.path.join(workdir, "native.cod"), errors="replace") as fh:
            listing = fh.read()

        prepared = []
        unlifted_hits = []
        for c in CODESEG_CASES:
            code = conf_main._bytes_from_listing(listing, c["name"])
            lines, _mnemonics = conf_main._lift(code)
            for line in lines:
                s = line.strip()
                if "RECOMP_UNIMPL" in s or "/* UNIMPLEMENTED" in s or (s.startswith("/*") and s != "/* nop */"):
                    unlifted_hits.append((c["name"], s))
            prepared.append((c["name"], c["kind"], lines, c["inputs"]))

        if unlifted_hits:
            print("Part A FAIL: unlifted instructions found:", file=sys.stderr)
            for name, line in unlifted_hits:
                print(f"  {name}: {line}", file=sys.stderr)
            return 0, len(unlifted_hits)

        why_of = {c["name"]: c["why"] for c in CODESEG_CASES}
        tol_of = {c["name"]: c.get("tol", 0.0) for c in CODESEG_CASES}
        with open(os.path.join(workdir, "harness.c"), "w", encoding="utf-8") as fh:
            fh.write(harness_source(prepared, why_of, tol_of))

        r = conf_main._cl(
            vcvars,
            workdir,
            f'/W3 /I"{runtime_inc}" harness.c native.obj /Feharness.exe',
        )
        if r.returncode != 0:
            print("Part A harness build failed:\n" + r.stdout + r.stderr, file=sys.stderr)
            return 0, 1

        run = subprocess.run(
            [os.path.join(workdir, "harness.exe")],
            capture_output=True,
            text=True,
        )
        out = run.stdout.strip()
        print(f"[Part A: CODESEG ISA snippets] {out}")
        if run.stderr.strip():
            print(run.stderr.strip(), file=sys.stderr)
        m = re.search(r"(\d+)\s+vectors,\s+(\d+)\s+mismatches", out)
        if not m or run.returncode != 0:
            return (int(m.group(1)) if m else 0), (int(m.group(2)) if m else 1)
        return int(m.group(1)), int(m.group(2))


def _assemble_nasm_flat(asm_text: str, workdir: str) -> bytes:
    asm_path = os.path.join(workdir, "multi.asm")
    bin_path = os.path.join(workdir, "multi.bin")
    with open(asm_path, "w", encoding="utf-8") as fh:
        fh.write(asm_text)
    r = subprocess.run(
        ["nasm", "-f", "bin", asm_path, "-o", bin_path],
        capture_output=True,
        text=True,
    )
    if r.returncode != 0:
        raise RuntimeError(f"nasm failed:\n{r.stdout}\n{r.stderr}")
    return Path(bin_path).read_bytes()


def _run_part_b(vcvars: str, runtime_inc: str) -> tuple[int, int]:
    """Multi-function CODESEG call/ret silicon differential tests.

    Tests:
      1. Direct call returning CF via stc/clc -> caller branches with jae
      2. Direct call returning CF via cmc -> caller branches with jb
      3. Direct call returning ZF via cmp -> caller branches with je
      4. Register-based calling convention (ax, edi, ebp in -> eax, ebx, edx out)
      5. Indirect call via table [base + edx*4] returning CF -> caller jae
    """
    BASE_VA = 0x20000000
    TABLE_OFF = 0x0400  # 2-entry jump table at BASE_VA + 0x400

    # Fixed 0x80-byte slots so addresses are exact and deterministic.
    asm_src = f"""
bits 32
org 0x{BASE_VA:08X}

; 0x00100000: callee_cf_stc_clc (returns CF = bit0(eax))
callee_cf_stc_clc:
    test eax, 1
    jnz .set_c
    clc
    ret
.set_c:
    stc
    ret

times (0x0080 - ($ - $$)) db 0x90
; 0x00100080: caller_cf_direct (calls callee_cf_stc_clc, branches on jae)
caller_cf_direct:
    call callee_cf_stc_clc
    jae .no_carry
    mov eax, 0x11112222
    ret
.no_carry:
    mov eax, 0x33334444
    ret

times (0x0100 - ($ - $$)) db 0x90
; 0x00100100: callee_cf_cmc (returns CF = (eax & 2) != 0 via clc + cmc)
callee_cf_cmc:
    clc
    test eax, 2
    jz .done
    cmc
.done:
    ret

times (0x0180 - ($ - $$)) db 0x90
; 0x00100180: caller_cf_cmc (calls callee_cf_cmc, branches on jb)
caller_cf_cmc:
    call callee_cf_cmc
    jb .got_carry
    mov eax, 0x55550000
    ret
.got_carry:
    mov eax, 0xAAAA0001
    ret

times (0x0200 - ($ - $$)) db 0x90
; 0x00100200: callee_zf_cmp (returns ZF = (eax == ecx))
callee_zf_cmp:
    cmp eax, ecx
    ret

times (0x0280 - ($ - $$)) db 0x90
; 0x00100280: caller_zf_direct (calls callee_zf_cmp, branches on je)
caller_zf_direct:
    call callee_zf_cmp
    je .equal
    mov eax, 0x00000000
    ret
.equal:
    mov eax, 0x0000CAFE
    ret

times (0x0300 - ($ - $$)) db 0x90
; 0x00100300: callee_reg_cc (inputs in ax, edi, ebp; outputs in eax, ebx, edx)
callee_reg_cc:
    movzx ebx, ax
    add ebx, edi
    xor ebx, ebp
    mov edx, ebp
    shl edx, 4
    mov eax, ebx
    add eax, edx
    ret

times (0x0380 - ($ - $$)) db 0x90
; 0x00100380: caller_reg_cc (packs inputs into ax, edi, ebp, calls callee_reg_cc)
caller_reg_cc:
    push ebx
    push edi
    push ebp
    mov edi, ecx
    mov ebp, eax
    shr ebp, 16
    call callee_reg_cc
    xor eax, ebx
    add eax, edx
    pop ebp
    pop edi
    pop ebx
    ret

times (0x{TABLE_OFF:04X} - ($ - $$)) db 0x00
; 0x00100400: 2-entry function pointer table for indirect call
dd callee_ind_clc
dd callee_ind_stc

times (0x0480 - ($ - $$)) db 0x90
; 0x00100480: callee_ind_clc
callee_ind_clc:
    clc
    ret

times (0x0500 - ($ - $$)) db 0x90
; 0x00100500: callee_ind_stc
callee_ind_stc:
    stc
    ret

times (0x0580 - ($ - $$)) db 0x90
; 0x00100580: caller_cf_indirect (calls [0x00100400 + (eax&1)*4]; jae)
caller_cf_indirect:
    and eax, 1
    call dword [0x{BASE_VA + TABLE_OFF:08X} + eax*4]
    jae .ind_clear
    mov eax, 0x77778888
    ret
.ind_clear:
    mov eax, 0x99990000
    ret

times (0x0600 - ($ - $$)) db 0x90
; Preserve the high half and test the branch without an unbounded loop.
%macro counter_probe 2
    mov cx, ax
    test edx, edx
    %1 %2 .taken
    xor ecx, 0x8000
.taken:
    mov eax, ecx
    ret
%endmacro
cx_loop:
    counter_probe a16, loop
times (0x0680 - ($ - $$)) db 0x90
cx_loope:
    counter_probe a16, loope
times (0x0700 - ($ - $$)) db 0x90
cx_loopne:
    mov edx, 1
    counter_probe a16, loopne
times (0x0780 - ($ - $$)) db 0x90
ecx_loop:
    counter_probe a32, loop
times (0x0800 - ($ - $$)) db 0x90
word_immediate_pair:
    push eax
    push strict word 0x1357
    push strict word 0x00ff
    pop bx
    pop dx
    pop eax
    xor eax, ebx
    add eax, edx
    ret
times (0x0880 - ($ - $$)) db 0x90
short_immediate_pair:
    push strict dword -1
    push word -1
    push word 7
    pop eax
    pop ebx
    xor eax, ebx
    ret
times (0x0900 - ($ - $$)) db 0x90
"""

    func_specs = [
        (BASE_VA + 0x0000, BASE_VA + 0x0080, "sub_00100000"),
        (BASE_VA + 0x0080, BASE_VA + 0x0100, "sub_00100080"),
        (BASE_VA + 0x0100, BASE_VA + 0x0180, "sub_00100100"),
        (BASE_VA + 0x0180, BASE_VA + 0x0200, "sub_00100180"),
        (BASE_VA + 0x0200, BASE_VA + 0x0280, "sub_00100200"),
        (BASE_VA + 0x0280, BASE_VA + 0x0300, "sub_00100280"),
        (BASE_VA + 0x0300, BASE_VA + 0x0380, "sub_00100300"),
        (BASE_VA + 0x0380, BASE_VA + 0x0400, "sub_00100380"),
        (BASE_VA + 0x0480, BASE_VA + 0x0500, "sub_00100480"),
        (BASE_VA + 0x0500, BASE_VA + 0x0580, "sub_00100500"),
        (BASE_VA + 0x0580, BASE_VA + 0x0600, "sub_00100580"),
        (BASE_VA + 0x0600, BASE_VA + 0x0680, "sub_00100600"),
        (BASE_VA + 0x0680, BASE_VA + 0x0700, "sub_00100680"),
        (BASE_VA + 0x0700, BASE_VA + 0x0780, "sub_00100700"),
        (BASE_VA + 0x0780, BASE_VA + 0x0800, "sub_00100780"),
        (BASE_VA + 0x0800, BASE_VA + 0x0880, "sub_00100800"),
        (BASE_VA + 0x0880, BASE_VA + 0x0900, "sub_00100880"),
    ]

    with tempfile.TemporaryDirectory(prefix="rct1_codeseg_b_") as workdir:
        blob = _assemble_nasm_flat(asm_src, workdir)
        dis = Disassembler()
        func_db = {}
        for start, end, name in func_specs:
            # Trim trailing padding nops after the last ret
            raw = blob[start - BASE_VA : end - BASE_VA]
            insns = list(dis._cs.disasm(raw, start))
            last_ret = max(
                (idx for idx, ins in enumerate(insns) if ins.mnemonic in ("ret", "retn")),
                default=len(insns) - 1,
            )
            insns = insns[: last_ret + 1]
            real_end = insns[-1].address + insns[-1].size
            func_db[start] = {
                "name": name,
                "start": hex(start),
                "_addr": start,
                "end": real_end,
                "size": real_end - start,
            }

        prev_sections = recomp_config._SECTIONS
        recomp_config._SECTIONS = [
            recomp_config.Section(".text", BASE_VA, len(blob), 0, len(blob), True)
        ]
        try:
            translator = FunctionTranslator(bytes(blob), func_db)
            lifted_bodies = []
            unlifted_hits = []
            for start, _, name in func_specs:
                code_c = translator.translate_function(start, func_db[start])
                for line in code_c.splitlines():
                    if "RECOMP_UNIMPL" in line or "/* UNIMPLEMENTED" in line:
                        unlifted_hits.append((name, line.strip()))
                lifted_bodies.append(code_c)
        finally:
            recomp_config._SECTIONS = prev_sections

        if unlifted_hits:
            print("Part B FAIL: unlifted instructions found:", file=sys.stderr)
            for name, line in unlifted_hits:
                print(f"  {name}: {line}", file=sys.stderr)
            return 0, len(unlifted_hits)

        # Build a 32-bit MSVC harness that maps `blob` at BASE_VA (0x00100000),
        # calls each caller natively on x86-32 silicon AND calls the lifted C,
        # and compares eax bit-for-bit!
        blob_hex = ", ".join(f"0x{b:02X}" for b in blob)
        decls = "\n".join(f"void {name}(void);" for _, _, name in func_specs)
        icall_cases = "\n".join(
            f"        case 0x{va:08X}u: {name}(); return;"
            for va, _, name in func_specs
        )

        harness_c = f"""#define RECOMP_GENERATED_CODE 1
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "recomp_types.h"

RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi;
RECOMP_TLS uint32_t g_ebp, g_seh_ebp, g_eflags = 0x00000202u;
RECOMP_TLS int g_df = 0;
RECOMP_TLS double g_fp_stack[8];
RECOMP_TLS int g_fp_top = 0;
RECOMP_TLS uint16_t g_fp_control_word = 0x027Fu;
RECOMP_TLS uint16_t g_fp_cc = 0;
RECOMP_TLS int g_fp_cmp = 0;
RECOMP_TLS uint32_t g_mxcsr = 0x1F80u;
ptrdiff_t g_xbox_mem_offset = 0;

{decls}

static void dispatch_icall(uint32_t target, uint32_t esp_after) {{
    (void)esp_after;
    switch (target) {{
{icall_cases}
        default:
            printf("UNREGISTERED ICALL 0x%08X\\n", target);
            ExitProcess(99);
    }}
}}

#undef RECOMP_ICALL
#define RECOMP_ICALL(t) dispatch_icall((t), g_esp)
#undef RECOMP_ICALL_SAFE
#define RECOMP_ICALL_SAFE(t, e) dispatch_icall((t), (e))
#undef RECOMP_ICALL_SAFE_AT
#define RECOMP_ICALL_SAFE_AT(t, e, s) dispatch_icall((t), (e))
#undef RECOMP_ABI_CALL
#define RECOMP_ABI_CALL(va, fn) fn()

#define eax g_eax
#define ecx g_ecx
#define edx g_edx
#define esp g_esp
#define ebx g_ebx
#define esi g_esi
#define edi g_edi

{"".join(lifted_bodies)}

#undef eax
#undef ecx
#undef edx
#undef esp
#undef ebx
#undef esi
#undef edi

static const unsigned char g_blob[] = {{ {blob_hex} }};
static uint8_t g_lifted_stack[16384];
static void *g_fn_ptr;
static uint32_t g_in_a, g_in_c, g_nat_eax;

static uint32_t run_native(uint32_t va, uint32_t a, uint32_t c) {{
    g_fn_ptr = (void *)(uintptr_t)va;
    g_in_a = a;
    g_in_c = c;
    __asm {{
        pushad
        mov eax, g_in_a
        mov ecx, g_in_c
        xor edx, edx
        xor ebx, ebx
        xor esi, esi
        xor edi, edi
        call dword ptr g_fn_ptr
        mov g_nat_eax, eax
        popad
    }}
    return g_nat_eax;
}}

static uint32_t run_lifted(void (*fn)(void), uint32_t a, uint32_t c) {{
    uint8_t *sp = g_lifted_stack + sizeof(g_lifted_stack) - 64;
    uint32_t ret = 0xDEADBEEFu;
    memcpy(sp - 4, &ret, 4);
    g_esp = (uint32_t)(uintptr_t)(sp - 4);
    g_eax = a; g_ecx = c; g_edx = 0; g_ebx = 0; g_esi = 0; g_edi = 0;
    g_ebp = 0; g_eflags = 0x00000202u; g_df = 0;
    fn();
    return g_eax;
}}

int main(void) {{
    void *mem = VirtualAlloc((void *)0x{BASE_VA:08X}u, 0x10000,
                             MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) {{
        printf("VirtualAlloc at 0x{BASE_VA:08X} failed (err=%lu)\\n", GetLastError());
        return 2;
    }}
    memcpy(mem, g_blob, sizeof(g_blob));

    static const struct {{
        const char *name;
        uint32_t va;
        void (*lifted)(void);
    }} tests[] = {{
        {{ "cf_return_direct",   0x{BASE_VA + 0x0080:08X}u, sub_00100080 }},
        {{ "cf_return_cmc",      0x{BASE_VA + 0x0180:08X}u, sub_00100180 }},
        {{ "zf_return_direct",   0x{BASE_VA + 0x0280:08X}u, sub_00100280 }},
        {{ "reg_cc_call",        0x{BASE_VA + 0x0380:08X}u, sub_00100380 }},
        {{ "cf_return_indirect", 0x{BASE_VA + 0x0580:08X}u, sub_00100580 }},
        {{ "cx_loop",            0x{BASE_VA + 0x0600:08X}u, sub_00100600 }},
        {{ "cx_loope",           0x{BASE_VA + 0x0680:08X}u, sub_00100680 }},
        {{ "cx_loopne",          0x{BASE_VA + 0x0700:08X}u, sub_00100700 }},
        {{ "ecx_loop",           0x{BASE_VA + 0x0780:08X}u, sub_00100780 }},
        {{ "push_imm16",         0x{BASE_VA + 0x0800:08X}u, sub_00100800 }},
        {{ "push_imm8_word",     0x{BASE_VA + 0x0880:08X}u, sub_00100880 }},
    }};

    static const uint32_t vecs[][2] = {{
        {{0, 0}}, {{1, 0}}, {{2, 2}}, {{3, 1}},
        {{0x0000007Fu, 0x0000007Fu}}, {{0x0000FFFFu, 0x12345678u}},
        {{0x12345678u, 0x9ABCDEF0u}}, {{0xFFFFFFFFu, 0xFFFFFFFFu}},
        {{0x80000000u, 0x7FFFFFFFu}}, {{0xCAFE0001u, 0x00000002u}},
        {{1, 0xBEEF0000u}},
    }};

    int total = 0, fail = 0;
    for (int t = 0; t < (int)(sizeof(tests) / sizeof(tests[0])); t++) {{
        for (int v = 0; v < (int)(sizeof(vecs) / sizeof(vecs[0])); v++) {{
            uint32_t a = vecs[v][0], c = vecs[v][1];
            uint32_t nat = run_native(tests[t].va, a, c);
            uint32_t lif = run_lifted(tests[t].lifted, a, c);
            total++;
            if (nat != lif) {{
                printf("FAIL %s vec %d (a=%08X c=%08X): native=%08X lifted=%08X\\n",
                       tests[t].name, v, a, c, nat, lif);
                fail++;
            }}
        }}
    }}
    printf("%d multi-function vectors, %d mismatches\\n", total, fail);
    return fail ? 1 : 0;
}}
"""
        hpath = os.path.join(workdir, "multi_harness.c")
        with open(hpath, "w", encoding="utf-8") as fh:
            fh.write(harness_c)

        r = conf_main._cl(
            vcvars,
            workdir,
            f'/W3 /I"{runtime_inc}" multi_harness.c /Femulti_harness.exe /link /DYNAMICBASE:NO /BASE:0x00400000',
        )
        if r.returncode != 0:
            print("Part B harness build failed:\n" + r.stdout + r.stderr, file=sys.stderr)
            return 0, 1

        run = subprocess.run(
            [os.path.join(workdir, "multi_harness.exe")],
            capture_output=True,
            text=True,
        )
        out = run.stdout.strip()
        print(f"[Part B: CODESEG multi-function call/ret] {out}")
        if run.stderr.strip():
            print(run.stderr.strip(), file=sys.stderr)
        m = re.search(r"(\d+)\s+multi-function vectors,\s+(\d+)\s+mismatches", out)
        if not m or run.returncode != 0:
            return (int(m.group(1)) if m else 0), (int(m.group(2)) if m else 1)
        return int(m.group(1)), int(m.group(2))


def main() -> int:
    vcvars = conf_main._find_vcvars()
    if not vcvars:
        print("ERROR: 32-bit MSVC (vcvars32.bat) not found.", file=sys.stderr)
        return 1
    runtime_inc = str(TOOLKIT_DIR / "templates" / "runtime")

    va, fa = _run_part_a(vcvars, runtime_inc)
    vb, fb = _run_part_b(vcvars, runtime_inc)

    total_v = va + vb
    total_f = fa + fb
    print(f"[CODESEG Conformance Summary] {total_v} vectors, {total_f} mismatches")
    if total_v == 0 or total_f > 0:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
