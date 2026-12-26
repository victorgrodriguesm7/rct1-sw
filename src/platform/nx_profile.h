/*
 * rct1-sw — Console-guided sampling profiler (M7, RECOMP_NX_PROFILE=1).
 *
 * When RECOMP_NX_PROFILE=1 is enabled in sdmc:/switch/rct1sw/rct1sw_env.txt,
 * samples the active guest VA (g_recomp_cur_va) at 1 kHz on Horizon core 2,
 * tracks GPU draw/flip/texture-cache metrics, and periodically writes
 * sdmc:/switch/rct1sw/prof.bin + a top-12 summary to rct1sw.log.
 *
 * When disabled (default), incurs zero background threads and zero timer calls.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RCT1SW_NX_PROF_PATH "sdmc:/switch/rct1sw/prof.bin"

/* Active guest VA updated by RECOMP_ABI_CALL when RECOMP_NX_PROFILE_HOOK=1. */
extern volatile uint32_t g_recomp_cur_va;

void     rct1sw_nx_profile_init(void);
void     rct1sw_nx_profile_shutdown(void);
int      rct1sw_nx_profile_enabled(void);

/* Returns monotonic nanoseconds when profiling is enabled, 0 when disabled. */
uint64_t rct1sw_nx_profile_now_ns(void);

/* Record NV2A draw / flip metrics (no-op when profiling is disabled). */
void     rct1sw_nx_profile_record_draw(uint64_t elapsed_ns, uint32_t triangles);
void     rct1sw_nx_profile_record_flip(uint64_t elapsed_ns, uint64_t tex_hits, uint64_t tex_misses);

#ifdef __cplusplus
}
#endif
