/**
 * rct1-sw — Optional Touch / Pointer Virtual Cursor Support (M5).
 *
 * Strictly gated behind RCT1SW_TOUCH_CURSOR=1.
 * Maps host touch/pointer coordinates into virtual OHCI USB gamepad Left-Stick
 * and A/B inputs without modifying any game simulation logic or guest RAM.
 */
#pragma once

#include <stdint.h>

/* Register window pointer callback and OHCI USB gamepad overlay if
 * RCT1SW_TOUCH_CURSOR=1. No-op when disabled. */
void rct1sw_touch_cursor_init(void);

/* Unregister callbacks and clear active touch state. */
void rct1sw_touch_cursor_shutdown(void);

/* Feed a normalized/guest-space pointer sample (x in [0,640), y in [0,480)).
 * Used directly by Switch handheld hidGetTouchScreenStates (M6) and by the
 * Win32 window pointer callback on PC. */
void rct1sw_touch_cursor_feed_guest(float gx, float gy, int active,
                                    int primary_down, int secondary_down);

/* Feed a raw host window client coordinate (mapped through the active
 * widescreen viewport to guest 640x480 space). */
void rct1sw_touch_cursor_feed_window(int32_t client_x, int32_t client_y,
                                     uint32_t win_w, uint32_t win_h,
                                     int buttons);

/* Signal that all fingers were lifted from the touchscreen. If a quick tap
 * was started before the cursor reached the target, the cursor finishes
 * travelling to the tapped point and pulses A (or B for 2-finger tap). */
void rct1sw_touch_cursor_release(void);

/* Pure deterministic proportional stick steering helper (unit-testable).
 * Xbox Left-Stick Y is positive UP; screen Y is positive DOWN. */
void rct1sw_touch_cursor_compute_stick(float cur_x, float cur_y,
                                       float target_x, float target_y,
                                       int16_t *out_lx, int16_t *out_ly);

/* Apply current touch state to a 20-byte Xbox XID report given read-only
 * guest cursor coordinates (cur_x, cur_y). Exposed for unit testing. */
void rct1sw_touch_cursor_apply_report(uint8_t report20[20],
                                      float cur_x, float cur_y);
