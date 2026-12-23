/**
 * rct1-sw — Manual override hook table and ICALL/UNIMPL diagnostics.
 *
 * Every hand-written override added here MUST have a matching entry in
 * config/overrides.json (enforced by Gate G3).
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <xbox/xboxrecomp.h>
#include "boot/verify.h"

extern RECOMP_TLS uint32_t g_esp;
extern ptrdiff_t g_xbox_mem_offset;

extern volatile uint32_t g_icall_trace[16];
extern volatile uint32_t g_icall_trace_idx;
extern volatile uint64_t g_icall_count;

typedef void (*recomp_func_t)(void);

recomp_func_t recomp_lookup_manual(uint32_t xbox_va)
{
    (void)xbox_va;
    return (recomp_func_t)0;
}

void recomp_icall_fail_log(uint32_t va)
{
    verify_fault("ICALL", va);
    static uint32_t printed = 0;
    printed++;
    if (printed <= 20 || (printed % 1000u) == 0u) {
        uint32_t ret = g_esp >= 0x1000u && g_esp <= 0x03FFFFFCu
                     ? *(uint32_t *)(g_xbox_mem_offset + g_esp) : 0;
        fprintf(stderr, "[ICALL] Unresolved VA 0x%08X (hit #%u, total icalls=%llu, stack top=0x%08X)\n",
                va, printed, (unsigned long long)g_icall_count, ret);
        fflush(stderr);
    }
}

void recomp_icall_not_code_log(uint32_t va)
{
    verify_fault("non-code", va);
    enum { SLOTS = 16 };
    static uint32_t seen[SLOTS];
    static uint64_t hits[SLOTS];
    static int count = 0;
    int i;

    for (i = 0; i < count; i++) {
        if (seen[i] == va)
            break;
    }
    if (i == count) {
        if (count == SLOTS)
            return;
        seen[count] = va;
        hits[count] = 0;
        count++;
    }
    hits[i]++;
    uint64_t n = hits[i];
    while (n >= 10 && n % 10 == 0)
        n /= 10;
    if (n != 1)
        return;

    fprintf(stderr, "[ICALL] target 0x%08X is not code -- skipped %llu time(s)\n",
            va, (unsigned long long)hits[i]);
    fflush(stderr);
}

void recomp_unimpl(const char *text, uint32_t va)
{
    verify_fault("untranslated", va);
    static int printed = 0;
    const char *trap = getenv("RECOMP_UNIMPL_TRAP");
    int stop = trap && *trap && *trap != '0';

    if (printed < 50 || stop) {
        printed++;
        fprintf(stderr, "[UNIMPL] untranslated instruction REACHED: `%s` at 0x%08X\n",
                text, va);
        fflush(stderr);
    }
    if (stop)
        abort();
}
