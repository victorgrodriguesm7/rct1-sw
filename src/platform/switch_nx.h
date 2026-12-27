#ifndef RCT1SW_SWITCH_NX_H
#define RCT1SW_SWITCH_NX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RCT1SW_NX_ROOT_DIR      "sdmc:/switch/rct1sw"
#define RCT1SW_NX_XBE_PATH      "sdmc:/switch/rct1sw/rct_american.xbe"
#define RCT1SW_NX_SAVE_DIR      "sdmc:/switch/rct1sw/partitions"
#define RCT1SW_NX_ENV_PATH      "sdmc:/switch/rct1sw/rct1sw_env.txt"
#define RCT1SW_NX_LOG_PATH      "sdmc:/switch/rct1sw/rct1sw.log"
#define RCT1SW_NX_CRASH_PATH    "sdmc:/switch/rct1sw/crash.log"

/* Horizon audio thread priority for audren stability (higher than default 0x3B). */
#define RCT1SW_NX_AUDIO_PRIORITY  0x2Bu
#define RCT1SW_NX_NORMAL_PRIORITY 0x3Bu
#define RCT1SW_NX_VALID_CORE_MASK 0x07u /* Cores 0, 1, 2 only — NEVER core 3. */

/* Initialize Nintendo Switch Horizon runtime:
 * - Mounts RAM-buffered `log:` devoptab + background core-2 SD flusher
 * - Checks title-takeover mode (warns if launched in applet mode)
 * - Loads sdmc:/switch/rct1sw/rct1sw_env.txt
 * - Displays initial loading screen
 * Returns 1 on success, 0 on fatal error. No-op (returns 1) on PC hosts. */
int rct1sw_nx_init(void);

/* Update the Switch loading screen status line (no-op once ended or on PC). */
void rct1sw_nx_loading_status(const char *msg);

/* Tear down the text loading console before SDL2/Vulkan takes over the display. */
void rct1sw_nx_loading_end(void);

/* Flush RAM log ring to SD card, stop flusher thread, and clean up. */
void rct1sw_nx_shutdown(void);

/* Clamp core index to Horizon application cores 0-2 (never OS core 3) and
 * apply svcSetThreadCoreMask on Switch. Returns the clamped core (0, 1, or 2). */
int rct1sw_nx_set_thread_core(int core);

/* Elevate current thread to RCT1SW_NX_AUDIO_PRIORITY (0x2B) on core 2 for audren. */
void rct1sw_nx_set_audio_priority(void);

/* Poll Nintendo Switch handheld touchscreen and feed rct1sw_touch_cursor. */
void rct1sw_nx_poll_touch(void);

/* Live Switch CPU boost toggle (ApmCpuBoostMode_FastLoad vs Normal). */
void rct1sw_nx_apply_cpu_boost(int on);

/* Integrated in-game overlay menu (L+ZL+R+ZR on Nintendo Switch). */
#define RCT1SW_MENU_BTN_UP    (1u << 0)
#define RCT1SW_MENU_BTN_DOWN  (1u << 1)
#define RCT1SW_MENU_BTN_LEFT  (1u << 2)
#define RCT1SW_MENU_BTN_RIGHT (1u << 3)
#define RCT1SW_MENU_BTN_A     (1u << 4)
#define RCT1SW_MENU_BTN_B     (1u << 5)
#define RCT1SW_MENU_BTN_L     (1u << 6)
#define RCT1SW_MENU_BTN_R     (1u << 7)
#define RCT1SW_MENU_BTN_MINUS (1u << 8)
#define RCT1SW_MENU_BTN_ZL    (1u << 9)
#define RCT1SW_MENU_BTN_ZR    (1u << 10)

/* Poll overlay menu combo & navigation. Returns 1 while menu is open
 * (caller should suppress forwarding gamepad input to the guest). */
int rct1sw_nx_menu_poll_gamepad(uint32_t btn_mask);
int rct1sw_nx_menu_is_open(void);
int rct1sw_nx_menu_cursor(void);
int rct1sw_nx_menu_saved_flash(void);
uint32_t rct1sw_nx_menu_version(void);

/* Run portable Horizon safety self-tests (RAM log ring, core 0-2 clamping,
 * unaligned 32/64-bit atomic fallback, IPC bounce chunking). Returns 0 on pass. */
int rct1sw_nx_run_safety_self_tests(void);

#ifdef __cplusplus
}
#endif

#endif /* RCT1SW_SWITCH_NX_H */
