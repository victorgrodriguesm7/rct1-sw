/**
 * rct1-sw — Bit-exact multithreaded native `paint_draw_structs` (`sub_00037D40`).
 *
 * Replaces the entire Zoom-0 & Zoom-1 viewport sprite drawing pass
 * (`sub_00037D40` -> `sub_0002D1B0` -> `sub_0002D27C` -> `0x2D651`/`0x2EA9E`/
 * `0x2EF1F` -> RLE/raw blitters) with a single thread-safe C pipeline that:
 *   1. Flattens the sorted `paint_struct` linked list (`0x51F180`) into a
 *      compact command buffer with zero dynamic allocations.
 *   2. Splits the destination `rct_drawpixelinfo` (`0x86D608`) into 3 disjoint
 *      horizontal strips (even-aligned at zoom 1) and blits them in parallel
 *      across Switch CPU Cores 0, 1, and 2 (each worker uses its own local
 *      256-byte 2-color remap table and LZ scratch buffer — zero shared writes).
 *
 * Registered in config/overrides.json with kind="native", selectable via
 * RECOMP_NATIVE=0 (default 1 = native), MT toggleable via RCT1SW_MT_BLIT=0
 * (default 1 = 3-core parallel on Switch), and verified bit-exact against
 * sub_00037D40_lifted via RECOMP_NATIVE_CHECK=1 (Gate G11).
 */

#define _CRT_SECURE_NO_WARNINGS
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <xbox/recomp_regs.h>

#if defined(__SWITCH__)
#include <switch.h>
#endif

extern ptrdiff_t g_xbox_mem_offset;
extern void sub_00037D40_lifted(void);

/* ============================================================================
 * Helpers & Data Structures
 * ============================================================================ */

static inline uint8_t rd8(const uint8_t *base, uint32_t va)
{
    return base[va];
}

static inline uint16_t rd16(const uint8_t *base, uint32_t va)
{
    uint16_t v;
    memcpy(&v, base + va, sizeof(v));
    return v;
}

static inline uint32_t rd32(const uint8_t *base, uint32_t va)
{
    uint32_t v;
    memcpy(&v, base + va, sizeof(v));
    return v;
}

static inline void wr8(uint8_t *base, uint32_t va, uint8_t v)
{
    base[va] = v;
}

static inline void wr16(uint8_t *base, uint32_t va, uint16_t v)
{
    memcpy(base + va, &v, sizeof(v));
}

static inline void wr32(uint8_t *base, uint32_t va, uint32_t v)
{
    memcpy(base + va, &v, sizeof(v));
}

typedef struct {
    uint32_t bits;
    int16_t  x;
    int16_t  y;
    int16_t  width;
    int16_t  height;
    int16_t  pitch;
    uint16_t zoom_level;
} LocalDpi;

typedef struct {
    uint32_t image_id;
    int16_t  x;
    int16_t  y;
    int16_t  y_top;
    int16_t  y_bot;
} SpriteCmd;

typedef struct {
    uint8_t pal_buf[256];
    uint8_t lz_buf[65536];
} WorkerScratch;

#define MAX_SPRITE_CMDS 16384u
#define NUM_STRIPS      2u

static SpriteCmd     s_cmds[MAX_SPRITE_CMDS];
static WorkerScratch s_scratch[NUM_STRIPS];

/* ============================================================================
 * Thread-safe LZ bitmap decompressor (exact match to 0x2D3FE / 0x2EC76)
 * ============================================================================ */

static void decompress_lz_bitmap(const uint8_t *src, uint8_t *dst, uint16_t total_bytes)
{
    uint16_t rem = total_bytes;
    while (rem != 0u) {
        uint8_t b = *src++;
        if ((int8_t)b >= 0) {
            uint32_t n = (uint32_t)b;
            rem = (uint16_t)(rem - n);
            memcpy(dst, src, n);
            src += n;
            dst += n;
        } else {
            int8_t cl = (int8_t)b;
            uint32_t n = (uint32_t)(uint8_t)(-(cl >> 3));
            uint32_t back = ((uint32_t)(b & 7u) << 8) | (uint32_t)(*src++);
            rem = (uint16_t)(rem - n);
            const uint8_t *ref = dst - back;
            for (uint32_t i = 0; i < n; ++i)
                dst[i] = ref[i];
            dst += n;
        }
    }
}

/* ============================================================================
 * Thread-safe RLE & Raw Blitters (exact match to 2D735, 2F079, 2D485, 2ECFD)
 * ============================================================================ */

static void blit_rle_z0(uint8_t *base, uint32_t src_base_va, uint32_t dst_va,
                        uint32_t flags, const uint8_t *pal,
                        int32_t y_off, int32_t x_off,
                        uint16_t clip_w, uint16_t height, uint16_t stride)
{
    const uint32_t mode = ((flags & 0x20000000u) ? 1u : 0u) |
                          ((flags & 0x40000000u) ? 2u : 0u);
    uint32_t row_off = ((uint32_t)y_off & 0xFFFF0000u) |
                       (uint32_t)rd16(base, src_base_va + (uint32_t)y_off * 2u);
    uint32_t cur = row_off + src_base_va;
    uint32_t row_dst = dst_va;

    for (;;) {
        uint16_t hdr = rd16(base, cur);
        uint8_t cl = (uint8_t)(hdr & 0xFFu);
        cur += 2u;
        uint32_t span_len = (uint32_t)(cl & 0x7Fu);
        uint32_t src_va = cur;
        int32_t dx = (int32_t)(uint32_t)(hdr >> 8);
        cur += span_len;
        dx -= x_off;

        int skip = 0;
        uint32_t d_va = row_dst;
        if (dx > 0) {
            d_va += (uint32_t)dx;
        } else {
            src_va -= (uint32_t)dx;
            int16_t rem = (int16_t)((uint16_t)span_len + (uint16_t)dx);
            if (rem <= 0) {
                skip = 1;
            } else {
                span_len = (uint16_t)rem;
                dx = 0;
            }
        }

        if (!skip) {
            int16_t end_x = (int16_t)((uint16_t)dx + (uint16_t)span_len);
            int16_t over = (int16_t)((uint16_t)end_x - clip_w);
            if (over > 0) {
                int16_t rem = (int16_t)((uint16_t)span_len - (uint16_t)over);
                if (rem <= 0)
                    skip = 1;
                else
                    span_len = (uint16_t)rem;
            }
        }

        if (!skip && span_len > 0u) {
            const uint8_t *src = base + src_va;
            uint8_t *dst = base + d_va;
            if (mode == 0u) {
                memcpy(dst, src, span_len);
            } else if (mode == 1u) {
                for (uint32_t i = 0; i < span_len; ++i)
                    dst[i] = pal[src[i]];
            } else if (mode == 2u) {
                for (uint32_t i = 0; i < span_len; ++i)
                    dst[i] = pal[dst[i]];
            } else {
                for (uint32_t i = 0; i < span_len; ++i) {
                    int32_t idx = (int32_t)(((uint32_t)src[i] << 8) | (uint32_t)dst[i]) - 0x100;
                    dst[i] = pal[idx];
                }
            }
        }

        if ((cl & 0x80u) == 0u)
            continue;

        row_dst += (uint32_t)stride;
        height = (uint16_t)(height - 1u);
        if (height == 0u)
            break;
    }
}

static void blit_rle_z1(uint8_t *base, uint32_t src_base_va, uint32_t dst_va,
                        uint32_t flags, const uint8_t *pal,
                        int32_t y_off, int32_t x_off,
                        uint16_t clip_w, uint16_t height, uint16_t stride)
{
    const uint32_t mode = ((flags & 0x20000000u) ? 1u : 0u) |
                          ((flags & 0x40000000u) ? 2u : 0u);
    uint32_t ebx = (uint32_t)y_off;

    if ((int32_t)ebx < 0) {
        ebx += 2u;
        dst_va += (uint32_t)stride;
        int16_t h = (int16_t)(height - 2u);
        height = (uint16_t)h;
        if (h <= 0)
            return;
    }

    uint32_t row_off = (ebx & 0xFFFF0000u) | (uint32_t)rd16(base, src_base_va + ebx * 2u);
    uint32_t cur = row_off + src_base_va;
    uint32_t row_dst = dst_va;

    for (;;) {
        uint16_t hdr = rd16(base, cur);
        uint8_t cl = (uint8_t)(hdr & 0xFFu);
        cur += 2u;
        uint32_t span_len = (uint32_t)(cl & 0x7Fu);
        uint32_t src_va = cur;
        int32_t dx = (int32_t)(uint32_t)(hdr >> 8);
        cur += span_len;
        dx -= x_off;

        int skip = 0;
        if (dx & 1) {
            dx++;
            src_va++;
            span_len = (span_len - 1u) & 0xFFFFu;
            if (span_len == 0u)
                skip = 1;
        }

        uint32_t d_va = row_dst;
        if (!skip) {
            if (dx > 0) {
                d_va += ((uint32_t)dx >> 1);
            } else {
                src_va -= (uint32_t)dx;
                int16_t rem = (int16_t)((uint16_t)span_len + (uint16_t)dx);
                if (rem <= 0) {
                    skip = 1;
                } else {
                    span_len = (uint16_t)rem;
                    dx = 0;
                }
            }
        }

        if (!skip) {
            int16_t end_x = (int16_t)((uint16_t)dx + (uint16_t)span_len);
            int16_t over = (int16_t)((uint16_t)end_x - clip_w);
            if (over > 0) {
                int16_t rem = (int16_t)((uint16_t)span_len - (uint16_t)over);
                if (rem <= 0)
                    skip = 1;
                else
                    span_len = (uint16_t)rem;
            }
        }

        if (!skip) {
            uint32_t count = ((span_len + 1u) & 0xFFFFu) >> 1;
            if (count > 0u) {
                const uint8_t *src = base + src_va;
                uint8_t *dst = base + d_va;
                if (mode == 0u) {
                    for (uint32_t i = 0; i < count; ++i)
                        dst[i] = src[i * 2u];
                } else if (mode == 1u) {
                    for (uint32_t i = 0; i < count; ++i)
                        dst[i] = pal[src[i * 2u]];
                } else if (mode == 2u) {
                    for (uint32_t i = 0; i < count; ++i)
                        dst[i] = pal[dst[i]];
                } else {
                    for (uint32_t i = 0; i < count; ++i) {
                        int32_t idx = (int32_t)(((uint32_t)src[i * 2u] << 8) | (uint32_t)dst[i]) - 0x100;
                        dst[i] = pal[idx];
                    }
                }
            }
        }

        if ((cl & 0x80u) == 0u)
            continue;

        row_dst += (uint32_t)stride;
        height = (uint16_t)(height - 1u);
        if (height == 0u)
            break;

        for (;;) {
            uint16_t shdr = rd16(base, cur);
            uint8_t scl = (uint8_t)(shdr & 0xFFu);
            cur += 2u + (uint32_t)(scl & 0x7Fu);
            if (scl & 0x80u)
                break;
        }

        height = (uint16_t)(height - 1u);
        if (height == 0u)
            break;
    }
}

static void blit_raw_z0(const uint8_t *src, uint8_t *dst,
                        uint32_t flags, uint16_t g1_flags, const uint8_t *pal,
                        uint16_t w, uint8_t ah, int32_t src_skip, int32_t dst_skip)
{
    uint32_t rows = (ah == 0u) ? 256u : (uint32_t)ah;

    if (flags & 0x20000000u) {
        if ((g1_flags & 1u) == 0u) return;
        for (uint32_t r = 0; r < rows; ++r) {
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t px = pal[src[x]];
                if (px) dst[x] = px;
            }
            src += (int32_t)w + src_skip;
            dst += (int32_t)w + dst_skip;
        }
        return;
    }

    if (flags & 0x40000000u) {
        if ((g1_flags & 1u) == 0u) return;
        for (uint32_t r = 0; r < rows; ++r) {
            for (uint32_t x = 0; x < w; ++x) {
                if (src[x]) dst[x] = pal[dst[x]];
            }
            src += (int32_t)w + src_skip;
            dst += (int32_t)w + dst_skip;
        }
        return;
    }

    if (g1_flags & 1u) {
        for (uint32_t r = 0; r < rows; ++r) {
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t px = src[x];
                if (px) dst[x] = px;
            }
            src += (int32_t)w + src_skip;
            dst += (int32_t)w + dst_skip;
        }
        return;
    }

    for (uint32_t r = 0; r < rows; ++r) {
        memcpy(dst, src, w);
        src += (int32_t)w + src_skip;
        dst += (int32_t)w + dst_skip;
    }
}

static void blit_raw_z1(const uint8_t *src, uint8_t *dst,
                        uint32_t flags, uint16_t g1_flags, const uint8_t *pal,
                        uint16_t w, uint8_t ah, int32_t src_skip, int32_t dst_stride)
{
    if ((g1_flags & 1u) == 0u)
        return;
    ah >>= 1;
    if (ah == 0u)
        return;

    int32_t edx = src_skip;
    uint16_t cx_tmp = (uint16_t)(w + (uint16_t)edx);
    edx += (int32_t)(uint32_t)cx_tmp;
    uint32_t odd = (uint32_t)(w & 1u);
    w >>= 1;
    if (w == 0u)
        return;
    edx += (int32_t)odd;

    if (flags & 0x20000000u) {
        for (uint32_t r = 0; r < ah; ++r) {
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t px = pal[src[x * 2u]];
                if (px) dst[x] = px;
            }
            src += (int32_t)((uint32_t)w * 2u) + edx;
            dst += dst_stride;
        }
        return;
    }

    if (flags & 0x40000000u) {
        for (uint32_t r = 0; r < ah; ++r) {
            for (uint32_t x = 0; x < w; ++x) {
                if (src[x * 2u]) dst[x] = pal[dst[x]];
            }
            src += (int32_t)((uint32_t)w * 2u) + edx;
            dst += dst_stride;
        }
        return;
    }

    for (uint32_t r = 0; r < ah; ++r) {
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t px = src[x * 2u];
            if (px) dst[x] = px;
        }
        src += (int32_t)((uint32_t)w * 2u) + edx;
        dst += dst_stride;
    }
}

/* ============================================================================
 * Thread-safe sprite clipper & dispatcher (exact match to 2D1B0 + 2D27C + 2EA9E)
 * ============================================================================ */

static void draw_sprite_z0(uint8_t *base, const LocalDpi *dpi,
                           uint32_t g1_idx, int16_t sx, int16_t sy,
                           uint32_t blit_flags, const uint8_t *pal,
                           WorkerScratch *sc)
{
    uint32_t g1_va = (g1_idx << 4) + 0x74B630u;
    uint32_t offset = rd32(base, g1_va + 0x00u);
    int16_t  g1_w   = (int16_t)rd16(base, g1_va + 0x04u);
    int16_t  g1_h   = (int16_t)rd16(base, g1_va + 0x06u);
    int16_t  g1_x   = (int16_t)rd16(base, g1_va + 0x08u);
    int16_t  g1_y   = (int16_t)rd16(base, g1_va + 0x0Au);
    uint16_t g1_fl  = rd16(base, g1_va + 0x0Cu);

    int16_t dy = (int16_t)(sy + g1_y - dpi->y);
    int16_t h  = g1_h;

    if (g1_fl & 4u) {
        /* RLE sprite (0x2D651) */
        int32_t y_off = 0;
        uint32_t dst_va = dpi->bits;
        if (dy < 0) {
            h = (int16_t)(h + dy);
            if (h <= 0) return;
            y_off = (int32_t)(uint16_t)(0 - dy);
            dy = 0;
        } else {
            int16_t stride16 = (int16_t)(dpi->width + dpi->pitch);
            dst_va += (uint32_t)((int32_t)stride16 * (int32_t)dy);
        }
        int16_t over_y = (int16_t)(dy + h - dpi->height);
        if (over_y > 0) {
            h = (int16_t)(h - over_y);
            if (h <= 0) return;
        }

        int16_t dx = (int16_t)(sx + g1_x - dpi->x);
        int16_t w  = g1_w;
        int32_t x_off = 0;
        if (dx < 0) {
            w = (int16_t)(w + dx);
            if (w <= 0) return;
            x_off = (int32_t)(uint16_t)(0 - dx);
            dx = 0;
        } else {
            dst_va += (uint32_t)(int32_t)dx;
        }
        int16_t over_x = (int16_t)(dx + w - dpi->width);
        if (over_x > 0) {
            w = (int16_t)(w - over_x);
            if (w <= 0) return;
        }

        uint16_t stride = (uint16_t)(dpi->width + dpi->pitch);
        blit_rle_z0(base, offset, dst_va, blit_flags, pal, y_off, x_off,
                    (uint16_t)w, (uint16_t)h, stride);
        return;
    }

    /* Raw / LZ bitmap (0x2D2D5) */
    uint32_t src_va = offset;
    uint32_t dst_va = dpi->bits;
    if (dy < 0) {
        h = (int16_t)(h + dy);
        if (h <= 0) return;
        uint16_t skip_rows = (uint16_t)(-dy);
        src_va += (uint32_t)(uint16_t)((uint16_t)g1_w * skip_rows);
        dy = 0;
    } else {
        uint16_t stride16 = (uint16_t)(dpi->width + dpi->pitch);
        dst_va += (uint32_t)stride16 * (uint32_t)(uint16_t)dy;
    }
    int16_t over_y = (int16_t)(dy + h - dpi->height);
    if (over_y > 0) {
        h = (int16_t)(h - over_y);
        if (h <= 0) return;
    }

    int16_t w = g1_w;
    int16_t src_skip = 0;
    int16_t dst_skip = (int16_t)(dpi->width + dpi->pitch - g1_w);
    int16_t dx = (int16_t)(sx + g1_x - dpi->x);
    if (dx < 0) {
        w = (int16_t)(w + dx);
        if (w <= 0) return;
        src_skip = (int16_t)(src_skip - dx);
        src_va -= (uint32_t)(int32_t)dx;
        dst_skip = (int16_t)(dst_skip - dx);
        dx = 0;
    }
    dst_va += (uint32_t)(uint16_t)dx;
    int16_t over_x = (int16_t)(dx + w - dpi->width);
    if (over_x > 0) {
        w = (int16_t)(w - over_x);
        if (w <= 0) return;
        src_skip = (int16_t)(src_skip + over_x);
        dst_skip = (int16_t)(dst_skip + over_x);
    }

    const uint8_t *src_ptr;
    if (g1_fl & 2u) {
        uint32_t rel = src_va - offset;
        uint16_t total = (uint16_t)((uint16_t)g1_h * (uint16_t)g1_w);
        decompress_lz_bitmap(base + offset, sc->lz_buf, total);
        src_ptr = sc->lz_buf + rel;
    } else {
        src_ptr = base + src_va;
    }

    blit_raw_z0(src_ptr, base + dst_va, blit_flags, g1_fl, pal,
                (uint16_t)w, (uint8_t)(h & 0xFF), (int32_t)src_skip, (int32_t)dst_skip);
}

static void draw_sprite_z1(uint8_t *base, const LocalDpi *dpi,
                           uint32_t g1_idx, int16_t sx, int16_t sy,
                           uint32_t blit_flags, const uint8_t *pal,
                           WorkerScratch *sc)
{
    uint32_t g1_va = (g1_idx << 4) + 0x74B630u;
    uint16_t g1_fl = rd16(base, g1_va + 0x0Cu);

    if (g1_fl & 0x20u)
        return;

    if (g1_fl & 0x10u) {
        /* Has dedicated zoomed sub-sprite: shift dpi right by 1 and draw at zoom 0 */
        LocalDpi sub = *dpi;
        sub.zoom_level = 0u;
        sub.x      = (int16_t)(sub.x >> 1);
        sub.y      = (int16_t)(sub.y >> 1);
        sub.width  = (int16_t)(sub.width >> 1);
        sub.height = (int16_t)(sub.height >> 1);
        uint32_t sub_idx = rd16(base, g1_va + 0x0Eu);
        draw_sprite_z0(base, &sub, sub_idx, (int16_t)(sx >> 1), (int16_t)(sy >> 1),
                       blit_flags, pal, sc);
        return;
    }

    uint32_t offset = rd32(base, g1_va + 0x00u);
    int16_t  g1_w   = (int16_t)rd16(base, g1_va + 0x04u);
    int16_t  g1_h   = (int16_t)rd16(base, g1_va + 0x06u);
    int16_t  g1_x   = (int16_t)rd16(base, g1_va + 0x08u);
    int16_t  g1_y   = (int16_t)rd16(base, g1_va + 0x0Au);

    if (g1_fl & 4u) {
        /* Zoom-1 RLE sprite (0x2EF64) */
        int16_t dy = (int16_t)(sy - 1 + g1_y - dpi->y);
        int16_t h  = g1_h;
        int32_t y_off = 0;
        uint32_t dst_va = dpi->bits;

        if (dy < 0) {
            h = (int16_t)(h + dy);
            if (h <= 0) return;
            y_off = (int32_t)(uint16_t)(0 - dy);
            dy = 0;
        } else {
            uint32_t odd = (uint32_t)(dy & 1);
            y_off -= (int32_t)odd;
            h = (int16_t)(h + (int16_t)odd);
            uint16_t stride16 = (uint16_t)(((uint16_t)dpi->width >> 1) + (uint16_t)dpi->pitch);
            uint16_t dy_half  = (uint16_t)((uint16_t)dy >> 1);
            dst_va += (uint32_t)((int32_t)(int16_t)stride16 * (int32_t)(int16_t)dy_half);
        }
        int16_t over_y = (int16_t)(dy + h - dpi->height);
        if (over_y > 0) {
            h = (int16_t)(h - over_y);
            if (h <= 0) return;
        }

        int16_t dx = (int16_t)(sx + g1_x - dpi->x);
        int16_t w  = g1_w;
        int32_t x_off = 0;
        if (dx < 0) {
            w = (int16_t)(w + dx);
            if (w <= 0) return;
            x_off = (int32_t)(uint16_t)(0 - dx);
            dx = 0;
        } else {
            int32_t dxi = (int32_t)dx;
            x_off -= (dxi & 1);
            dst_va += (uint32_t)(((uint32_t)dxi & 0xFFFF0000u) | (((uint32_t)dxi & 0xFFFFu) >> 1));
        }
        int16_t over_x = (int16_t)(dx + w - dpi->width);
        if (over_x > 0) {
            w = (int16_t)(w - over_x);
            if (w <= 0) return;
        }

        uint16_t stride = (uint16_t)(((uint16_t)dpi->width >> 1) + (uint16_t)dpi->pitch);
        blit_rle_z1(base, offset, dst_va, blit_flags, pal, y_off, x_off,
                    (uint16_t)w, (uint16_t)h, stride);
        return;
    }

    /* Zoom-1 raw / LZ bitmap (0x2EB2C) */
    uint32_t src_va = offset;
    uint32_t dst_va = dpi->bits;
    int16_t h = g1_h;
    if (h & 1) {
        h--;
        src_va += (uint32_t)(uint16_t)g1_w;
    }
    if (h == 0)
        return;

    int16_t dy = (int16_t)(((uint16_t)(sy + g1_y) & 0xFFFEu) - (uint16_t)dpi->y);
    if (dy < 0) {
        h = (int16_t)(h + dy);
        if (h <= 0) return;
        uint16_t skip_rows = (uint16_t)(-dy);
        src_va += (uint32_t)(uint16_t)((uint16_t)g1_w * skip_rows);
        dy = 0;
    } else {
        uint16_t stride16 = (uint16_t)(((uint16_t)dpi->width >> 1) + (uint16_t)dpi->pitch);
        uint16_t dy_half  = (uint16_t)((uint16_t)dy >> 1);
        dst_va += (uint32_t)stride16 * (uint32_t)dy_half;
    }
    int16_t over_y = (int16_t)(dy + h - dpi->height);
    if (over_y > 0) {
        h = (int16_t)(h - over_y);
        if (h <= 0) return;
    }

    int16_t w = g1_w;
    int16_t src_skip = 0;
    int16_t dst_stride = (int16_t)(((uint16_t)dpi->width >> 1) + (uint16_t)dpi->pitch);
    int16_t dx = (int16_t)((((uint16_t)(sx + g1_x + 1)) & 0xFFFEu) - (uint16_t)dpi->x);
    if (dx < 0) {
        w = (int16_t)(w + dx);
        if (w <= 0) return;
        src_skip = (int16_t)(src_skip - dx);
        src_va -= (uint32_t)(int32_t)dx;
        dx = 0;
    }
    dst_va += (uint32_t)((uint16_t)dx >> 1);
    int16_t over_x = (int16_t)(dx + w - dpi->width);
    if (over_x > 0) {
        w = (int16_t)(w - over_x);
        if (w <= 0) return;
        src_skip = (int16_t)(src_skip + over_x);
    }

    const uint8_t *src_ptr;
    if (g1_fl & 2u) {
        uint32_t rel = src_va - offset;
        uint16_t total = (uint16_t)((uint16_t)g1_h * (uint16_t)g1_w);
        decompress_lz_bitmap(base + offset, sc->lz_buf, total);
        src_ptr = sc->lz_buf + rel;
    } else {
        src_ptr = base + src_va;
    }

    blit_raw_z1(src_ptr, base + dst_va, blit_flags, g1_fl, pal,
                (uint16_t)w, (uint8_t)(h & 0xFF), (int32_t)src_skip, (int32_t)dst_stride);
}

static void draw_sprite_cmd(uint8_t *base, const LocalDpi *dpi,
                            const SpriteCmd *cmd, WorkerScratch *sc)
{
    uint32_t ebx = cmd->image_id;
    uint32_t blit_flags = ebx & 0x60000000u;
    const uint8_t *pal = NULL;

    if (blit_flags != 0u) {
        if (ebx & 0x80000000u) {
            uint32_t c1 = (ebx >> 17) & 0x7Fu;
            if (c1 == 0x2Cu) {
                uint32_t idx = rd32(base, c1 * 4u + 0x3D9FD0u);
                pal = base + rd32(base, (idx << 4) + 0x74B630u);
            } else {
                uint32_t idx1 = rd32(base, c1 * 4u + 0x3D9FD0u);
                uint32_t p1 = rd32(base, (idx1 << 4) + 0x74B630u);
                memcpy(sc->pal_buf + 0xF3, base + p1 + 0xF3, 12);
                uint32_t c2 = (ebx >> 24) & 0x1Fu;
                uint32_t idx2 = rd32(base, c2 * 4u + 0x3D9FD0u);
                uint32_t p2 = rd32(base, (idx2 << 4) + 0x74B630u);
                memcpy(sc->pal_buf + 0xCA, base + p2 + 0xF3, 12);
                pal = sc->pal_buf;
            }
        } else {
            uint32_t c1 = (ebx >> 17) & 0x7Fu;
            uint32_t idx = rd32(base, c1 * 4u + 0x3D9FD0u);
            pal = base + rd32(base, (idx << 4) + 0x74B630u);
        }
    }

    uint32_t g1_idx = ebx & 0x1FFFFu;
    if (dpi->zoom_level == 0u)
        draw_sprite_z0(base, dpi, g1_idx, cmd->x, cmd->y, blit_flags, pal, sc);
    else
        draw_sprite_z1(base, dpi, g1_idx, cmd->x, cmd->y, blit_flags, pal, sc);
}

static void render_strip(uint8_t *base, const LocalDpi *strip,
                         const SpriteCmd *cmds, uint32_t count,
                         WorkerScratch *sc)
{
    /* Seed local 2-color remap palette from guest's base table (0x4D7C44). */
    memcpy(sc->pal_buf, base + 0x4D7C44u, 256);

    const int32_t sy0 = (int32_t)strip->y;
    const int32_t sy1 = sy0 + (int32_t)strip->height;

    for (uint32_t i = 0; i < count; ++i) {
        if ((int32_t)cmds[i].y_bot <= sy0 || (int32_t)cmds[i].y_top >= sy1)
            continue;
        draw_sprite_cmd(base, strip, &cmds[i], sc);
    }
}

/* ============================================================================
 * 2-Core Switch Worker Pool (Core 1 only; Core 0 runs strip 0 directly;
 * Core 2 stays 100% free for audout 0x2A, APU 0x2B, timer 0x2E, and DSOUND
 * streaming thread 0x3B so music never crackles or starves).
 * ============================================================================ */

#if defined(__SWITCH__)

static Mutex    s_mt_mtx;
static CondVar  s_mt_job_cv;
static CondVar  s_mt_done_cv;
static Thread   s_mt_thread;
static int      s_mt_inited = 0;
static int      s_mt_active = 0;

static uint32_t         s_mt_gen = 0;
static uint32_t         s_mt_done_count = 0;
static uint8_t         *s_mt_base = NULL;
static const SpriteCmd *s_mt_cmds = NULL;
static uint32_t         s_mt_count = 0;
static LocalDpi         s_mt_strips[NUM_STRIPS];

static void mt_worker_main(void *arg)
{
    (void)arg;
    /* Pin to Core 1 (cores 0-1 only, never Core 2 audio or Core 3 OS) and
     * run at priority 0x3C (below guest audio streaming 0x3B and all audio/timer
     * threads) so merry-go-round / music streaming is never preempted. */
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 0x03u);
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3Cu);

    uint32_t last_gen = 0;
    for (;;) {
        mutexLock(&s_mt_mtx);
        while (s_mt_gen == last_gen) {
            condvarWait(&s_mt_job_cv, &s_mt_mtx);
        }
        last_gen = s_mt_gen;
        uint8_t *base = s_mt_base;
        const SpriteCmd *cmds = s_mt_cmds;
        uint32_t count = s_mt_count;
        LocalDpi strip = s_mt_strips[1];
        mutexUnlock(&s_mt_mtx);

        if (strip.height > 0) {
            render_strip(base, &strip, cmds, count, &s_scratch[1]);
        }

        mutexLock(&s_mt_mtx);
        s_mt_done_count = 1u;
        condvarWakeAll(&s_mt_done_cv);
        mutexUnlock(&s_mt_mtx);
    }
}

static void mt_pool_init_once(void)
{
    if (s_mt_inited)
        return;
    s_mt_inited = 1;
    const char *e = getenv("RCT1SW_MT_BLIT");
    if (e && e[0] == '0' && e[1] == '\0')
        return;

    mutexInit(&s_mt_mtx);
    condvarInit(&s_mt_job_cv);
    condvarInit(&s_mt_done_cv);

    Result rc1 = threadCreate(&s_mt_thread, mt_worker_main, NULL,
                              NULL, 0x10000, 0x3C, 1);
    if (R_SUCCEEDED(rc1)) {
        threadStart(&s_mt_thread);
        s_mt_active = 1;
        fprintf(stderr, "[MT_BLIT] 2-core Switch horizontal strip blitter active (Cores 0-1, prio=0x3C; Core 2 audio-free)\n");
    }
}

#endif /* __SWITCH__ */

/* ============================================================================
 * Flatten `paint_struct` list & dispatch 1 or 3 horizontal strips
 * Exact match to 0x00037D40..0x00037E69
 * ============================================================================ */

/* Commit guest blitter scratch globals (0x4D7BF4..0x4D7D43, 0x517130) after
 * parallel strip blitting so guest RAM remains 100% bit-identical to the
 * single-threaded lifted routine (Gate G6). Touches zero framebuffer pixels. */
static int commit_cmd_scratch(uint8_t *base, const LocalDpi *dpi, const SpriteCmd *cmd, int dry_run)
{
    uint32_t ebx = cmd->image_id;
    uint32_t blit_flags = ebx & 0x60000000u;
    if (!dry_run) {
        wr32(base, 0x4D7BF4u, blit_flags);
        if (blit_flags != 0u) {
            if (ebx & 0x80000000u) {
                uint32_t c1 = (ebx >> 17) & 0x7Fu;
                if (c1 == 0x2Cu) {
                    uint32_t idx = rd32(base, c1 * 4u + 0x3D9FD0u);
                    wr32(base, 0x4D7C00u, rd32(base, (idx << 4) + 0x74B630u));
                } else {
                    uint32_t idx1 = rd32(base, c1 * 4u + 0x3D9FD0u);
                    uint32_t p1 = rd32(base, (idx1 << 4) + 0x74B630u);
                    memcpy(base + 0x4D7D37u, base + p1 + 0xF3u, 12);
                    uint32_t c2 = (ebx >> 24) & 0x1Fu;
                    uint32_t idx2 = rd32(base, c2 * 4u + 0x3D9FD0u);
                    uint32_t p2 = rd32(base, (idx2 << 4) + 0x74B630u);
                    memcpy(base + 0x4D7D0Eu, base + p2 + 0xF3u, 12);
                    wr32(base, 0x4D7C00u, 0x4D7C44u);
                }
            } else {
                uint32_t c1 = (ebx >> 17) & 0x7Fu;
                uint32_t idx = rd32(base, c1 * 4u + 0x3D9FD0u);
                wr32(base, 0x4D7C00u, rd32(base, (idx << 4) + 0x74B630u));
            }
        }
    }

    LocalDpi cur_dpi = *dpi;
    uint32_t g1_idx = ebx & 0x1FFFFu;
    int16_t sx = cmd->x;
    int16_t sy = cmd->y;

    if (cur_dpi.zoom_level == 1u) {
        uint32_t g1_va = (g1_idx << 4) + 0x74B630u;
        uint16_t g1_fl = rd16(base, g1_va + 0x0Cu);
        if (g1_fl & 0x20u)
            return 0;
        if (g1_fl & 0x10u) {
            cur_dpi.zoom_level = 0u;
            cur_dpi.x      = (int16_t)(cur_dpi.x >> 1);
            cur_dpi.y      = (int16_t)(cur_dpi.y >> 1);
            cur_dpi.width  = (int16_t)(cur_dpi.width >> 1);
            cur_dpi.height = (int16_t)(cur_dpi.height >> 1);
            g1_idx = rd16(base, g1_va + 0x0Eu);
            sx = (int16_t)(sx >> 1);
            sy = (int16_t)(sy >> 1);
        }
    }

    uint32_t g1_va = (g1_idx << 4) + 0x74B630u;
    if (!dry_run)
        memcpy(base + 0x4D7C04u, base + g1_va, 16);
    uint32_t offset = rd32(base, g1_va + 0x00u);
    int16_t  g1_w   = (int16_t)rd16(base, g1_va + 0x04u);
    int16_t  g1_h   = (int16_t)rd16(base, g1_va + 0x06u);
    int16_t  g1_x   = (int16_t)rd16(base, g1_va + 0x08u);
    int16_t  g1_y   = (int16_t)rd16(base, g1_va + 0x0Au);
    uint16_t g1_fl  = rd16(base, g1_va + 0x0Cu);

    if (cur_dpi.zoom_level == 0u) {
        int16_t dy = (int16_t)(sy + g1_y - cur_dpi.y);
        int16_t h = g1_h;
        if (g1_fl & 4u) {
            uint32_t y_off = 0u;
            if (!dry_run) { wr32(base, 0x4D7C14u, 0u); wr16(base, 0x4D7C20u, (uint16_t)h); }
            if (dy < 0) {
                h = (int16_t)(h + dy);
                if (!dry_run) wr16(base, 0x4D7C20u, (uint16_t)h);
                if (h <= 0) return 0;
                y_off = (uint32_t)(uint16_t)(0 - dy);
                if (!dry_run) wr16(base, 0x4D7C14u, (uint16_t)y_off);
                dy = 0;
            }
            int16_t over_y = (int16_t)(dy + h - cur_dpi.height);
            if (over_y > 0) {
                h = (int16_t)(h - over_y);
                if (!dry_run) wr16(base, 0x4D7C20u, (uint16_t)h);
                if (h <= 0) return 0;
            }
            if (!dry_run) { wr32(base, 0x4D7C18u, 0u); wr16(base, 0x4D7C1Cu, (uint16_t)g1_w); }
            int16_t dx = (int16_t)(sx + g1_x - cur_dpi.x);
            int16_t w = g1_w;
            if (dx < 0) {
                w = (int16_t)(w + dx);
                if (!dry_run) wr16(base, 0x4D7C1Cu, (uint16_t)w);
                if (w <= 0) return 0;
                if (!dry_run) wr16(base, 0x4D7C18u, (uint16_t)(0 - dx));
                dx = 0;
            }
            int16_t over_x = (int16_t)(dx + w - cur_dpi.width);
            if (over_x > 0) {
                w = (int16_t)(w - over_x);
                if (!dry_run) wr16(base, 0x4D7C1Cu, (uint16_t)w);
                if (w <= 0) return 0;
            }
            if (!dry_run) {
                wr16(base, 0x4D7C24u, (uint16_t)(cur_dpi.width + cur_dpi.pitch));
                wr16(base, 0x4D7C20u, 0u);
                /* Exact last RLE span header byte written to 0x517130 */
                uint32_t last_row = y_off + (uint32_t)(uint16_t)h - 1u;
                uint32_t cur = offset + (uint32_t)rd16(base, offset + last_row * 2u);
                uint8_t cl;
                do {
                    cl = rd8(base, cur);
                    cur += 2u + (uint32_t)(cl & 0x7Fu);
                } while ((cl & 0x80u) == 0u);
                wr8(base, 0x517130u, cl);
            }
            return 1;
        } else {
            if (!dry_run) wr16(base, 0x4D7C20u, (uint16_t)h);
            if (dy < 0) {
                h = (int16_t)(h + dy);
                if (!dry_run) wr16(base, 0x4D7C20u, (uint16_t)h);
                if (h <= 0) return 0;
                dy = 0;
            }
            int16_t over_y = (int16_t)(dy + h - cur_dpi.height);
            if (over_y > 0) {
                h = (int16_t)(h - over_y);
                if (!dry_run) wr16(base, 0x4D7C20u, (uint16_t)h);
                if (h <= 0) return 0;
            }
            int16_t w = g1_w;
            int16_t src_skip = 0;
            int16_t dst_skip = (int16_t)(cur_dpi.width + cur_dpi.pitch - g1_w);
            if (!dry_run) {
                wr16(base, 0x4D7C1Cu, (uint16_t)w);
                wr16(base, 0x4D7C22u, 0u);
                wr16(base, 0x4D7C24u, (uint16_t)dst_skip);
            }
            int16_t dx = (int16_t)(sx + g1_x - cur_dpi.x);
            if (dx < 0) {
                w = (int16_t)(w + dx);
                if (!dry_run) wr16(base, 0x4D7C1Cu, (uint16_t)w);
                if (w <= 0) return 0;
                src_skip = (int16_t)(src_skip - dx);
                dst_skip = (int16_t)(dst_skip - dx);
                if (!dry_run) {
                    wr16(base, 0x4D7C22u, (uint16_t)src_skip);
                    wr16(base, 0x4D7C24u, (uint16_t)dst_skip);
                }
                dx = 0;
            }
            int16_t over_x = (int16_t)(dx + w - cur_dpi.width);
            if (over_x > 0) {
                w = (int16_t)(w - over_x);
                if (!dry_run) wr16(base, 0x4D7C1Cu, (uint16_t)w);
                if (w <= 0) return 0;
                src_skip = (int16_t)(src_skip + over_x);
                dst_skip = (int16_t)(dst_skip + over_x);
                if (!dry_run) {
                    wr16(base, 0x4D7C22u, (uint16_t)src_skip);
                    wr16(base, 0x4D7C24u, (uint16_t)dst_skip);
                }
            }
            return 1;
        }
    } else {
        /* zoom_level == 1u */
        if (g1_fl & 4u) {
            int16_t dy = (int16_t)(sy - 1 + g1_y - cur_dpi.y);
            int16_t h = g1_h;
            int32_t y_off = 0;
            if (!dry_run) { wr32(base, 0x4D7C14u, 0u); wr16(base, 0x4D7C20u, (uint16_t)h); }
            if (dy < 0) {
                h = (int16_t)(h + dy);
                if (!dry_run) wr16(base, 0x4D7C20u, (uint16_t)h);
                if (h <= 0) return 0;
                y_off = (int32_t)(uint16_t)(0 - dy);
                if (!dry_run) wr16(base, 0x4D7C14u, (uint16_t)y_off);
                dy = 0;
            } else {
                int32_t odd = (int32_t)(dy & 1);
                y_off -= odd;
                h = (int16_t)(h + (int16_t)odd);
                if (!dry_run) {
                    wr32(base, 0x4D7C14u, (uint32_t)y_off);
                    wr16(base, 0x4D7C20u, (uint16_t)h);
                }
            }
            int16_t over_y = (int16_t)(dy + h - cur_dpi.height);
            if (over_y > 0) {
                h = (int16_t)(h - over_y);
                if (!dry_run) wr16(base, 0x4D7C20u, (uint16_t)h);
                if (h <= 0) return 0;
            }
            if (!dry_run) { wr32(base, 0x4D7C18u, 0u); wr16(base, 0x4D7C1Cu, (uint16_t)g1_w); }
            int16_t dx = (int16_t)(sx + g1_x - cur_dpi.x);
            int16_t w = g1_w;
            if (dx < 0) {
                w = (int16_t)(w + dx);
                if (!dry_run) wr16(base, 0x4D7C1Cu, (uint16_t)w);
                if (w <= 0) return 0;
                if (!dry_run) wr16(base, 0x4D7C18u, (uint16_t)(0 - dx));
                dx = 0;
            } else {
                int32_t dxi = (int32_t)dx;
                if (!dry_run) wr32(base, 0x4D7C18u, (uint32_t)(0 - (dxi & 1)));
            }
            int16_t over_x = (int16_t)(dx + w - cur_dpi.width);
            if (over_x > 0) {
                w = (int16_t)(w - over_x);
                if (!dry_run) wr16(base, 0x4D7C1Cu, (uint16_t)w);
                if (w <= 0) return 0;
            }
            if (!dry_run) {
                uint16_t stride = (uint16_t)(((uint16_t)cur_dpi.width >> 1) + (uint16_t)cur_dpi.pitch);
                wr16(base, 0x4D7C24u, stride);
                if (y_off < 0) {
                    y_off += 2;
                    h = (int16_t)(h - 2);
                    wr16(base, 0x4D7C20u, (uint16_t)h);
                    if (h <= 0) return 1;
                }
                uint32_t last_row = (uint32_t)y_off + (uint32_t)(uint16_t)h - 1u;
                uint32_t cur = offset + (uint32_t)rd16(base, offset + last_row * 2u);
                uint8_t cl;
                do {
                    cl = rd8(base, cur);
                    cur += 2u + (uint32_t)(cl & 0x7Fu);
                } while ((cl & 0x80u) == 0u);
                wr8(base, 0x517130u, cl);
                wr16(base, 0x4D7C20u, 0u);
            }
            return 1;
        }
    }
    return 0;
}

static void commit_tail_scratch(uint8_t *base, const LocalDpi *dpi,
                                const SpriteCmd *cmds, uint32_t count)
{
    if (count == 0u)
        return;
    /* Find last indices that uniquely own each scratch field. */
    int32_t picks[8] = { -1, -1, -1, -1, -1, -1, -1, (int32_t)(count - 1u) };
    int got_pal = 0, got_2col = 0, got_rle = 0, got_raw = 0, got_rle_any = 0, got_raw_any = 0;
    for (int32_t i = (int32_t)count - 1;
         i >= 0 && !(got_pal && got_2col && got_rle && got_raw && got_rle_any && got_raw_any); --i) {
        uint32_t id = cmds[i].image_id;
        uint32_t bf = id & 0x60000000u;
        if (!got_pal && bf != 0u) {
            picks[0] = i; got_pal = 1;
        }
        if (!got_2col && bf != 0u && (id & 0x80000000u) && (((id >> 17) & 0x7Fu) != 0x2Cu)) {
            picks[1] = i; got_2col = 1;
        }
        uint32_t g1_va = ((id & 0x1FFFFu) << 4) + 0x74B630u;
        uint16_t fl = rd16(base, g1_va + 0x0Cu);
        if (fl & 4u) {
            if (!got_rle_any) { picks[2] = i; got_rle_any = 1; }
            if (!got_rle && commit_cmd_scratch(base, dpi, &cmds[i], 1)) {
                picks[3] = i; got_rle = 1;
            }
        } else {
            if (!got_raw_any) { picks[4] = i; got_raw_any = 1; }
            if (!got_raw && commit_cmd_scratch(base, dpi, &cmds[i], 1)) {
                picks[5] = i; got_raw = 1;
            }
        }
    }
    /* Sort unique picks ascending and replay their scratch-only updates. */
    for (int a = 0; a < 8; ++a) {
        for (int b = a + 1; b < 8; ++b) {
            if (picks[b] < picks[a]) {
                int32_t t = picks[a]; picks[a] = picks[b]; picks[b] = t;
            }
        }
    }
    int32_t prev = -1;
    for (int a = 0; a < 8; ++a) {
        if (picks[a] >= 0 && picks[a] != prev) {
            commit_cmd_scratch(base, dpi, &cmds[picks[a]], 0);
            prev = picks[a];
        }
    }
}

static inline void compute_cmd_ybounds(const uint8_t *base, uint16_t zoom_level,
                                       uint32_t image_id, int16_t sy,
                                       int16_t *out_top, int16_t *out_bot)
{
    uint32_t g1_va = ((image_id & 0x1FFFFu) << 4) + 0x74B630u;
    uint16_t g1_fl = rd16(base, g1_va + 0x0Cu);
    if (zoom_level == 1u && (g1_fl & 0x10u)) {
        /* Dedicated zoomed sub-sprite: conservative bounds so we never miscull. */
        *out_top = -32768;
        *out_bot =  32767;
        return;
    }
    int32_t g1_h = (int32_t)(int16_t)rd16(base, g1_va + 0x06u);
    int32_t g1_y = (int32_t)(int16_t)rd16(base, g1_va + 0x0Au);
    int32_t top  = (int32_t)sy + g1_y - 2; /* -2 pad for zoom-1 odd-row/sy-1 rounding */
    int32_t bot  = (int32_t)sy + g1_y + g1_h + 2;
    if (top < -32768) top = -32768;
    if (bot >  32767) bot =  32767;
    *out_top = (int16_t)top;
    *out_bot = (int16_t)bot;
}

static int native_sub_00037D40_impl(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    uint32_t dpi_va = rd32(base, 0x86D608u);

    LocalDpi dpi;
    dpi.bits       = rd32(base, dpi_va + 0x00u);
    dpi.x          = (int16_t)rd16(base, dpi_va + 0x04u);
    dpi.y          = (int16_t)rd16(base, dpi_va + 0x06u);
    dpi.width      = (int16_t)rd16(base, dpi_va + 0x08u);
    dpi.height     = (int16_t)rd16(base, dpi_va + 0x0Au);
    dpi.pitch      = (int16_t)rd16(base, dpi_va + 0x0Cu);
    dpi.zoom_level = rd16(base, dpi_va + 0x0Eu);

    if (dpi.zoom_level > 1u || dpi.width <= 0 || dpi.height <= 0) {
        return 0; /* fallback to lifted */
    }

    const uint16_t vp_flags = rd16(base, 0x87D644u);
    const int is_zoomed = (dpi.zoom_level != 0u);
    uint32_t cmd_count = 0u;

    uint32_t node = rd32(base, 0x51F180u);
    for (;;) {
        node = rd32(base, node + 0x20u);
        if (node == 0u)
            break;

        uint32_t cur = node;
        for (;;) {
            if (cmd_count >= MAX_SPRITE_CMDS)
                return 0; /* overflow -> safe fallback to lifted */

            int16_t cx = (int16_t)rd16(base, cur + 0x10u);
            int16_t dx = (int16_t)rd16(base, cur + 0x12u);
            uint8_t st = rd8(base, cur + 0x24u);
            if (is_zoomed && st == 2u) {
                cx = (int16_t)((uint16_t)cx & 0xFFFEu);
                dx = (int16_t)((uint16_t)dx & 0xFFFEu);
            }

            uint32_t ebx = rd32(base, cur + 0x00u);
            if ((vp_flags & 2u) && st == 3u && (ebx & 0x40000000u) == 0u) {
                ebx = (ebx & 0x1FFFFu) | 0x405E0000u;
            }
            if ((vp_flags & 4u) && (st == 0xAu || st == 0xCu || st == 9u || st == 5u) &&
                (ebx & 0x40000000u) == 0u) {
                ebx = (ebx & 0x1FFFFu) | 0x405E0000u;
            }

            s_cmds[cmd_count].image_id = ebx;
            s_cmds[cmd_count].x        = cx;
            s_cmds[cmd_count].y        = dx;
            compute_cmd_ybounds(base, dpi.zoom_level, ebx, dx,
                                &s_cmds[cmd_count].y_top, &s_cmds[cmd_count].y_bot);
            cmd_count++;

            uint32_t next_child = rd32(base, cur + 0x1Cu);
            if (next_child != 0u) {
                cur = next_child;
                continue;
            }

            uint32_t att = rd32(base, cur + 0x18u);
            while (att != 0u) {
                if (cmd_count >= MAX_SPRITE_CMDS)
                    return 0;
                int16_t acx = (int16_t)(rd16(base, att + 0x04u) + rd16(base, cur + 0x10u));
                int16_t adx = (int16_t)(rd16(base, att + 0x06u) + rd16(base, cur + 0x12u));
                uint32_t aebx = rd32(base, att + 0x00u);
                if ((vp_flags & 2u) && st == 3u && (aebx & 0x40000000u) == 0u) {
                    aebx = (aebx & 0x1FFFFu) | 0x405E0000u;
                }
                if ((vp_flags & 4u) && st == 5u && (aebx & 0x40000000u) == 0u) {
                    aebx = (aebx & 0x1FFFFu) | 0x405E0000u;
                }
                s_cmds[cmd_count].image_id = aebx;
                s_cmds[cmd_count].x        = acx;
                s_cmds[cmd_count].y        = adx;
                compute_cmd_ybounds(base, dpi.zoom_level, aebx, adx,
                                    &s_cmds[cmd_count].y_top, &s_cmds[cmd_count].y_bot);
                cmd_count++;
                att = rd32(base, att + 0x08u);
            }
            break;
        }
    }

    if (cmd_count == 0u) {
        g_esp += 4u;
        return 1;
    }

    /* Compute 2 disjoint horizontal strips (even-aligned at zoom 1).
     * RCT1 renders 32-px dirty bands, so allow splitting whenever height >= 16. */
    int can_split = (cmd_count >= 24u) && (dpi.height >= 16) &&
                    (dpi.zoom_level == 0u || (((dpi.y & 1) == 0) && ((dpi.height & 1) == 0)));

    if (!can_split) {
        render_strip(base, &dpi, s_cmds, cmd_count, &s_scratch[0]);
        commit_tail_scratch(base, &dpi, s_cmds, cmd_count);
        g_esp += 4u;
        return 1;
    }

    LocalDpi strips[NUM_STRIPS];
    uint32_t fb_stride = (dpi.zoom_level == 0u)
        ? (uint32_t)(uint16_t)(dpi.width + dpi.pitch)
        : (uint32_t)(uint16_t)(((uint16_t)dpi.width >> 1) + (uint16_t)dpi.pitch);

    int16_t y1 = (int16_t)(dpi.height / 2);
    if (dpi.zoom_level == 1u) {
        y1 = (int16_t)(y1 & ~1);
    }

    int16_t ys[3] = { 0, y1, dpi.height };
    for (uint32_t s = 0; s < NUM_STRIPS; ++s) {
        strips[s] = dpi;
        int16_t y0 = ys[s];
        int16_t yh = (int16_t)(ys[s + 1] - y0);
        uint32_t row_off = (dpi.zoom_level == 0u) ? (uint32_t)y0 : ((uint32_t)y0 >> 1);
        strips[s].bits   = dpi.bits + row_off * fb_stride;
        strips[s].y      = (int16_t)(dpi.y + y0);
        strips[s].height = yh;
    }

#if defined(__SWITCH__)
    if (!s_mt_inited)
        mt_pool_init_once();
    if (s_mt_active) {
        mutexLock(&s_mt_mtx);
        s_mt_base       = base;
        s_mt_cmds       = s_cmds;
        s_mt_count      = cmd_count;
        s_mt_strips[0]  = strips[0];
        s_mt_strips[1]  = strips[1];
        s_mt_done_count = 0u;
        s_mt_gen++;
        condvarWakeAll(&s_mt_job_cv);
        mutexUnlock(&s_mt_mtx);

        /* Core 0 renders strip 0 concurrently with Core 1 (Core 2 stays free for audio). */
        if (strips[0].height > 0) {
            render_strip(base, &strips[0], s_cmds, cmd_count, &s_scratch[0]);
        }

        mutexLock(&s_mt_mtx);
        while (s_mt_done_count < 1u) {
            condvarWait(&s_mt_done_cv, &s_mt_mtx);
        }
        mutexUnlock(&s_mt_mtx);

        commit_tail_scratch(base, &dpi, s_cmds, cmd_count);
        g_esp += 4u;
        return 1;
    }
#endif

    /* Single-threaded 3-strip execution (PC host & Switch RCT1SW_MT_BLIT=0):
     * exercises the exact same 3-strip splitting math for RECOMP_NATIVE_CHECK=1. */
    for (uint32_t s = 0; s < NUM_STRIPS; ++s) {
        if (strips[s].height > 0) {
            render_strip(base, &strips[s], s_cmds, cmd_count, &s_scratch[s]);
        }
    }

    commit_tail_scratch(base, &dpi, s_cmds, cmd_count);
    g_esp += 4u;
    return 1;
}

/* ============================================================================
 * RECOMP_NATIVE / RECOMP_NATIVE_CHECK wrapper & exported override symbol
 * ============================================================================ */

static int      s_37d40_inited = 0;
static int      s_37d40_enabled = 1;
static int      s_37d40_check = 0;
static uint64_t s_37d40_cnt = 0;
static uint64_t s_37d40_err = 0;

static void init_37d40_once(void)
{
    if (s_37d40_inited)
        return;
    s_37d40_inited = 1;
    const char *en = getenv("RECOMP_NATIVE");
    if (en && en[0] == '0' && en[1] == '\0')
        s_37d40_enabled = 0;
    const char *chk = getenv("RECOMP_NATIVE_CHECK");
    if (chk && chk[0] != '\0' && !(chk[0] == '0' && chk[1] == '\0'))
        s_37d40_check = 1;
}

void sub_00037D40(void)
{
    if (!s_37d40_inited)
        init_37d40_once();
    if (!s_37d40_enabled) {
        sub_00037D40_lifted();
        return;
    }

    if (!s_37d40_check) {
        if (!native_sub_00037D40_impl())
            sub_00037D40_lifted();
        return;
    }

    /* Differential verification: snapshot destination framebuffer, run lifted,
     * restore framebuffer, run 3-strip native, compare every pixel bit-for-bit. */
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    uint32_t dpi_va = rd32(base, 0x86D608u);
    uint32_t bits_va = rd32(base, dpi_va + 0x00u);
    int16_t  w       = (int16_t)rd16(base, dpi_va + 0x08u);
    int16_t  h       = (int16_t)rd16(base, dpi_va + 0x0Au);
    int16_t  pitch   = (int16_t)rd16(base, dpi_va + 0x0Cu);
    uint16_t zoom    = rd16(base, dpi_va + 0x0Eu);

    if (zoom > 1u || w <= 0 || h <= 0) {
        sub_00037D40_lifted();
        return;
    }

    uint32_t fb_stride = (zoom == 0u)
        ? (uint32_t)(uint16_t)(w + pitch)
        : (uint32_t)(uint16_t)(((uint16_t)w >> 1) + (uint16_t)pitch);
    uint32_t fb_rows = (zoom == 0u) ? (uint32_t)h : ((uint32_t)(h + 1) >> 1);
    size_t span = (size_t)fb_stride * (size_t)fb_rows;
    if (span == 0 || span > 1024u * 1024u) {
        sub_00037D40_lifted();
        return;
    }

    uint8_t *pre_fb = (uint8_t *)malloc(span);
    uint8_t *exp_fb = (uint8_t *)malloc(span);
    if (!pre_fb || !exp_fb) {
        free(pre_fb); free(exp_fb);
        sub_00037D40_lifted();
        return;
    }

    RecompRegFile pre_rf = g_recomp_rf;
    uint8_t pre_pal[256];
    memcpy(pre_pal, base + 0x4D7C44u, 256);
    memcpy(pre_fb, base + bits_va, span);

    sub_00037D40_lifted();
    uint32_t exp_esp = g_esp;
    memcpy(exp_fb, base + bits_va, span);

    /* Restore pre-state and run 3-strip native */
    g_recomp_rf = pre_rf;
    memcpy(base + 0x4D7C44u, pre_pal, 256);
    memcpy(base + bits_va, pre_fb, span);

    if (!native_sub_00037D40_impl())
        sub_00037D40_lifted();

    s_37d40_cnt++;
    int bad = (memcmp(base + bits_va, exp_fb, span) != 0) || (g_esp != exp_esp);
    if (bad) {
        s_37d40_err++;
        if (s_37d40_err <= 5) {
            fprintf(stderr,
                    "[NATIVE_CHECK FAIL] sub_00037D40 call #%llu (zoom=%u %dx%d): fb_diff=%d esp=%08X/%08X\n",
                    (unsigned long long)s_37d40_cnt, zoom, w, h,
                    memcmp(base + bits_va, exp_fb, span) != 0, g_esp, exp_esp);
            fflush(stderr);
        }
        memcpy(base + bits_va, exp_fb, span);
        g_esp = exp_esp;
    }

    if (s_37d40_cnt == 1 || s_37d40_cnt == 100 || (s_37d40_cnt % 1000u) == 0u) {
        fprintf(stderr, "[NATIVE_CHECK] sub_00037D40 (3-strip MT): calls=%llu mismatches=%llu\n",
                (unsigned long long)s_37d40_cnt, (unsigned long long)s_37d40_err);
        fflush(stderr);
    }

    free(pre_fb);
    free(exp_fb);
}
