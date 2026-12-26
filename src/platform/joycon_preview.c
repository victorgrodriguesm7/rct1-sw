/**
 * rct1-sw — Clean-Room Procedural Joy-Con Tutorial Controller Preview (M5).
 *
 * All artwork (base Joy-Con Grip + circular alpha-blended button highlights)
 * is generated mathematically with zero external or game-derived binary assets.
 */
#include "joycon_preview.h"
#include "enhancements.h"
#include "switch_labels.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Verified raw FNV-1a64 hashes of tutTextures.xpr DXT1 highlight overlays. */
#define TUT_TEX1_A_FNV      0x40C939D395C7557FULL /* 16x16 DXT1 */
#define TUT_TEX2_B_FNV      0xEC342C8B2E41851FULL /* 16x16 DXT1 */
#define TUT_TEX3_X_FNV      0xC8FAA632A15D6363ULL /* 16x16 DXT1 */
#define TUT_TEX4_Y_FNV      0x392EF62F7CD834B9ULL /* 16x16 DXT1 */
#define TUT_TEX5_WHITE_FNV  0x925E67CAADB61C4EULL /* 16x16 DXT1 */
#define TUT_TEX6_BLACK_FNV  0x0E4D57765660D7D8ULL /* 16x16 DXT1 */
#define TUT_TEX9_DPAD_L_FNV 0x0E26D677C13A432FULL /* 32x32 DXT1 */
#define TUT_TEX10_DPAD_R_FNV 0x40CA6BA40CDC0C2BULL /* 32x32 DXT1 */
#define TUT_TEX11_DPAD_U_FNV 0x74D4EABDCDDCCA3AULL /* 32x32 DXT1 */
#define TUT_TEX12_DPAD_D_FNV 0xD06DCC0AA5F88BB9ULL /* 32x32 DXT1 */

/* Shift D-Pad overlays from original Xbox position (74, 95) to vertically-aligned
 * Left Joy-Con D-Pad center (50, 102). */
#define DPAD_SHIFT_DX  (-24.0f)
#define DPAD_SHIFT_DY  (  7.0f)

static uint32_t argb_blend(uint32_t dst, uint32_t src)
{
    uint32_t sa = (src >> 24) & 0xFFu;
    if (sa == 0u) return dst;
    if (sa == 255u) return src;

    uint32_t da = (dst >> 24) & 0xFFu;
    uint32_t inv = 255u - sa;
    uint32_t oa = sa + (da * inv + 127u) / 255u;
    if (oa == 0u) return 0u;

    uint32_t sr = (src >> 16) & 0xFFu, sg = (src >> 8) & 0xFFu, sb = src & 0xFFu;
    uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu, db = dst & 0xFFu;

    uint32_t r = (sr * sa + dr * da * inv / 255u) / oa;
    uint32_t g = (sg * sa + dg * da * inv / 255u) / oa;
    uint32_t b = (sb * sa + db * da * inv / 255u) / oa;
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    return (oa << 24) | (r << 16) | (g << 8) | b;
}

static void put_px_dim(uint32_t *buf, uint32_t w, uint32_t h, int x, int y, uint32_t argb)
{
    if ((unsigned)x >= w || (unsigned)y >= h)
        return;
    uint32_t *p = &buf[(size_t)y * w + (size_t)x];
    *p = argb_blend(*p, argb);
}

static void put_px(uint32_t *buf, int x, int y, uint32_t argb)
{
    put_px_dim(buf, RCT1SW_TUT_CTRL_WIDTH, RCT1SW_TUT_CTRL_HEIGHT, x, y, argb);
}

static uint32_t with_alpha(uint32_t rgb, float cov)
{
    if (cov <= 0.0f) return 0u;
    if (cov >= 1.0f) return 0xFF000000u | (rgb & 0x00FFFFFFu);
    uint32_t a = (uint32_t)(cov * 255.0f + 0.5f);
    return (a << 24) | (rgb & 0x00FFFFFFu);
}

static uint32_t shade_rgb(uint32_t rgb, float factor)
{
    int r = (int)((float)((rgb >> 16) & 0xFFu) * factor + 0.5f);
    int g = (int)((float)((rgb >>  8) & 0xFFu) * factor + 0.5f);
    int b = (int)((float)( rgb        & 0xFFu) * factor + 0.5f);
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, float t)
{
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    int ra = (int)((a >> 16) & 0xFFu), ga = (int)((a >> 8) & 0xFFu), ba = (int)(a & 0xFFu);
    int rb = (int)((b >> 16) & 0xFFu), gb = (int)((b >> 8) & 0xFFu), bb = (int)(b & 0xFFu);
    int r = ra + (int)((float)(rb - ra) * t + 0.5f);
    int g = ga + (int)((float)(gb - ga) * t + 0.5f);
    int bl = ba + (int)((float)(bb - ba) * t + 0.5f);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

/* Signed distance to an axis-aligned rounded box centered at (cx, cy). */
static float sdf_rbox(float x, float y, float cx, float cy, float hx, float hy, float r)
{
    float dx = fabsf(x - cx) - (hx - r);
    float dy = fabsf(y - cy) - (hy - r);
    float ox = dx > 0.0f ? dx : 0.0f;
    float oy = dy > 0.0f ? dy : 0.0f;
    float outside = sqrtf(ox * ox + oy * oy);
    float inside = dx > dy ? dx : dy;
    if (inside > 0.0f) inside = 0.0f;
    return outside + inside - r;
}

static void fill_rbox(uint32_t *buf, float x0, float y0, float x1, float y1,
                      float radius, uint32_t fill_rgb, uint32_t border_rgb, float border_w)
{
    float cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
    float hx = 0.5f * (x1 - x0), hy = 0.5f * (y1 - y0);
    int ix0 = (int)floorf(x0 - 2.0f), iy0 = (int)floorf(y0 - 2.0f);
    int ix1 = (int)ceilf(x1 + 2.0f),  iy1 = (int)ceilf(y1 + 2.0f);
    for (int y = iy0; y <= iy1; ++y) {
        for (int x = ix0; x <= ix1; ++x) {
            float d = sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, radius);
            if (d > 1.0f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov <= 0.0f) continue;
            float t = ((float)y - y0) / (y1 - y0 + 0.001f);
            float shade = 1.08f - 0.16f * t;
            uint32_t col = (d > -border_w) ? border_rgb : shade_rgb(fill_rgb, shade);
            put_px(buf, x, y, with_alpha(col, cov));
        }
    }
}

static void fill_circle(uint32_t *buf, float cx, float cy, float r,
                        uint32_t fill_rgb, uint32_t border_rgb, float border_w)
{
    int ix0 = (int)floorf(cx - r - 2.0f), iy0 = (int)floorf(cy - r - 2.0f);
    int ix1 = (int)ceilf(cx + r + 2.0f),  iy1 = (int)ceilf(cy + r + 2.0f);
    for (int y = iy0; y <= iy1; ++y) {
        for (int x = ix0; x <= ix1; ++x) {
            float dx = (float)x + 0.5f - cx;
            float dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy) - r;
            if (d > 1.0f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov <= 0.0f) continue;
            uint32_t col = (d > -border_w) ? border_rgb : fill_rgb;
            put_px(buf, x, y, with_alpha(col, cov));
        }
    }
}

/* Render a clean circular glowing highlight with smooth alpha (zero black border). */
static void render_glow_orb(uint32_t *out_argb, uint32_t w, uint32_t h,
                            float cx, float cy, float radius,
                            uint32_t core_rgb, uint32_t ring_rgb)
{
    memset(out_argb, 0, (size_t)w * h * sizeof(uint32_t));
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            float dx = (float)x + 0.5f - cx;
            float dy = (float)y + 0.5f - cy;
            float dist = sqrtf(dx * dx + dy * dy);
            float norm = dist / radius;
            if (norm >= 1.15f)
                continue;
            float alpha = 1.0f;
            if (norm > 0.72f) {
                alpha = (1.15f - norm) / (1.15f - 0.72f);
                if (alpha < 0.0f) alpha = 0.0f;
            }
            /* Bright hot center fading to saturated ring color */
            uint32_t col = lerp_rgb(core_rgb, ring_rgb, norm > 1.0f ? 1.0f : norm);
            put_px_dim(out_argb, w, h, (int)x, (int)y, with_alpha(col, alpha));
        }
    }
}

static void draw_stick(uint32_t *buf, float cx, float cy, float r)
{
    fill_circle(buf, cx, cy, r + 2.2f, 0x16191Eu, 0x0B0D10u, 1.2f);
    fill_circle(buf, cx, cy, r, 0x343942u, 0x20242Bu, 1.8f);
    fill_circle(buf, cx, cy, r * 0.62f, 0x282C34u, 0x454C58u, 1.0f);
    fill_circle(buf, cx - r * 0.25f, cy - r * 0.25f, r * 0.22f, 0x4E5664u, 0x4E5664u, 0.0f);
}

static void draw_button(uint32_t *buf, float cx, float cy, float r, uint32_t cap_rgb)
{
    fill_circle(buf, cx, cy, r + 1.0f, 0x14171Cu, 0x14171Cu, 0.0f);
    fill_circle(buf, cx, cy, r, cap_rgb, 0x232730u, 1.0f);
}

uint32_t rct1sw_joycon_candidate_bytes(uint32_t width, uint32_t height, uint32_t color_fmt)
{
    if (width == 256u && height == 256u && color_fmt == 0x0Eu)
        return 65536u;
    if (width == 16u && height == 16u && color_fmt == 0x0Cu)
        return 128u;
    if (width == 32u && height == 32u && color_fmt == 0x0Cu)
        return 512u;
    if (width == RCT1SW_KEYB_TEX0_WIDTH && height == RCT1SW_KEYB_TEX0_HEIGHT &&
        color_fmt == RCT1SW_KEYB_TEX0_COLOR)
        return RCT1SW_KEYB_TEX0_BYTES;
    return 0u;
}

/* ---- Clean-room Switch keyboard button icons (keybTextures.xpr tex[0]) ---- */

static float sdf_segment(float px, float py, float ax, float ay, float bx, float by)
{
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float denom = bax * bax + bay * bay;
    float h = denom > 1e-6f ? (pax * bax + pay * bay) / denom : 0.0f;
    if (h < 0.0f) h = 0.0f;
    if (h > 1.0f) h = 1.0f;
    float dx = pax - bax * h;
    float dy = pay - bay * h;
    return sqrtf(dx * dx + dy * dy);
}

static void draw_stroke_dim(uint32_t *buf, uint32_t w, uint32_t h,
                            float ax, float ay, float bx, float by,
                            float radius, uint32_t rgb)
{
    float minx = (ax < bx ? ax : bx) - radius - 2.0f;
    float maxx = (ax > bx ? ax : bx) + radius + 2.0f;
    float miny = (ay < by ? ay : by) - radius - 2.0f;
    float maxy = (ay > by ? ay : by) + radius + 2.0f;
    for (int y = (int)floorf(miny); y <= (int)ceilf(maxy); ++y) {
        for (int x = (int)floorf(minx); x <= (int)ceilf(maxx); ++x) {
            float d = sdf_segment((float)x + 0.5f, (float)y + 0.5f, ax, ay, bx, by) - radius;
            if (d > 1.0f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov > 0.0f)
                put_px_dim(buf, w, h, x, y, with_alpha(rgb, cov));
        }
    }
}

static void fill_circle_dim(uint32_t *buf, uint32_t w, uint32_t h,
                            float cx, float cy, float r,
                            uint32_t fill_rgb, uint32_t border_rgb, float border_w)
{
    int ix0 = (int)floorf(cx - r - 2.0f), iy0 = (int)floorf(cy - r - 2.0f);
    int ix1 = (int)ceilf(cx + r + 2.0f),  iy1 = (int)ceilf(cy + r + 2.0f);
    for (int y = iy0; y <= iy1; ++y) {
        for (int x = ix0; x <= ix1; ++x) {
            float dx = (float)x + 0.5f - cx;
            float dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy) - r;
            if (d > 1.0f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov <= 0.0f) continue;
            float shade = 1.06f - 0.14f * ((dy + r) / (2.0f * r + 0.001f));
            uint32_t col = (d > -border_w) ? border_rgb : shade_rgb(fill_rgb, shade);
            put_px_dim(buf, w, h, x, y, with_alpha(col, cov));
        }
    }
}

static void fill_rbox_dim(uint32_t *buf, uint32_t w, uint32_t h,
                          float x0, float y0, float x1, float y1,
                          float radius, uint32_t fill_rgb, uint32_t border_rgb, float border_w)
{
    float cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
    float hx = 0.5f * (x1 - x0), hy = 0.5f * (y1 - y0);
    int ix0 = (int)floorf(x0 - 2.0f), iy0 = (int)floorf(y0 - 2.0f);
    int ix1 = (int)ceilf(x1 + 2.0f),  iy1 = (int)ceilf(y1 + 2.0f);
    for (int y = iy0; y <= iy1; ++y) {
        for (int x = ix0; x <= ix1; ++x) {
            float d = sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, radius);
            if (d > 1.0f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov <= 0.0f) continue;
            float shade = 1.08f - 0.16f * (((float)y - y0) / (y1 - y0 + 0.001f));
            uint32_t col = (d > -border_w) ? border_rgb : shade_rgb(fill_rgb, shade);
            put_px_dim(buf, w, h, x, y, with_alpha(col, cov));
        }
    }
}

static void draw_switch_glyph(uint32_t *buf, uint32_t w, uint32_t h,
                              float cx, float cy, float s, char ch, uint32_t rgb)
{
    float r = s * 0.16f;
    if (r < 1.0f) r = 1.0f;
    switch (ch) {
    case 'A':
        draw_stroke_dim(buf, w, h, cx, cy - s, cx - s * 0.72f, cy + s, r, rgb);
        draw_stroke_dim(buf, w, h, cx, cy - s, cx + s * 0.72f, cy + s, r, rgb);
        draw_stroke_dim(buf, w, h, cx - s * 0.45f, cy + s * 0.25f, cx + s * 0.45f, cy + s * 0.25f, r, rgb);
        break;
    case 'B':
        draw_stroke_dim(buf, w, h, cx - s * 0.55f, cy - s, cx - s * 0.55f, cy + s, r, rgb);
        draw_stroke_dim(buf, w, h, cx - s * 0.55f, cy - s, cx + s * 0.28f, cy - s, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.28f, cy - s, cx + s * 0.52f, cy - s * 0.55f, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.52f, cy - s * 0.55f, cx + s * 0.25f, cy - s * 0.05f, r, rgb);
        draw_stroke_dim(buf, w, h, cx - s * 0.55f, cy - s * 0.05f, cx + s * 0.30f, cy - s * 0.05f, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.30f, cy - s * 0.05f, cx + s * 0.58f, cy + s * 0.48f, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.58f, cy + s * 0.48f, cx + s * 0.30f, cy + s, r, rgb);
        draw_stroke_dim(buf, w, h, cx - s * 0.55f, cy + s, cx + s * 0.30f, cy + s, r, rgb);
        break;
    case 'X':
        draw_stroke_dim(buf, w, h, cx - s * 0.65f, cy - s, cx + s * 0.65f, cy + s, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.65f, cy - s, cx - s * 0.65f, cy + s, r, rgb);
        break;
    case 'Y':
        draw_stroke_dim(buf, w, h, cx - s * 0.68f, cy - s, cx, cy + s * 0.05f, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.68f, cy - s, cx, cy + s * 0.05f, r, rgb);
        draw_stroke_dim(buf, w, h, cx, cy + s * 0.05f, cx, cy + s, r, rgb);
        break;
    case 'L':
        draw_stroke_dim(buf, w, h, cx - s * 0.45f, cy - s, cx - s * 0.45f, cy + s, r, rgb);
        draw_stroke_dim(buf, w, h, cx - s * 0.45f, cy + s, cx + s * 0.55f, cy + s, r, rgb);
        break;
    case 'R':
        draw_stroke_dim(buf, w, h, cx - s * 0.55f, cy - s, cx - s * 0.55f, cy + s, r, rgb);
        draw_stroke_dim(buf, w, h, cx - s * 0.55f, cy - s, cx + s * 0.30f, cy - s, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.30f, cy - s, cx + s * 0.55f, cy - s * 0.50f, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.55f, cy - s * 0.50f, cx + s * 0.30f, cy + s * 0.02f, r, rgb);
        draw_stroke_dim(buf, w, h, cx - s * 0.55f, cy + s * 0.02f, cx + s * 0.30f, cy + s * 0.02f, r, rgb);
        draw_stroke_dim(buf, w, h, cx + s * 0.05f, cy + s * 0.02f, cx + s * 0.58f, cy + s, r, rgb);
        break;
    default:
        break;
    }
}

static void erase_keyb_rect(uint32_t *buf, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint32_t bg)
{
    for (uint32_t y = y0; y <= y1 && y < RCT1SW_KEYB_TEX0_HEIGHT; ++y) {
        uint32_t *row = buf + (size_t)y * RCT1SW_KEYB_TEX0_WIDTH;
        for (uint32_t x = x0; x <= x1 && x < RCT1SW_KEYB_TEX0_WIDTH; ++x)
            row[x] = bg;
    }
}

void rct1sw_joycon_patch_keyboard_icons(uint32_t *out_argb)
{
    if (!out_argb)
        return;

    const uint32_t w = RCT1SW_KEYB_TEX0_WIDTH;
    const uint32_t h = RCT1SW_KEYB_TEX0_HEIGHT;
    /* Sample the exact uniform dark overlay background from an empty region. */
    uint32_t bg = out_argb[(size_t)360u * w + 250u];
    if (bg == 0u)
        bg = 0xC3000000u;

    /* Erase the 6 original Xbox ovals (B, A, X, Y, White, Black) */
    erase_keyb_rect(out_argb,  89u, 336u, 119u, 375u, bg); /* B (Cancel) */
    erase_keyb_rect(out_argb, 409u, 336u, 439u, 375u, bg); /* A (Select) */
    erase_keyb_rect(out_argb,  68u, 378u,  98u, 417u, bg); /* X (Caps) */
    erase_keyb_rect(out_argb, 191u, 378u, 221u, 417u, bg); /* Y (Symbols) */
    erase_keyb_rect(out_argb, 314u, 384u, 339u, 412u, bg); /* White (Space -> R) */
    erase_keyb_rect(out_argb, 453u, 384u, 478u, 412u, bg); /* Black (Backspace -> L) */

    /* Nintendo Switch charcoal circular face buttons (B, A, X, Y) */
    const uint32_t face_fill = 0x2A2E36u;
    const uint32_t face_rim  = 0xB8C0CCu;
    const uint32_t glyph_col = 0xF8FAFCu;

    fill_circle_dim(out_argb, w, h, 104.0f, 355.5f, 13.5f, face_fill, face_rim, 1.8f);
    draw_switch_glyph(out_argb, w, h, 104.0f, 355.5f, 6.2f, 'B', glyph_col);

    fill_circle_dim(out_argb, w, h, 424.0f, 355.5f, 13.5f, face_fill, face_rim, 1.8f);
    draw_switch_glyph(out_argb, w, h, 424.0f, 355.5f, 6.2f, 'A', glyph_col);

    fill_circle_dim(out_argb, w, h,  83.0f, 397.5f, 13.5f, face_fill, face_rim, 1.8f);
    draw_switch_glyph(out_argb, w, h,  83.0f, 397.5f, 6.2f, 'X', glyph_col);

    fill_circle_dim(out_argb, w, h, 206.0f, 397.5f, 13.5f, face_fill, face_rim, 1.8f);
    draw_switch_glyph(out_argb, w, h, 206.0f, 397.5f, 6.2f, 'Y', glyph_col);

    /* Nintendo Switch shoulder bumper pills: R (Space / White) and L (Backspace / Black) */
    fill_rbox_dim(out_argb, w, h, 311.0f, 386.0f, 342.0f, 410.0f, 7.0f, 0x343A44u, 0xC8D0DCu, 1.6f);
    draw_switch_glyph(out_argb, w, h, 326.5f, 398.0f, 5.4f, 'R', glyph_col);

    fill_rbox_dim(out_argb, w, h, 450.0f, 386.0f, 481.0f, 410.0f, 7.0f, 0x343A44u, 0xC8D0DCu, 1.6f);
    draw_switch_glyph(out_argb, w, h, 465.5f, 398.0f, 5.4f, 'L', glyph_col);
}

int rct1sw_joycon_matches_tutorial_tex(uint32_t width, uint32_t height,
                                       uint32_t color_fmt,
                                       const uint8_t *raw_guest_bytes)
{
    if (!raw_guest_bytes)
        return 0;
    if (width != RCT1SW_TUT_CTRL_WIDTH || height != RCT1SW_TUT_CTRL_HEIGHT ||
        color_fmt != RCT1SW_TUT_CTRL_COLOR)
        return 0;
    return rct1sw_fnv1a64(raw_guest_bytes, RCT1SW_TUT_CTRL_BYTES) == RCT1SW_TUT_CTRL_FNV1A64;
}

void rct1sw_joycon_render_preview(uint32_t *out_argb)
{
    if (!out_argb)
        return;

    memset(out_argb, 0, (size_t)RCT1SW_TUT_CTRL_WIDTH * RCT1SW_TUT_CTRL_HEIGHT * sizeof(uint32_t));

    /* Sleek, real-proportioned Nintendo Switch Joy-Con Grip strictly inside
     * tutTextures.xpr tex[0]'s bounding box x=[8, 192), y=[24, 168):
     *   - Left Joy-Con (Neon Blue):  x=[23, 77),  center x=50 (Stick & D-Pad vertically aligned!)
     *   - Center Comfort Grip:       x=[77, 123), matte charcoal bridge with P1-P4 LEDs
     *   - Right Joy-Con (Neon Red):  x=[123, 177), center x=150 (A/B/X/Y & R-Stick vertically aligned!) */

    /* Soft drop shadow under lower edge */
    fill_rbox(out_argb, 22.0f, 36.0f, 178.0f, 156.0f, 16.0f, 0x0A0C10u, 0x0A0C10u, 0.0f);

    /* L / ZL and R / ZR shoulder triggers along top */
    fill_rbox(out_argb, 32.0f, 27.0f, 66.0f, 39.0f, 5.0f, 0x262A32u, 0x121418u, 1.5f);
    fill_rbox(out_argb, 134.0f, 27.0f, 168.0f, 39.0f, 5.0f, 0x262A32u, 0x121418u, 1.5f);

    /* Ergonomic charcoal Joy-Con Comfort Grip outer handles */
    fill_rbox(out_argb, 13.0f, 76.0f, 36.0f, 158.0f, 12.0f, 0x282C34u, 0x14171Cu, 2.0f);
    fill_rbox(out_argb, 164.0f, 76.0f, 187.0f, 158.0f, 12.0f, 0x282C34u, 0x14171Cu, 2.0f);

    /* Center Comfort Grip bridge (x=[75, 125)) */
    fill_rbox(out_argb, 75.0f, 38.0f, 125.0f, 148.0f, 6.0f, 0x2B3038u, 0x16191Fu, 2.0f);
    fill_rbox(out_argb, 83.0f, 46.0f, 117.0f, 140.0f, 4.0f, 0x22262Eu, 0x353B45u, 1.0f);
    /* Left/right vertical rail LED indicators (like real Joy-Con Grip) */
    fill_circle(out_argb, 87.0f, 74.0f, 2.1f, 0x34E868u, 0x165428u, 0.7f); /* P1 lit */
    fill_circle(out_argb, 87.0f, 83.0f, 1.8f, 0x171A1Fu, 0x343A44u, 0.6f);
    fill_circle(out_argb, 87.0f, 92.0f, 1.8f, 0x171A1Fu, 0x343A44u, 0.6f);
    fill_circle(out_argb, 87.0f, 101.0f, 1.8f, 0x171A1Fu, 0x343A44u, 0.6f);
    fill_circle(out_argb, 113.0f, 74.0f, 2.1f, 0x34E868u, 0x165428u, 0.7f); /* P1 lit */
    fill_circle(out_argb, 113.0f, 83.0f, 1.8f, 0x171A1Fu, 0x343A44u, 0.6f);
    fill_circle(out_argb, 113.0f, 92.0f, 1.8f, 0x171A1Fu, 0x343A44u, 0.6f);
    fill_circle(out_argb, 113.0f, 101.0f, 1.8f, 0x171A1Fu, 0x343A44u, 0.6f);

    /* Left Joy-Con (Neon Blue #0AB9E6, x=[23, 77), center x=50) */
    fill_rbox(out_argb, 23.0f, 35.0f, 77.0f, 152.0f, 15.0f, 0x0AB9E6u, 0x066B87u, 2.0f);
    fill_rbox(out_argb, 72.0f, 37.0f, 77.0f, 150.0f, 2.0f, 0x1C1F25u, 0x121418u, 1.0f);

    /* Right Joy-Con (Neon Red #FF3C28, x=[123, 177), center x=150) */
    fill_rbox(out_argb, 123.0f, 35.0f, 177.0f, 152.0f, 15.0f, 0xFF3C28u, 0x991E12u, 2.0f);
    fill_rbox(out_argb, 123.0f, 37.0f, 128.0f, 150.0f, 2.0f, 0x1C1F25u, 0x121418u, 1.0f);

    /* Left Joy-Con controls — Stick & D-Pad strictly aligned on x = 50:
     *   '-' button (top inner)
     *   Left analog stick at (50, 65)
     *   4 directional buttons centered at (50, 102)
     *   Capture square button (bottom inner) */
    fill_rbox(out_argb, 61.0f, 45.0f, 69.0f, 49.0f, 1.2f, 0x20242Bu, 0x0E1014u, 0.8f);
    draw_stick(out_argb, 50.0f, 65.0f, 10.5f);
    draw_button(out_argb, 50.0f,  93.0f, 4.2f, 0x2E333Cu); /* Up */
    draw_button(out_argb, 50.0f, 111.0f, 4.2f, 0x2E333Cu); /* Down */
    draw_button(out_argb, 41.0f, 102.0f, 4.2f, 0x2E333Cu); /* Left */
    draw_button(out_argb, 59.0f, 102.0f, 4.2f, 0x2E333Cu); /* Right */
    fill_rbox(out_argb, 58.0f, 129.0f, 66.0f, 137.0f, 1.5f, 0x242830u, 0x101216u, 0.8f);

    /* Right Joy-Con controls — Diamond & R-Stick strictly aligned on x = 150:
     *   '+' button (top inner)
     *   Switch face button diamond centered at (150, 65):
     *     Top (X): (150, 51), Left (Y): (136, 65), Right (A): (163, 65), Bottom (B): (150, 79)
     *   Right analog stick at (150, 110)
     *   Home circular button (bottom inner) */
    fill_rbox(out_argb, 130.0f, 45.0f, 138.0f, 49.0f, 1.0f, 0x20242Bu, 0x0E1014u, 0.6f);
    fill_rbox(out_argb, 132.0f, 43.0f, 136.0f, 51.0f, 1.0f, 0x20242Bu, 0x0E1014u, 0.6f);
    draw_button(out_argb, 150.0f, 51.0f, 5.0f, 0x2E333Cu); /* Switch X (Top) */
    draw_button(out_argb, 136.0f, 65.0f, 5.0f, 0x2E333Cu); /* Switch Y (Left) */
    draw_button(out_argb, 163.0f, 65.0f, 5.0f, 0x2E333Cu); /* Switch A (Right) */
    draw_button(out_argb, 150.0f, 79.0f, 5.0f, 0x2E333Cu); /* Switch B (Bottom) */
    draw_switch_glyph(out_argb, 256u, 256u, 150.0f, 51.0f, 2.3f, 'X', 0xD8DEE8u);
    draw_switch_glyph(out_argb, 256u, 256u, 136.0f, 65.0f, 2.3f, 'Y', 0xD8DEE8u);
    draw_switch_glyph(out_argb, 256u, 256u, 163.0f, 65.0f, 2.3f, 'A', 0xD8DEE8u);
    draw_switch_glyph(out_argb, 256u, 256u, 150.0f, 79.0f, 2.3f, 'B', 0xD8DEE8u);
    draw_stick(out_argb, 150.0f, 110.0f, 10.5f);
    fill_circle(out_argb, 135.0f, 133.0f, 4.2f, 0x282C34u, 0x7A8290u, 1.2f);
}

int rct1sw_joycon_maybe_replace_tex(uint32_t width, uint32_t height,
                                    uint32_t color_fmt,
                                    const uint8_t *raw_guest_bytes,
                                    uint32_t *out_argb,
                                    float *out_dx, float *out_dy)
{
    if (out_dx) *out_dx = 0.0f;
    if (out_dy) *out_dy = 0.0f;
    if (!rct1sw_enhancements_get()->joycon_preview || !raw_guest_bytes || !out_argb)
        return 0;

    uint32_t nbytes = rct1sw_joycon_candidate_bytes(width, height, color_fmt);
    if (!nbytes)
        return 0;

    uint64_t h = rct1sw_fnv1a64(raw_guest_bytes, nbytes);

    /* In-game virtual keyboard base texture (keybTextures.xpr tex[0], 1024x512 SZ_A8R8G8B8):
     * replace the 6 Xbox button ovals (B, A, X, Y, White, Black) with Switch icons (B, A, X, Y, R, L). */
    if (width == RCT1SW_KEYB_TEX0_WIDTH && height == RCT1SW_KEYB_TEX0_HEIGHT &&
        color_fmt == RCT1SW_KEYB_TEX0_COLOR && h == RCT1SW_KEYB_TEX0_FNV1A64) {
        rct1sw_joycon_patch_keyboard_icons(out_argb);
        static int keyb_logged = 0;
        if (!keyb_logged) {
            printf("[ENH] joycon_preview: patched virtual keyboard button icons (1024x512) with Switch B/A/X/Y/R/L icons\n");
            keyb_logged = 1;
        }
        return 1;
    }

    /* Base controller preview (tex[0], 256x256 DXT3) */
    if (width == 256u && height == 256u && h == RCT1SW_TUT_CTRL_FNV1A64) {
        rct1sw_joycon_render_preview(out_argb);
        static int logged = 0;
        if (!logged) {
            printf("[ENH] joycon_preview: replaced tutorial controller texture (256x256 DXT3) with clean-room Joy-Con artwork\n");
            logged = 1;
        }
        return 1;
    }

    /* 16x16 DXT1 face/shoulder button highlights -> clean alpha-blended glows
     * shifted to physical Nintendo Switch Joy-Con button positions (matching
     * SDL2 label-based mapping where Switch A=Confirm, B=Cancel, X=X, Y=Y,
     * R=White, L=Black):
     *   A (Xbox bottom -> Switch right): (+13, -14)
     *   B (Xbox right  -> Switch bottom): (-13, +14)
     *   X (Xbox left   -> Switch top):    (+14, -14)
     *   Y (Xbox top    -> Switch left):   (-14, +14)
     *   White (R shoulder, right):        (  0, -69)
     *   Black (L shoulder, left):         (-116, -57) */
    if (width == 16u && height == 16u) {
        uint32_t core = 0u, ring = 0u;
        float dx = 0.0f, dy = 0.0f;
        int is_shoulder = 0;
        if (h == TUT_TEX1_A_FNV)          { core = 0xE8FFE8u; ring = 0x24E048u; dx =   13.0f; dy = -14.0f; }
        else if (h == TUT_TEX2_B_FNV)     { core = 0xFFE8E8u; ring = 0xFF2828u; dx =  -13.0f; dy =  14.0f; }
        else if (h == TUT_TEX3_X_FNV)     { core = 0xE8F6FFu; ring = 0x2898FFu; dx =   14.0f; dy = -14.0f; }
        else if (h == TUT_TEX4_Y_FNV)     { core = 0xFFFFE0u; ring = 0xFFD018u; dx =  -14.0f; dy =  14.0f; }
        else if (h == TUT_TEX5_WHITE_FNV) { core = 0xFFFFFFu; ring = 0xFF8868u; dx =    0.0f; dy = -69.0f; is_shoulder = 1; }
        else if (h == TUT_TEX6_BLACK_FNV) { core = 0xFFFFFFu; ring = 0x68E4FFu; dx = -116.0f; dy = -57.0f; is_shoulder = 1; }
        else return 0;

        if (is_shoulder) {
            /* Clean horizontal capsule glow for L / R shoulder buttons */
            memset(out_argb, 0, 16u * 16u * sizeof(uint32_t));
            for (uint32_t y = 0; y < 16u; ++y) {
                for (uint32_t x = 0; x < 16u; ++x) {
                    float d = sdf_rbox((float)x + 0.5f, (float)y + 0.5f, 8.0f, 8.0f, 7.0f, 3.6f, 3.2f);
                    if (d > 1.5f) continue;
                    float a = (d <= 0.0f) ? 1.0f : (1.5f - d) / 1.5f;
                    float t = d < -1.5f ? 0.0f : (d + 1.5f) / 3.0f;
                    if (t > 1.0f) t = 1.0f;
                    put_px_dim(out_argb, 16u, 16u, (int)x, (int)y, with_alpha(lerp_rgb(core, ring, t), a));
                }
            }
        } else {
            render_glow_orb(out_argb, 16u, 16u, 8.0f, 8.0f, 6.2f, core, ring);
        }
        if (out_dx) *out_dx = dx;
        if (out_dy) *out_dy = dy;
        return 1;
    }

    /* 32x32 DXT1 D-Pad directional highlights -> clean alpha-blended glow shifted
     * onto the vertically-aligned Left Joy-Con D-Pad at (50, 102). */
    if (width == 32u && height == 32u) {
        float cx = 16.0f, cy = 16.0f;
        if (h == TUT_TEX9_DPAD_L_FNV)       { cx =  7.0f; cy = 16.0f; }
        else if (h == TUT_TEX10_DPAD_R_FNV) { cx = 25.0f; cy = 16.0f; }
        else if (h == TUT_TEX11_DPAD_U_FNV) { cx = 16.0f; cy =  7.0f; }
        else if (h == TUT_TEX12_DPAD_D_FNV) { cx = 16.0f; cy = 25.0f; }
        else return 0;

        render_glow_orb(out_argb, 32u, 32u, cx, cy, 5.8f, 0xFFFFFFu, 0x50E8FFu);
        if (out_dx) *out_dx = DPAD_SHIFT_DX;
        if (out_dy) *out_dy = DPAD_SHIFT_DY;
        return 1;
    }

    return 0;
}
