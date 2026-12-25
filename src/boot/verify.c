/* The independent capture and host share a validated plan. Only xemu writes
 * expected hashes. --probe exercises the same reads without a reference. */
#define _CRT_SECURE_NO_WARNINGS
#include "verify.h"
#include <windows.h>
#include <bcrypt.h>
#include <process.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xbox/xboxrecomp.h>
#include <nv2a_backend.h>
#include <usb_gamepad.h>
#include "platform/vk_nv2a.h"

typedef struct MCPXAPUState MCPXAPUState;
extern MCPXAPUState *g_apu_state;
extern void mcpx_apu_set_virtual_clock(MCPXAPUState *d, int on);
extern void mcpx_apu_step_virtual_frames(MCPXAPUState *d, int count);
extern int  apu_wav_open(const char *path, double max_secs);
extern void apu_wav_close(void);
extern uint32_t xbox_ActiveDirContextCount(void);

enum { REGIONS = 7, CHECKPOINTS = 4, MAX_STEPS = 256, MAX_EXCLUSIONS = 128 };
typedef struct {
    uint32_t va, size;
    char id[64];
} Region;
typedef struct {
    uint32_t va, size;
} Exclusion;
typedef struct {
    uint32_t tick;
    char sha[REGIONS][65];
} Checkpoint;
typedef struct {
    uint32_t tick;
    uint8_t payload[18];
} Step;

static Region regions[REGIONS];
static Exclusion exclusions[MAX_EXCLUSIONS];
static Checkpoint points[CHECKPOINTS];
static Step steps[MAX_STEPS];
static unsigned step_count, exclusion_count, next_point, next_tick, start_tick;
static unsigned divergences;
static volatile LONG pad_step;
static const char *scenario;
static const char *dump_frames_dir;
static const char *dump_audio_path;
static uint32_t last_dumped_flip;
static bool probe, forest;
static BCRYPT_ALG_HANDLE sha256;
extern ptrdiff_t g_xbox_mem_offset;
extern RECOMP_TLS uint32_t g_esp;
extern RECOMP_TLS uint32_t g_esi;
extern volatile uint32_t g_icall_trace[16];
extern volatile uint32_t g_icall_trace_idx;

static bool digest(const void *data, size_t size, char hex[65])
{
    unsigned char hash[32];
    if (size > UINT32_MAX ||
        BCryptHash(sha256, NULL, 0, (PUCHAR)data, (ULONG)size, hash, sizeof(hash)) < 0)
        return false;
    for (unsigned i = 0; i < sizeof(hash); ++i)
        sprintf(hex + 2 * i, "%02x", hash[i]);
    return true;
}

static bool digest_region(const Region *r, const uint8_t *data, char hex[65])
{
    BCRYPT_HASH_HANDLE hash_handle = NULL;
    unsigned char hash[32];
    uint32_t pos = 0;
    if (BCryptCreateHash(sha256, &hash_handle, NULL, 0, NULL, 0, 0) < 0)
        return false;
    for (unsigned i = 0; i < exclusion_count; ++i) {
        uint32_t eva = exclusions[i].va;
        uint32_t esize = exclusions[i].size;
        if (eva < r->va || eva + esize > r->va + r->size)
            continue;
        uint32_t off = eva - r->va;
        if (off > pos &&
            BCryptHashData(hash_handle, (PUCHAR)(data + pos), (ULONG)(off - pos), 0) < 0) {
            BCryptDestroyHash(hash_handle);
            return false;
        }
        pos = off + esize;
    }
    if (pos < r->size &&
        BCryptHashData(hash_handle, (PUCHAR)(data + pos), (ULONG)(r->size - pos), 0) < 0) {
        BCryptDestroyHash(hash_handle);
        return false;
    }
    bool ok = BCryptFinishHash(hash_handle, hash, sizeof(hash), 0) >= 0;
    BCryptDestroyHash(hash_handle);
    if (!ok)
        return false;
    for (unsigned i = 0; i < sizeof(hash); ++i)
        sprintf(hex + 2 * i, "%02x", hash[i]);
    return true;
}

static bool is_excluded(uint32_t va)
{
    for (unsigned i = 0; i < exclusion_count; ++i) {
        if (va >= exclusions[i].va && va < exclusions[i].va + exclusions[i].size)
            return true;
    }
    return false;
}

static void replay(int pad, uint8_t *payload)
{
    LONG index = InterlockedCompareExchange(&pad_step, 0, 0);
    if (pad == 0 && index)
        memcpy(payload, steps[index - 1].payload, 18);
}

static bool read_plan(FILE *f, const char *actual, const char *game_dir)
{
    char pinned[65];
    unsigned long long epoch, disc_time;
    if (fscanf(f, "%64s %llu %llu %u %u", pinned, &epoch, &disc_time, &step_count, &start_tick) != 5 ||
        strcmp(actual, pinned) || !epoch || step_count > MAX_STEPS)
        return false;
    for (unsigned i = 0; i < step_count; ++i) {
        if (fscanf(f, "%u", &steps[i].tick) != 1)
            return false;
        for (unsigned j = 0; j < 18; ++j) {
            unsigned byte;
            if (fscanf(f, "%2x", &byte) != 1)
                return false;
            steps[i].payload[j] = (uint8_t)byte;
        }
    }
    for (unsigned i = 0; i < REGIONS; ++i) {
        Region *r = &regions[i];
        if (fscanf(f, "%63s %x %x", r->id, &r->va, &r->size) != 3 ||
            !r->size || r->va < 0x10000 || (uint64_t)r->va + r->size > 0x04000000)
            return false;
    }
    if (fscanf(f, "%u", &exclusion_count) != 1 || exclusion_count > MAX_EXCLUSIONS)
        return false;
    for (unsigned i = 0; i < exclusion_count; ++i) {
        if (fscanf(f, "%x %x", &exclusions[i].va, &exclusions[i].size) != 2 ||
            !exclusions[i].size || exclusions[i].va < 0x10000 ||
            (uint64_t)exclusions[i].va + exclusions[i].size > 0x04000000)
            return false;
    }
    for (unsigned i = 0; i < CHECKPOINTS; ++i) {
        if (fscanf(f, "%u", &points[i].tick) != 1)
            return false;
        for (unsigned j = 0; !probe && j < REGIONS; ++j)
            if (fscanf(f, "%64s", points[i].sha[j]) != 1 || strlen(points[i].sha[j]) != 64)
                return false;
    }
    xbox_SetRtcEpoch(epoch);
    return xbox_SetDiscDirectoryMetadata(game_dir, disc_time);
}

void verify_set_dump_frames_dir(const char *dir)
{
    dump_frames_dir = dir;
}

void verify_set_dump_audio_path(const char *path)
{
    dump_audio_path = path;
}

bool verify_init(const char *id, bool diagnostic, const void *xbe, size_t size,
                 const char *game_dir)
{
    char cmd[160], actual[65];
    if (strcmp(id, "boot_to_title") && strcmp(id, "forest_frontiers_idle") &&
        strcmp(id, "ride_build_and_test") && strcmp(id, "save_and_reload")) {
        fprintf(stderr, "Unknown scenario: %s\n", id);
        return false;
    }
    probe = diagnostic;
    if (BCryptOpenAlgorithmProvider(&sha256, BCRYPT_SHA256_ALGORITHM, NULL, 0) < 0 ||
        !digest(xbe, size, actual))
        return false;
    /* Both interpolated arguments come from the fixed allowlist above. */
    snprintf(cmd, sizeof(cmd), "python tools/oracle/plan.py %s %s", id, probe ? "--probe" : "");
    FILE *f = _popen(cmd, "r");
    if (!f)
        return false;
    bool valid = read_plan(f, actual, game_dir);
    if (_pclose(f) != 0 || !valid) {
        fprintf(stderr, "Invalid or unavailable oracle plan for %s\n", id);
        return false;
    }
    scenario = id;
    forest = !strcmp(id, "forest_frontiers_idle") || !strcmp(id, "ride_build_and_test") ||
             !strcmp(id, "save_and_reload");
    usb_gamepad_replay = replay;
    _putenv_s("RECOMP_UNIMPL_TRAP", "1");
    if (!getenv("RECOMP_WATCHDOG_SECS"))
        _putenv_s("RECOMP_WATCHDOG_SECS", "120");
    return true;
}

static uint32_t verify_stack_return(void)
{
    if ((g_esp >= 0x10000u && g_esp <= 0x03FFFFFCu) ||
        xbox_RetailLaunchStackContains(g_esp, sizeof(uint32_t)))
        return *(const uint32_t *)(g_xbox_mem_offset + g_esp);
    return 0;
}

void verify_fault(const char *kind, uint32_t va)
{
    /* Returning from an unresolved tail jump can unbalance the guest stack. */
    if (scenario) {
        uint32_t ret = verify_stack_return();
        fprintf(stderr, "guest fault=%s va=0x%08X boundaries=%u esp=0x%08X stack_top=0x%08X\n",
                kind, va, next_tick, g_esp, ret);
        for (unsigned i = 16; i; --i)
            fprintf(stderr, "recent call %08X\n", g_icall_trace[(g_icall_trace_idx - i) & 15]);
        _exit(4);
    }
}

static void diff_snapshot(const Region *r, const uint8_t *data, const char *expected)
{
    char path[256], hex[65];
    snprintf(path, sizeof(path), "work/oracle_out/%s/%u/%s.ramsnap", scenario, next_tick - start_tick, r->id);
    FILE *f = fopen(path, "rb");
    if (!f)
        return;
    uint8_t *ref = malloc(r->size);
    if (ref && fread(ref, 1, r->size, f) == r->size && fgetc(f) == EOF &&
        digest_region(r, ref, hex) && !strcmp(hex, expected)) {
        bool all = getenv("RCT1SW_DIFF_ALL") != NULL;
        unsigned clusters = 0;
        for (unsigned i = 0; i < r->size; ++i) {
            if (!is_excluded(r->va + i) && ref[i] != data[i]) {
                if (!all) {
                    fprintf(stderr, "first difference offset=0x%X va=0x%08X\n", i, r->va + i);
                    break;
                }
                unsigned start = i;
                while (i + 1 < r->size && (is_excluded(r->va + i + 1) || ref[i + 1] != data[i + 1]))
                    ++i;
                if (clusters < 40)
                    fprintf(stderr, "diff cluster #%u: va=0x%08X len=0x%X\n",
                            clusters, r->va + start, i - start + 1);
                ++clusters;
            }
        }
        if (all)
            fprintf(stderr, "total diff clusters=%u in %s\n", clusters, r->id);
    } else {
        fprintf(stderr, "Ignoring stale or invalid snapshot\n");
    }
    free(ref);
    fclose(f);
}

/* Entry observer only. No guest registers, calls or RAM are replaced.
 * Only the external kernel KeTickCount clock export is stepped deterministically
 * (10000 + tick * 25 ms, matching xemu_capture.py) in --verify/--probe mode. */
void recomp_call_profile_hit(uint32_t va)
{
    if (!scenario)
        return;
    if (va == 0x00190B00u) {
        /* Xbox TCR minimum 3-second "Saving..." wait loop at 0x00195ED0 polls
         * GetTickCount() - [0x89E0F0] < esi without returning to the main loop. */
        if (verify_stack_return() == 0x00195ED5u) {
            uint32_t t0 = *(const uint32_t *)((const uint8_t *)g_xbox_mem_offset + 0x0089E0F0u);
            xbox_SetVirtualTickCount(t0 + g_esi);
        }
        return;
    }
    if (va == 0x00195770u) {
        /* The reference pins KeTickCount at this helper's first read. Keep
         * the earlier live clock for boot waits, then pin the initial value. */
        xbox_SetVirtualTickCount(10000u);
        mcpx_apu_set_virtual_clock(g_apu_state, 1);
        if (dump_audio_path)
            apu_wav_open(dump_audio_path, 0.0);
        return;
    }
    if (va == 0x00195680u) {
        uint32_t ret = verify_stack_return();
        if (ret == 0x0001107Cu) {
            Sleep(25); /* drift-ok: host 40Hz pacing for OHCI/vblank in --verify */
            xbox_SetVirtualTickCount(10000u + next_tick * 25u);
        }
        return;
    }
    if (va != 0x00195790u)
        return;
    if (next_tick > 0)
        mcpx_apu_step_virtual_frames(g_apu_state, (next_tick & 1u) ? 38 : 37);
    xbox_SetVirtualTickCount(10000u + next_tick * 25u);
    const uint8_t *ram = (const uint8_t *)g_xbox_mem_offset;
    uint32_t tick = *(const volatile uint32_t *)(ram + 0x0089F440);
    uint32_t loop = *(const volatile uint32_t *)(ram + 0x0050AE08);
    if (tick != next_tick || loop != tick) {
        fprintf(stderr, "tick=%u expected_tick=%u loop=%u\n", tick, next_tick, loop);
        _exit(4);
    }
    uint32_t expected_previous_ms = 10000u + (tick ? tick - 1u : 0u) * 25u;
    uint32_t previous_ms = *(const uint32_t *)(ram + 0x0089F138u);
    if (previous_ms != expected_previous_ms) {
        fprintf(stderr, "tick=%u previous_ms=%u expected_ms=%u\n",
                tick, previous_ms, expected_previous_ms);
        _exit(4);
    }
    if ((unsigned)pad_step < step_count && steps[pad_step].tick == tick) {
        InterlockedIncrement(&pad_step);
        /* Give the 8 ms OHCI polling thread one cycle to deliver the updated
         * XID report through the genuine XPP USB path before this tick runs. */
        Sleep(16); /* drift-ok: OHCI USB poll synchronization in --verify */
    }
    if (getenv("RCT1SW_PAD_DIAGNOSTIC") && forest && tick <= 270) {
        uint32_t active = *(const uint32_t *)(ram + 0x00888638u);
        uint32_t port = *(const uint32_t *)(ram + 0x0089E0C0u);
        uint32_t selected = *(const uint32_t *)(ram + 0x00506E04u);
        uint32_t report = port && port < 0x83FFFFE0u
            ? *(const uint8_t *)(ram + port + 20) : 0;
        fprintf(stderr, "[PAD-DIAG] tick=%u active=%u port=%08X selected=%08X report=%02X "
                "delta=%u cache=%u cursor=(%.3f,%.3f)\n",
                tick, active, port, selected, report, *(const uint32_t *)(ram + 0x0089F130u),
                *(const uint32_t *)(ram + 0x004FA0E8u),
                *(const float *)(ram + 0x0089DE78u), *(const float *)(ram + 0x0089DE28u));
    }

    Checkpoint *point = &points[next_point];
    if (tick == start_tick + point->tick) {
        if (forest &&
            (_strnicmp((const char *)(ram + 0x005024A4), "sc0.sc4", 7) ||
             _strnicmp((const char *)(ram + 0x006F6978), "forest frontiers", 16))) {
            fprintf(stderr, "tick=%u scenario=%s park not loaded\n", point->tick, scenario);
            _exit(4);
        }
        for (unsigned i = 0; i < REGIONS; ++i) {
            const Region *r = &regions[i];
            const uint8_t *data = ram + r->va;
            char hex[65];
            if (!digest_region(r, data, hex))
                _exit(5);
            if (!probe && strcmp(hex, point->sha[i])) {
                ++divergences;
                fprintf(stderr, "tick=%u region=%s expected=%s actual=%s\n",
                        point->tick, r->id, point->sha[i], hex);
                fprintf(stderr, "  host rng0=0x%08X rng1=0x%08X 553104=0x%08X 553108=0x%08X 4FA0E8=%u\n",
                        *(const uint32_t *)(ram + 0x4D750Au),
                        *(const uint32_t *)(ram + 0x4D750Eu),
                        *(const uint32_t *)(ram + 0x553104u),
                        *(const uint32_t *)(ram + 0x553108u),
                        *(const uint32_t *)(ram + 0x4FA0E8u));
                diff_snapshot(r, data, point->sha[i]);
                if (!getenv("RCT1SW_DIFF_ALL"))
                    _exit(6);
            }
        }
        printf("[%s] %s tick=%u regions=%d\n", probe ? "PROBE" : "VERIFY", scenario, point->tick, REGIONS);
        if (dump_frames_dir) {
            /* Allow the NV2A poll thread to complete any in-flight flip before snapshotting. */
            uint32_t flips = nv2a_pb_flip_count();
            for (int w = 0; w < 125 && flips == last_dumped_flip; ++w) {
                Sleep(2); /* drift-ok: wait for async NV2A flip during --dump-frames */
                flips = nv2a_pb_flip_count();
            }
            char fpath[512];
            uint32_t fw = 0, fh = 0, ff = 0;
            snprintf(fpath, sizeof(fpath), "%s/%u.ppm", dump_frames_dir, point->tick);
            if (nv2a_pb_save_last_frame_ppm(fpath, &fw, &fh, &ff)) {
                last_dumped_flip = ff;
                printf("[FRAME] %s tick=%u %ux%u flips=%u path=%s\n",
                       scenario, point->tick, fw, fh, ff, fpath);
            } else {
                fprintf(stderr, "[FRAME FAIL] %s tick=%u no frame available (flips=%u)\n",
                        scenario, point->tick, flips);
                _exit(7);
            }
        }
        if (++next_point == CHECKPOINTS) {
            if (vk_nv2a_active()) {
                uint32_t v_errs = vk_nv2a_validation_errors();
                uint32_t v_draws = vk_nv2a_draw_count();
                vk_nv2a_print_summary();
                if (v_errs > 0 || v_draws == 0) {
                    fprintf(stderr, "[VK FAIL] validation_errors=%u draws=%u\n", v_errs, v_draws);
                    _exit(8);
                }
            }
            if (divergences) {
                fprintf(stderr, "[VERIFY FAIL] %s divergences=%u\n", scenario, divergences);
                _exit(6);
            }
            uint32_t leaked_dirs = xbox_ActiveDirContextCount();
            if (leaked_dirs != 0) {
                fprintf(stderr, "[DIR FAIL] %s active_dir_contexts=%u (expected 0)\n",
                        scenario, leaked_dirs);
                _exit(9);
            }
            if (!probe)
                printf("[VERIFY PASS] %s checkpoints=%u comparisons=%u divergences=0\n",
                       scenario, next_point, next_point * REGIONS);
            apu_wav_close();
            _exit(0);
        }
    }
    ++next_tick;
}
