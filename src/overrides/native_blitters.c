/**
 * rct1-sw — Bit-exact native C overrides for Switch-profiled hot leaf routines.
 *
 * Every function here is registered in config/overrides.json with kind="native",
 * backed by real Nintendo Switch console profiling (work/switch_logs/prof.bin),
 * selectable via RECOMP_NATIVE=0 (default 1 = native), and bit-exact verified
 * against the lifted original via RECOMP_NATIVE_CHECK=1 (Gate G11).
 *
 * Targets (all 100% pure leaf functions, calls=[]):
 *   - sub_0002F079 (7.47%): Zoom-1 (medium zoom) RLE sprite blitter
 *   - sub_0002D735 (5.97%): Zoom-0 (close zoom)  RLE sprite blitter
 *   - sub_00037AD2 (3.64%): paint_session_arrange topological sprite sorter
 *   - sub_0002ECFD (1.76%): Zoom-1 raw-bitmap sprite blitter
 *   - sub_0002D485 (1.72%): Zoom-0 raw-bitmap sprite blitter
 */

#define _CRT_SECURE_NO_WARNINGS
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <xbox/recomp_regs.h>

extern ptrdiff_t g_xbox_mem_offset;

/* Lifted originals (deterministically renamed by tools/regen.py). */
extern void sub_0002F079_lifted(void);
extern void sub_0002D735_lifted(void);
extern void sub_00037AD2_lifted(void);
extern void sub_0002ECFD_lifted(void);
extern void sub_0002D485_lifted(void);
extern void sub_00035F93_lifted(void);
extern void sub_0003664B_lifted(void);

/* ============================================================================
 * Runtime switches: RECOMP_NATIVE (default 1) & RECOMP_NATIVE_CHECK (default 0)
 * ============================================================================ */

static int s_native_inited = 0;
static int s_native_enabled = 1;
static int s_native_check = 0;

static uint64_t s_cnt_2F079 = 0, s_err_2F079 = 0;
static uint64_t s_cnt_2D735 = 0, s_err_2D735 = 0;
static uint64_t s_cnt_37AD2 = 0, s_err_37AD2 = 0;
static uint64_t s_cnt_2ECFD = 0, s_err_2ECFD = 0;
static uint64_t s_cnt_2D485 = 0, s_err_2D485 = 0;
static uint64_t s_cnt_35F93 = 0, s_err_35F93 = 0;
static uint64_t s_cnt_3664B = 0, s_err_3664B = 0;

static void native_check_report(void)
{
    uint64_t total_calls = s_cnt_2F079 + s_cnt_2D735 + s_cnt_37AD2 + s_cnt_2ECFD + s_cnt_2D485 +
                           s_cnt_35F93 + s_cnt_3664B;
    uint64_t total_errs  = s_err_2F079 + s_err_2D735 + s_err_37AD2 + s_err_2ECFD + s_err_2D485 +
                           s_err_35F93 + s_err_3664B;
    fprintf(stderr,
            "[NATIVE_CHECK] summary: total=%llu mismatches=%llu | "
            "2F079=%llu(%llu) 2D735=%llu(%llu) 37AD2=%llu(%llu) "
            "2ECFD=%llu(%llu) 2D485=%llu(%llu) 35F93=%llu(%llu) 3664B=%llu(%llu)\n",
            (unsigned long long)total_calls, (unsigned long long)total_errs,
            (unsigned long long)s_cnt_2F079, (unsigned long long)s_err_2F079,
            (unsigned long long)s_cnt_2D735, (unsigned long long)s_err_2D735,
            (unsigned long long)s_cnt_37AD2, (unsigned long long)s_err_37AD2,
            (unsigned long long)s_cnt_2ECFD, (unsigned long long)s_err_2ECFD,
            (unsigned long long)s_cnt_2D485, (unsigned long long)s_err_2D485,
            (unsigned long long)s_cnt_35F93, (unsigned long long)s_err_35F93,
            (unsigned long long)s_cnt_3664B, (unsigned long long)s_err_3664B);
    fflush(stderr);
}

static void native_init_once(void)
{
    if (s_native_inited)
        return;
    s_native_inited = 1;
    const char *en = getenv("RECOMP_NATIVE");
    if (en && en[0] == '0' && en[1] == '\0')
        s_native_enabled = 0;
    const char *chk = getenv("RECOMP_NATIVE_CHECK");
    if (chk && chk[0] != '\0' && !(chk[0] == '0' && chk[1] == '\0')) {
        s_native_check = 1;
        atexit(native_check_report);
    }
}

static inline uint8_t *gptr(uint32_t va)
{
    return (uint8_t *)((uintptr_t)va + g_xbox_mem_offset);
}

static inline uint8_t rd8(uint8_t *base, uint32_t va)
{
    return base[va];
}

static inline uint16_t rd16(uint8_t *base, uint32_t va)
{
    uint16_t v;
    memcpy(&v, base + va, sizeof(v));
    return v;
}

static inline uint32_t rd32(uint8_t *base, uint32_t va)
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

/* ============================================================================
 * 1. sub_0002F079 — Zoom-1 (medium zoom) RLE sprite blitter
 *    Exact byte range: 0x0002F079 .. 0x00030719 (5792 B, 4 branches)
 * ============================================================================ */

static void native_sub_0002F079(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    const uint32_t flags = rd32(base, 0x4D7BF4u);
    const uint32_t mode = ((flags & 0x20000000u) ? 1u : 0u) |
                          ((flags & 0x40000000u) ? 2u : 0u);
    const uint32_t pal_va = rd32(base, 0x4D7C00u);
    const int32_t  x_off  = (int32_t)rd32(base, 0x4D7C18u);
    const uint16_t clip_w = rd16(base, 0x4D7C1Cu);
    const uint16_t stride = rd16(base, 0x4D7C24u);

    uint32_t esi = g_esi;
    uint32_t edi = g_edi;
    uint32_t ebx = rd32(base, 0x4D7C14u);

    if ((int32_t)ebx < 0) {
        ebx += 2u;
        edi += (uint32_t)stride;
        int16_t h = (int16_t)(rd16(base, 0x4D7C20u) - 2u);
        wr16(base, 0x4D7C20u, (uint16_t)h);
        if (h <= 0) {
            g_esp += 4u;
            return;
        }
    }

    uint32_t row_off = (ebx & 0xFFFF0000u) | (uint32_t)rd16(base, esi + ebx * 2u);
    uint32_t cur = row_off + esi;
    uint32_t row_dst = edi;
    uint16_t height = rd16(base, 0x4D7C20u);
    uint8_t *const pal = base + pal_va;

    for (;;) {
        uint16_t hdr = rd16(base, cur);
        uint8_t cl = (uint8_t)(hdr & 0xFFu);
        wr8(base, 0x517130u, cl);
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

        uint32_t dst_va = row_dst;
        if (!skip) {
            if (dx > 0) {
                dst_va += ((uint32_t)dx >> 1);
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
                if (rem <= 0) {
                    skip = 1;
                } else {
                    span_len = (uint16_t)rem;
                }
            }
        }

        if (!skip) {
            uint32_t count = ((span_len + 1u) & 0xFFFFu) >> 1;
            if (count > 0u) {
                const uint8_t *src = base + src_va;
                uint8_t *dst = base + dst_va;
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
                        uint32_t idx = (((uint32_t)src[i * 2u] << 8) | (uint32_t)dst[i]) - 0x100u;
                        dst[i] = base[pal_va + idx];
                    }
                }
            }
        }

        if ((cl & 0x80u) == 0u)
            continue;

        row_dst += (uint32_t)stride;
        height = (uint16_t)(height - 1u);
        wr16(base, 0x4D7C20u, height);
        if (height == 0u)
            break;

        /* Skip one source RLE row (zoom 1 advances 2 source rows per dest row). */
        for (;;) {
            uint16_t shdr = rd16(base, cur);
            uint8_t scl = (uint8_t)(shdr & 0xFFu);
            wr8(base, 0x517130u, scl);
            cur += 2u + (uint32_t)(scl & 0x7Fu);
            if (scl & 0x80u)
                break;
        }

        height = (uint16_t)(height - 1u);
        wr16(base, 0x4D7C20u, height);
        if (height == 0u)
            break;
    }

    g_esp += 4u;
}

/* ============================================================================
 * 2. sub_0002D735 — Zoom-0 (close zoom) RLE sprite blitter
 *    Exact byte range: 0x0002D735 .. 0x0002EA9E (4969 B, 4 branches)
 * ============================================================================ */

static void native_sub_0002D735(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    const uint32_t flags = rd32(base, 0x4D7BF4u);
    const uint32_t mode = ((flags & 0x20000000u) ? 1u : 0u) |
                          ((flags & 0x40000000u) ? 2u : 0u);
    const uint32_t pal_va = rd32(base, 0x4D7C00u);
    const int32_t  x_off  = (int32_t)rd32(base, 0x4D7C18u);
    const uint16_t clip_w = rd16(base, 0x4D7C1Cu);
    const uint16_t stride = rd16(base, 0x4D7C24u);

    uint32_t esi = g_esi;
    uint32_t ebx = rd32(base, 0x4D7C14u);
    uint32_t row_off = (ebx & 0xFFFF0000u) | (uint32_t)rd16(base, esi + ebx * 2u);
    uint32_t cur = row_off + esi;
    uint32_t row_dst = g_edi;
    uint16_t height = rd16(base, 0x4D7C20u);
    uint8_t *const pal = base + pal_va;

    for (;;) {
        uint16_t hdr = rd16(base, cur);
        uint8_t cl = (uint8_t)(hdr & 0xFFu);
        wr8(base, 0x517130u, cl);
        cur += 2u;
        uint32_t span_len = (uint32_t)(cl & 0x7Fu);
        uint32_t src_va = cur;
        int32_t dx = (int32_t)(uint32_t)(hdr >> 8);
        cur += span_len;
        dx -= x_off;

        int skip = 0;
        uint32_t dst_va = row_dst;
        if (dx > 0) {
            dst_va += (uint32_t)dx;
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
                if (rem <= 0) {
                    skip = 1;
                } else {
                    span_len = (uint16_t)rem;
                }
            }
        }

        if (!skip && span_len > 0u) {
            const uint8_t *src = base + src_va;
            uint8_t *dst = base + dst_va;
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
                    uint32_t idx = (((uint32_t)src[i] << 8) | (uint32_t)dst[i]) - 0x100u;
                    dst[i] = base[pal_va + idx];
                }
            }
        }

        if ((cl & 0x80u) == 0u)
            continue;

        row_dst += (uint32_t)stride;
        height = (uint16_t)(height - 1u);
        wr16(base, 0x4D7C20u, height);
        if (height == 0u)
            break;
    }

    g_esp += 4u;
}

/* ============================================================================
 * 3. sub_00037AD2 — paint_session_arrange (topological sprite sorter)
 *    Exact byte range: 0x00037AD2 .. 0x00037D40 (622 B)
 * ============================================================================ */

static void native_sub_00037AD2(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;

    uint32_t head = rd32(base, 0x51F184u);
    wr32(base, 0x51F184u, head + 0x30u);
    wr32(base, 0x51F180u, head);
    wr32(base, head + 0x20u, 0u);

    uint32_t q_min = rd32(base, 0x54E388u);
    if (q_min == 0xFFFFFFFFu) {
        g_esp += 4u;
        return;
    }

    uint32_t q_max = rd32(base, 0x54E38Cu);
    uint32_t tail = head;
    for (uint32_t q = q_min; ; ++q) {
        uint32_t node = rd32(base, q * 4u + 0x54DF88u);
        if (node != 0u) {
            wr32(base, tail + 0x20u, node);
            do {
                tail = node;
                node = rd32(base, tail + 0x20u);
            } while (node != 0u);
        }
        if (q >= q_max)
            break;
    }

    const uint32_t rot_base = rd32(base, 0x87D640u);
    const uint32_t rot_hi   = rot_base & 0xFFFF0000u;
    const uint16_t rot_lo   = (uint16_t)rot_base;

    /* Pass 1: initial quadrant q_min (marks cx == q_min with 3, cx == q_min+1 with 3). */
    /* Pass 2: q = q_min+1 .. q_max-1 (marks cx == q with 1, cx == q+1 with 3). */
    for (uint32_t q = q_min; q < q_max || q == q_min; ++q) {
        if (q != q_min && q >= q_max)
            break;
        const uint8_t eq_flag = (q == q_min) ? 3u : 1u;
        const uint16_t ax = (uint16_t)q;
        const uint16_t bx = (uint16_t)(q + 1u);

        uint32_t prev = head;
        uint32_t cur = rd32(base, prev + 0x20u);
        while (cur != 0u && ax > rd16(base, cur + 0x14u)) {
            prev = cur;
            cur = rd32(base, prev + 0x20u);
        }
        if (cur == 0u) {
            if (q == q_min) continue;
            continue;
        }

        wr32(base, 0x54E390u, prev);
        uint32_t scan = prev;
        for (;;) {
            scan = rd32(base, scan + 0x20u);
            if (scan == 0u)
                break;
            uint16_t cx = rd16(base, scan + 0x14u);
            if (cx > bx) {
                wr8(base, scan + 0x17u, 0x80u);
                break;
            }
            uint8_t dl = 0u;
            if (cx == bx) dl |= 3u;
            if (cx == ax) dl |= eq_flag;
            wr8(base, scan + 0x17u, dl);
        }

        uint32_t edi = rd32(base, 0x54E390u);
        for (;;) {
            uint32_t p = rd32(base, edi + 0x20u);
            if (p == 0u)
                break;
            uint8_t fl = rd8(base, p + 0x17u);
            if (fl & 0x80u)
                break;
            if ((fl & 0x01u) == 0u) {
                edi = p;
                continue;
            }
            wr8(base, p + 0x17u, (uint8_t)(fl & 0xFEu));
            wr32(base, 0x54E394u, edi);

            const uint16_t p_x0 = *(const uint16_t *)(base + p + 0x04u);
            const uint16_t p_y0 = *(const uint16_t *)(base + p + 0x06u);
            const uint16_t p_z0 = *(const uint16_t *)(base + p + 0x08u);
            const uint16_t p_z1 = *(const uint16_t *)(base + p + 0x0Au);
            const uint16_t p_x1 = *(const uint16_t *)(base + p + 0x0Cu);
            const uint16_t p_y1 = *(const uint16_t *)(base + p + 0x0Eu);
            const uint8_t *const cmp_tbl = base + rot_hi + 0x3DB41Cu;

            uint32_t inner_prev = p;
            for (;;) {
                uint32_t qnode = *(const uint32_t *)(base + inner_prev + 0x20u);
                if (qnode == 0u)
                    break;
                const uint8_t *qp = base + qnode;
                uint8_t qfl = qp[0x17u];
                if (qfl & 0x80u)
                    break;
                if ((qfl & 0x02u) == 0u) {
                    inner_prev = qnode;
                    continue;
                }

                uint32_t di = ((uint32_t)rot_lo << 6) |
                              ((uint32_t)(p_x0 < *(const uint16_t *)(qp + 0x0Cu)) << 5) |
                              ((uint32_t)(p_y0 < *(const uint16_t *)(qp + 0x0Eu)) << 4) |
                              ((uint32_t)(p_z0 < *(const uint16_t *)(qp + 0x0Au)) << 3) |
                              ((uint32_t)(p_x1 < *(const uint16_t *)(qp + 0x04u)) << 2) |
                              ((uint32_t)(p_y1 < *(const uint16_t *)(qp + 0x06u)) << 1) |
                              ((uint32_t)(p_z1 < *(const uint16_t *)(qp + 0x08u)));

                if (cmp_tbl[di & 0xFFFFu] != 0u) {
                    uint32_t qnext = *(const uint32_t *)(qp + 0x20u);
                    *(uint32_t *)(base + inner_prev + 0x20u) = qnext;
                    uint32_t ins = *(const uint32_t *)(base + 0x54E394u);
                    uint32_t old_head = *(const uint32_t *)(base + ins + 0x20u);
                    *(uint32_t *)(base + ins + 0x20u) = qnode;
                    *(uint32_t *)(base + qnode + 0x20u) = old_head;
                    /* inner_prev stays at same node (its next is now qnext). */
                } else {
                    inner_prev = qnode;
                }
            }

            edi = rd32(base, 0x54E394u);
        }

        if (q == q_min && q_min + 1u >= q_max)
            break;
    }

    g_esp += 4u;
}

/* ============================================================================
 * 4. sub_0002ECFD — Zoom-1 raw-bitmap sprite blitter
 *    Exact byte range: 0x0002ECFD .. 0x0002EF1F (546 B)
 * ============================================================================ */

static void native_sub_0002ECFD(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    uint32_t eax = g_eax;
    uint32_t ebx = g_ebx;
    uint32_t edx = g_edx;
    uint32_t esi = g_esi;
    uint32_t edi = g_edi;
    uint32_t ebp = g_ebp;
    uint16_t flags10 = rd16(base, 0x4D7C10u);

    if (ebx & 0x20000000u) {
        if ((flags10 & 1u) == 0u) { g_esp += 4u; return; }
        /* Remapped zoom-1 raw bitmap (0x2EE7D) */
        uint16_t w = rd16(base, 0x4D7C1Cu);
        uint8_t ah = (uint8_t)((eax >> 8) & 0xFFu);
        ah >>= 1;
        if (ah == 0u) { g_esp += 4u; return; }
        uint16_t cx_tmp = (uint16_t)(w + (uint16_t)edx);
        edx += (uint32_t)cx_tmp;
        uint32_t odd = (uint32_t)(w & 1u);
        w >>= 1;
        if (w == 0u) { g_esp += 4u; return; }
        edx += odd;
        wr16(base, 0x4D7C1Cu, w);
        const uint8_t *pal = base + rd32(base, 0x4D7C00u);
        uint32_t sub_w = rd32(base, 0x4D7C1Cu);
        for (uint32_t row = 0; row < ah; ++row) {
            uint8_t *dst = base + edi;
            const uint8_t *src = base + esi;
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t px = pal[src[x * 2u]];
                if (px) dst[x] = px;
            }
            esi += (uint32_t)w * 2u + edx;
            edi = edi + (uint32_t)w - sub_w + ebp;
        }
        g_esp += 4u;
        return;
    }

    if (ebx & 0x40000000u) {
        if ((flags10 & 1u) == 0u) { g_esp += 4u; return; }
        /* Glass/translucent zoom-1 raw bitmap (0x2ED46) */
        uint16_t w = rd16(base, 0x4D7C1Cu);
        uint8_t ah = (uint8_t)((eax >> 8) & 0xFFu);
        ah >>= 1;
        if (ah == 0u) { g_esp += 4u; return; }
        uint16_t cx_tmp = (uint16_t)(w + (uint16_t)edx);
        edx += (uint32_t)cx_tmp;
        uint32_t odd = (uint32_t)(w & 1u);
        w >>= 1;
        if (w == 0u) { g_esp += 4u; return; }
        edx += odd;
        wr16(base, 0x4D7C1Cu, w);
        const uint8_t *pal = base + rd32(base, 0x4D7C00u);
        uint32_t sub_w = rd32(base, 0x4D7C1Cu);
        for (uint32_t row = 0; row < ah; ++row) {
            uint8_t *dst = base + edi;
            const uint8_t *src = base + esi;
            for (uint32_t x = 0; x < w; ++x) {
                if (src[x * 2u]) dst[x] = pal[dst[x]];
            }
            esi += (uint32_t)w * 2u + edx;
            edi = edi + (uint32_t)w - sub_w + ebp;
        }
        g_esp += 4u;
        return;
    }

    if ((flags10 & 1u) == 0u) {
        g_esp += 4u;
        return;
    }

    /* Raw transparent zoom-1 bitmap (0x2EE07) */
    uint16_t w = rd16(base, 0x4D7C1Cu);
    uint8_t ah = (uint8_t)((eax >> 8) & 0xFFu);
    ah >>= 1;
    if (ah == 0u) { g_esp += 4u; return; }
    uint16_t cx_tmp = (uint16_t)(w + (uint16_t)edx);
    edx += (uint32_t)cx_tmp;
    uint32_t odd = (uint32_t)(w & 1u);
    w >>= 1;
    if (w == 0u) { g_esp += 4u; return; }
    edx += odd;
    for (uint32_t row = 0; row < ah; ++row) {
        uint8_t *dst = base + edi;
        const uint8_t *src = base + esi;
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t px = src[x * 2u];
            if (px) dst[x] = px;
        }
        esi += (uint32_t)w * 2u + edx;
        edi += ebp;
    }
    g_esp += 4u;
}

/* ============================================================================
 * 5. sub_0002D485 — Zoom-0 raw-bitmap sprite blitter
 *    Exact byte range: 0x0002D485 .. 0x0002D651 (460 B)
 * ============================================================================ */

static void native_sub_0002D485(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    uint32_t eax = g_eax;
    uint32_t ebx = g_ebx;
    uint32_t edx = g_edx;
    uint32_t esi = g_esi;
    uint32_t edi = g_edi;
    uint32_t ebp = g_ebp;
    uint16_t flags10 = rd16(base, 0x4D7C10u);
    uint16_t w = rd16(base, 0x4D7C1Cu);
    uint32_t rows = (eax >> 8) & 0xFFu;
    if (rows == 0u) rows = 256u; /* dec ah wraps 0 -> 255 -> 0 */

    if (ebx & 0x20000000u) {
        if ((flags10 & 1u) == 0u) { g_esp += 4u; return; }
        /* Remapped transparent zoom-0 raw bitmap (0x2D599) */
        const uint8_t *pal = base + rd32(base, 0x4D7C00u);
        uint32_t rcount = (eax >> 8) & 0xFFu; /* movzx cx, ah; dec cx; loop jns -> rcount rows (0 => 65536? never 0 in practice) */
        if (rcount == 0u) { sub_0002D485_lifted(); return; }
        for (uint32_t row = 0; row < rcount; ++row) {
            uint8_t *dst = base + edi;
            const uint8_t *src = base + esi;
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t px = pal[src[x]];
                if (px) dst[x] = px;
            }
            esi += (uint32_t)w + edx;
            edi += (uint32_t)w + ebp;
        }
        g_esp += 4u;
        return;
    }

    if (ebx & 0x40000000u) {
        if ((flags10 & 1u) == 0u) { g_esp += 4u; return; }
        /* Glass transparent zoom-0 raw bitmap (0x2D4CD) */
        const uint8_t *pal = base + rd32(base, 0x4D7C00u);
        uint32_t rcount = (eax >> 8) & 0xFFu;
        if (rcount == 0u) { sub_0002D485_lifted(); return; }
        for (uint32_t row = 0; row < rcount; ++row) {
            uint8_t *dst = base + edi;
            const uint8_t *src = base + esi;
            for (uint32_t x = 0; x < w; ++x) {
                if (src[x]) dst[x] = pal[dst[x]];
            }
            esi += (uint32_t)w + edx;
            edi += (uint32_t)w + ebp;
        }
        g_esp += 4u;
        return;
    }

    if (flags10 & 1u) {
        /* Raw transparent zoom-0 bitmap (0x2D54D) */
        for (uint32_t row = 0; row < rows; ++row) {
            uint8_t *dst = base + edi;
            const uint8_t *src = base + esi;
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t px = src[x];
                if (px) dst[x] = px;
            }
            esi += (uint32_t)w + edx;
            edi += (uint32_t)w + ebp;
        }
        g_esp += 4u;
        return;
    }

    /* Raw opaque zoom-0 bitmap (0x2D4B8: rep movsb) */
    for (uint32_t row = 0; row < rows; ++row) {
        memcpy(base + edi, base + esi, w);
        esi += (uint32_t)w + edx;
        edi += (uint32_t)w + ebp;
    }
    g_esp += 4u;
}

/* ============================================================================
 * Differential verifier (RECOMP_NATIVE_CHECK=1) & exported override entries
 * ============================================================================ */

/* Blitter differential check: snapshots the destination rectangle + blitter
 * globals, runs lifted, records expected, restores pre-state, runs native,
 * and asserts bit-exact equality on every destination byte and modified global. */
static void run_checked_rle_blitter(const char *name,
                                    void (*lifted_fn)(void),
                                    void (*native_fn)(void),
                                    uint64_t *cnt, uint64_t *err,
                                    int is_zoom1)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    RecompRegFile pre_rf = g_recomp_rf;
    uint16_t pre_4d7c1c = rd16(base, 0x4D7C1Cu);
    uint16_t pre_4d7c20 = rd16(base, 0x4D7C20u);
    uint8_t  pre_517130 = rd8(base, 0x517130u);

    uint32_t dst_va = pre_rf.r_edi;
    uint32_t stride = rd16(base, 0x4D7C24u);
    uint32_t rows = pre_4d7c20;
    if (is_zoom1) rows = (rows + 3u) >> 1;
    /* Conservative span covering all possibly-written rows */
    size_t span = (size_t)stride * (size_t)(rows + 2u) + 512u;
    if (span > 1024u * 1024u) span = 1024u * 1024u;

    uint8_t *pre_fb = (uint8_t *)malloc(span);
    uint8_t *exp_fb = (uint8_t *)malloc(span);
    if (!pre_fb || !exp_fb) {
        free(pre_fb); free(exp_fb);
        lifted_fn();
        return;
    }
    memcpy(pre_fb, base + dst_va, span);

    lifted_fn();
    uint16_t exp_4d7c1c = rd16(base, 0x4D7C1Cu);
    uint16_t exp_4d7c20 = rd16(base, 0x4D7C20u);
    uint8_t  exp_517130 = rd8(base, 0x517130u);
    uint32_t exp_esp    = g_esp;
    memcpy(exp_fb, base + dst_va, span);

    /* Restore pre-state and run native */
    g_recomp_rf = pre_rf;
    wr16(base, 0x4D7C1Cu, pre_4d7c1c);
    wr16(base, 0x4D7C20u, pre_4d7c20);
    wr8(base, 0x517130u, pre_517130);
    memcpy(base + dst_va, pre_fb, span);

    native_fn();
    (*cnt)++;
    if (*cnt == 1 || *cnt == 1000 || (*cnt % 25000u) == 0u)
        native_check_report();

    int bad = (memcmp(base + dst_va, exp_fb, span) != 0) ||
              (rd16(base, 0x4D7C1Cu) != exp_4d7c1c) ||
              (rd16(base, 0x4D7C20u) != exp_4d7c20) ||
              (rd8(base, 0x517130u) != exp_517130) ||
              (g_esp != exp_esp);
    if (bad) {
        (*err)++;
        if (*err <= 5) {
            fprintf(stderr,
                    "[NATIVE_CHECK FAIL] %s call #%llu: fb_diff=%d "
                    "4d7c1c=%u/%u 4d7c20=%u/%u 517130=%02X/%02X esp=%08X/%08X\n",
                    name, (unsigned long long)*cnt,
                    memcmp(base + dst_va, exp_fb, span) != 0,
                    rd16(base, 0x4D7C1Cu), exp_4d7c1c,
                    rd16(base, 0x4D7C20u), exp_4d7c20,
                    rd8(base, 0x517130u), exp_517130,
                    g_esp, exp_esp);
            fflush(stderr);
        }
        /* Restore lifted result so verification run can continue collecting all diffs */
        memcpy(base + dst_va, exp_fb, span);
        wr16(base, 0x4D7C1Cu, exp_4d7c1c);
        wr16(base, 0x4D7C20u, exp_4d7c20);
        wr8(base, 0x517130u, exp_517130);
        g_esp = exp_esp;
    }

    free(pre_fb);
    free(exp_fb);
}

static void run_checked_raw_blitter(const char *name,
                                    void (*lifted_fn)(void),
                                    void (*native_fn)(void),
                                    uint64_t *cnt, uint64_t *err)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    RecompRegFile pre_rf = g_recomp_rf;
    uint16_t pre_4d7c1c = rd16(base, 0x4D7C1Cu);

    uint32_t dst_va = pre_rf.r_edi;
    uint32_t rows = ((pre_rf.r_eax >> 8) & 0xFFu);
    if (rows == 0u) rows = 256u;
    uint32_t row_step = (uint32_t)pre_4d7c1c + pre_rf.r_ebp;
    size_t span = (size_t)row_step * (size_t)(rows + 1u) + 256u;
    if (span > 1024u * 1024u) span = 1024u * 1024u;

    uint8_t *pre_fb = (uint8_t *)malloc(span);
    uint8_t *exp_fb = (uint8_t *)malloc(span);
    if (!pre_fb || !exp_fb) {
        free(pre_fb); free(exp_fb);
        lifted_fn();
        return;
    }
    memcpy(pre_fb, base + dst_va, span);

    lifted_fn();
    uint16_t exp_4d7c1c = rd16(base, 0x4D7C1Cu);
    uint32_t exp_esp    = g_esp;
    memcpy(exp_fb, base + dst_va, span);

    g_recomp_rf = pre_rf;
    wr16(base, 0x4D7C1Cu, pre_4d7c1c);
    memcpy(base + dst_va, pre_fb, span);

    native_fn();
    (*cnt)++;
    if (*cnt == 1 || *cnt == 1000 || (*cnt % 25000u) == 0u)
        native_check_report();

    int bad = (memcmp(base + dst_va, exp_fb, span) != 0) ||
              (rd16(base, 0x4D7C1Cu) != exp_4d7c1c) ||
              (g_esp != exp_esp);
    if (bad) {
        (*err)++;
        if (*err <= 5) {
            fprintf(stderr,
                    "[NATIVE_CHECK FAIL] %s call #%llu: fb_diff=%d 4d7c1c=%u/%u esp=%08X/%08X\n",
                    name, (unsigned long long)*cnt,
                    memcmp(base + dst_va, exp_fb, span) != 0,
                    rd16(base, 0x4D7C1Cu), exp_4d7c1c,
                    g_esp, exp_esp);
            fflush(stderr);
        }
        memcpy(base + dst_va, exp_fb, span);
        wr16(base, 0x4D7C1Cu, exp_4d7c1c);
        g_esp = exp_esp;
    }

    free(pre_fb);
    free(exp_fb);
}

static void run_checked_37AD2(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    RecompRegFile pre_rf = g_recomp_rf;
    /* Paint pool + arrange globals live in [0x51F180 .. 0x54E398). */
    const uint32_t pool_va = 0x51F180u;
    const size_t   pool_sz = 0x54E398u - 0x51F180u;

    uint8_t *pre_pool = (uint8_t *)malloc(pool_sz);
    uint8_t *exp_pool = (uint8_t *)malloc(pool_sz);
    if (!pre_pool || !exp_pool) {
        free(pre_pool); free(exp_pool);
        sub_00037AD2_lifted();
        return;
    }
    memcpy(pre_pool, base + pool_va, pool_sz);

    sub_00037AD2_lifted();
    uint32_t exp_esp = g_esp;
    memcpy(exp_pool, base + pool_va, pool_sz);

    g_recomp_rf = pre_rf;
    memcpy(base + pool_va, pre_pool, pool_sz);

    native_sub_00037AD2();
    s_cnt_37AD2++;
    if (s_cnt_37AD2 == 1 || s_cnt_37AD2 == 100 || (s_cnt_37AD2 % 1000u) == 0u)
        native_check_report();

    int bad = (memcmp(base + pool_va, exp_pool, pool_sz) != 0) || (g_esp != exp_esp);
    if (bad) {
        s_err_37AD2++;
        if (s_err_37AD2 <= 5) {
            fprintf(stderr, "[NATIVE_CHECK FAIL] sub_00037AD2 call #%llu: pool_diff=%d esp=%08X/%08X\n",
                    (unsigned long long)s_cnt_37AD2,
                    memcmp(base + pool_va, exp_pool, pool_sz) != 0,
                    g_esp, exp_esp);
            fflush(stderr);
        }
        memcpy(base + pool_va, exp_pool, pool_sz);
        g_esp = exp_esp;
    }

    free(pre_pool);
    free(exp_pool);
}

void sub_0002F079(void)
{
    if (!s_native_inited) native_init_once();
    if (!s_native_enabled) { sub_0002F079_lifted(); return; }
    if (s_native_check) {
        run_checked_rle_blitter("sub_0002F079", sub_0002F079_lifted, native_sub_0002F079,
                                &s_cnt_2F079, &s_err_2F079, 1);
        return;
    }
    native_sub_0002F079();
}

void sub_0002D735(void)
{
    if (!s_native_inited) native_init_once();
    if (!s_native_enabled) { sub_0002D735_lifted(); return; }
    if (s_native_check) {
        run_checked_rle_blitter("sub_0002D735", sub_0002D735_lifted, native_sub_0002D735,
                                &s_cnt_2D735, &s_err_2D735, 0);
        return;
    }
    native_sub_0002D735();
}

void sub_00037AD2(void)
{
    if (!s_native_inited) native_init_once();
    if (!s_native_enabled) { sub_00037AD2_lifted(); return; }
    if (s_native_check) {
        run_checked_37AD2();
        return;
    }
    native_sub_00037AD2();
}

void sub_0002ECFD(void)
{
    if (!s_native_inited) native_init_once();
    if (!s_native_enabled) { sub_0002ECFD_lifted(); return; }
    if (s_native_check) {
        run_checked_raw_blitter("sub_0002ECFD", sub_0002ECFD_lifted, native_sub_0002ECFD,
                                &s_cnt_2ECFD, &s_err_2ECFD);
        return;
    }
    native_sub_0002ECFD();
}

void sub_0002D485(void)
{
    if (!s_native_inited) native_init_once();
    if (!s_native_enabled) { sub_0002D485_lifted(); return; }
    if (s_native_check) {
        run_checked_raw_blitter("sub_0002D485", sub_0002D485_lifted, native_sub_0002D485,
                                &s_cnt_2D485, &s_err_2D485);
        return;
    }
    native_sub_0002D485();
}

/* ============================================================================
 * 6. sub_00035F93 — paint_add_image_as_parent (rotation 0, inline bbox)
 *    Exact byte range: 0x00035F93 .. 0x00036138 (421 B, pure leaf)
 * ============================================================================ */

static inline uint32_t parity8_u32(uint32_t v)
{
    v &= 0xFFu;
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return (v & 1u) ^ 1u;
}

static void native_sub_00035F93(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    uint32_t eax = g_eax;
    uint32_t ebx = g_ebx;
    uint32_t ecx = g_ecx;
    uint32_t edx = g_edx;
    uint32_t esi = g_esi;
    uint32_t edi = g_edi;

    wr32(base, 0x54E3A4u, 0u);
    int16_t bp16 = (int16_t)((int8_t)((eax >> 8) & 0xFFu) + (int16_t)(uint16_t)edx);
    edx = ((uint32_t)(uint16_t)bp16 << 16) | (edx & 0xFFFFu);

    uint32_t ebp = rd32(base, 0x51F184u);
    if (ebp >= rd32(base, 0x51F17Cu)) {
        g_edx = edx;
        g_ebp = ebp;
        g_seh_ebp = ebp;
        g_eflags |= 1u;
        g_esp += 4u;
        return;
    }

    wr32(base, ebp, ebx);
    int16_t ax = (int16_t)(int8_t)(eax & 0xFFu);
    int16_t cx = (int16_t)(int8_t)(ecx & 0xFFu);
    int16_t si = (int16_t)((uint16_t)esi - 1u);
    int16_t di = (int16_t)(uint16_t)edi;
    { int16_t t = si; si = di; di = t; }
    { int16_t t = cx; cx = ax; ax = t; }
    si = (int16_t)(0 - si);
    cx = (int16_t)(0 - cx);
    ax = (int16_t)(ax + (int16_t)rd16(base, 0x501F04u));
    cx = (int16_t)(cx + (int16_t)rd16(base, 0x501F08u));
    ebx = (ebx & 0x1FFFFu) << 4;
    di = (int16_t)(di + ax);
    si = (int16_t)(si + cx);
    wr16(base, ebp + 0x0Cu, (uint16_t)di);
    wr32(base, ebp + 0x08u, edx);
    wr16(base, ebp + 0x0Eu, (uint16_t)si);

    di = (int16_t)(ax + cx);
    si = (int16_t)((int16_t)((int16_t)(0 - cx) + ax) >> 1);
    si = (int16_t)(si - (int16_t)(uint16_t)edx);
    wr16(base, ebp + 0x10u, (uint16_t)di);
    wr16(base, ebp + 0x12u, (uint16_t)si);

    di = (int16_t)(di + (int16_t)rd16(base, ebx + 0x74B638u));
    si = (int16_t)(si + (int16_t)rd16(base, ebx + 0x74B63Au));
    wr16(base, 0x54E398u, (uint16_t)di);
    wr16(base, 0x54E39Au, (uint16_t)si);

    int16_t right  = (int16_t)(di + (int16_t)rd16(base, ebx + 0x74B634u));
    int16_t bottom = (int16_t)(si + (int16_t)rd16(base, ebx + 0x74B636u));
    ebx = rd32(base, 0x86D608u);
    int16_t dpi_x = (int16_t)rd16(base, ebx + 4u);
    int16_t dpi_y = (int16_t)rd16(base, ebx + 6u);
    int16_t out_di = right;
    int16_t out_si = bottom;

    if (right <= dpi_x || bottom <= dpi_y) {
        goto fail_35F93;
    }
    out_di = (int16_t)(dpi_x + (int16_t)rd16(base, ebx + 8u));
    if (out_di <= di) {
        goto fail_35F93;
    }
    out_di = (int16_t)(dpi_y + (int16_t)rd16(base, ebx + 0x0Au));
    if (out_di <= si) {
        goto fail_35F93;
    }

    wr8(base, ebp + 0x16u, 0u);
    wr16(base, ebp + 0x04u, (uint16_t)ax);
    wr16(base, ebp + 0x06u, (uint16_t)cx);
    wr32(base, ebp + 0x18u, 0u);
    wr32(base, ebp + 0x1Cu, 0u);
    wr16(base, ebp + 0x24u, rd16(base, 0x501F0Cu));
    wr32(base, ebp + 0x28u, rd32(base, 0x501F10u));
    wr32(base, ebp + 0x2Cu, rd32(base, 0x501F14u));
    wr32(base, 0x54E3A4u, ebp);

    int16_t q16 = (int16_t)((uint16_t)ax - (uint16_t)cx);
    q16 = (int16_t)(q16 + 0x1000);
    if (q16 < 0) q16 = 0;
    uint32_t q32 = (uint32_t)((uint16_t)q16 >> 5);
    if (q32 > 0xFFu) q32 = 0xFFu;

    wr16(base, ebp + 0x14u, (uint16_t)q32);
    uint32_t prev_head = rd32(base, q32 * 4u + 0x54DF88u);
    wr32(base, q32 * 4u + 0x54DF88u, ebp);
    wr32(base, ebp + 0x20u, prev_head);
    if (q32 < rd32(base, 0x54E388u)) wr32(base, 0x54E388u, q32);
    if (q32 > rd32(base, 0x54E38Cu)) wr32(base, 0x54E38Cu, q32);
    wr32(base, 0x51F184u, ebp + 0x30u);

    g_eax = (eax & 0xFFFF0000u) | (uint16_t)ax;
    g_ebx = prev_head;
    g_ecx = (ecx & 0xFFFF0000u) | (uint16_t)cx;
    g_edx = edx;
    g_esi = (esi & 0xFFFF0000u) | (uint16_t)out_si;
    g_edi = q32;
    g_ebp = ebp;
    g_seh_ebp = ebp;
    g_eflags = (g_eflags & ~0x8C5u) |
               (parity8_u32((uint16_t)ax) ? 0x4u : 0u) |
               (((uint16_t)ax == 0u) ? 0x40u : 0u) |
               ((ax < 0) ? 0x80u : 0u);
    g_esp += 4u;
    return;

fail_35F93:
    g_eax = (eax & 0xFFFF0000u) | (uint16_t)ax;
    g_ebx = ebx;
    g_ecx = (ecx & 0xFFFF0000u) | (uint16_t)cx;
    g_edx = edx;
    g_esi = (esi & 0xFFFF0000u) | (uint16_t)out_si;
    g_edi = (edi & 0xFFFF0000u) | (uint16_t)out_di;
    g_ebp = ebp;
    g_seh_ebp = ebp;
    g_eflags |= 1u;
    g_esp += 4u;
}

/* ============================================================================
 * 7. sub_0003664B — paint_add_image_as_parent (rotation 0, separate bbox)
 *    Exact byte range: 0x0003664B .. 0x00036802 (439 B, pure leaf)
 * ============================================================================ */

static void native_sub_0003664B(void)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    uint32_t eax = g_eax;
    uint32_t ebx = g_ebx;
    uint32_t ecx = g_ecx;
    uint32_t edx = g_edx;
    uint32_t esi = g_esi;
    uint32_t edi = g_edi;

    wr32(base, 0x54E3A4u, 0u);
    int16_t bp16 = (int16_t)((int8_t)((eax >> 8) & 0xFFu) + (int16_t)rd16(base, 0x502478u));
    edx = ((uint32_t)(uint16_t)bp16 << 16) | (edx & 0xFFFFu);

    uint32_t ebp = rd32(base, 0x51F184u);
    if (ebp >= rd32(base, 0x51F17Cu)) {
        g_edx = edx;
        g_ebp = ebp;
        g_seh_ebp = ebp;
        g_eflags |= 1u;
        g_esp += 4u;
        return;
    }

    wr32(base, ebp, ebx);
    int16_t ax = (int16_t)(int8_t)(eax & 0xFFu);
    int16_t cx = (int16_t)(int8_t)(ecx & 0xFFu);
    { int16_t t = cx; cx = ax; ax = t; }
    cx = (int16_t)(0 - cx);
    ax = (int16_t)(ax + (int16_t)rd16(base, 0x501F04u));
    cx = (int16_t)(cx + (int16_t)rd16(base, 0x501F08u));
    uint32_t g1_off = (ebx & 0x1FFFFu) << 4;

    int16_t sx = (int16_t)(ax + cx);
    int16_t sy = (int16_t)((int16_t)((int16_t)(0 - cx) + ax) >> 1);
    sy = (int16_t)(sy - (int16_t)(uint16_t)edx);
    wr16(base, ebp + 0x10u, (uint16_t)sx);
    wr16(base, ebp + 0x12u, (uint16_t)sy);

    int16_t left = (int16_t)(sx + (int16_t)rd16(base, g1_off + 0x74B638u));
    int16_t top  = (int16_t)(sy + (int16_t)rd16(base, g1_off + 0x74B63Au));
    wr16(base, 0x54E398u, (uint16_t)left);
    wr16(base, 0x54E39Au, (uint16_t)top);

    int16_t right  = (int16_t)(left + (int16_t)rd16(base, g1_off + 0x74B634u));
    int16_t bottom = (int16_t)(top  + (int16_t)rd16(base, g1_off + 0x74B636u));
    ebx = rd32(base, 0x86D608u);
    int16_t dpi_x = (int16_t)rd16(base, ebx + 4u);
    int16_t dpi_y = (int16_t)rd16(base, ebx + 6u);
    int16_t out_ax = right;
    int16_t out_cx = bottom;

    if (right <= dpi_x || bottom <= dpi_y) {
        goto fail_3664B;
    }
    out_ax = (int16_t)(dpi_x + (int16_t)rd16(base, ebx + 8u));
    if (out_ax <= left) {
        goto fail_3664B;
    }
    out_ax = (int16_t)(dpi_y + (int16_t)rd16(base, ebx + 0x0Au));
    if (out_ax <= top) {
        goto fail_3664B;
    }

    uint16_t saved_dx = (uint16_t)edx;
    uint32_t edx_bb = (edx & 0xFFFF0000u) | rd16(base, 0x502478u);
    int16_t bb_cx = (int16_t)rd16(base, 0x502474u);
    int16_t bb_ax = (int16_t)rd16(base, 0x502476u);
    int16_t si = (int16_t)((uint16_t)esi - 1u);
    int16_t di = (int16_t)(uint16_t)edi;
    { int16_t t = si; si = di; di = t; }
    si = (int16_t)(0 - si);
    bb_cx = (int16_t)(0 - bb_cx);
    bb_ax = (int16_t)(bb_ax + (int16_t)rd16(base, 0x501F04u));
    bb_cx = (int16_t)(bb_cx + (int16_t)rd16(base, 0x501F08u));
    di = (int16_t)(di + bb_ax);
    si = (int16_t)(si + bb_cx);

    wr16(base, ebp + 0x0Cu, (uint16_t)di);
    wr32(base, ebp + 0x08u, edx_bb);
    wr16(base, ebp + 0x0Eu, (uint16_t)si);
    wr8(base, ebp + 0x16u, 0u);
    wr16(base, ebp + 0x04u, (uint16_t)bb_ax);
    wr16(base, ebp + 0x06u, (uint16_t)bb_cx);
    wr32(base, ebp + 0x18u, 0u);
    wr32(base, ebp + 0x1Cu, 0u);
    wr16(base, ebp + 0x24u, rd16(base, 0x501F0Cu));
    wr32(base, ebp + 0x28u, rd32(base, 0x501F10u));
    wr32(base, ebp + 0x2Cu, rd32(base, 0x501F14u));
    wr32(base, 0x54E3A4u, ebp);

    int16_t q16 = (int16_t)((uint16_t)bb_ax - (uint16_t)bb_cx);
    q16 = (int16_t)(q16 + 0x1000);
    if (q16 < 0) q16 = 0;
    uint32_t q32 = (uint32_t)((uint16_t)q16 >> 5);
    if (q32 > 0xFFu) q32 = 0xFFu;

    wr16(base, ebp + 0x14u, (uint16_t)q32);
    uint32_t prev_head = rd32(base, q32 * 4u + 0x54DF88u);
    wr32(base, q32 * 4u + 0x54DF88u, ebp);
    wr32(base, ebp + 0x20u, prev_head);
    if (q32 < rd32(base, 0x54E388u)) wr32(base, 0x54E388u, q32);
    if (q32 > rd32(base, 0x54E38Cu)) wr32(base, 0x54E38Cu, q32);
    wr32(base, 0x51F184u, ebp + 0x30u);

    g_eax = (eax & 0xFFFF0000u) | (uint16_t)bb_ax;
    g_ebx = prev_head;
    g_ecx = (ecx & 0xFFFF0000u) | (uint16_t)bb_cx;
    g_edx = (edx_bb & 0xFFFF0000u) | saved_dx;
    g_esi = (esi & 0xFFFF0000u) | (uint16_t)si;
    g_edi = q32;
    g_ebp = ebp;
    g_seh_ebp = ebp;
    g_eflags = (g_eflags & ~0x8C5u) |
               (parity8_u32((uint16_t)bb_ax) ? 0x4u : 0u) |
               (((uint16_t)bb_ax == 0u) ? 0x40u : 0u) |
               ((bb_ax < 0) ? 0x80u : 0u);
    g_esp += 4u;
    return;

fail_3664B:
    g_eax = (eax & 0xFFFF0000u) | (uint16_t)out_ax;
    g_ebx = ebx;
    g_ecx = (ecx & 0xFFFF0000u) | (uint16_t)out_cx;
    g_edx = edx;
    g_ebp = ebp;
    g_seh_ebp = ebp;
    g_eflags |= 1u;
    g_esp += 4u;
}

static void run_checked_paint_add(const char *name,
                                  void (*lifted_fn)(void),
                                  void (*native_fn)(void),
                                  uint64_t *cnt, uint64_t *err)
{
    uint8_t *const base = (uint8_t *)g_xbox_mem_offset;
    RecompRegFile pre_rf = g_recomp_rf;
    uint32_t pre_next = rd32(base, 0x51F184u);
    uint32_t pre_min  = rd32(base, 0x54E388u);
    uint32_t pre_max  = rd32(base, 0x54E38Cu);
    uint16_t pre_98   = rd16(base, 0x54E398u);
    uint16_t pre_9a   = rd16(base, 0x54E39Au);
    uint32_t pre_last = rd32(base, 0x54E3A4u);
    uint8_t  pre_ps[0x30];
    uint32_t pre_quads[256];
    memcpy(pre_ps, base + pre_next, sizeof(pre_ps));
    memcpy(pre_quads, base + 0x54DF88u, sizeof(pre_quads));

    lifted_fn();
    RecompRegFile exp_rf = g_recomp_rf;
    uint32_t exp_next = rd32(base, 0x51F184u);
    uint32_t exp_min  = rd32(base, 0x54E388u);
    uint32_t exp_max  = rd32(base, 0x54E38Cu);
    uint16_t exp_98   = rd16(base, 0x54E398u);
    uint16_t exp_9a   = rd16(base, 0x54E39Au);
    uint32_t exp_last = rd32(base, 0x54E3A4u);
    uint8_t  exp_ps[0x30];
    uint32_t exp_quads[256];
    memcpy(exp_ps, base + pre_next, sizeof(exp_ps));
    memcpy(exp_quads, base + 0x54DF88u, sizeof(exp_quads));

    /* Restore pre-state and run native. */
    g_recomp_rf = pre_rf;
    wr32(base, 0x51F184u, pre_next);
    wr32(base, 0x54E388u, pre_min);
    wr32(base, 0x54E38Cu, pre_max);
    wr16(base, 0x54E398u, pre_98);
    wr16(base, 0x54E39Au, pre_9a);
    wr32(base, 0x54E3A4u, pre_last);
    memcpy(base + pre_next, pre_ps, sizeof(pre_ps));
    memcpy(base + 0x54DF88u, pre_quads, sizeof(pre_quads));

    native_fn();
    (*cnt)++;
    if (*cnt == 1 || *cnt == 1000 || (*cnt % 25000u) == 0u)
        native_check_report();

    int bad = (g_eax != exp_rf.r_eax) || (g_ebx != exp_rf.r_ebx) ||
              (g_ecx != exp_rf.r_ecx) || (g_edx != exp_rf.r_edx) ||
              (g_esi != exp_rf.r_esi) || (g_edi != exp_rf.r_edi) ||
              (g_ebp != exp_rf.r_ebp) || (g_esp != exp_rf.r_esp) ||
              ((g_eflags & 1u) != (exp_rf.r_eflags & 1u)) ||
              (rd32(base, 0x51F184u) != exp_next) ||
              (rd32(base, 0x54E388u) != exp_min) ||
              (rd32(base, 0x54E38Cu) != exp_max) ||
              (rd16(base, 0x54E398u) != exp_98) ||
              (rd16(base, 0x54E39Au) != exp_9a) ||
              (rd32(base, 0x54E3A4u) != exp_last) ||
              (memcmp(base + pre_next, exp_ps, sizeof(exp_ps)) != 0) ||
              (memcmp(base + 0x54DF88u, exp_quads, sizeof(exp_quads)) != 0);
    if (bad) {
        (*err)++;
        if (*err <= 5) {
            fprintf(stderr,
                    "[NATIVE_CHECK FAIL] %s call #%llu: cf=%u/%u eax=%08X/%08X ebx=%08X/%08X "
                    "ecx=%08X/%08X edx=%08X/%08X esi=%08X/%08X edi=%08X/%08X ebp=%08X/%08X "
                    "ps_diff=%d q_diff=%d\n",
                    name, (unsigned long long)*cnt,
                    g_eflags & 1u, exp_rf.r_eflags & 1u,
                    g_eax, exp_rf.r_eax, g_ebx, exp_rf.r_ebx,
                    g_ecx, exp_rf.r_ecx, g_edx, exp_rf.r_edx,
                    g_esi, exp_rf.r_esi, g_edi, exp_rf.r_edi,
                    g_ebp, exp_rf.r_ebp,
                    memcmp(base + pre_next, exp_ps, sizeof(exp_ps)) != 0,
                    memcmp(base + 0x54DF88u, exp_quads, sizeof(exp_quads)) != 0);
            fflush(stderr);
        }
        g_recomp_rf = exp_rf;
        wr32(base, 0x51F184u, exp_next);
        wr32(base, 0x54E388u, exp_min);
        wr32(base, 0x54E38Cu, exp_max);
        wr16(base, 0x54E398u, exp_98);
        wr16(base, 0x54E39Au, exp_9a);
        wr32(base, 0x54E3A4u, exp_last);
        memcpy(base + pre_next, exp_ps, sizeof(exp_ps));
        memcpy(base + 0x54DF88u, exp_quads, sizeof(exp_quads));
    }
}

void sub_00035F93(void)
{
    if (!s_native_inited) native_init_once();
    if (!s_native_enabled) { sub_00035F93_lifted(); return; }
    if (s_native_check) {
        run_checked_paint_add("sub_00035F93", sub_00035F93_lifted, native_sub_00035F93,
                              &s_cnt_35F93, &s_err_35F93);
        return;
    }
    native_sub_00035F93();
}

void sub_0003664B(void)
{
    if (!s_native_inited) native_init_once();
    if (!s_native_enabled) { sub_0003664B_lifted(); return; }
    if (s_native_check) {
        run_checked_paint_add("sub_0003664B", sub_0003664B_lifted, native_sub_0003664B,
                              &s_cnt_3664B, &s_err_3664B);
        return;
    }
    native_sub_0003664B();
}
