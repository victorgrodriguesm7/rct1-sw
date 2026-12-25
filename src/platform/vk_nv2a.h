/* Vulkan NV2A render backend for rct1-sw (M3). */
#pragma once

#include <stdint.h>

/* Initialize Vulkan device, register Nv2aBackend with present_sync readback.
 * Returns 1 on success, 0 on failure (caller may fall back to CPU presenter). */
int      vk_nv2a_init(int enable_validation);
void     vk_nv2a_print_summary(void);
void     vk_nv2a_shutdown(void);
int      vk_nv2a_active(void);
uint32_t vk_nv2a_validation_errors(void);
uint32_t vk_nv2a_draw_count(void);
uint32_t vk_nv2a_clear_count(void);
uint32_t vk_nv2a_flip_count(void);
const char *vk_nv2a_device_name(void);
