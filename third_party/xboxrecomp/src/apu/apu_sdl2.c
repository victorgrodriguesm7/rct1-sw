/**
 * SDL2 Audio Output Backend (POSIX hosts)
 *
 * The xa2_* contract of apu_xaudio2.h on macOS and Linux: the APU frame
 * thread hands over one EP period (256 stereo frames) at a time, and the
 * device queue paces it (mcpx_apu_pace_step reads xa2_queued_samples).
 * SDL's push API (SDL_QueueAudio) is the queue; its device thread pulls one
 * device buffer per callback and pads a short pull with silence, which is
 * why the pacing marks keep at least one device buffer queued.
 *
 * Headless runs (RECOMP_HEADLESS=1) use SDL's "dummy" driver unless
 * SDL_AUDIODRIVER is already set: it drains the queue in real time without
 * a device, so pacing behaves as on a real device and nothing reaches the
 * speakers. SDL_AUDIODRIVER=coreaudio (or pulseaudio, pipewire)
 * with RECOMP_HEADLESS=1 is the way to hear a headless run.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apu_xaudio2.h"

#if defined(__SWITCH__)

#include <switch.h>
#include <time.h>

#define SDLA_SAMPLE_RATE         48000
#define SDLA_CHANNELS            2
#define SDLA_BUF_SAMPLES_DEFAULT 1024
#define SDLA_NUM_BUFS_DEFAULT    4
#define NX_AUDOUT_BUFS           4
#define NX_AUDOUT_FRAMES         1024u
#define NX_AUDOUT_BYTES          (NX_AUDOUT_FRAMES * SDLA_CHANNELS * sizeof(int16_t)) /* 4096 = 0x1000 */
#define NX_RING_FRAMES           16384u
#define NX_RING_MASK             (NX_RING_FRAMES - 1u)

static uint8_t        g_nx_pcm_bufs[NX_AUDOUT_BUFS][NX_AUDOUT_BYTES] __attribute__((aligned(0x1000)));
static AudioOutBuffer g_nx_audout_bufs[NX_AUDOUT_BUFS];
static int16_t        g_nx_ring[NX_RING_FRAMES * SDLA_CHANNELS];
static uint32_t       g_nx_write;
static uint32_t       g_nx_read;
static int            g_initialized;
static int            g_frames_written;
static unsigned       g_underruns;
static uint64_t       g_samples_queued;
static int            g_dry;
static int            g_primed;
static int64_t        g_underrun_logged_ms;
static Thread         g_nx_audio_thread;
static int            g_nx_audio_thread_started;
static volatile int   g_nx_audio_stop;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void nx_fill_buf(void *dst, uint32_t want)
{
    if (!__atomic_load_n(&g_primed, __ATOMIC_ACQUIRE)) {
        memset(dst, 0, want * SDLA_CHANNELS * sizeof(int16_t));
        return;
    }
    uint32_t rd    = g_nx_read;
    uint32_t wr    = __atomic_load_n(&g_nx_write, __ATOMIC_ACQUIRE);
    uint32_t avail = wr - rd;
    uint32_t take  = want < avail ? want : avail;

    if (take > 0) {
        uint32_t pos   = rd & NX_RING_MASK;
        uint32_t first = NX_RING_FRAMES - pos;
        if (first > take)
            first = take;
        memcpy(dst, &g_nx_ring[pos * SDLA_CHANNELS],
               first * SDLA_CHANNELS * sizeof(int16_t));
        if (take > first) {
            memcpy((uint8_t *)dst + first * SDLA_CHANNELS * sizeof(int16_t),
                   &g_nx_ring[0],
                   (take - first) * SDLA_CHANNELS * sizeof(int16_t));
        }
        __atomic_store_n(&g_nx_read, rd + take, __ATOMIC_RELEASE);
    }
    if (take < want) {
        memset((uint8_t *)dst + take * SDLA_CHANNELS * sizeof(int16_t), 0,
               (want - take) * SDLA_CHANNELS * sizeof(int16_t));
    }
}

static void nx_audout_thread_main(void *arg)
{
    (void)arg;
    /* Highest audio priority (0x2A, above APU mixer 0x2B) on core 2 (never core 3). */
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2A);
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, (1u << 2));

    for (int i = 0; i < NX_AUDOUT_BUFS; ++i) {
        memset(g_nx_pcm_bufs[i], 0, NX_AUDOUT_BYTES);
        g_nx_audout_bufs[i].next        = NULL;
        g_nx_audout_bufs[i].buffer      = g_nx_pcm_bufs[i];
        g_nx_audout_bufs[i].buffer_size = NX_AUDOUT_BYTES;
        g_nx_audout_bufs[i].data_size   = NX_AUDOUT_BYTES;
        g_nx_audout_bufs[i].data_offset = 0;
        audoutAppendAudioOutBuffer(&g_nx_audout_bufs[i]);
    }

    while (!__atomic_load_n(&g_nx_audio_stop, __ATOMIC_ACQUIRE)) {
        AudioOutBuffer *released = NULL;
        u32 count = 0;
        Result rc = audoutWaitPlayFinish(&released, &count, 100000000ULL); /* 100 ms timeout */
        if (R_SUCCEEDED(rc) && released && count > 0) {
            nx_fill_buf(released->buffer, NX_AUDOUT_FRAMES);
            released->data_size   = NX_AUDOUT_BYTES;
            released->data_offset = 0;
            audoutAppendAudioOutBuffer(released);
        }
    }
}

int xa2_init(void)
{
    if (g_initialized)
        return 1;
    Result rc = audoutInitialize();
    if (R_FAILED(rc)) {
        fprintf(stderr, "[AUDOUT] audoutInitialize failed: 0x%X\n", (unsigned)rc);
        return 0;
    }
    rc = audoutStartAudioOut();
    if (R_FAILED(rc)) {
        fprintf(stderr, "[AUDOUT] audoutStartAudioOut failed: 0x%X\n", (unsigned)rc);
        audoutExit();
        return 0;
    }

    g_nx_write = 0;
    g_nx_read  = 0;
    g_frames_written = 0;
    g_samples_queued = 0;
    g_underruns = 0;
    g_dry = 0;
    g_primed = 0;
    g_nx_audio_stop = 0;

    rc = threadCreate(&g_nx_audio_thread, nx_audout_thread_main, NULL, NULL,
                      0x10000, 0x2A, 2);
    if (R_FAILED(rc)) {
        fprintf(stderr, "[AUDOUT] threadCreate failed: 0x%X\n", (unsigned)rc);
        audoutStopAudioOut();
        audoutExit();
        return 0;
    }
    threadStart(&g_nx_audio_thread);
    g_nx_audio_thread_started = 1;
    g_initialized = 1;

    fprintf(stderr, "[AUDOUT] Switch native audout initialized (%u Hz stereo 16-bit, %d x %u-sample buffers, %.1f ms queued max, prio=0x2A core=2)\n",
            (unsigned)audoutGetSampleRate(), NX_AUDOUT_BUFS, NX_AUDOUT_FRAMES,
            1000.0 * NX_AUDOUT_BUFS * NX_AUDOUT_FRAMES / SDLA_SAMPLE_RATE);
    return 1;
}

void xa2_shutdown(void)
{
    if (!g_initialized)
        return;
    __atomic_store_n(&g_nx_audio_stop, 1, __ATOMIC_RELEASE);
    if (g_nx_audio_thread_started) {
        threadWaitForExit(&g_nx_audio_thread);
        threadClose(&g_nx_audio_thread);
        g_nx_audio_thread_started = 0;
    }
    audoutStopAudioOut();
    audoutExit();
    fprintf(stderr, "[AUDOUT] shut down (%d periods written, %u underruns)\n",
            g_frames_written, g_underruns);
    g_initialized = 0;
}

int xa2_is_active(void) { return g_initialized; }

int xa2_submit_samples(const int16_t *samples, int num_samples)
{
    if (!g_initialized || num_samples <= 0)
        return 0;
    uint32_t wr = g_nx_write;
    uint32_t rd = __atomic_load_n(&g_nx_read, __ATOMIC_ACQUIRE);
    uint32_t free_f = NX_RING_FRAMES - (wr - rd);
    uint32_t n = (uint32_t)num_samples;
    if (n > free_f)
        n = free_f;
    if (n > 0) {
        uint32_t pos = wr & NX_RING_MASK;
        uint32_t first = NX_RING_FRAMES - pos;
        if (first > n)
            first = n;
        memcpy(&g_nx_ring[pos * SDLA_CHANNELS], samples,
               first * SDLA_CHANNELS * sizeof(int16_t));
        if (n > first) {
            memcpy(&g_nx_ring[0], samples + first * SDLA_CHANNELS,
                   (n - first) * SDLA_CHANNELS * sizeof(int16_t));
        }
        __atomic_store_n(&g_nx_write, wr + n, __ATOMIC_RELEASE);
    }
    g_frames_written++;
    g_samples_queued += (uint64_t)n;
    if (!__atomic_load_n(&g_primed, __ATOMIC_RELAXED)) {
        int low, high;
        xa2_pacing_marks(SDLA_BUF_SAMPLES_DEFAULT, SDLA_NUM_BUFS_DEFAULT, 256, &low, &high);
        if ((wr + n - rd) >= (uint32_t)low)
            __atomic_store_n(&g_primed, 1, __ATOMIC_RELEASE);
    }
    return 1;
}

int xa2_get_buffer_size(void)  { return SDLA_BUF_SAMPLES_DEFAULT; }
int xa2_get_buffer_count(void) { return SDLA_NUM_BUFS_DEFAULT; }

int xa2_queued_samples(void)
{
    if (!g_initialized)
        return 0;
    uint32_t queued = __atomic_load_n(&g_nx_write, __ATOMIC_ACQUIRE)
                    - __atomic_load_n(&g_nx_read, __ATOMIC_ACQUIRE);
    if (queued == 0 && g_frames_written > 0 && __atomic_load_n(&g_primed, __ATOMIC_ACQUIRE)) {
        if (!g_dry) {
            int64_t now = now_ms();
            g_dry = 1;
            g_underruns++;
            if (now - g_underrun_logged_ms >= 1000) {
                g_underrun_logged_ms = now;
                fprintf(stderr, "[AUDOUT] underrun x%u\n", g_underruns);
            }
        }
    } else {
        g_dry = 0;
    }
    return (int)queued;
}

void xa2_expect_drain(void) { g_dry = 1; }
unsigned xa2_underruns(void) { return g_underruns; }

uint64_t xa2_samples_played(void)
{
    if (!g_initialized)
        return 0;
    uint32_t q = __atomic_load_n(&g_nx_write, __ATOMIC_ACQUIRE)
               - __atomic_load_n(&g_nx_read, __ATOMIC_ACQUIRE);
    return g_samples_queued > q ? g_samples_queued - q : 0;
}

#elif !defined(_WIN32)

#include <SDL.h>
#include <time.h>
#if defined(__SWITCH__)
#include <switch.h>
#endif

#define SDLA_SAMPLE_RATE   48000
#define SDLA_CHANNELS      2
/* Device buffer size and count: the same knobs as the XAudio2 backend
 * (512 x 4 here: 10.7 ms per buffer, 43 ms queued at the high mark; the
 * XAudio2 backend defaults to 6, for borderless fullscreen on Windows). The
 * count is a pacing mark here, not a slot limit: SDL's queue is unbounded. */
#if defined(__SWITCH__)
#define SDLA_BUF_SAMPLES_DEFAULT 1024
#else
#define SDLA_BUF_SAMPLES_DEFAULT 512
#endif
#define SDLA_NUM_BUFS_DEFAULT    4
#define SDLA_BUF_SAMPLES_MIN     128
#define SDLA_BUF_SAMPLES_MAX     4096
#define SDLA_NUM_BUFS_MIN        2
#define SDLA_NUM_BUFS_MAX        8

static SDL_AudioDeviceID g_dev;
static int       g_buf_samples = SDLA_BUF_SAMPLES_DEFAULT;
static int       g_num_bufs    = SDLA_NUM_BUFS_DEFAULT;
static int       g_initialized;
static int       g_audio_opened;    /* this backend brought SDL audio up */
static int       g_frames_written;  /* periods handed to the queue */
static unsigned  g_underruns;
static uint64_t  g_samples_queued;  /* samples handed to the queue, ever */
static int       g_dry;
/* The device plays once the queue holds this much (see xa2_submit_samples). */
static int       g_primed;
static int64_t   g_underrun_logged_ms;

#if defined(__SWITCH__)
/* Lock-free SPSC ring buffer for Switch audren callback: allows elevating
 * SDL2's internal audio thread to priority 0x2B on core 2 so the guest CPU
 * on core 0 can never starve audren and trigger a permanent pace stall. */
#define NX_RING_FRAMES 16384u
#define NX_RING_MASK   (NX_RING_FRAMES - 1u)
static int16_t   g_nx_ring[NX_RING_FRAMES * SDLA_CHANNELS];
static uint32_t  g_nx_write;
static uint32_t  g_nx_read;
static int       g_nx_cb_prio_set;

static void nx_audio_callback(void *userdata, Uint8 *stream, int len)
{
    (void)userdata;
    if (!g_nx_cb_prio_set) {
        g_nx_cb_prio_set = 1;
        /* Priority 0x2A (1 higher than APU mixer's 0x2B) on core 2 so audren
         * always preempts the mixer cleanly for its 0.05 ms buffer refill. */
        svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2A);
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, (1u << 2));
        fprintf(stderr, "[SDL2] Switch audren callback active (prio=0x2A core=2 len=%d)\n", len);
    }
    if (!__atomic_load_n(&g_primed, __ATOMIC_ACQUIRE)) {
        memset(stream, 0, (size_t)len);
        return;
    }
    uint32_t want = (uint32_t)len / (SDLA_CHANNELS * sizeof(int16_t));
    uint32_t rd   = g_nx_read;
    uint32_t wr   = __atomic_load_n(&g_nx_write, __ATOMIC_ACQUIRE);
    uint32_t avail = wr - rd;
    uint32_t take  = want < avail ? want : avail;

    if (take > 0) {
        uint32_t pos = rd & NX_RING_MASK;
        uint32_t first = NX_RING_FRAMES - pos;
        if (first > take)
            first = take;
        memcpy(stream, &g_nx_ring[pos * SDLA_CHANNELS],
               first * SDLA_CHANNELS * sizeof(int16_t));
        if (take > first) {
            memcpy(stream + first * SDLA_CHANNELS * sizeof(int16_t),
                   &g_nx_ring[0],
                   (take - first) * SDLA_CHANNELS * sizeof(int16_t));
        }
        __atomic_store_n(&g_nx_read, rd + take, __ATOMIC_RELEASE);
    }
    if (take < want) {
        memset(stream + take * SDLA_CHANNELS * sizeof(int16_t), 0,
               (want - take) * SDLA_CHANNELS * sizeof(int16_t));
    }
}
#endif

static int env_int(const char *name, int def, int lo, int hi)
{
    const char *e = getenv(name);
    int v;
    if (!e || !*e) return def;
    v = atoi(e);
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int xa2_init(void)
{
    SDL_AudioSpec want, have;
    const char *e, *driver;

    if (g_initialized) return 1;

    g_buf_samples = env_int("RECOMP_AUDIO_BUF_SAMPLES", SDLA_BUF_SAMPLES_DEFAULT,
                            SDLA_BUF_SAMPLES_MIN, SDLA_BUF_SAMPLES_MAX);
    g_num_bufs = env_int("RECOMP_AUDIO_BUF_COUNT", SDLA_NUM_BUFS_DEFAULT,
                         SDLA_NUM_BUFS_MIN, SDLA_NUM_BUFS_MAX);

    /* SDL installs SIGINT/SIGTERM handlers that only post SDL_QUIT, which
     * nothing reads in a headless run; keep the default handlers so Ctrl-C
     * still ends the process. */
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");

    /* Headless: no speakers unless the caller names a driver. Must be set
     * before the audio subsystem starts; 0 keeps an existing value. */
    e = getenv("RECOMP_HEADLESS");
    if (e && *e && *e != '0')
        SDL_setenv("SDL_AUDIODRIVER", "dummy", 0);

    if (!SDL_WasInit(SDL_INIT_AUDIO)) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            fprintf(stderr, "[SDL2] audio init failed: %s\n", SDL_GetError());
            return 0;
        }
        g_audio_opened = 1;
    }

    memset(&want, 0, sizeof(want));
    want.freq     = SDLA_SAMPLE_RATE;
    want.format   = AUDIO_S16SYS;
    want.channels = SDLA_CHANNELS;
    want.samples  = (Uint16)g_buf_samples;
#if defined(__SWITCH__)
    g_nx_write = 0;
    g_nx_read  = 0;
    g_nx_cb_prio_set = 0;
    want.callback = nx_audio_callback;
#else
    want.callback = NULL;                       /* push: SDL_QueueAudio */
#endif

    /* No format changes allowed: the mixer's 48 kHz s16 stereo is what the
     * queue takes, and SDL converts for the device if it has to. */
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (g_dev == 0) {
        fprintf(stderr, "[SDL2] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        if (g_audio_opened) { SDL_QuitSubSystem(SDL_INIT_AUDIO); g_audio_opened = 0; }
        return 0;
    }
    if (have.samples > 0 && have.samples != g_buf_samples) {
        fprintf(stderr, "[SDL2] device buffer is %d samples (asked %d)\n",
                have.samples, g_buf_samples);
        g_buf_samples = have.samples;
        /* The queue marks and the pacer's stall window assume buffers no
         * larger than the env limit. A driver that grants more is still
         * fed, against marks sized for the limit, and may underrun. */
        if (g_buf_samples > SDLA_BUF_SAMPLES_MAX)
            g_buf_samples = SDLA_BUF_SAMPLES_MAX;
    }

    g_frames_written = 0;
    g_samples_queued = 0;
    g_dry = 0;
    /* Left paused until the first periods are queued. Playing from the open,
     * the device pulled a whole buffer 4 ms after the first submit, with one
     * period (256 samples) of it queued: an underrun before the game had
     * played anything. xa2_submit_samples resumes it. */
    g_primed = 0;
    g_initialized = 1;

#if defined(__SWITCH__)
    /* Unpause immediately while main() is idle so SDL_RunAudio enters
     * nx_audio_callback right away, elevates to prio 0x2A on core 2, and
     * outputs silence until g_primed becomes 1. */
    SDL_PauseAudioDevice(g_dev, 0);
#endif

    driver = SDL_GetCurrentAudioDriver();
    fprintf(stderr, "[SDL2] audio initialized: driver %s (%d Hz stereo 16-bit, %d x %d-sample buffers, %.1f ms queued max)%s\n",
            driver ? driver : "?", SDLA_SAMPLE_RATE, g_num_bufs, g_buf_samples,
            1000.0 * g_num_bufs * g_buf_samples / SDLA_SAMPLE_RATE,
            driver && !strcmp(driver, "dummy") ? " [silent: no device output]" : "");
    return 1;
}

void xa2_shutdown(void)
{
    if (g_dev) {
        SDL_PauseAudioDevice(g_dev, 1);
        SDL_ClearQueuedAudio(g_dev);
        SDL_CloseAudioDevice(g_dev);
        g_dev = 0;
    }
    if (g_audio_opened) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        g_audio_opened = 0;
    }
    if (g_initialized)
        fprintf(stderr, "[SDL2] shut down (%d periods written, %u underruns)\n",
                g_frames_written, g_underruns);
    g_initialized = 0;
}

int xa2_is_active(void)
{
    return g_initialized;
}

/* Hand one EP period to the queue. SDL copies the samples, so the caller's
 * buffer is free on return. Nothing is ever refused by depth: the queue is
 * unbounded and pacing by queue depth holds it at the marks. */
int xa2_submit_samples(const int16_t *samples, int num_samples)
{
    if (!g_initialized || !g_dev || num_samples <= 0) return 0;
#if defined(__SWITCH__)
    {
        uint32_t wr = g_nx_write;
        uint32_t rd = __atomic_load_n(&g_nx_read, __ATOMIC_ACQUIRE);
        uint32_t free_f = NX_RING_FRAMES - (wr - rd);
        uint32_t n = (uint32_t)num_samples;
        if (n > free_f)
            n = free_f;
        if (n > 0) {
            uint32_t pos = wr & NX_RING_MASK;
            uint32_t first = NX_RING_FRAMES - pos;
            if (first > n)
                first = n;
            memcpy(&g_nx_ring[pos * SDLA_CHANNELS], samples,
                   first * SDLA_CHANNELS * sizeof(int16_t));
            if (n > first) {
                memcpy(&g_nx_ring[0], samples + first * SDLA_CHANNELS,
                       (n - first) * SDLA_CHANNELS * sizeof(int16_t));
            }
            __atomic_store_n(&g_nx_write, wr + n, __ATOMIC_RELEASE);
        }
        g_frames_written++;
        g_samples_queued += (uint64_t)n;
        if (!__atomic_load_n(&g_primed, __ATOMIC_RELAXED)) {
            int low, high;
            xa2_pacing_marks(g_buf_samples, g_num_bufs, 256, &low, &high);
            if ((wr + n - rd) < (uint32_t)low)
                return 1;
            __atomic_store_n(&g_primed, 1, __ATOMIC_RELEASE);
        }
        return 1;
    }
#else
    if (SDL_QueueAudio(g_dev, samples,
                       (Uint32)num_samples * SDLA_CHANNELS * sizeof(int16_t)) != 0) {
        fprintf(stderr, "[SDL2] SDL_QueueAudio failed: %s\n", SDL_GetError());
        return 0;
    }
    g_frames_written++;
    g_samples_queued += (uint64_t)num_samples;
    /* The pacer's low mark (the same marks apu_core paces by; 256 is one EP
     * period) before the first pull: the pacer fills to its high mark, so
     * the low one is always reached. */
    if (!g_primed) {
        int low, high;
        xa2_pacing_marks(g_buf_samples, g_num_bufs, 256, &low, &high);
        if (SDL_GetQueuedAudioSize(g_dev) / (SDLA_CHANNELS * sizeof(int16_t))
                < (Uint32)low)
            return 1;
        g_primed = 1;
        SDL_PauseAudioDevice(g_dev, 0);
    }
    return 1;
#endif
}

int xa2_get_buffer_size(void)
{
    return g_buf_samples;
}

int xa2_get_buffer_count(void)
{
    return g_num_bufs;
}

/* Samples queued and not yet pulled by the device thread. The device holds
 * up to one more buffer in flight, which this does not count, the same way
 * XAudio2's BuffersQueued does not count the one playing. Also the underrun
 * detector: an empty queue after audio has started means the device's last
 * pull was short and padded with silence; counted once per dry spell and
 * reported at most once a second. A drain announced by xa2_expect_drain
 * (the frame thread pausing) is not one. */
int xa2_queued_samples(void)
{
    Uint32 queued;

    if (!g_initialized || !g_dev) return 0;
#if defined(__SWITCH__)
    queued = __atomic_load_n(&g_nx_write, __ATOMIC_ACQUIRE)
           - __atomic_load_n(&g_nx_read, __ATOMIC_ACQUIRE);
#else
    queued = SDL_GetQueuedAudioSize(g_dev) / (SDLA_CHANNELS * sizeof(int16_t));
#endif
    if (queued == 0 && g_frames_written > 0 && g_primed) {
        if (!g_dry) {
            int64_t now = now_ms();
            g_dry = 1;
            g_underruns++;
            if (now - g_underrun_logged_ms >= 1000) {
                g_underrun_logged_ms = now;
                fprintf(stderr, "[SDL2] underrun x%u\n", g_underruns);
            }
        }
    } else {
        g_dry = 0;
    }
    return (int)queued;
}

void xa2_expect_drain(void)
{
    g_dry = 1;
}

unsigned xa2_underruns(void)
{
    return g_underruns;
}

/* What the device thread has pulled off the queue; it pulls one device
 * buffer per callback, so this leads the speaker by up to one buffer. */
uint64_t xa2_samples_played(void)
{
    uint64_t queued;

    if (!g_initialized || !g_dev) return 0;
    queued = SDL_GetQueuedAudioSize(g_dev) / (SDLA_CHANNELS * sizeof(int16_t));
    return g_samples_queued > queued ? g_samples_queued - queued : 0;
}

#endif /* !_WIN32 */
