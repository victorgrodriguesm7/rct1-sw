/*
 * rct1-sw — Console-guided sampling profiler (M7, RECOMP_NX_PROFILE=1).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "nx_profile.h"
#include "switch_nx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

volatile uint32_t g_recomp_cur_va = 0;

static volatile int      s_prof_enabled = 0;
static volatile uint64_t s_draws = 0;
static volatile uint64_t s_triangles = 0;
static volatile uint64_t s_draw_ns = 0;
static volatile uint64_t s_flips = 0;
static volatile uint64_t s_flip_ns = 0;
static volatile uint64_t s_tex_hits = 0;
static volatile uint64_t s_tex_misses = 0;

typedef struct {
    char     magic[4];      /* "RCTP" */
    uint32_t version;       /* 1 */
    uint64_t total_samples;
    uint64_t duration_ms;
    uint64_t flips;
    uint64_t draws;
    uint64_t triangles;
    uint64_t draw_ns;
    uint64_t flip_ns;
    uint64_t tex_hits;
    uint64_t tex_misses;
    uint32_t entry_count;
    uint32_t reserved;
} Rct1swProfHeader;

typedef struct {
    uint32_t va;
    uint32_t samples;
} Rct1swProfEntry;

#if defined(__SWITCH__)

#include <switch.h>
#include <time.h>

#define PROF_TABLE_BITS 12u
#define PROF_TABLE_CAP  (1u << PROF_TABLE_BITS)
#define PROF_TABLE_MASK (PROF_TABLE_CAP - 1u)

static Rct1swProfEntry s_table[PROF_TABLE_CAP];
static Rct1swProfEntry s_sorted[PROF_TABLE_CAP];
static uint64_t        s_total_samples = 0;
static uint64_t        s_start_ns = 0;
static Thread          s_prof_thread;
static int             s_prof_thread_started = 0;
static volatile int    s_prof_stop = 0;

/* Static .bss write buffer so Horizon SD IPC never uses stack/guest memory. */
static uint8_t s_prof_io_buf[sizeof(Rct1swProfHeader) + PROF_TABLE_CAP * sizeof(Rct1swProfEntry)]
    __attribute__((aligned(0x1000)));

static uint64_t monotonic_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void prof_record_sample(uint32_t va)
{
    if (!va)
        return;
    s_total_samples++;
    uint32_t idx = ((va >> 2) * 2654435761u) & PROF_TABLE_MASK;
    for (uint32_t probe = 0; probe < PROF_TABLE_CAP; ++probe) {
        uint32_t slot = (idx + probe) & PROF_TABLE_MASK;
        if (s_table[slot].va == va) {
            s_table[slot].samples++;
            return;
        }
        if (s_table[slot].va == 0) {
            s_table[slot].va = va;
            s_table[slot].samples = 1;
            return;
        }
    }
}

static int cmp_prof_desc(const void *a, const void *b)
{
    const Rct1swProfEntry *ea = (const Rct1swProfEntry *)a;
    const Rct1swProfEntry *eb = (const Rct1swProfEntry *)b;
    if (eb->samples > ea->samples) return 1;
    if (eb->samples < ea->samples) return -1;
    return (ea->va < eb->va) ? -1 : (ea->va > eb->va ? 1 : 0);
}

static void prof_flush(void)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < PROF_TABLE_CAP; ++i) {
        if (s_table[i].va && s_table[i].samples)
            s_sorted[n++] = s_table[i];
    }
    if (n > 1)
        qsort(s_sorted, n, sizeof(Rct1swProfEntry), cmp_prof_desc);

    uint64_t now = monotonic_ns();
    uint64_t dur_ms = (now > s_start_ns) ? ((now - s_start_ns) / 1000000ULL) : 1ULL;
    if (dur_ms == 0) dur_ms = 1;

    uint64_t flips   = __atomic_load_n(&s_flips, __ATOMIC_RELAXED);
    uint64_t draws   = __atomic_load_n(&s_draws, __ATOMIC_RELAXED);
    uint64_t tris    = __atomic_load_n(&s_triangles, __ATOMIC_RELAXED);
    uint64_t draw_ns = __atomic_load_n(&s_draw_ns, __ATOMIC_RELAXED);
    uint64_t flip_ns = __atomic_load_n(&s_flip_ns, __ATOMIC_RELAXED);
    uint64_t thits   = __atomic_load_n(&s_tex_hits, __ATOMIC_RELAXED);
    uint64_t tmiss   = __atomic_load_n(&s_tex_misses, __ATOMIC_RELAXED);

    Rct1swProfHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, "RCTP", 4);
    hdr.version       = 1u;
    hdr.total_samples = s_total_samples;
    hdr.duration_ms   = dur_ms;
    hdr.flips         = flips;
    hdr.draws         = draws;
    hdr.triangles     = tris;
    hdr.draw_ns       = draw_ns;
    hdr.flip_ns       = flip_ns;
    hdr.tex_hits      = thits;
    hdr.tex_misses    = tmiss;
    hdr.entry_count   = n;

    size_t total_bytes = sizeof(hdr) + (size_t)n * sizeof(Rct1swProfEntry);
    memcpy(s_prof_io_buf, &hdr, sizeof(hdr));
    if (n > 0)
        memcpy(s_prof_io_buf + sizeof(hdr), s_sorted, (size_t)n * sizeof(Rct1swProfEntry));

    FILE *f = fopen(RCT1SW_NX_PROF_PATH, "wb");
    if (f) {
        fwrite(s_prof_io_buf, 1, total_bytes, f);
        fclose(f);
    }

    double fps = (double)flips * 1000.0 / (double)dur_ms;
    double avg_draws = flips ? ((double)draws / (double)flips) : 0.0;
    double avg_draw_ms = flips ? ((double)draw_ns / 1000000.0 / (double)flips) : 0.0;
    double avg_flip_ms = flips ? ((double)flip_ns / 1000000.0 / (double)flips) : 0.0;
    double hit_pct = (thits + tmiss) ? (100.0 * (double)thits / (double)(thits + tmiss)) : 0.0;

    fprintf(stderr,
            "[PROF] t=%.1fs flips=%llu (%.1f fps) draws/f=%.1f gpu_draw=%.2fms "
            "flip=%.2fms tex_hit=%.1f%% samples=%llu\n",
            (double)dur_ms / 1000.0, (unsigned long long)flips, fps, avg_draws,
            avg_draw_ms, avg_flip_ms, hit_pct, (unsigned long long)s_total_samples);

    uint32_t top = n < 12u ? n : 12u;
    if (top > 0 && s_total_samples > 0) {
        fprintf(stderr, "[PROF] Top hot VAs:");
        for (uint32_t i = 0; i < top; ++i) {
            double pct = 100.0 * (double)s_sorted[i].samples / (double)s_total_samples;
            fprintf(stderr, " %08X(%.1f%%)", (unsigned)s_sorted[i].va, pct);
        }
        fprintf(stderr, "\n");
    }
}

static void prof_thread_main(void *arg)
{
    (void)arg;
    /* Pin profiler sampler to core 2 (cores 0-2 only, never OS core 3). */
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, (1u << 2));
    svcSetThreadPriority(CUR_THREAD_HANDLE, RCT1SW_NX_NORMAL_PRIORITY);

    uint64_t last_flush_ns = s_start_ns;
    while (!s_prof_stop) {
        uint32_t va = g_recomp_cur_va;
        prof_record_sample(va);
        svcSleepThread(1000000ULL); /* 1 ms (1 kHz) */

        uint64_t now = monotonic_ns();
        if (now - last_flush_ns >= 5000000000ULL) { /* flush every 5 s */
            prof_flush();
            last_flush_ns = now;
        }
    }
    prof_flush();
}

void rct1sw_nx_profile_init(void)
{
    const char *e = getenv("RECOMP_NX_PROFILE");
    if (!e || !*e || *e == '0')
        return;
    memset(s_table, 0, sizeof(s_table));
    s_total_samples = 0;
    s_draws = s_triangles = s_draw_ns = 0;
    s_flips = s_flip_ns = s_tex_hits = s_tex_misses = 0;
    s_start_ns = monotonic_ns();
    s_prof_stop = 0;
    s_prof_enabled = 1;
    if (R_SUCCEEDED(threadCreate(&s_prof_thread, prof_thread_main, NULL, NULL,
                                 0x10000, RCT1SW_NX_NORMAL_PRIORITY, 2))) {
        threadStart(&s_prof_thread);
        s_prof_thread_started = 1;
        fprintf(stderr, "[PROF] Console 1 kHz sampling profiler active -> %s\n",
                RCT1SW_NX_PROF_PATH);
    }
}

void rct1sw_nx_profile_shutdown(void)
{
    if (!s_prof_enabled)
        return;
    s_prof_stop = 1;
    if (s_prof_thread_started) {
        threadWaitForExit(&s_prof_thread);
        threadClose(&s_prof_thread);
        s_prof_thread_started = 0;
    }
    s_prof_enabled = 0;
}

uint64_t rct1sw_nx_profile_now_ns(void)
{
    return s_prof_enabled ? monotonic_ns() : 0ULL;
}

#else /* Non-Switch host */

void rct1sw_nx_profile_init(void) {}
void rct1sw_nx_profile_shutdown(void) {}
uint64_t rct1sw_nx_profile_now_ns(void) { return 0ULL; }

#endif /* __SWITCH__ */

int rct1sw_nx_profile_enabled(void)
{
    return s_prof_enabled ? 1 : 0;
}

void rct1sw_nx_profile_record_draw(uint64_t elapsed_ns, uint32_t triangles)
{
#if defined(__SWITCH__)
    if (!s_prof_enabled)
        return;
    __atomic_add_fetch(&s_draws, 1ULL, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_triangles, (uint64_t)triangles, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_draw_ns, elapsed_ns, __ATOMIC_RELAXED);
#else
    (void)elapsed_ns;
    (void)triangles;
#endif
}

void rct1sw_nx_profile_record_flip(uint64_t elapsed_ns, uint64_t tex_hits, uint64_t tex_misses)
{
#if defined(__SWITCH__)
    if (!s_prof_enabled)
        return;
    __atomic_add_fetch(&s_flips, 1ULL, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_flip_ns, elapsed_ns, __ATOMIC_RELAXED);
    __atomic_store_n(&s_tex_hits, tex_hits, __ATOMIC_RELAXED);
    __atomic_store_n(&s_tex_misses, tex_misses, __ATOMIC_RELAXED);
#else
    (void)elapsed_ns;
    (void)tex_hits;
    (void)tex_misses;
#endif
}
