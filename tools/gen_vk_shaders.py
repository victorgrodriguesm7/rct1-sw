#!/usr/bin/env python3
"""Generate SPIR-V 1.0 vertex & fragment shaders for src/platform/vk_nv2a_shaders.h.

Pure-Python SPIR-V assembler (zero external SDK / glslc dependency).
"""
from __future__ import annotations

import struct
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
OUT_PATH = REPO_ROOT / "src" / "platform" / "vk_nv2a_shaders.h"

# SPIR-V 1.0 constants
SPV_MAGIC = 0x07230203
SPV_VERSION = 0x00010000

# Opcodes
OpCapability = 17
OpMemoryModel = 14
OpEntryPoint = 15
OpExecutionMode = 16
OpDecorate = 71
OpMemberDecorate = 72
OpTypeVoid = 19
OpTypeBool = 20
OpTypeInt = 21
OpTypeFloat = 22
OpTypeVector = 23
OpTypeImage = 25
OpTypeSampledImage = 27
OpTypeStruct = 30
OpTypePointer = 32
OpTypeFunction = 33
OpConstant = 43
OpVariable = 59
OpFunction = 54
OpFunctionEnd = 56
OpLabel = 248
OpLoad = 61
OpStore = 62
OpAccessChain = 65
OpCompositeExtract = 81
OpImageSampleImplicitLod = 87
OpFMul = 133
OpFSub = 131
OpIEqual = 170
OpINotEqual = 171
OpFOrdEqual = 180
OpFUnordNotEqual = 183
OpFOrdLessThan = 184
OpFOrdGreaterThan = 186
OpFOrdLessThanEqual = 188
OpFOrdGreaterThanEqual = 190
OpBranch = 249
OpBranchConditional = 250
OpSwitch = 251
OpKill = 252
OpReturn = 253

# Enums
Cap_Shader = 1
Addr_Logical = 0
Mem_GLSL450 = 1
ExecModel_Vertex = 0
ExecModel_Fragment = 4
ExecMode_OriginUpperLeft = 7

SC_UniformConstant = 0
SC_Input = 1
SC_Output = 3
SC_PushConstant = 9

Dec_Block = 2
Dec_BuiltIn = 11
Dec_Location = 30
Dec_Binding = 33
Dec_DescriptorSet = 34
Dec_Offset = 35
BuiltIn_Position = 0

Dim_2D = 1
ImgFmt_Unknown = 0


def pack_str(s: str) -> list[int]:
    b = s.encode("utf-8") + b"\x00"
    while len(b) % 4:
        b += b"\x00"
    return list(struct.unpack(f"<{len(b)//4}I", b))


def ins(opcode: int, *operands: int) -> list[int]:
    wc = 1 + len(operands)
    return [(wc << 16) | opcode, *operands]


def assemble(bound: int, words: list[int]) -> list[int]:
    header = [SPV_MAGIC, SPV_VERSION, 0, bound, 0]
    return header + words


def build_vs() -> list[int]:
    w: list[int] = []
    # IDs
    t_void = 1
    t_func = 2
    t_f32 = 3
    t_v2f = 4
    t_v4f = 5
    t_int = 6
    c_0 = 7
    t_pervert = 8
    tp_out_pervert = 9
    tp_out_v4f = 10
    tp_out_v2f = 11
    tp_in_v4f = 12
    tp_in_v2f = 13

    v_pervert = 14
    v_in_pos = 15
    v_in_col = 16
    v_in_uv = 17
    v_out_col = 18
    v_out_uv = 19

    fn_main = 20
    lbl_entry = 21
    r_pos = 22
    r_col = 23
    r_uv = 24
    p_glpos = 25

    w += ins(OpCapability, Cap_Shader)
    w += ins(OpMemoryModel, Addr_Logical, Mem_GLSL450)
    w += ins(
        OpEntryPoint,
        ExecModel_Vertex,
        fn_main,
        *pack_str("main"),
        v_pervert,
        v_in_pos,
        v_in_col,
        v_in_uv,
        v_out_col,
        v_out_uv,
    )

    # Decorations
    w += ins(OpDecorate, t_pervert, Dec_Block)
    w += ins(OpMemberDecorate, t_pervert, 0, Dec_BuiltIn, BuiltIn_Position)
    w += ins(OpDecorate, v_in_pos, Dec_Location, 0)
    w += ins(OpDecorate, v_in_col, Dec_Location, 1)
    w += ins(OpDecorate, v_in_uv, Dec_Location, 2)
    w += ins(OpDecorate, v_out_col, Dec_Location, 0)
    w += ins(OpDecorate, v_out_uv, Dec_Location, 1)

    # Types & constants
    w += ins(OpTypeVoid, t_void)
    w += ins(OpTypeFunction, t_func, t_void)
    w += ins(OpTypeFloat, t_f32, 32)
    w += ins(OpTypeVector, t_v2f, t_f32, 2)
    w += ins(OpTypeVector, t_v4f, t_f32, 4)
    w += ins(OpTypeInt, t_int, 32, 1)
    w += ins(OpConstant, t_int, c_0, 0)
    w += ins(OpTypeStruct, t_pervert, t_v4f)
    w += ins(OpTypePointer, tp_out_pervert, SC_Output, t_pervert)
    w += ins(OpTypePointer, tp_out_v4f, SC_Output, t_v4f)
    w += ins(OpTypePointer, tp_out_v2f, SC_Output, t_v2f)
    w += ins(OpTypePointer, tp_in_v4f, SC_Input, t_v4f)
    w += ins(OpTypePointer, tp_in_v2f, SC_Input, t_v2f)

    # Global variables
    w += ins(OpVariable, tp_out_pervert, v_pervert, SC_Output)
    w += ins(OpVariable, tp_in_v4f, v_in_pos, SC_Input)
    w += ins(OpVariable, tp_in_v4f, v_in_col, SC_Input)
    w += ins(OpVariable, tp_in_v2f, v_in_uv, SC_Input)
    w += ins(OpVariable, tp_out_v4f, v_out_col, SC_Output)
    w += ins(OpVariable, tp_out_v2f, v_out_uv, SC_Output)

    # main()
    w += ins(OpFunction, t_void, fn_main, 0, t_func)
    w += ins(OpLabel, lbl_entry)
    w += ins(OpLoad, t_v4f, r_pos, v_in_pos)
    w += ins(OpAccessChain, tp_out_v4f, p_glpos, v_pervert, c_0)
    w += ins(OpStore, p_glpos, r_pos)
    w += ins(OpLoad, t_v4f, r_col, v_in_col)
    w += ins(OpStore, v_out_col, r_col)
    w += ins(OpLoad, t_v2f, r_uv, v_in_uv)
    w += ins(OpStore, v_out_uv, r_uv)
    w += ins(OpReturn)
    w += ins(OpFunctionEnd)

    return assemble(26, w)


def build_fs() -> list[int]:
    """Fragment shader:
        layout(set=0, binding=0) uniform sampler2D tex0;
        layout(push_constant) uniform PC {
            uint alpha_enable;
            uint alpha_func; // 0=NEVER..7=ALWAYS (GL_func - 0x200)
            float alpha_ref;
            uint pad;
        } pc;
        layout(location=0) in vec4 in_col;
        layout(location=1) in vec2 in_uv;
        layout(location=0) out vec4 out_frag;
    """
    next_id = 1

    def nid() -> int:
        nonlocal next_id
        i = next_id
        next_id += 1
        return i

    t_void = nid()
    t_func = nid()
    t_bool = nid()
    t_u32 = nid()
    t_i32 = nid()
    t_f32 = nid()
    t_v2f = nid()
    t_v4f = nid()
    t_img = nid()
    t_samp = nid()
    t_pc = nid()

    tp_uc_samp = nid()
    tp_pc_struct = nid()
    tp_pc_u32 = nid()
    tp_pc_f32 = nid()
    tp_in_v4f = nid()
    tp_in_v2f = nid()
    tp_out_v4f = nid()

    c_u0 = nid()
    c_i0 = nid()
    c_i1 = nid()
    c_i2 = nid()

    v_tex0 = nid()
    v_pc = nid()
    v_in_col = nid()
    v_in_uv = nid()
    v_out_frag = nid()

    fn_main = nid()
    lbl_entry = nid()
    lbl_atest = nid()
    lbl_c0 = nid()  # NEVER
    lbl_c1 = nid()  # LESS
    lbl_c2 = nid()  # EQUAL
    lbl_c3 = nid()  # LEQUAL
    lbl_c4 = nid()  # GREATER
    lbl_c5 = nid()  # NOTEQUAL
    lbl_c6 = nid()  # GEQUAL
    lbl_kill = nid()
    lbl_done = nid()

    r_samp = nid()
    r_uv = nid()
    r_tex = nid()
    r_col = nid()
    r_out = nid()
    p_en = nid()
    r_en = nid()
    b_en = nid()
    r_alpha = nid()
    p_ref = nid()
    r_ref = nid()
    p_fn = nid()
    r_fn = nid()
    b_lt = nid()
    b_eq = nid()
    b_le = nid()
    b_gt = nid()
    b_ne = nid()
    b_ge = nid()

    w: list[int] = []
    w += ins(OpCapability, Cap_Shader)
    w += ins(OpMemoryModel, Addr_Logical, Mem_GLSL450)
    w += ins(
        OpEntryPoint,
        ExecModel_Fragment,
        fn_main,
        *pack_str("main"),
        v_in_col,
        v_in_uv,
        v_out_frag,
    )
    w += ins(OpExecutionMode, fn_main, ExecMode_OriginUpperLeft)

    # Decorations
    w += ins(OpDecorate, v_tex0, Dec_DescriptorSet, 0)
    w += ins(OpDecorate, v_tex0, Dec_Binding, 0)
    w += ins(OpDecorate, t_pc, Dec_Block)
    w += ins(OpMemberDecorate, t_pc, 0, Dec_Offset, 0)
    w += ins(OpMemberDecorate, t_pc, 1, Dec_Offset, 4)
    w += ins(OpMemberDecorate, t_pc, 2, Dec_Offset, 8)
    w += ins(OpMemberDecorate, t_pc, 3, Dec_Offset, 12)
    w += ins(OpDecorate, v_in_col, Dec_Location, 0)
    w += ins(OpDecorate, v_in_uv, Dec_Location, 1)
    w += ins(OpDecorate, v_out_frag, Dec_Location, 0)

    # Types
    w += ins(OpTypeVoid, t_void)
    w += ins(OpTypeFunction, t_func, t_void)
    w += ins(OpTypeBool, t_bool)
    w += ins(OpTypeInt, t_u32, 32, 0)
    w += ins(OpTypeInt, t_i32, 32, 1)
    w += ins(OpTypeFloat, t_f32, 32)
    w += ins(OpTypeVector, t_v2f, t_f32, 2)
    w += ins(OpTypeVector, t_v4f, t_f32, 4)
    w += ins(OpTypeImage, t_img, t_f32, Dim_2D, 0, 0, 0, 1, ImgFmt_Unknown)
    w += ins(OpTypeSampledImage, t_samp, t_img)
    w += ins(OpTypeStruct, t_pc, t_u32, t_u32, t_f32, t_u32)

    w += ins(OpTypePointer, tp_uc_samp, SC_UniformConstant, t_samp)
    w += ins(OpTypePointer, tp_pc_struct, SC_PushConstant, t_pc)
    w += ins(OpTypePointer, tp_pc_u32, SC_PushConstant, t_u32)
    w += ins(OpTypePointer, tp_pc_f32, SC_PushConstant, t_f32)
    w += ins(OpTypePointer, tp_in_v4f, SC_Input, t_v4f)
    w += ins(OpTypePointer, tp_in_v2f, SC_Input, t_v2f)
    w += ins(OpTypePointer, tp_out_v4f, SC_Output, t_v4f)

    # Constants
    w += ins(OpConstant, t_u32, c_u0, 0)
    w += ins(OpConstant, t_i32, c_i0, 0)
    w += ins(OpConstant, t_i32, c_i1, 1)
    w += ins(OpConstant, t_i32, c_i2, 2)

    # Variables
    w += ins(OpVariable, tp_uc_samp, v_tex0, SC_UniformConstant)
    w += ins(OpVariable, tp_pc_struct, v_pc, SC_PushConstant)
    w += ins(OpVariable, tp_in_v4f, v_in_col, SC_Input)
    w += ins(OpVariable, tp_in_v2f, v_in_uv, SC_Input)
    w += ins(OpVariable, tp_out_v4f, v_out_frag, SC_Output)

    # main()
    w += ins(OpFunction, t_void, fn_main, 0, t_func)
    w += ins(OpLabel, lbl_entry)
    w += ins(OpLoad, t_samp, r_samp, v_tex0)
    w += ins(OpLoad, t_v2f, r_uv, v_in_uv)
    w += ins(OpImageSampleImplicitLod, t_v4f, r_tex, r_samp, r_uv)
    w += ins(OpLoad, t_v4f, r_col, v_in_col)
    w += ins(OpFMul, t_v4f, r_out, r_tex, r_col)

    w += ins(OpAccessChain, tp_pc_u32, p_en, v_pc, c_i0)
    w += ins(OpLoad, t_u32, r_en, p_en)
    w += ins(OpINotEqual, t_bool, b_en, r_en, c_u0)
    w += ins(OpBranchConditional, b_en, lbl_atest, lbl_done)

    # Alpha test dispatch
    w += ins(OpLabel, lbl_atest)
    w += ins(OpCompositeExtract, t_f32, r_alpha, r_out, 3)
    w += ins(OpAccessChain, tp_pc_f32, p_ref, v_pc, c_i2)
    w += ins(OpLoad, t_f32, r_ref, p_ref)
    w += ins(OpAccessChain, tp_pc_u32, p_fn, v_pc, c_i1)
    w += ins(OpLoad, t_u32, r_fn, p_fn)
    w += ins(
        OpSwitch,
        r_fn,
        lbl_done,
        0, lbl_c0,
        1, lbl_c1,
        2, lbl_c2,
        3, lbl_c3,
        4, lbl_c4,
        5, lbl_c5,
        6, lbl_c6,
    )

    w += ins(OpLabel, lbl_c0)
    w += ins(OpBranch, lbl_kill)

    w += ins(OpLabel, lbl_c1)
    w += ins(OpFOrdLessThan, t_bool, b_lt, r_alpha, r_ref)
    w += ins(OpBranchConditional, b_lt, lbl_done, lbl_kill)

    w += ins(OpLabel, lbl_c2)
    w += ins(OpFOrdEqual, t_bool, b_eq, r_alpha, r_ref)
    w += ins(OpBranchConditional, b_eq, lbl_done, lbl_kill)

    w += ins(OpLabel, lbl_c3)
    w += ins(OpFOrdLessThanEqual, t_bool, b_le, r_alpha, r_ref)
    w += ins(OpBranchConditional, b_le, lbl_done, lbl_kill)

    w += ins(OpLabel, lbl_c4)
    w += ins(OpFOrdGreaterThan, t_bool, b_gt, r_alpha, r_ref)
    w += ins(OpBranchConditional, b_gt, lbl_done, lbl_kill)

    w += ins(OpLabel, lbl_c5)
    w += ins(OpFUnordNotEqual, t_bool, b_ne, r_alpha, r_ref)
    w += ins(OpBranchConditional, b_ne, lbl_done, lbl_kill)

    w += ins(OpLabel, lbl_c6)
    w += ins(OpFOrdGreaterThanEqual, t_bool, b_ge, r_alpha, r_ref)
    w += ins(OpBranchConditional, b_ge, lbl_done, lbl_kill)

    w += ins(OpLabel, lbl_kill)
    w += ins(OpKill)

    w += ins(OpLabel, lbl_done)
    w += ins(OpStore, v_out_frag, r_out)
    w += ins(OpReturn)
    w += ins(OpFunctionEnd)

    return assemble(next_id, w)


def fmt_array(name: str, words: list[int]) -> str:
    lines = [f"static const uint32_t {name}[{len(words)}] = {{"]
    for i in range(0, len(words), 8):
        chunk = ", ".join(f"0x{x:08X}u" for x in words[i : i + 8])
        lines.append(f"    {chunk},")
    lines.append("};")
    return "\n".join(lines)


def main() -> None:
    vs = build_vs()
    fs = build_fs()
    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    header = (
        "/* Auto-generated SPIR-V 1.0 shaders for vk_nv2a.c (tools/gen_vk_shaders.py). */\n"
        "#pragma once\n"
        "#include <stdint.h>\n\n"
        + fmt_array("vk_nv2a_vs_spv", vs)
        + "\n\n"
        + fmt_array("vk_nv2a_fs_spv", fs)
        + "\n"
    )
    OUT_PATH.write_text(header, encoding="utf-8")
    print(f"Wrote {OUT_PATH} (vs={len(vs)} words, fs={len(fs)} words)")


if __name__ == "__main__":
    main()
