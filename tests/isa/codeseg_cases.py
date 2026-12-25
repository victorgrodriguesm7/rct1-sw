"""CODESEG-specific x86-32 ISA conformance cases for rct1-sw (Gate G4).

Targets the exact hand-written MASM assembly idioms verified in M0 inside
rct_american.xbe (.text 0x00011000-0x0018FFFF and CODESEG 0x001AA760-0x0039AF80):
  - Partial 8/16-bit register writes preserving upper bits (0x001F2921 idiom)
  - Carry-flag manipulation: stc, clc, cmc -> jc/jae/adc/sbb
  - Flag save/restore: lahf, sahf
  - Full register save/restore: pushad / popad
  - xchg (8/16/32-bit reg-reg and reg-mem)
  - String ops: rep movsb/movsw/movsd, rep stosb/stosw/stosd, repe cmpsb, repne scasb
  - Sign-extension from high byte: movsx bp, ah (0x00036138 idiom)
  - x87 FPU at PC=53 (double rounding)
"""

from __future__ import annotations

import sys
from pathlib import Path

_TOOLKIT = Path(__file__).resolve().parents[2] / "third_party" / "xboxrecomp"
if str(_TOOLKIT) not in sys.path:
    sys.path.insert(0, str(_TOOLKIT))

from tools.conformance.cases import Case, _EDGES, _FP, _PAIRS

_SMALL_PAIRS = [
    (0x00000000, 0x00000000),
    (0x00000001, 0x00000002),
    (0x0000007F, 0x00000080),
    (0x000000FF, 0x00000100),
    (0x00007FFF, 0x00008000),
    (0x0000FFFF, 0x12345678),
    (0x7FFFFFFF, 0x80000000),
    (0xFFFFFFFF, 0xA5A55A5A),
    (0xDEADBEEF, 0xCAFEBABE),
]

CODESEG_CASES = [
    # 1. Partial 8/16-bit writes preserving upper bits (exact 0x001F2921 idiom)
    Case(
        "codeseg_partial_ax_ah_preserve_upper",
        "0x001F2921 idiom: mov eax,-1; mov ax,cx; shr ax,4; mov ah,8 must keep upper 16 bits 0xFFFF",
        [
            "mov edx, eax",
            "mov eax, 0FFFFFFFFh",
            "mov ax, cx",
            "shr ax, 4",
            "mov ah, 8",
            "xor eax, edx",
        ],
        _SMALL_PAIRS,
    ),
    Case(
        "codeseg_partial_al_ah_independent",
        "writing al must not clobber ah or upper 16 bits; writing ah must not clobber al or upper 16 bits",
        [
            "add al, cl",
            "sub ah, ch",
            "rol al, 3",
            "ror ah, 2",
        ],
        _SMALL_PAIRS,
    ),
    Case(
        "codeseg_movsx_bp_ah",
        "0x00036138 idiom: movsx bp, ah sign-extends high byte into 16-bit bp without clobbering upper 16 bits of ebp",
        [
            "push ebp",
            "mov ebp, 0CAFE0000h",
            "movsx bp, ah",
            "mov eax, ebp",
            "pop ebp",
        ],
        [(a, 0) for a in _EDGES],
    ),

    # 2. stc / clc / cmc (CODESEG has 179 stc, 98 clc, 61 cmc)
    Case(
        "codeseg_stc_clc_cmc_chain",
        "stc -> cmc -> cmc -> adc/sbb chain",
        [
            "stc",
            "adc eax, ecx",
            "clc",
            "sbb eax, ecx",
            "stc",
            "cmc",
            "adc eax, 1",
            "cmc",
            "adc eax, 0",
        ],
        _PAIRS[:25],
    ),
    Case(
        "codeseg_stc_jnc_jc",
        "stc/clc/cmc directly feeding setc/setnc",
        [
            "xor edx, edx",
            "stc",
            "setc dl",
            "clc",
            "setnc dh",
            "cmc",
            "setc al",
            "movzx eax, al",
            "shl eax, 16",
            "or eax, edx",
        ],
        [(0, 0), (1, 1)],
    ),

    # 3. lahf / sahf (CODESEG has 43 lahf, 51 sahf)
    Case(
        "codeseg_lahf_sahf_roundtrip",
        "lahf captures SF/ZF/PF/CF into ah; sahf restores them for setcc (AF is unmodelled)",
        [
            "cmp eax, ecx",
            "lahf",
            "mov edx, eax",
            "xor eax, eax",
            "mov ah, dh",
            "xor ecx, ecx",
            "xor edx, edx",
            "sahf",
            "setb al",
            "sete cl",
            "sets dl",
            "and eax, 0FFh",
            "shl ecx, 8",
            "shl edx, 16",
            "or eax, ecx",
            "or eax, edx",
        ],
        _SMALL_PAIRS,
    ),

    # 4. pushad / popad (CODESEG has 114 pusha, 50 popa)
    Case(
        "codeseg_pushad_popad_roundtrip",
        "pushad saves all 8 GPRs; popad restores all except esp",
        [
            "push ebx",
            "push esi",
            "push edi",
            "mov ebx, eax",
            "xor ebx, 011223344h",
            "mov esi, ecx",
            "xor esi, 055667788h",
            "mov edi, eax",
            "add edi, ecx",
            "pushad",
            "xor eax, eax",
            "xor ebx, ebx",
            "xor ecx, ecx",
            "xor edx, edx",
            "xor esi, esi",
            "xor edi, edi",
            "popad",
            "add eax, ebx",
            "xor eax, esi",
            "add eax, edi",
            "pop edi",
            "pop esi",
            "pop ebx",
        ],
        _SMALL_PAIRS,
    ),

    # 5. xchg (CODESEG has 746 xchg)
    Case(
        "codeseg_xchg_8_16_32",
        "xchg across 32-bit, 16-bit, and 8-bit partial registers",
        [
            "xchg eax, ecx",
            "xchg ax, cx",
            "xchg al, ah",
            "xchg al, cl",
            "xchg ah, ch",
            "xor eax, ecx",
        ],
        _SMALL_PAIRS,
    ),
    Case(
        "codeseg_xchg_mem32",
        "xchg between register and stack memory",
        [
            "push ecx",
            "xchg dword ptr [esp], eax",
            "pop edx",
            "shl eax, 1",
            "xor eax, edx",
        ],
        _SMALL_PAIRS,
    ),

    # 6. String ops (CODESEG has 170 repz/repnz)
    Case(
        "codeseg_rep_stosb_movsb_fwd",
        "cld + rep stosb + rep movsb on stack buffer",
        [
            "push esi",
            "push edi",
            "sub esp, 32",
            "cld",
            "mov edi, esp",
            "mov edx, ecx",
            "mov ecx, 16",
            "rep stosb",
            "mov esi, esp",
            "lea edi, [esp+16]",
            "mov ecx, 16",
            "rep movsb",
            "mov eax, dword ptr [esp+16]",
            "xor eax, dword ptr [esp+28]",
            "add esp, 32",
            "pop edi",
            "pop esi",
        ],
        [(0x00, 0), (0x5A, 0), (0xFF, 0), (0x123456AB, 0)],
    ),
    Case(
        "codeseg_rep_movsd_backward_std",
        "std + rep movsd copies backwards and decrements esi/edi by 4*ecx",
        [
            "push esi",
            "push edi",
            "sub esp, 32",
            "mov dword ptr [esp+0], eax",
            "mov dword ptr [esp+4], ecx",
            "mov dword ptr [esp+8], 012345678h",
            "mov dword ptr [esp+12], 09ABCDEF0h",
            "std",
            "lea esi, [esp+12]",
            "lea edi, [esp+28]",
            "mov ecx, 4",
            "rep movsd",
            "cld",
            "mov eax, dword ptr [esp+16]",
            "xor eax, dword ptr [esp+20]",
            "add eax, dword ptr [esp+24]",
            "xor eax, dword ptr [esp+28]",
            "add esp, 32",
            "pop edi",
            "pop esi",
        ],
        _SMALL_PAIRS[:5],
    ),
    Case(
        "codeseg_repne_scasb_and_repe_cmpsb",
        "repne scasb finds byte and sets ZF/ecx; repe cmpsb compares buffers",
        [
            "push esi",
            "push edi",
            "sub esp, 16",
            "mov dword ptr [esp+0], eax",
            "mov dword ptr [esp+4], ecx",
            "mov dword ptr [esp+8], eax",
            "mov dword ptr [esp+12], ecx",
            "cld",
            "mov edi, esp",
            "mov al, cl",
            "mov ecx, 8",
            "repne scasb",
            "setz dl",
            "movzx edx, dl",
            "shl edx, 8",
            "or edx, ecx",
            "mov esi, esp",
            "lea edi, [esp+8]",
            "mov ecx, 8",
            "repe cmpsb",
            "setz al",
            "movzx eax, al",
            "shl eax, 16",
            "or eax, edx",
            "add esp, 16",
            "pop edi",
            "pop esi",
        ],
        _SMALL_PAIRS,
    ),

    # 7. x87 FPU at PC=53 (CODESEG has light fld/fadd/fmul/fcom/fnstsw/sahf)
    Case(
        "codeseg_x87_pc53_arith_and_cmp",
        "x87 double-precision (PC=53) fld/fadd/fmul/fcomp + fnstsw ax + sahf",
        [
            "fld qword ptr [eax]",
            "fadd qword ptr [eax+16]",
            "fmul qword ptr [eax]",
            "fcomp qword ptr [eax+16]",
            "fnstsw ax",
            "and eax, 04500h",
        ],
        _FP,
        kind="fpu",
    ),

    # 8. bt followed by register-restoring pops before setc/sbb (e.g. 0x0002B0C8, 0x0002B19D)
    Case(
        "codeseg_bt_pop_jc",
        "bt [mem], reg followed by pop overwriting base/index before setc",
        [
            "push ebx",
            "push edx",
            "sub esp, 8",
            "mov dword ptr [esp], eax",
            "mov dword ptr [esp+4], 055AA33CCh",
            "mov edx, esp",
            "mov ebx, ecx",
            "and ebx, 31",
            "push 012345678h",
            "push 09ABCDEF0h",
            "bt dword ptr [edx], ebx",
            "pop edx",
            "pop ebx",
            "setc al",
            "movzx eax, al",
            "add esp, 8",
            "pop edx",
            "pop ebx",
        ],
        [
            (0x00000001, 0),
            (0x00000001, 1),
            (0x80000000, 31),
            (0x80000000, 30),
            (0x00000020, 5),
            (0x00000020, 4),
            (0xAAAAAAAA, 1),
            (0xAAAAAAAA, 2),
        ],
    ),
]
