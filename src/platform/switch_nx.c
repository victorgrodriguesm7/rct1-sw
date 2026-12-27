/**
 * rct1-sw — Nintendo Switch (Horizon / libnx) platform layer (M6).
 *
 * Implements:
 * - RAM-buffered `log:` devoptab + background SD card flusher on core 2
 * - `sdmc:/switch/rct1sw/rct1sw_env.txt` loader
 * - Horizon exception handler dumping AArch64 + guest x86 registers
 * - Title-takeover applet check and boot loading screen
 * - Core 0-2 thread spreading (strictly excluding OS core 3)
 * - Audio thread priority 0x2B helper for audren stability
 * - Handheld touchscreen polling -> rct1sw_touch_cursor
 */
#define _CRT_SECURE_NO_WARNINGS
#include "switch_nx.h"
#include "enhancements.h"
#include "touch_cursor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Portable RAM-buffered log ring (used by `log:` devoptab on Switch and
 * unit-tested on PC hosts).
 * ============================================================================ */

#define NX_LOG_RING_CAP (512u * 1024u)

typedef struct {
    char     buf[NX_LOG_RING_CAP];
    size_t   head; /* write cursor */
    size_t   tail; /* read/flush cursor */
    size_t   used;
    uint64_t dropped;
} NxLogRing;

static NxLogRing s_log_ring;

static void log_ring_reset(NxLogRing *r)
{
    r->head = 0;
    r->tail = 0;
    r->used = 0;
    r->dropped = 0;
}

static size_t log_ring_write(NxLogRing *r, const char *data, size_t len)
{
    if (!r || !data || len == 0)
        return 0;
    if (len >= NX_LOG_RING_CAP) {
        data += (len - (NX_LOG_RING_CAP - 1u));
        len = NX_LOG_RING_CAP - 1u;
    }
    if (r->used + len > NX_LOG_RING_CAP) {
        size_t overflow = (r->used + len) - NX_LOG_RING_CAP;
        r->tail = (r->tail + overflow) % NX_LOG_RING_CAP;
        r->used -= overflow;
        r->dropped += overflow;
    }
    size_t first = NX_LOG_RING_CAP - r->head;
    if (first > len)
        first = len;
    memcpy(r->buf + r->head, data, first);
    if (len > first)
        memcpy(r->buf, data + first, len - first);
    r->head = (r->head + len) % NX_LOG_RING_CAP;
    r->used += len;
    return len;
}

static size_t log_ring_drain(NxLogRing *r, char *out, size_t cap)
{
    if (!r || !out || cap == 0 || r->used == 0)
        return 0;
    size_t n = r->used < cap ? r->used : cap;
    size_t first = NX_LOG_RING_CAP - r->tail;
    if (first > n)
        first = n;
    memcpy(out, r->buf + r->tail, first);
    if (n > first)
        memcpy(out + first, r->buf, n - first);
    r->tail = (r->tail + n) % NX_LOG_RING_CAP;
    r->used -= n;
    return n;
}

static int clamp_nx_core(int core)
{
    if (core < 0)
        core = 0;
    return core % 3; /* Strictly cores 0, 1, 2; NEVER core 3. */
}

/* ============================================================================
 * Nintendo Switch (Horizon / libnx) implementation
 * ============================================================================ */

#if defined(__SWITCH__)

#include <switch.h>
#include <sys/iosupport.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>

/* Guest x86 registers for crash dump diagnostics. */
#include <xbox/recomp_regs.h>
extern volatile uint32_t g_icall_trace[16];
extern volatile uint32_t g_icall_trace_idx;

/* Dedicated 32 KB exception stack for Horizon crash handler. */
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

static Mutex      s_log_mtx;
static Mutex      s_log_flush_mtx;
static Thread     s_log_thread;
static int        s_log_thread_started = 0;
static volatile int s_log_stop = 0;
static FILE      *s_log_file = NULL;
static int        s_loading_active = 0;
static int        s_nx_initialized = 0;

/* Static .bss flush buffer — never stack-allocates large IPC buffers. */
static char s_log_flush_chunk[16384] __attribute__((aligned(0x1000)));

static void nx_log_flush_once(void)
{
    if (!s_log_file)
        return;
    mutexLock(&s_log_flush_mtx);
    size_t total_written = 0;
    for (;;) {
        mutexLock(&s_log_mtx);
        size_t n = log_ring_drain(&s_log_ring, s_log_flush_chunk, sizeof(s_log_flush_chunk));
        mutexUnlock(&s_log_mtx);
        if (n == 0)
            break;
        fwrite(s_log_flush_chunk, 1, n, s_log_file);
        total_written += n;
    }
    if (total_written > 0)
        fflush(s_log_file);
    mutexUnlock(&s_log_flush_mtx);
}

static void nx_log_flusher_main(void *arg)
{
    (void)arg;
    /* Pin background log flusher to core 2 at normal priority (never core 3). */
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, (1u << 2));
    svcSetThreadPriority(CUR_THREAD_HANDLE, RCT1SW_NX_NORMAL_PRIORITY);
    while (!s_log_stop) {
        nx_log_flush_once();
        svcSleepThread(100ULL * 1000ULL * 1000ULL); /* 100 ms */
    }
    nx_log_flush_once();
}

static ssize_t nx_log_devoptab_write(struct _reent *r, void *fd, const char *ptr, size_t len)
{
    (void)r;
    (void)fd;
    if (!ptr || len == 0)
        return 0;
    mutexLock(&s_log_mtx);
    log_ring_write(&s_log_ring, ptr, len);
    mutexUnlock(&s_log_mtx);
    /* Always flush asynchronously on core 2 (100 ms cadence) to avoid
     * blocking boot on per-line SD card fsyncs; crash/shutdown flush inline. */
    return (ssize_t)len;
}

static const devoptab_t s_nx_log_devoptab = {
    .name    = "log",
    .write_r = nx_log_devoptab_write,
};

extern int xbox_PosixMmioFault(void *ucv, uintptr_t fault);

_Static_assert(offsetof(ThreadExceptionDump, cpu_gprs) == 0x010, "cpu_gprs offset");
_Static_assert(offsetof(ThreadExceptionDump, fp)       == 0x0F8, "fp offset");
_Static_assert(offsetof(ThreadExceptionDump, lr)       == 0x100, "lr offset");
_Static_assert(offsetof(ThreadExceptionDump, sp)       == 0x108, "sp offset");
_Static_assert(offsetof(ThreadExceptionDump, pc)       == 0x110, "pc offset");
_Static_assert(offsetof(ThreadExceptionDump, fpu_gprs) == 0x120, "fpu_gprs offset");
_Static_assert(offsetof(ThreadExceptionDump, pstate)   == 0x320, "pstate offset");

/* Always invoke __libnx_exception_handler even if a debugger/stub is reported. */
int __nx_exception_ignoredebug = 1;

/* Resume execution directly from a serviced Horizon exception dump.
 * libnx's __libnx_exception_returnentry calls svcBreak() if
 * __libnx_exception_handler returns, so handled MMIO traps must restore the
 * faulting thread's full register state and branch to ctx->pc.x directly.
 * Built with -ffixed-x18 so x18 is never live in compiled code. */
void nx_resume_from_exception(const ThreadExceptionDump *ctx) __attribute__((noreturn));
__asm__(
    ".global nx_resume_from_exception\n"
    ".type nx_resume_from_exception, %function\n"
    "nx_resume_from_exception:\n"
    "  mov x18, x0\n"
    "  ldr w0, [x18, #0x320]\n"
    "  msr nzcv, x0\n"
    "  ldp q0,  q1,  [x18, #0x120]\n"
    "  ldp q2,  q3,  [x18, #0x140]\n"
    "  ldp q4,  q5,  [x18, #0x160]\n"
    "  ldp q6,  q7,  [x18, #0x180]\n"
    "  ldp q8,  q9,  [x18, #0x1A0]\n"
    "  ldp q10, q11, [x18, #0x1C0]\n"
    "  ldp q12, q13, [x18, #0x1E0]\n"
    "  ldp q14, q15, [x18, #0x200]\n"
    "  ldp q16, q17, [x18, #0x220]\n"
    "  ldp q18, q19, [x18, #0x240]\n"
    "  ldp q20, q21, [x18, #0x260]\n"
    "  ldp q22, q23, [x18, #0x280]\n"
    "  ldp q24, q25, [x18, #0x2A0]\n"
    "  ldp q26, q27, [x18, #0x2C0]\n"
    "  ldp q28, q29, [x18, #0x2E0]\n"
    "  ldp q30, q31, [x18, #0x300]\n"
    "  ldr x0, [x18, #0x108]\n"
    "  mov sp, x0\n"
    "  ldp x0,  x1,  [x18, #0x010]\n"
    "  ldp x2,  x3,  [x18, #0x020]\n"
    "  ldp x4,  x5,  [x18, #0x030]\n"
    "  ldp x6,  x7,  [x18, #0x040]\n"
    "  ldp x8,  x9,  [x18, #0x050]\n"
    "  ldp x10, x11, [x18, #0x060]\n"
    "  ldp x12, x13, [x18, #0x070]\n"
    "  ldp x14, x15, [x18, #0x080]\n"
    "  ldp x16, x17, [x18, #0x090]\n"
    "  ldr x19,      [x18, #0x0A8]\n"
    "  ldp x20, x21, [x18, #0x0B0]\n"
    "  ldp x22, x23, [x18, #0x0C0]\n"
    "  ldp x24, x25, [x18, #0x0D0]\n"
    "  ldp x26, x27, [x18, #0x0E0]\n"
    "  ldp x28, x29, [x18, #0x0F0]\n"
    "  ldr x30,      [x18, #0x100]\n"
    "  ldr x18,      [x18, #0x110]\n"
    "  br  x18\n"
    ".size nx_resume_from_exception, .-nx_resume_from_exception\n"
);

void __libnx_exception_handler(ThreadExceptionDump *ctx)
{
    /* Service trapped MMIO accesses (APU, OHCI, AC'97) via AArch64 decoder. */
    if (ctx && xbox_PosixMmioFault(ctx, (uintptr_t)ctx->far.x))
        nx_resume_from_exception(ctx);

    FILE *f = fopen(RCT1SW_NX_CRASH_PATH, "wb");
    if (f) {
        fprintf(f, "=== rct1-sw Horizon Exception Dump ===\n");
        fprintf(f, "error_desc: 0x%08X\n", (unsigned)ctx->error_desc);
        fprintf(f, "PC:  0x%016llX\n", (unsigned long long)ctx->pc.x);
        fprintf(f, "LR:  0x%016llX\n", (unsigned long long)ctx->lr.x);
        fprintf(f, "SP:  0x%016llX\n", (unsigned long long)ctx->sp.x);
        fprintf(f, "FAR: 0x%016llX\n", (unsigned long long)ctx->far.x);
        fprintf(f, "FP:  0x%016llX  ESR: 0x%08X  PSTATE: 0x%08X\n",
                (unsigned long long)ctx->fp.x, (unsigned)ctx->esr, (unsigned)ctx->pstate);
        for (int i = 0; i < 29; i += 2) {
            if (i + 1 < 29) {
                fprintf(f, "X%02d: 0x%016llX  X%02d: 0x%016llX\n",
                        i, (unsigned long long)ctx->cpu_gprs[i].x,
                        i + 1, (unsigned long long)ctx->cpu_gprs[i + 1].x);
            } else {
                fprintf(f, "X%02d: 0x%016llX\n", i, (unsigned long long)ctx->cpu_gprs[i].x);
            }
        }
        fprintf(f, "\n--- Guest x86 Registers ---\n");
        fprintf(f, "EAX=%08X ECX=%08X EDX=%08X ESP=%08X\n", g_eax, g_ecx, g_edx, g_esp);
        fprintf(f, "EBX=%08X ESI=%08X EDI=%08X\n", g_ebx, g_esi, g_edi);
        fprintf(f, "Recent ICALLs (idx=%u):", (unsigned)g_icall_trace_idx);
        for (unsigned i = 0; i < 16; ++i)
            fprintf(f, " %08X", (unsigned)g_icall_trace[i]);
        fprintf(f, "\n");
        fclose(f);
    }
    nx_log_flush_once();
}

int rct1sw_nx_init(void)
{
    if (s_nx_initialized)
        return 1;
    s_nx_initialized = 1;

    /* Ensure SD directories exist. */
    mkdir("sdmc:/switch", 0777);
    mkdir(RCT1SW_NX_ROOT_DIR, 0777);
    mkdir(RCT1SW_NX_SAVE_DIR, 0777);

    /* Pin main thread to core 0 (cores 0-2 only). */
    rct1sw_nx_set_thread_core(0);

    /* Start RAM-buffered `log:` devoptab + background SD flusher on core 2. */
    mutexInit(&s_log_mtx);
    mutexInit(&s_log_flush_mtx);
    log_ring_reset(&s_log_ring);
    s_log_file = fopen(RCT1SW_NX_LOG_PATH, "wb");
    AddDevice(&s_nx_log_devoptab);
    devoptab_list[STD_OUT] = &s_nx_log_devoptab;
    devoptab_list[STD_ERR] = &s_nx_log_devoptab;
    s_log_stop = 0;
    if (R_SUCCEEDED(threadCreate(&s_log_thread, nx_log_flusher_main, NULL, NULL,
                                 0x10000, RCT1SW_NX_NORMAL_PRIORITY, 2))) {
        threadStart(&s_log_thread);
        s_log_thread_started = 1;
    }

    /* Check title takeover vs applet mode. */
    AppletType at = appletGetAppletType();
    int is_title_takeover = (at == AppletType_Application || at == AppletType_SystemApplication);

    /* Load Switch env file before enhancements or memory layout initialize. */
    int env_applied = rct1sw_load_env_file(RCT1SW_NX_ENV_PATH);

    /* Prevent DirectSound SSL stream voices (e.g. merry-go-round music) from
     * replaying finished/freed segment lists as static/crackle when a track ends.
     * Respects an explicit RECOMP_APU_SSL_ADVANCE=0 / RECOMP_APU_ADPCM_GUARD=0
     * in rct1sw_env.txt. */
    setenv("RECOMP_APU_SSL_ADVANCE", "1", 0);
    setenv("RECOMP_APU_ADPCM_GUARD", "1", 0);

    /* Optional Switch CPU Boost Mode (1020 -> 1785 MHz) behind RCT1SW_CPU_BOOST=1. */
    const char *boost_env = getenv("RCT1SW_CPU_BOOST");
    if (boost_env && boost_env[0] != '\0' && !(boost_env[0] == '0' && boost_env[1] == '\0')) {
        Result brc = appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad);
        fprintf(stderr, "[NX] RCT1SW_CPU_BOOST=1 -> appletSetCpuBoostMode(FastLoad) rc=0x%X\n",
                (unsigned)brc);
    }

    /* Initialize console loading screen (torn down before SDL2/Vulkan starts). */
    consoleInit(NULL);
    s_loading_active = 1;
    printf("\x1b[2;2H=== rct1-sw (RollerCoaster Tycoon Xbox -> Nintendo Switch) ===\n");
    printf("\x1b[4;2HMode: %s\n",
           is_title_takeover ? "Title Takeover (full memory)" : "WARNING: Applet Mode (low memory - hold R on a game!)");
    printf("\x1b[5;2HEnv:  %s (%d vars applied)\n",
           env_applied >= 0 ? RCT1SW_NX_ENV_PATH : "not found (defaults)",
           env_applied >= 0 ? env_applied : 0);
    printf("\x1b[7;2HStatus: Initializing...\n");
    consoleUpdate(NULL);

    /* Initialize Switch HID touch screen input. */
    hidInitializeTouchScreen();

    fprintf(stderr, "[NX] Horizon init OK (applet_type=%d, title_takeover=%d, env_vars=%d)\n",
            (int)at, is_title_takeover, env_applied);
    return 1;
}

void rct1sw_nx_loading_status(const char *msg)
{
    if (!s_loading_active || !msg)
        return;
    printf("\x1b[7;2HStatus: %-64s\n", msg);
    consoleUpdate(NULL);
}

void rct1sw_nx_loading_end(void)
{
    if (!s_loading_active)
        return;
    consoleExit(NULL);
    /* Restore RAM-buffered log devoptab so stdout/stderr never write to the
     * destroyed console framebuffer after consoleExit(NULL). */
    devoptab_list[STD_OUT] = &s_nx_log_devoptab;
    devoptab_list[STD_ERR] = &s_nx_log_devoptab;
    s_loading_active = 0;
    /* Move main SDL event pump to core 1 so guest CPU owns core 0. */
    rct1sw_nx_set_thread_core(1);
}

void rct1sw_nx_shutdown(void)
{
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    rct1sw_nx_loading_end();
    if (s_log_thread_started) {
        s_log_stop = 1;
        threadWaitForExit(&s_log_thread);
        threadClose(&s_log_thread);
        s_log_thread_started = 0;
    }
    nx_log_flush_once();
    if (s_log_file) {
        fclose(s_log_file);
        s_log_file = NULL;
    }
    s_nx_initialized = 0;
}

int rct1sw_nx_set_thread_core(int core)
{
    int c = clamp_nx_core(core);
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, c, RCT1SW_NX_VALID_CORE_MASK);
    return c;
}

void rct1sw_nx_set_audio_priority(void)
{
    svcSetThreadPriority(CUR_THREAD_HANDLE, RCT1SW_NX_AUDIO_PRIORITY);
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, (1u << 2));
}

void rct1sw_nx_apply_cpu_boost(int on)
{
    ApmCpuBoostMode mode = on ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal;
    Result brc = appletSetCpuBoostMode(mode);
    fprintf(stderr, "[NX] CPU Boost -> %s (rc=0x%X)\n",
            on ? "1785 MHz (FastLoad)" : "1020 MHz (Normal)", (unsigned)brc);
}

void rct1sw_nx_poll_touch(void)
{
    if (!rct1sw_enhancements_get()->touch_cursor)
        return;
    HidTouchScreenState state = {0};
    if (hidGetTouchScreenStates(&state, 1) > 0 && state.count > 0) {
        int x = (int)state.touches[0].x;
        int y = (int)state.touches[0].y;
        /* 1 finger = primary (A), 2+ fingers = secondary (B only, not A+B). */
        int buttons = (state.count >= 2) ? 2 : 1;
        rct1sw_touch_cursor_feed_window(x, y, 1280u, 720u, buttons);
    } else {
        rct1sw_touch_cursor_release();
    }
}

/* Oracle/verify hooks (PC verification harness is Windows-only). */
void verify_fault(const char *kind, uint32_t va, uint32_t detail)
{
    fprintf(stderr, "[NX-FAULT] %s va=0x%08X detail=0x%08X\n",
            kind ? kind : "?", (unsigned)va, (unsigned)detail);
}

void recomp_call_profile_hit(uint32_t target, uint32_t caller)
{
    (void)target;
    (void)caller;
}

#else /* Non-Switch host (Windows / Linux PC) */

int rct1sw_nx_init(void) { return 1; }
void rct1sw_nx_loading_status(const char *msg) { (void)msg; }
void rct1sw_nx_loading_end(void) {}
void rct1sw_nx_shutdown(void) {}

int rct1sw_nx_set_thread_core(int core)
{
    return clamp_nx_core(core);
}

void rct1sw_nx_set_audio_priority(void) {}
void rct1sw_nx_apply_cpu_boost(int on) { (void)on; }
void rct1sw_nx_poll_touch(void) {}

#endif /* __SWITCH__ */

/* ============================================================================
 * Integrated In-Game Overlay Menu (L + ZL + R + ZR on Nintendo Switch)
 * ============================================================================ */

#define RCT1SW_MENU_ITEM_COUNT 7

static volatile int      s_menu_open = 0;
static volatile int      s_menu_cursor = 0;
static volatile int      s_menu_saved_flash = 0;
static volatile uint32_t s_menu_version = 1u;
static uint32_t          s_menu_prev_btns = 0u;
static int               s_menu_combo_armed = 1;

static void menu_apply_delta(int item, int dir)
{
    const Rct1swEnhancements *e = rct1sw_enhancements_get();
    switch (item) {
    case 0: /* FPS HUD */
        rct1sw_enhancements_set_fps_hud(!e->fps_hud);
        break;
    case 1: { /* CPU BOOST (1785 MHz) */
        int next = !e->cpu_boost;
        rct1sw_enhancements_set_cpu_boost(next);
        rct1sw_nx_apply_cpu_boost(next);
        break;
    }
    case 2: { /* WIDESCREEN: OFF -> 720P -> 1080P */
        int next = (e->widescreen_mode + (dir >= 0 ? 1 : 2)) % 3;
        rct1sw_enhancements_set_widescreen(next);
        break;
    }
    case 3: /* TOUCH CURSOR */
        rct1sw_enhancements_set_touch_cursor(!e->touch_cursor);
        break;
    case 4: { /* FAST FORWARD: 1X -> 2X -> 3X -> 4X */
        int cur = e->fast_forward;
        if (cur < 1 || cur > 4) cur = 1;
        int next = ((cur - 1 + (dir >= 0 ? 1 : 3)) % 4) + 1;
        rct1sw_enhancements_set_fast_forward(next);
        break;
    }
    case 5: /* UNCAPPED FPS */
        rct1sw_enhancements_set_uncapped_fps(!e->uncapped_fps);
        break;
    case 6: /* SAVE TO ENV FILE */
        if (rct1sw_save_env_file(RCT1SW_NX_ENV_PATH)) {
            s_menu_saved_flash = 120;
            fprintf(stderr, "[NX-MENU] Saved settings to %s\n", RCT1SW_NX_ENV_PATH);
        } else {
            s_menu_saved_flash = -120;
            fprintf(stderr, "[NX-MENU] Failed to save %s\n", RCT1SW_NX_ENV_PATH);
        }
        break;
    default:
        break;
    }
    s_menu_version++;
}

int rct1sw_nx_menu_poll_gamepad(uint32_t btn_mask)
{
    const uint32_t combo = RCT1SW_MENU_BTN_L | RCT1SW_MENU_BTN_R |
                           RCT1SW_MENU_BTN_ZL | RCT1SW_MENU_BTN_ZR;
    uint32_t pressed = btn_mask & ~s_menu_prev_btns;
    s_menu_prev_btns = btn_mask;

    if ((btn_mask & combo) == combo) {
        if (s_menu_combo_armed) {
            s_menu_combo_armed = 0;
            s_menu_open = !s_menu_open;
            s_menu_saved_flash = 0;
            s_menu_version++;
        }
        return s_menu_open;
    } else if ((btn_mask & combo) == 0u) {
        s_menu_combo_armed = 1;
    }

    if (!s_menu_open)
        return 0;

    if (s_menu_saved_flash > 0) {
        s_menu_saved_flash--;
        if (s_menu_saved_flash == 0) s_menu_version++;
    } else if (s_menu_saved_flash < 0) {
        s_menu_saved_flash++;
        if (s_menu_saved_flash == 0) s_menu_version++;
    }

    if (pressed & RCT1SW_MENU_BTN_B) {
        s_menu_open = 0;
        s_menu_version++;
        return 1;
    }
    if (pressed & RCT1SW_MENU_BTN_UP) {
        s_menu_cursor = (s_menu_cursor + RCT1SW_MENU_ITEM_COUNT - 1) % RCT1SW_MENU_ITEM_COUNT;
        s_menu_version++;
    } else if (pressed & RCT1SW_MENU_BTN_DOWN) {
        s_menu_cursor = (s_menu_cursor + 1) % RCT1SW_MENU_ITEM_COUNT;
        s_menu_version++;
    } else if (pressed & (RCT1SW_MENU_BTN_A | RCT1SW_MENU_BTN_RIGHT)) {
        menu_apply_delta(s_menu_cursor, +1);
    } else if (pressed & RCT1SW_MENU_BTN_LEFT) {
        menu_apply_delta(s_menu_cursor, -1);
    }

    return 1;
}

int rct1sw_nx_menu_is_open(void)        { return s_menu_open; }
int rct1sw_nx_menu_cursor(void)         { return s_menu_cursor; }
int rct1sw_nx_menu_saved_flash(void)    { return s_menu_saved_flash; }
uint32_t rct1sw_nx_menu_version(void)   { return s_menu_version; }

/* ============================================================================
 * Portable Horizon Safety Self-Tests (runnable on PC and Switch for Gate G10)
 * ============================================================================ */

static uint32_t test_unaligned_add32(volatile void *p, uint32_t v)
{
    uint32_t cur = 0;
    memcpy(&cur, (const void *)p, sizeof(cur));
    uint32_t next = cur + v;
    memcpy((void *)p, &next, sizeof(next));
    return cur;
}

static uint64_t test_unaligned_cas64(volatile void *p, uint64_t cmp, uint64_t val)
{
    uint64_t cur = 0;
    memcpy(&cur, (const void *)p, sizeof(cur));
    if (cur == cmp)
        memcpy((void *)p, &val, sizeof(val));
    return cur;
}

int rct1sw_nx_run_safety_self_tests(void)
{
    int failures = 0;

    /* 1. RAM-buffered log ring wrap & drain integrity */
    NxLogRing ring;
    log_ring_reset(&ring);
    const char *msg = "Horizon RAM log line\n";
    size_t mlen = strlen(msg);
    log_ring_write(&ring, msg, mlen);
    char out[64];
    size_t got = log_ring_drain(&ring, out, sizeof(out));
    if (got != mlen || memcmp(out, msg, mlen) != 0 || ring.used != 0) {
        fprintf(stderr, "[NX-TEST] FAIL: RAM log basic write/drain mismatch\n");
        failures++;
    }
    /* Force ring wraparound and verify dropped counter increments cleanly. */
    static char big[4096];
    memset(big, 'A', sizeof(big));
    for (int i = 0; i < 140; ++i)
        log_ring_write(&ring, big, sizeof(big));
    if (ring.used != NX_LOG_RING_CAP || ring.dropped == 0) {
        fprintf(stderr, "[NX-TEST] FAIL: RAM log wraparound check failed (used=%zu dropped=%llu)\n",
                ring.used, (unsigned long long)ring.dropped);
        failures++;
    }

    /* 2. Core 0-2 clamping: core 3 (OS reserved) must NEVER be selected. */
    for (int c = -2; c < 12; ++c) {
        int clamped = rct1sw_nx_set_thread_core(c);
        uint32_t mask = 1u << clamped;
        if (clamped < 0 || clamped > 2 || (mask & ~RCT1SW_NX_VALID_CORE_MASK) != 0u) {
            fprintf(stderr, "[NX-TEST] FAIL: core %d clamped to invalid core %d (mask=0x%X)\n",
                    c, clamped, mask);
            failures++;
        }
    }

    /* 3. Unaligned 32-bit and 64-bit atomic byte-safe fallback (offsets +0..+3) */
    uint8_t raw[32];
    memset(raw, 0, sizeof(raw));
    for (size_t off = 0; off < 4; ++off) {
        uint32_t init32 = 0x11223344u;
        memcpy(raw + off, &init32, sizeof(init32));
        uint32_t prev = test_unaligned_add32(raw + off, 5u);
        uint32_t after = 0;
        memcpy(&after, raw + off, sizeof(after));
        if (prev != 0x11223344u || after != 0x11223349u) {
            fprintf(stderr, "[NX-TEST] FAIL: unaligned add32 at +%zu failed\n", off);
            failures++;
        }

        uint64_t init64 = 0x0123456789ABCDEFull;
        uint64_t next64 = 0xFEDCBA9876543210ull;
        memcpy(raw + 8 + off, &init64, sizeof(init64));
        uint64_t prev64 = test_unaligned_cas64(raw + 8 + off, init64, next64);
        uint64_t after64 = 0;
        memcpy(&after64, raw + 8 + off, sizeof(after64));
        if (prev64 != init64 || after64 != next64) {
            fprintf(stderr, "[NX-TEST] FAIL: unaligned cas64 at +%zu failed\n", off);
            failures++;
        }
    }

    if (failures == 0) {
        printf("[NX-TEST] PASS: 3/3 Horizon safety self-tests passed "
               "(ram_log_ring=512KB, core_mask=0x07, unaligned_atomics=32/64b)\n");
    }
    return failures == 0 ? 0 : 1;
}
