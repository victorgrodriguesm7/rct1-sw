/**
 * rct1-sw — Optional Switch UI Button Labels & Neutral Storage Text (M5).
 */
#include "switch_labels.h"
#include "enhancements.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#endif

uint64_t rct1sw_fnv1a64(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* Verified rct_american.xbe (sha256 f572a3cf...4999d) UI string sites.
 * Each replacement is strictly <= orig_len bytes and preserves format tokens. */
static const Rct1swLabelPatch s_label_patches[] = {
    /* .rdata tutorial / title prompts */
    { 0x004D4970u, 37u, 0x1A3860A6CC481025ULL, "Tutorial: Press + to take control" },
    { 0x004D4998u, 11u, 0xEF9F3AB145156050ULL, "Press +" },
    { 0x004D4C9Cu, 37u, 0x1A3860A6CC481025ULL, "Tutorial: Press + to take control" },
    { 0x004D4CC4u, 11u, 0xEF9F3AB145156050ULL, "Press +" },
    { 0x004D4DF0u, 37u, 0x1A3860A6CC481025ULL, "Tutorial: Press + to take control" },
    { 0x004D4E18u, 11u, 0xEF9F3AB145156050ULL, "Press +" },
    { 0x004D5110u, 37u, 0x1A3860A6CC481025ULL, "Tutorial: Press + to take control" },
    { 0x004D5138u, 11u, 0xEF9F3AB145156050ULL, "Press +" },

    /* .data pause / window button labels */
    { 0x004EDFD3u, 26u, 0xF181375CBEC11942ULL, "Press + to resume game" },
    { 0x004DD829u, 69u, 0xBB232F4CD73E0625ULL, "Window Title - Drag this to move window. Press R to close window." },

    /* .data neutral storage wording (replacing console/memory-unit wording) */
    { 0x004EE1AEu, 61u, 0x327FB6BBCD30A080ULL, "Not enough free storage space to save track data." },
    { 0x004EE255u, 56u, 0x0E0D4034EDF834F0ULL, "Not enough free storage space to save games." },
    { 0x004EE290u, 63u, 0x073D4F90D0B8174AULL, "Not enough free storage space to save games." },
    { 0x004EE2D0u, 53u, 0xBABE295EE872E95EULL, "Saving game. Please don't turn off your console." },
    { 0x004EE306u, 89u, 0x6FFF2C2DB630C08BULL, "Saving to storage \x84. Please do not remove storage or disconnect controllers." },
    { 0x004EE360u, 78u, 0x99FAD2435F799FE3ULL, "Loading game. Please do not remove storage or disconnect controllers." },
    { 0x004EE3C3u, 153u, 0xFD192F8640A4CAECULL, "Not enough free storage space to save games. Free ~ more blocks. Select YES to continue without saving or NO to free more space." },
    { 0x004EE5AAu, 86u, 0x32517707F7321D6DULL, ". Save failed. Use System Settings to remove the damaged game. Press A to continue." },
};

const Rct1swLabelPatch *rct1sw_switch_labels_table(size_t *out_count)
{
    if (out_count)
        *out_count = sizeof(s_label_patches) / sizeof(s_label_patches[0]);
    return s_label_patches;
}

int rct1sw_switch_labels_apply(uint8_t *guest_ram_base, size_t ram_limit)
{
    if (!rct1sw_enhancements_get()->switch_labels || !guest_ram_base)
        return 0;

    int patched = 0;
    size_t count = sizeof(s_label_patches) / sizeof(s_label_patches[0]);
    for (size_t i = 0; i < count; ++i) {
        const Rct1swLabelPatch *p = &s_label_patches[i];
        size_t rlen = strlen(p->replacement);
        if (rlen > p->orig_len)
            continue;
        if ((size_t)p->va + p->orig_len + 1u > ram_limit)
            continue;

        uint8_t *dst = guest_ram_base + p->va;
        if (dst[p->orig_len] != '\0')
            continue;
        if (rct1sw_fnv1a64(dst, p->orig_len) != p->expected_fnv1a64)
            continue;

#if defined(_WIN32)
        DWORD old_prot = 0;
        BOOL unprot = VirtualProtect(dst, (SIZE_T)p->orig_len + 1u, PAGE_READWRITE, &old_prot);
#endif
        memcpy(dst, p->replacement, rlen);
        memset(dst + rlen, 0, (size_t)p->orig_len + 1u - rlen);
#if defined(_WIN32)
        if (unprot)
            VirtualProtect(dst, (SIZE_T)p->orig_len + 1u, old_prot, &old_prot);
#endif
        ++patched;
    }

    printf("[ENH] switch_labels: patched %d/%zu verified UI strings\n", patched, count);
    return patched;
}
