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
#include <usb_gamepad.h>

enum { REGIONS = 7, CHECKPOINTS = 4, MAX_STEPS = 256 };
typedef struct {
    uint32_t va, size;
    char id[64];
} Region;
typedef struct {
    uint32_t tick;
    char sha[REGIONS][65];
} Checkpoint;
typedef struct {
    uint32_t tick;
    uint8_t payload[18];
} Step;

static Region regions[REGIONS];
static Checkpoint points[CHECKPOINTS];
static Step steps[MAX_STEPS];
static unsigned step_count, next_point, next_tick, start_tick;
static volatile LONG pad_step;
static const char *scenario;
static bool probe, forest;
static BCRYPT_ALG_HANDLE sha256;
extern ptrdiff_t g_xbox_mem_offset;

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

static void replay(int pad, uint8_t *payload)
{
    LONG index = InterlockedCompareExchange(&pad_step, 0, 0);
    if (pad == 0 && index)
        memcpy(payload, steps[index - 1].payload, 18);
}

static bool read_plan(FILE *f, const char *actual)
{
    char pinned[65];
    unsigned long long epoch;
    if (fscanf(f, "%64s %llu %u %u", pinned, &epoch, &step_count, &start_tick) != 4 ||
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
    for (unsigned i = 0; i < CHECKPOINTS; ++i) {
        if (fscanf(f, "%u", &points[i].tick) != 1)
            return false;
        for (unsigned j = 0; !probe && j < REGIONS; ++j)
            if (fscanf(f, "%64s", points[i].sha[j]) != 1 || strlen(points[i].sha[j]) != 64)
                return false;
    }
    xbox_SetRtcEpoch(epoch);
    return true;
}

bool verify_init(const char *id, bool diagnostic, const void *xbe, size_t size)
{
    char cmd[160], actual[65];
    if (strcmp(id, "boot_to_title") && strcmp(id, "forest_frontiers_idle")) {
        fprintf(stderr, "Unknown M2 scenario\n");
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
    bool valid = read_plan(f, actual);
    if (_pclose(f) != 0 || !valid) {
        fprintf(stderr, "Invalid or unavailable oracle plan for %s\n", id);
        return false;
    }
    scenario = id;
    forest = !strcmp(id, "forest_frontiers_idle");
    usb_gamepad_replay = replay;
    _putenv_s("RECOMP_UNIMPL_TRAP", "1");
    _putenv_s("RECOMP_WATCHDOG_SECS", "120");
    return true;
}

void verify_fault(const char *kind, uint32_t va)
{
    /* Returning from an unresolved tail jump can unbalance the guest stack. */
    if (scenario) {
        fprintf(stderr, "guest fault=%s va=0x%08X boundaries=%u\n", kind, va, next_tick);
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
        digest(ref, r->size, hex) && !strcmp(hex, expected)) {
        for (unsigned i = 0; i < r->size; ++i) {
            if (ref[i] != data[i]) {
                fprintf(stderr, "first difference offset=0x%X va=0x%08X\n", i, r->va + i);
                break;
            }
        }
    } else {
        fprintf(stderr, "Ignoring stale or invalid snapshot\n");
    }
    free(ref);
    fclose(f);
}

/* Entry observer only. No guest registers, calls or RAM are replaced. */
void recomp_call_profile_hit(uint32_t va)
{
    if (!scenario || va != 0x00195790u)
        return;
    const uint8_t *ram = (const uint8_t *)g_xbox_mem_offset;
    uint32_t tick = *(const volatile uint32_t *)(ram + 0x0089F440);
    uint32_t loop = *(const volatile uint32_t *)(ram + 0x0050AE08);
    if (tick != next_tick || loop != tick) {
        fprintf(stderr, "tick=%u expected_tick=%u loop=%u\n", tick, next_tick, loop);
        _exit(4);
    }
    if ((unsigned)pad_step < step_count && steps[pad_step].tick == tick)
        InterlockedIncrement(&pad_step);

    Checkpoint *point = &points[next_point];
    if (tick == start_tick + point->tick) {
        if (probe && forest &&
            (_strnicmp((const char *)(ram + 0x005024A4), "sc0.sc4", 7) ||
             _strnicmp((const char *)(ram + 0x006F6978), "forest frontiers", 16))) {
            fprintf(stderr, "tick=%u scenario=%s park not loaded\n", point->tick, scenario);
            _exit(4);
        }
        for (unsigned i = 0; i < REGIONS; ++i) {
            const Region *r = &regions[i];
            const uint8_t *data = ram + r->va;
            char hex[65];
            if (!digest(data, r->size, hex))
                _exit(5);
            if (!probe && strcmp(hex, point->sha[i])) {
                fprintf(stderr, "tick=%u region=%s expected=%s actual=%s\n",
                        point->tick, r->id, point->sha[i], hex);
                diff_snapshot(r, data, point->sha[i]);
                _exit(6);
            }
        }
        printf("[%s] %s tick=%u regions=%d\n", probe ? "PROBE" : "VERIFY", scenario, point->tick, REGIONS);
        if (++next_point == CHECKPOINTS) {
            if (!probe)
                printf("[VERIFY PASS] %s checkpoints=%u comparisons=%u divergences=0\n",
                       scenario, next_point, next_point * REGIONS);
            _exit(0);
        }
    }
    ++next_tick;
}
