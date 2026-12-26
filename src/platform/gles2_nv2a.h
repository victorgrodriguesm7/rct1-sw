/* OpenGL ES 2.0 NV2A render backend for Nintendo Switch (M7). */
#pragma once

#include <stdint.h>

/* Register the OpenGL ES 2.0 NV2A backend with nv2a_pb_exec and enable
 * direct-GL window presentation in fb_present_sdl.c.
 * Returns 1 on success, 0 if unavailable (caller falls back to CPU presenter). */
int      gles2_nv2a_init(void);
void     gles2_nv2a_print_summary(void);
void     gles2_nv2a_shutdown(void);
int      gles2_nv2a_active(void);
uint32_t gles2_nv2a_draw_count(void);
uint32_t gles2_nv2a_clear_count(void);
uint32_t gles2_nv2a_flip_count(void);
const char *gles2_nv2a_device_name(void);
