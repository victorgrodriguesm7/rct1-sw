/**
 * rct1-sw — Clean-Room Joy-Con Tutorial Controller Preview (M5).
 *
 * Strictly gated behind RCT1SW_JOYCON_PREVIEW=1.
 * Intercepts tutTextures.xpr tex[0] (base controller) and tex[1..6, 9..12]
 * (DXT1 button/D-Pad press highlights) purely at presentation upload time:
 *   - Replaces tex[0] with original procedural Joy-Con Grip artwork (vertically
 *     aligned Left Stick + D-Pad, matching real Joy-Con proportions).
 *   - Replaces opaque-black DXT1 press highlights (tex[1..6, 9..12]) with
 *     clean-room alpha-blended circular glows (eliminating black square borders)
 *     and supplies presentation vertex offsets so D-Pad highlights land dead-center
 *     on the vertically-aligned Left Joy-Con D-Pad.
 * Zero guest RAM is modified; zero simulation impact.
 */
#pragma once

#include <stdint.h>

#define RCT1SW_TUT_CTRL_WIDTH   256u
#define RCT1SW_TUT_CTRL_HEIGHT  256u
#define RCT1SW_TUT_CTRL_COLOR   0x0Eu  /* NV097 DXT3 */
#define RCT1SW_TUT_CTRL_BYTES   65536u
#define RCT1SW_TUT_CTRL_FNV1A64 0x9F4CF7E5F194F1CCULL

#define RCT1SW_KEYB_TEX0_WIDTH   1024u
#define RCT1SW_KEYB_TEX0_HEIGHT  512u
#define RCT1SW_KEYB_TEX0_COLOR   0x06u  /* NV097 SZ_A8R8G8B8 */
#define RCT1SW_KEYB_TEX0_BYTES   2097152u
#define RCT1SW_KEYB_TEX0_FNV1A64 0x7A58469BFCDE8DE6ULL

/* Patch the 6 Xbox button icons (B, A, X, Y, White, Black) inside a decoded
 * 1024x512 keybTextures.xpr tex[0] ARGB8888 buffer with clean-room Nintendo
 * Switch button icons (B, A, X, Y, R, L). */
void rct1sw_joycon_patch_keyboard_icons(uint32_t *out_argb);

/* Returns 1 if the raw DXT3 texture bytes match tutTextures.xpr tex[0]. */
int rct1sw_joycon_matches_tutorial_tex(uint32_t width, uint32_t height,
                                       uint32_t color_fmt,
                                       const uint8_t *raw_guest_bytes);

/* Render clean-room 256x256 ARGB8888 Joy-Con Grip artwork into out_argb
 * (row-major 256*256 uint32_t, 0xAARRGGBB). */
void rct1sw_joycon_render_preview(uint32_t *out_argb);

/* Check flag + hash for tex[0] (base) and tex[1..6, 9..12] (press highlights).
 * If matched and RCT1SW_JOYCON_PREVIEW=1, overwrites out_argb, sets optional
 * presentation vertex offset (*out_dx, *out_dy), and returns 1. */
int rct1sw_joycon_maybe_replace_tex(uint32_t width, uint32_t height,
                                    uint32_t color_fmt,
                                    const uint8_t *raw_guest_bytes,
                                    uint32_t *out_argb,
                                    float *out_dx, float *out_dy);

/* Required raw byte count for a candidate tutorial texture, or 0 if not a candidate. */
uint32_t rct1sw_joycon_candidate_bytes(uint32_t width, uint32_t height, uint32_t color_fmt);
