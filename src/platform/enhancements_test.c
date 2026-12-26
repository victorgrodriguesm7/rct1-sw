/**
 * rct1-sw — M5 Enhancement Self-Test Suite (--test-enhancements).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "enhancements_test.h"
#include "enhancements.h"
#include "joycon_preview.h"
#include "switch_labels.h"
#include "touch_cursor.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "[ENH-TEST FAIL] %s\n", (msg)); \
        return 1; \
    } \
} while (0)

static int test_widescreen_math(void)
{
    int32_t vx = 0, vy = 0;
    uint32_t vw = 0, vh = 0;

    /* 1280x720 (handheld 16:9) must pillarbox 640x480 to exact 960x720 at x=160 */
    rct1sw_widescreen_viewport(1280u, 720u, 640u, 480u, &vx, &vy, &vw, &vh);
    CHECK(vx == 160 && vy == 0 && vw == 960u && vh == 720u, "720p viewport mismatch");

    /* 1920x1080 (docked 16:9) must pillarbox 640x480 to exact 1440x1080 at x=240 */
    rct1sw_widescreen_viewport(1920u, 1080u, 640u, 480u, &vx, &vy, &vw, &vh);
    CHECK(vx == 240 && vy == 0 && vw == 1440u && vh == 1080u, "1080p viewport mismatch");

    /* Inverse window->guest mapping: center of 1280x720 maps to ~(320, 240) */
    float gx = 0.0f, gy = 0.0f;
    CHECK(rct1sw_window_to_guest_coords(640, 360, 1280u, 720u, &gx, &gy) == 1, "center inside 720p");
    CHECK(fabsf(gx - 320.0f) < 1.0f && fabsf(gy - 240.0f) < 1.0f, "center guest coords");

    /* Pillar sidebar point (x=40 in 1280x720) must be rejected as outside viewport */
    CHECK(rct1sw_window_to_guest_coords(40, 360, 1280u, 720u, &gx, &gy) == 0, "pillar outside 720p");

    printf("[ENH-TEST] widescreen_math: PASS (720p=960x720@160,0 1080p=1440x1080@240,0)\n");
    return 0;
}

static int test_joycon_preview(const char *game_dir)
{
    uint32_t *buf = (uint32_t *)malloc(RCT1SW_TUT_CTRL_WIDTH * RCT1SW_TUT_CTRL_HEIGHT * sizeof(uint32_t));
    CHECK(buf != NULL, "alloc joycon preview buffer");

    rct1sw_joycon_render_preview(buf);

    uint32_t opaque_inside = 0;
    uint32_t opaque_outside = 0;
    uint32_t blue_px = 0;
    uint32_t red_px = 0;
    for (uint32_t y = 0; y < RCT1SW_TUT_CTRL_HEIGHT; ++y) {
        for (uint32_t x = 0; x < RCT1SW_TUT_CTRL_WIDTH; ++x) {
            uint32_t p = buf[(size_t)y * RCT1SW_TUT_CTRL_WIDTH + x];
            uint32_t a = (p >> 24) & 0xFFu;
            int in_box = (x >= 8u && x < 192u && y >= 24u && y < 168u);
            if (a > 0u) {
                if (in_box) {
                    ++opaque_inside;
                    uint32_t r = (p >> 16) & 0xFFu;
                    uint32_t g = (p >>  8) & 0xFFu;
                    uint32_t b =  p        & 0xFFu;
                    if (b > 160u && r < 60u) ++blue_px;
                    if (r > 180u && b < 80u && g < 100u) ++red_px;
                } else {
                    ++opaque_outside;
                }
            }
        }
    }
    CHECK(opaque_inside > 12000u, "joycon preview has sufficient coverage inside bbox");
    CHECK(opaque_outside == 0u, "joycon preview stays strictly inside tutTextures bbox");
    CHECK(blue_px > 1000u && red_px > 1000u, "joycon preview has both Neon Blue & Neon Red Joy-Cons");

    /* If local FooData/tutTextures.xpr exists, verify exact raw DXT3 hash match */
    int matched_disk = 0;
    if (game_dir && *game_dir) {
        char path[512];
        snprintf(path, sizeof(path), "%s/FooData/tutTextures.xpr", game_dir);
        FILE *f = fopen(path, "rb");
        if (f) {
            uint8_t hdr[12];
            if (fread(hdr, 1, sizeof(hdr), f) == sizeof(hdr) && memcmp(hdr, "XPR0", 4) == 0) {
                uint32_t hdr_size = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8) |
                                    ((uint32_t)hdr[10] << 16) | ((uint32_t)hdr[11] << 24);
                uint8_t *raw = (uint8_t *)malloc(RCT1SW_TUT_CTRL_BYTES);
                if (raw && fseek(f, (long)hdr_size, SEEK_SET) == 0 &&
                    fread(raw, 1, RCT1SW_TUT_CTRL_BYTES, f) == RCT1SW_TUT_CTRL_BYTES) {
                    CHECK(rct1sw_joycon_matches_tutorial_tex(256u, 256u, 0x0Eu, raw) == 1,
                          "tutTextures.xpr tex[0] raw hash match");
                    matched_disk = 1;
                }
                free(raw);
            }
            fclose(f);
        }
    }

    /* Verify clean-room virtual keyboard button icon patch (1024x512) */
    uint32_t *kbuf = (uint32_t *)malloc((size_t)RCT1SW_KEYB_TEX0_WIDTH * RCT1SW_KEYB_TEX0_HEIGHT * 4u);
    CHECK(kbuf != NULL, "alloc 1024x512 keyboard test buffer");
    for (size_t i = 0; i < (size_t)RCT1SW_KEYB_TEX0_WIDTH * RCT1SW_KEYB_TEX0_HEIGHT; ++i)
        kbuf[i] = 0xC3000000u;
    rct1sw_joycon_patch_keyboard_icons(kbuf);
    CHECK(kbuf[(size_t)360u * 1024u + 250u] == 0xC3000000u, "keyboard background preserved");
    {
        static const uint32_t k_cx[6] = { 104u, 424u, 83u, 206u, 326u, 465u };
        static const uint32_t k_cy[6] = { 355u, 355u, 397u, 397u, 398u, 398u };
        for (int i = 0; i < 6; ++i) {
            int lit = 0;
            for (uint32_t y = k_cy[i] - 8u; y <= k_cy[i] + 8u; ++y)
                for (uint32_t x = k_cx[i] - 8u; x <= k_cx[i] + 8u; ++x)
                    if (((kbuf[(size_t)y * 1024u + x] >> 16) & 0xFFu) > 200u)
                        ++lit;
            CHECK(lit > 10, "keyboard Switch button icon has crisp white glyph");
        }
    }
    free(kbuf);

    free(buf);
    printf("[ENH-TEST] joycon_preview: PASS (inside=%u outside=%u blue=%u red=%u xpr_match=%d keyb_icons=6)\n",
           opaque_inside, opaque_outside, blue_px, red_px, matched_disk);
    return 0;
}

static int test_touch_cursor(void)
{
    int16_t lx = 0, ly = 0;

    /* Within deadzone -> zero stick deflection */
    rct1sw_touch_cursor_compute_stick(320.0f, 240.0f, 321.0f, 240.5f, &lx, &ly);
    CHECK(lx == 0 && ly == 0, "touch deadzone produces zero stick");

    /* Target to the right and above -> +lx, +ly (Xbox +Y is up) */
    rct1sw_touch_cursor_compute_stick(320.0f, 240.0f, 400.0f, 160.0f, &lx, &ly);
    CHECK(lx == 32767 && ly == 32767, "touch right+up produces full +X/+Y stick");

    /* Target to the left and below -> -lx, -ly */
    rct1sw_touch_cursor_compute_stick(320.0f, 240.0f, 240.0f, 320.0f, &lx, &ly);
    CHECK(lx == -32767 && ly == -32767, "touch left+down produces full -X/-Y stick");

    /* Report application: primary click on target asserts A (report[4]=255) */
    uint8_t rep[20];
    memset(rep, 0, sizeof(rep));
    rct1sw_touch_cursor_feed_guest(320.0f, 240.0f, 1, 1, 0);
    rct1sw_touch_cursor_apply_report(rep, 322.0f, 239.0f);
    CHECK(rep[4] == 255u && rep[5] == 0u, "touch primary tap asserts A");

    /* Quick tap far from cursor: release before arrival still steers and pulses A on arrival */
    rct1sw_touch_cursor_shutdown();
    memset(rep, 0, sizeof(rep));
    rct1sw_touch_cursor_feed_guest(400.0f, 300.0f, 1, 1, 0);
    rct1sw_touch_cursor_release();
    rct1sw_touch_cursor_apply_report(rep, 200.0f, 300.0f);
    CHECK(rep[4] == 0u && rep[12] != 0u, "quick tap steers while travelling");
    memset(rep, 0, sizeof(rep));
    rct1sw_touch_cursor_apply_report(rep, 396.0f, 302.0f);
    CHECK(rep[4] == 255u, "quick tap pulses A upon reaching target");

    /* Secondary click asserts B (report[5]=255) */
    rct1sw_touch_cursor_shutdown();
    memset(rep, 0, sizeof(rep));
    rct1sw_touch_cursor_feed_guest(320.0f, 240.0f, 1, 0, 1);
    rct1sw_touch_cursor_apply_report(rep, 320.0f, 240.0f);
    CHECK(rep[5] == 255u, "touch secondary tap asserts B");

    rct1sw_touch_cursor_shutdown();
    printf("[ENH-TEST] touch_cursor: PASS (deadzone, +/-stick, A/B tap)\n");
    return 0;
}

static int test_switch_labels(const char *xbe_path)
{
    size_t count = 0;
    const Rct1swLabelPatch *tbl = rct1sw_switch_labels_table(&count);
    CHECK(tbl != NULL && count == 18u, "switch_labels table has 18 entries");

    for (size_t i = 0; i < count; ++i) {
        size_t rlen = strlen(tbl[i].replacement);
        CHECK(rlen > 0u && rlen <= tbl[i].orig_len, "replacement length <= orig_len");
    }

    /* If local rct_american.xbe exists, verify all 18 entries match exact FNV-1a64 hashes */
    int verified_xbe = 0;
    if (xbe_path && *xbe_path) {
        FILE *f = fopen(xbe_path, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            uint8_t *xbe = (sz > 0x200) ? (uint8_t *)malloc((size_t)sz) : NULL;
            if (xbe && fread(xbe, 1, (size_t)sz, f) == (size_t)sz) {
                uint32_t base = *(const uint32_t *)(xbe + 0x104);
                uint32_t nsec = *(const uint32_t *)(xbe + 0x11C);
                uint32_t sh_va = *(const uint32_t *)(xbe + 0x120);
                uint32_t sh_off = sh_va - base;
                for (size_t i = 0; i < count; ++i) {
                    const Rct1swLabelPatch *p = &tbl[i];
                    int found = 0;
                    for (uint32_t s = 0; s < nsec; ++s) {
                        uint32_t o = sh_off + s * 56u;
                        uint32_t va  = *(const uint32_t *)(xbe + o + 4u);
                        uint32_t roff = *(const uint32_t *)(xbe + o + 12u);
                        uint32_t rsz  = *(const uint32_t *)(xbe + o + 16u);
                        if (p->va >= va && p->va + p->orig_len < va + rsz) {
                            uint32_t foff = roff + (p->va - va);
                            CHECK(xbe[foff + p->orig_len] == 0u, "NUL terminator at orig_len");
                            CHECK(rct1sw_fnv1a64(xbe + foff, p->orig_len) == p->expected_fnv1a64,
                                  "switch_labels XBE FNV-1a64 match");
                            found = 1;
                            break;
                        }
                    }
                    CHECK(found == 1, "switch_labels VA mapped in XBE");
                    ++verified_xbe;
                }
            }
            free(xbe);
            fclose(f);
        }
    }

    printf("[ENH-TEST] switch_labels: PASS (entries=%zu xbe_verified=%d)\n", count, verified_xbe);
    return 0;
}

int rct1sw_run_enhancement_self_tests(const char *xbe_path, const char *game_dir)
{
    if (test_widescreen_math() != 0)
        return 1;
    if (test_joycon_preview(game_dir) != 0)
        return 1;
    if (test_touch_cursor() != 0)
        return 1;
    if (test_switch_labels(xbe_path) != 0)
        return 1;
    printf("[ENH-TEST PASS] All 4 enhancement subsystem suites verified.\n");
    return 0;
}
