/*
 * Consolidated per-thread guest x86 register file.
 *
 * Grouping eax..edi, ebp, seh_ebp, and eflags into a single 40-byte TLS
 * struct allows lifted functions (RECOMP_LOCAL_REGS=1) to resolve the TLS
 * base pointer once at function entry (`RecompRegFile *const _r_rf = &g_recomp_rf`)
 * instead of materializing 9 separate TLS offsets and spilling callee-saved
 * registers on soft-TP platforms (e.g. Nintendo Switch AArch64 `-mtp=soft`).
 */
#ifndef XBOX_RECOMP_REGS_H
#define XBOX_RECOMP_REGS_H

#include <stdint.h>

#ifndef RECOMP_TLS
#  if defined(_MSC_VER)
#    define RECOMP_TLS __declspec(thread)
#  elif defined(__GNUC__) || defined(__clang__)
#    define RECOMP_TLS __thread
#  else
#    define RECOMP_TLS _Thread_local
#  endif
#endif

typedef struct RecompRegFile {
    uint32_t r_eax, r_ecx, r_edx, r_esp;
    uint32_t r_ebx, r_esi, r_edi, r_ebp;
    uint32_t r_seh_ebp, r_eflags;
} RecompRegFile;

extern RECOMP_TLS RecompRegFile g_recomp_rf;

#ifndef RECOMP_NO_GLOBAL_REG_MACROS
#define g_eax     (g_recomp_rf.r_eax)
#define g_ecx     (g_recomp_rf.r_ecx)
#define g_edx     (g_recomp_rf.r_edx)
#define g_esp     (g_recomp_rf.r_esp)
#define g_ebx     (g_recomp_rf.r_ebx)
#define g_esi     (g_recomp_rf.r_esi)
#define g_edi     (g_recomp_rf.r_edi)
#define g_ebp     (g_recomp_rf.r_ebp)
#define g_seh_ebp (g_recomp_rf.r_seh_ebp)
#define g_eflags  (g_recomp_rf.r_eflags)
#endif

#endif /* XBOX_RECOMP_REGS_H */
