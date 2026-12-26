/**
 * rct1-sw — Optional Touch / Pointer Virtual Cursor Support (M5).
 */
#include "touch_cursor.h"
#include "enhancements.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <usb_gamepad.h>

extern ptrdiff_t xbox_GetMemoryOffset(void);

#if defined(_WIN32)
typedef void (*xbox_fb_pointer_cb_t)(int32_t x, int32_t y, uint32_t win_w, uint32_t win_h, int buttons);
extern void xbox_FramebufferWindowSetPointerCallback(xbox_fb_pointer_cb_t cb);
#endif

/* Read-only guest cursor coordinate VAs (640x480 screen pixels, verified in M2/M3). */
#define RCT1_GUEST_CURSOR_X_VA 0x0089DE78u
#define RCT1_GUEST_CURSOR_Y_VA 0x0089DE28u

static volatile int   s_touch_active = 0;
static volatile int   s_touch_primary = 0;
static volatile int   s_touch_secondary = 0;
static volatile float s_target_gx = 320.0f;
static volatile float s_target_gy = 240.0f;

static int16_t clamp_i16(float v)
{
    if (v > 32767.0f) return 32767;
    if (v < -32767.0f) return -32767;
    return (int16_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
}

void rct1sw_touch_cursor_compute_stick(float cur_x, float cur_y,
                                       float target_x, float target_y,
                                       int16_t *out_lx, int16_t *out_ly)
{
    const float deadzone = 2.0f;
    const float full_span = 48.0f;
    float dx = target_x - cur_x;
    float dy = target_y - cur_y;
    float dist = sqrtf(dx * dx + dy * dy);

    if (dist <= deadzone) {
        if (out_lx) *out_lx = 0;
        if (out_ly) *out_ly = 0;
        return;
    }

    float scale = 32767.0f / full_span;
    float fx = dx * scale;
    float fy = -dy * scale; /* Xbox stick +Y is up, screen +Y is down */
    if (out_lx) *out_lx = clamp_i16(fx);
    if (out_ly) *out_ly = clamp_i16(fy);
}

void rct1sw_touch_cursor_feed_guest(float gx, float gy, int active,
                                    int primary_down, int secondary_down)
{
    if (gx < 0.0f) gx = 0.0f;
    if (gx > 639.0f) gx = 639.0f;
    if (gy < 0.0f) gy = 0.0f;
    if (gy > 479.0f) gy = 479.0f;
    s_target_gx = gx;
    s_target_gy = gy;
    s_touch_primary = primary_down ? 1 : 0;
    s_touch_secondary = secondary_down ? 1 : 0;
    s_touch_active = active ? 1 : 0;
}

void rct1sw_touch_cursor_feed_window(int32_t client_x, int32_t client_y,
                                     uint32_t win_w, uint32_t win_h,
                                     int buttons)
{
    float gx = 320.0f, gy = 240.0f;
    if (!rct1sw_window_to_guest_coords(client_x, client_y, win_w, win_h, &gx, &gy)) {
        if (!buttons)
            s_touch_active = 0;
        return;
    }
    rct1sw_touch_cursor_feed_guest(gx, gy, 1, (buttons & 1) != 0, (buttons & 2) != 0);
}

void rct1sw_touch_cursor_apply_report(uint8_t report20[20],
                                      float cur_x, float cur_y)
{
    if (!report20 || !s_touch_active)
        return;
    if (cur_x < 0.0f || cur_x > 640.0f || cur_y < 0.0f || cur_y > 480.0f)
        return;

    int16_t phys_lx = (int16_t)((uint16_t)report20[12] | ((uint16_t)report20[13] << 8));
    int16_t phys_ly = (int16_t)((uint16_t)report20[14] | ((uint16_t)report20[15] << 8));
    /* Let physical left-stick input win if the player is actively deflecting it. */
    if (phys_lx > -4000 && phys_lx < 4000 && phys_ly > -4000 && phys_ly < 4000) {
        int16_t lx = 0, ly = 0;
        rct1sw_touch_cursor_compute_stick(cur_x, cur_y, s_target_gx, s_target_gy, &lx, &ly);
        report20[12] = (uint8_t)((uint16_t)lx & 0xFFu);
        report20[13] = (uint8_t)(((uint16_t)lx >> 8) & 0xFFu);
        report20[14] = (uint8_t)((uint16_t)ly & 0xFFu);
        report20[15] = (uint8_t)(((uint16_t)ly >> 8) & 0xFFu);
    }

    if (s_touch_primary) {
        float dx = s_target_gx - cur_x;
        float dy = s_target_gy - cur_y;
        if (dx * dx + dy * dy <= 144.0f) /* within 12 px of touched point */
            report20[4] = 255u; /* A button */
    }
    if (s_touch_secondary) {
        report20[5] = 255u; /* B button */
    }
}

static void touch_cursor_usb_overlay(int pad, uint8_t *report20)
{
    if (pad != 0 || !s_touch_active || !rct1sw_enhancements_get()->touch_cursor)
        return;
    ptrdiff_t mem_off = xbox_GetMemoryOffset();
    if (!mem_off)
        return;
    const uint8_t *ram = (const uint8_t *)(uintptr_t)mem_off;
    float cur_x = *(const float *)(ram + RCT1_GUEST_CURSOR_X_VA);
    float cur_y = *(const float *)(ram + RCT1_GUEST_CURSOR_Y_VA);
    rct1sw_touch_cursor_apply_report(report20, cur_x, cur_y);
}

void rct1sw_touch_cursor_init(void)
{
    if (!rct1sw_enhancements_get()->touch_cursor)
        return;
    s_touch_active = 0;
    s_touch_primary = 0;
    s_touch_secondary = 0;
    usb_gamepad_overlay = touch_cursor_usb_overlay;
#if defined(_WIN32)
    xbox_FramebufferWindowSetPointerCallback(rct1sw_touch_cursor_feed_window);
#endif
    printf("[ENH] touch_cursor: enabled (pointer/touch -> OHCI virtual stick + A/B)\n");
}

void rct1sw_touch_cursor_shutdown(void)
{
    s_touch_active = 0;
    s_touch_primary = 0;
    s_touch_secondary = 0;
    if (usb_gamepad_overlay == touch_cursor_usb_overlay)
        usb_gamepad_overlay = NULL;
#if defined(_WIN32)
    xbox_FramebufferWindowSetPointerCallback(NULL);
#endif
}
