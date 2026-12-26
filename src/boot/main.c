/**
 * rct1-sw — headless PC host boot harness.
 *
 * Target: RollerCoaster Tycoon (Original Xbox, Title ID 4947002E, XDK 1.0.5233)
 * Primary XBE: rct_american.xbe (base 0x00010000, retail entry 0x001910C2)
 */

#if defined(_WIN32)
#include <windows.h>
#include <dbghelp.h>
#endif
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <xbox/xboxrecomp.h>
#include <nv2a_backend.h>
#include <ohci.h>
#include <usb_gamepad.h>
#include "platform/vk_nv2a.h"
#include "platform/gles2_nv2a.h"
#include "platform/enhancements.h"
#include "platform/enhancements_test.h"
#include "platform/nx_profile.h"
#include "platform/switch_labels.h"
#include "platform/switch_nx.h"
#include "platform/touch_cursor.h"
#if defined(_WIN32)
#include "verify.h"
#endif

#define RCT1_ENTRY_VA   0x001910C2u
#if defined(__SWITCH__)
#define RCT1_XBE_PATH   RCT1SW_NX_XBE_PATH
#define RCT1_GAME_DIR   RCT1SW_NX_ROOT_DIR
#define RCT1_SAVE_DIR   RCT1SW_NX_SAVE_DIR
#else
#define RCT1_XBE_PATH   "work\\Rollercoaster Tycoon\\rct_american.xbe"
#define RCT1_GAME_DIR   "work\\Rollercoaster Tycoon"
#define RCT1_SAVE_DIR   "work\\partitions"
#endif

static void rct1_setenv(const char *k, const char *v)
{
#if defined(_WIN32)
    _putenv_s(k, v);
#else
    setenv(k, v, 1);
#endif
}

static bool rct1_has_env(const char *k)
{
#if defined(_WIN32)
    return GetEnvironmentVariableA(k, NULL, 0) != 0;
#else
    return getenv(k) != NULL;
#endif
}

/* Global guest CPU state defined in xbox_memory_layout.c */
extern RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
extern RECOMP_TLS uint32_t g_ebx, g_esi, g_edi;
extern RECOMP_TLS uint32_t g_seh_ebp;
extern ptrdiff_t g_xbox_mem_offset;

/* Generated dispatch table and entry point (from gen/) */
extern int recomp_dispatch_init(void);
extern void xbe_entry_point(void);
extern void xbox_path_init(const char *game_dir, const char *save_dir);
typedef struct MCPXAPUState MCPXAPUState;
extern MCPXAPUState *g_apu_state;
extern MCPXAPUState *mcpx_apu_init_standalone(uint8_t *ram);
extern void mcpx_apu_shutdown(MCPXAPUState *apu);
extern void xbox_FramebufferWindowSetPreferredSize(uint32_t w, uint32_t h);

static BOOL load_xbe(const char *path, void **out_data, size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "[BOOT] Cannot open XBE: %s\n", path);
        return FALSE;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return FALSE;
    }
    long size = ftell(f);
    if (size <= 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return FALSE;
    }
    void *data = malloc((size_t)size);
    if (!data) {
        fclose(f);
        return FALSE;
    }
    if (fread(data, 1, (size_t)size, f) != (size_t)size) {
        free(data);
        fclose(f);
        return FALSE;
    }
    fclose(f);
    *out_data = data;
    *out_size = (size_t)size;
    return TRUE;
}

#if defined(_WIN32)
static LONG CALLBACK veh_handler(PEXCEPTION_POINTERS ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        uintptr_t fault_addr = ep->ExceptionRecord->ExceptionInformation[1];
        if (xbox_VehMmioFault(ep))
            return EXCEPTION_CONTINUE_EXECUTION;

        fprintf(stderr, "[CRASH] Access violation at RIP=0x%llX base=%p fault=0x%llX (%s)\n",
                (unsigned long long)ep->ContextRecord->Rip,
                (void *)GetModuleHandleW(NULL),
                (unsigned long long)fault_addr,
                ep->ExceptionRecord->ExceptionInformation[0] ? "write" : "read");
        fprintf(stderr, "  eax=%08X ecx=%08X edx=%08X esp=%08X ebx=%08X esi=%08X edi=%08X\n",
                g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi);
        fflush(stderr);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

#if !defined(_WIN32)
extern int xbox_HostWindowMain(int (*guest_main)(void));
extern RECOMP_TLS uint32_t g_fs_base;
static int s_nx_guest_runner(void)
{
    /* Pin lifted x86 guest CPU thread to core 0 (NV2A/GLES2 on core 1, APU/audren on core 2). */
    rct1sw_nx_set_thread_core(0);
    /* xbox_HostWindowMain spawns a fresh pthread for the guest; initialize
     * per-thread guest stack and TIB base on this thread before entry. */
    g_esp = XBOX_STACK_TOP;
    g_fs_base = XBOX_TIB_MAIN;
    printf("[BOOT] Entering lifted guest entry xbe_entry_point (0x%08X, ESP=0x%08X)\n",
           RCT1_ENTRY_VA, g_esp);
    xbe_entry_point();
    return 0;
}
#endif

int main(int argc, char **argv)
{
    const char *xbe_path = RCT1_XBE_PATH;
    const char *game_dir = RCT1_GAME_DIR;
    bool dry_run = false;
    bool test_enhancements = false;
    bool test_nx_safety = false;
    const char *scenario = NULL;
    bool probe = false;
    const char *renderer = getenv("RCT1SW_RENDERER");
    const char *dump_frames = NULL;
    const char *dump_audio = NULL;
    bool vk_validation = getenv("RCT1SW_VK_VALIDATION") != NULL;

    rct1sw_nx_init();

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dry-run") == 0) {
            dry_run = true;
        } else if (strcmp(argv[i], "--test-enhancements") == 0) {
            test_enhancements = true;
        } else if (strcmp(argv[i], "--test-nx-safety") == 0) {
            test_nx_safety = true;
        } else if (strcmp(argv[i], "--xbe") == 0 && i + 1 < argc) {
            xbe_path = argv[++i];
        } else if (strcmp(argv[i], "--game-dir") == 0 && i + 1 < argc) {
            game_dir = argv[++i];
        } else if ((!strcmp(argv[i], "--verify") || !strcmp(argv[i], "--probe")) && i + 1 < argc) {
            probe = !strcmp(argv[i], "--probe");
            scenario = argv[++i];
        } else if (strcmp(argv[i], "--renderer") == 0 && i + 1 < argc) {
            renderer = argv[++i];
        } else if (strcmp(argv[i], "--dump-frames") == 0 && i + 1 < argc) {
            dump_frames = argv[++i];
        } else if (strcmp(argv[i], "--dump-audio") == 0 && i + 1 < argc) {
            dump_audio = argv[++i];
        } else if (strcmp(argv[i], "--vk-validation") == 0) {
            vk_validation = true;
        } else {
            fprintf(stderr, "Usage: rct1sw [--dry-run | --test-enhancements | --test-nx-safety | --verify ID | --probe ID] "
                    "[--renderer vulkan|gles2|cpu] [--dump-frames DIR] [--dump-audio WAV] [--vk-validation] "
                    "[--xbe FILE --game-dir DIR]\n");
            rct1sw_nx_shutdown();
            return 2;
        }
    }

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    printf("=== rct1-sw (RollerCoaster Tycoon Xbox Static Recomp) ===\n");
    rct1sw_enhancements_init();
    rct1sw_enhancements_log();
    rct1sw_nx_profile_init();

    if (test_nx_safety) {
        int rc = rct1sw_nx_run_safety_self_tests();
        rct1sw_nx_shutdown();
        return rc;
    }

    if (test_enhancements) {
        int rc = rct1sw_run_enhancement_self_tests(xbe_path, game_dir);
        rct1sw_nx_shutdown();
        return rc;
    }

#if defined(_WIN32)
    SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME);
    SymInitialize(GetCurrentProcess(), NULL, TRUE);
    AddVectoredExceptionHandler(1, veh_handler);
#endif

    if (dry_run) {
        if (!recomp_dispatch_init()) {
            fprintf(stderr, "[BOOT] recomp_dispatch_init failed\n");
            rct1sw_nx_shutdown();
            return 1;
        }
        printf("[BOOT] dry-run OK (entry=0x%08X, dispatch initialized)\n", RCT1_ENTRY_VA);
        rct1sw_nx_shutdown();
        return 0;
    }

    rct1sw_nx_loading_status("Loading rct_american.xbe...");
    void *xbe_data = NULL;
    size_t xbe_size = 0;
    if (!load_xbe(xbe_path, &xbe_data, &xbe_size)) {
        rct1sw_nx_shutdown();
        return 1;
    }

#if defined(_WIN32)
    if (scenario) {
        if (dump_frames)
            verify_set_dump_frames_dir(dump_frames);
        if (dump_audio)
            verify_set_dump_audio_path(dump_audio);
        if (!verify_init(scenario, probe, xbe_data, xbe_size, game_dir)) {
            free(xbe_data);
            return 2;
        }
    }
#else
    (void)probe;
    (void)dump_audio;
#endif
    bool interactive = (scenario == NULL);
    bool want_pb = interactive || (dump_frames != NULL) || (renderer != NULL);
    bool want_vulkan = false;
    bool want_gles2 = false;
    if (renderer) {
        if (strcmp(renderer, "vulkan") == 0) {
            want_vulkan = true;
        } else if (strcmp(renderer, "gles2") == 0) {
            want_gles2 = true;
        } else if (strcmp(renderer, "cpu") != 0) {
            fprintf(stderr, "[BOOT] Unknown renderer '%s' (expected vulkan, gles2, or cpu)\n", renderer);
            free(xbe_data);
            rct1sw_nx_profile_shutdown();
            rct1sw_nx_shutdown();
            return 2;
        }
    } else if (interactive) {
#if defined(__SWITCH__)
        want_gles2 = true; /* Default to hardware Tegra X1 GLES2 backend on Switch */
#else
        want_vulkan = true;
#endif
    }

    /* These toolkit options must be set before the memory and IRQ threads start. */
    rct1_setenv("RECOMP_XBE_STACK", "1");
    rct1_setenv("RECOMP_HEAP_RECLAIM", "1");
    /* OHCI's physical addresses must distinguish the image from DMA blocks. */
    rct1_setenv("RECOMP_CONTIG_AVOID_IMAGE", "1");
    rct1_setenv("RECOMP_TITLE_KEVENTS", "1");
    rct1_setenv("RECOMP_RETAIL_HANDLES", "1");
    rct1_setenv("RECOMP_RETAIL_VM", "1");
    rct1_setenv("RECOMP_RETAIL_CONTIG", "1");
    if (scenario && !rct1_has_env("RECOMP_RETAIL_LAUNCH_STACK"))
        rct1_setenv("RECOMP_RETAIL_LAUNCH_STACK", "1");
    /* Verification hashes the guest's critical-section headers and lock state. */
    if (scenario && !rct1_has_env("RECOMP_CS_MODE"))
        rct1_setenv("RECOMP_CS_MODE", "guest");
    rct1_setenv("RECOMP_DISPATCH_GATE", "1");
    rct1_setenv("RECOMP_VBLANK", "paced");
    if (interactive) {
        const Rct1swEnhancements *enh = rct1sw_enhancements_get();
        rct1_setenv("RECOMP_PB_EXEC", "1");
        if (!rct1_has_env("RECOMP_FB_WINDOW"))
            rct1_setenv("RECOMP_FB_WINDOW", "1");
        if (!rct1_has_env("RECOMP_D3D_PRESENT"))
            rct1_setenv("RECOMP_D3D_PRESENT", "1");
        if (enh->widescreen_mode != RCT1SW_WS_OFF) {
            uint32_t ww = 640u, wh = 480u;
            rct1sw_widescreen_target_size(&ww, &wh);
            xbox_FramebufferWindowSetPreferredSize(ww, wh);
        }
        if ((enh->uncapped_fps || enh->fast_forward > 1) &&
            !rct1_has_env("RECOMP_PRESENT_VSYNC")) {
            rct1_setenv("RECOMP_PRESENT_VSYNC", "0");
        }
        if (enh->fast_forward > 1)
            xbox_SetTickClockScale((uint32_t)enh->fast_forward);
        rct1_setenv("RECOMP_USB", "1");
        rct1_setenv("RECOMP_KEYBOARD", "1");
        usb_gamepad_set_original_model(1);
    } else {
        if (want_pb)
            rct1_setenv("RECOMP_PB_EXEC", "1");
        if (!probe || strcmp(scenario, "boot_to_title") != 0) {
            rct1_setenv("RECOMP_USB", "1");
            usb_gamepad_set_original_model(1);
        }
    }
    rct1_setenv("RECOMP_AC97_READY", "1");
    if (!interactive && !rct1_has_env("RECOMP_MUTE"))
        rct1_setenv("RECOMP_MUTE", "1");
    if (!rct1_has_env("RECOMP_SAVE_DIR"))
        rct1_setenv("RECOMP_SAVE_DIR", "");

    rct1sw_nx_loading_status("Mapping 64 MB Xbox guest RAM...");
    if (!xbox_MemoryLayoutInit(xbe_data, xbe_size)) {
        fprintf(stderr, "[BOOT] xbox_MemoryLayoutInit failed\n");
        free(xbe_data);
        rct1sw_nx_shutdown();
        return 1;
    }
    g_xbox_mem_offset = xbox_GetMemoryOffset();

    /* Apply optional Switch UI wording patches ONLY when RCT1SW_SWITCH_LABELS=1. */
    if (rct1sw_enhancements_get()->switch_labels)
        rct1sw_switch_labels_apply((uint8_t *)xbox_GetMemoryBase(), 64u * 1024u * 1024u);
    if (interactive && rct1sw_enhancements_get()->touch_cursor)
        rct1sw_touch_cursor_init();

    if (dump_frames)
        nv2a_pb_enable_frame_capture(1);
    if (want_gles2) {
        rct1_setenv("RECOMP_STRIP_ALT_WINDING", "1");
        if (!gles2_nv2a_init()) {
            fprintf(stderr, "[BOOT] GLES2 unavailable; falling back to CPU presenter\n");
        }
    } else if (want_vulkan) {
        rct1_setenv("RECOMP_STRIP_ALT_WINDING", "1");
        if (!vk_nv2a_init(vk_validation ? 1 : 0)) {
            if (!interactive) {
                fprintf(stderr, "[BOOT] Vulkan renderer requested but failed to initialize\n");
                xbox_MemoryLayoutShutdown();
                free(xbe_data);
                rct1sw_nx_shutdown();
                return 1;
            }
            fprintf(stderr, "[BOOT] Vulkan unavailable; falling back to CPU presenter\n");
        }
    }
    if (interactive) {
        printf("[INPUT] OHCI USB pad active (Gamepad + Keyboard: Arrows=D-Pad, WASD=LStick, "
               "Enter=START, Backspace=BACK, Z/X/C/V=A/B/X/Y, Q/E=White/Black, 1/2=LT/RT, F11=Fullscreen)\n");
    }

    /* Headless GPU completion. XDK polls the fence through the device
     * pointer at 0x003AD501 and again in the loop at 0x003AD600. */
    if (xbox_Nv2aMirrorFence(0x003B5E48u, 0x2Cu, 0x30u) < 0) {
        fprintf(stderr, "[BOOT] Cannot register NV2A completion fence\n");
        xbox_MemoryLayoutShutdown();
        free(xbe_data);
        rct1sw_nx_shutdown();
        return 1;
    }

    rct1sw_nx_loading_status("Initializing MCPX APU & Xbox kernel HLE...");
    g_apu_state = mcpx_apu_init_standalone((uint8_t *)xbox_GetMemoryBase());
    if (!g_apu_state) {
        fprintf(stderr, "[BOOT] APU initialization failed\n");
        xbox_MemoryLayoutShutdown();
        free(xbe_data);
        rct1sw_nx_shutdown();
        return 1;
    }
    xbox_kernel_init();
    xbox_path_init(game_dir, RCT1_SAVE_DIR);
    xbox_kernel_bridge_init();
    xbox_OhciInit();
    g_esp = XBOX_STACK_TOP;

    if (!recomp_dispatch_init())
        fprintf(stderr, "[BOOT] flat dispatch unavailable; using binary search\n");

    xbox_WatchdogStart();

    /* Tear down Switch console loading screen right before presentation begins. */
    rct1sw_nx_loading_end();

#if defined(_WIN32)
    printf("[BOOT] Entering lifted guest entry xbe_entry_point (0x%08X, ESP=0x%08X)\n",
           RCT1_ENTRY_VA, g_esp);
    xbe_entry_point();
#else
    xbox_HostWindowMain(s_nx_guest_runner);
#endif

    rct1sw_touch_cursor_shutdown();
    xbox_kernel_shutdown();
    if (gles2_nv2a_active())
        gles2_nv2a_shutdown();
    if (vk_nv2a_active())
        vk_nv2a_shutdown();
    if (g_apu_state)
        mcpx_apu_shutdown(g_apu_state);
    xbox_MemoryLayoutShutdown();
    free(xbe_data);
    rct1sw_nx_profile_shutdown();
    rct1sw_nx_shutdown();
    return scenario ? 1 : 0; /* Returning before the final checkpoint fails. */
}
