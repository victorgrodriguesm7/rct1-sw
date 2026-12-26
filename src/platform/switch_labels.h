/**
 * rct1-sw — Optional Switch UI Button Labels & Neutral Storage Text (M5).
 *
 * Strictly gated behind RCT1SW_SWITCH_LABELS=1.
 * Every patch verifies the exact FNV-1a 64-bit hash of the original string
 * bytes in guest RAM before writing a NUL-terminated replacement of length
 * <= original length. When disabled (default), zero guest bytes are touched.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t    va;
    uint16_t    orig_len;
    uint64_t    expected_fnv1a64;
    const char *replacement;
} Rct1swLabelPatch;

/* Apply verified Switch label patches to guest RAM if RCT1SW_SWITCH_LABELS=1.
 * Returns number of strings patched (0 when disabled or hash mismatch). */
int rct1sw_switch_labels_apply(uint8_t *guest_ram_base, size_t ram_limit);

/* Expose patch table for self-tests and Gate G9 verification. */
const Rct1swLabelPatch *rct1sw_switch_labels_table(size_t *out_count);

/* Deterministic FNV-1a 64-bit helper used to verify original bytes. */
uint64_t rct1sw_fnv1a64(const void *data, size_t len);
