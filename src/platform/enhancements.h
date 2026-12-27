/**
 * rct1-sw — M5 Enhancement Configuration (Strictly A/B Gated).
 *
 * Every enhancement defaults to OFF (0 / 1x). When all flags are OFF,
 * simulation RAM digests remain bit-identical to the M2 oracle (Gate G9).
 *
 * Runtime switches (environment variables on PC, or sdmc:/switch/rct1sw/rct1sw_env.txt
 * on Nintendo Switch):
 *   RCT1SW_ENV_FILE        Optional path to KEY=VALUE env file (does not override set vars)
 *   RCT1SW_WIDESCREEN      0|off (default), 1|720p|handheld (1280x720), 2|1080p|docked (1920x1080)
 *   RCT1SW_SWITCH_LABELS   0 (default) | 1 (Switch +/-/R/storage UI wording patches)
 *   RCT1SW_JOYCON_PREVIEW  0 (default) | 1 (clean-room Joy-Con preview in tutorial)
 *   RCT1SW_TOUCH_CURSOR    0 (default) | 1 (touch/pointer -> virtual OHCI cursor input)
 *   RCT1SW_FAST_FORWARD    0|1 (default, 1x) | 2..4 (exact-tick clock multiplier)
 *   RCT1SW_UNCAPPED_FPS    0 (default) | 1 (disable present vsync; simulation tick stays exact)
 *   RCT1SW_FPS_HUD         0 (default) | 1 (on-screen current + 5s rolling avg FPS overlay)
 *   RCT1SW_CPU_BOOST       0 (default) | 1 (Switch ApmCpuBoostMode_FastLoad: 1785 MHz CPU)
 */
#pragma once

#include <stdint.h>

typedef enum {
    RCT1SW_WS_OFF   = 0,
    RCT1SW_WS_720P  = 1,
    RCT1SW_WS_1080P = 2
} Rct1swWidescreenMode;

typedef struct {
    int widescreen_mode;    /* Rct1swWidescreenMode (0 = OFF) */
    int switch_labels;      /* 0 = OFF, 1 = ON */
    int joycon_preview;     /* 0 = OFF, 1 = ON */
    int touch_cursor;       /* 0 = OFF, 1 = ON */
    int fast_forward;       /* 1 = OFF (1x), 2..4 = multiplier */
    int uncapped_fps;       /* 0 = OFF, 1 = ON */
    int fps_hud;            /* 0 = OFF, 1 = ON */
    int cpu_boost;          /* 0 = OFF, 1 = ON (Switch CPU boost toggle) */
} Rct1swEnhancements;

/* Load KEY=VALUE pairs from a text file (ignores comments/blanks; never overrides
 * already-set environment variables). Returns number of variables applied, or -1 if
 * the file could not be opened. */
int rct1sw_load_env_file(const char *path);

/* Parse RCT1SW_* environment variables into the global enhancement config.
 * Safe to call multiple times (re-reads current environment). */
void rct1sw_enhancements_init(void);

/* Read-only pointer to current enhancement configuration. */
const Rct1swEnhancements *rct1sw_enhancements_get(void);

/* Live setters for in-game overlay menu (all remain OFF by default for Gate G9). */
void rct1sw_enhancements_set_widescreen(int mode);
void rct1sw_enhancements_set_touch_cursor(int on);
void rct1sw_enhancements_set_fast_forward(int mult);
void rct1sw_enhancements_set_uncapped_fps(int on);
void rct1sw_enhancements_set_fps_hud(int on);
void rct1sw_enhancements_set_cpu_boost(int on);

/* Persist current RCT1SW_* settings to an env file (preserving any RECOMP_* lines).
 * Uses a static .bss buffer (Horizon IPC safe). Returns 1 on success, 0 on error. */
int rct1sw_save_env_file(const char *path);

/* Returns 1 if any enhancement is enabled, 0 if all are OFF (oracle-exact). */
int rct1sw_enhancements_any_enabled(void);

/* Print one-line summary of enhancement flags to stdout. */
void rct1sw_enhancements_log(void);

/* Preferred presentation window size for the active widescreen mode. */
void rct1sw_widescreen_target_size(uint32_t *out_w, uint32_t *out_h);

/* Compute aspect-preserving viewport inside a host window (no HUD distortion). */
void rct1sw_widescreen_viewport(uint32_t win_w, uint32_t win_h,
                                uint32_t src_w, uint32_t src_h,
                                int32_t *vp_x, int32_t *vp_y,
                                uint32_t *vp_w, uint32_t *vp_h);

/* Map host window/touch pixel coordinates into guest 640x480 coordinates.
 * Returns 1 if the point lies inside the active game viewport, 0 otherwise. */
int rct1sw_window_to_guest_coords(int32_t client_x, int32_t client_y,
                                  uint32_t win_w, uint32_t win_h,
                                  float *out_gx, float *out_gy);
