/**
 * rct1-sw — M5 Enhancement Configuration & Env File Loader.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "enhancements.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#endif

static Rct1swEnhancements s_enh = {
    RCT1SW_WS_OFF,
    0,
    0,
    0,
    1,
    0,
    0
};

static int str_ieq(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static int parse_bool_env(const char *name)
{
    const char *v = getenv(name);
    if (!v || !*v)
        return 0;
    if (str_ieq(v, "0") || str_ieq(v, "false") || str_ieq(v, "off") || str_ieq(v, "no"))
        return 0;
    return 1;
}

static int parse_widescreen_env(void)
{
    const char *v = getenv("RCT1SW_WIDESCREEN");
    if (!v || !*v)
        return RCT1SW_WS_OFF;
    if (str_ieq(v, "0") || str_ieq(v, "off") || str_ieq(v, "false") || str_ieq(v, "4:3"))
        return RCT1SW_WS_OFF;
    if (str_ieq(v, "2") || str_ieq(v, "1080p") || str_ieq(v, "docked") || str_ieq(v, "1920x1080"))
        return RCT1SW_WS_1080P;
    if (str_ieq(v, "1") || str_ieq(v, "720p") || str_ieq(v, "handheld") || str_ieq(v, "1280x720") ||
        str_ieq(v, "16:9") || str_ieq(v, "on") || str_ieq(v, "true"))
        return RCT1SW_WS_720P;
    return RCT1SW_WS_OFF;
}

static int parse_fast_forward_env(void)
{
    const char *v = getenv("RCT1SW_FAST_FORWARD");
    if (!v || !*v)
        return 1;
    if (str_ieq(v, "0") || str_ieq(v, "1") || str_ieq(v, "off") || str_ieq(v, "false"))
        return 1;
    if (str_ieq(v, "2") || str_ieq(v, "2x"))
        return 2;
    if (str_ieq(v, "3") || str_ieq(v, "3x"))
        return 3;
    if (str_ieq(v, "4") || str_ieq(v, "4x"))
        return 4;
    int n = atoi(v);
    if (n >= 2 && n <= 4)
        return n;
    return 1;
}

static void trim_inplace(char *s)
{
    char *start = s;
    while (*start && isspace((unsigned char)*start))
        ++start;
    if (start != s)
        memmove(s, start, strlen(start) + 1);
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        s[--len] = '\0';
}

static int env_set_if_missing(const char *key, const char *val)
{
    if (!key || !*key)
        return 0;
    /* Only permit RCT1SW_* or RECOMP_* keys from env files. */
    if (strncmp(key, "RCT1SW_", 7) != 0 && strncmp(key, "RECOMP_", 7) != 0)
        return 0;
    if (getenv(key) != NULL)
        return 0;
#if defined(_WIN32)
    return _putenv_s(key, val ? val : "") == 0 ? 1 : 0;
#else
    return setenv(key, val ? val : "", 0) == 0 ? 1 : 0;
#endif
}

int rct1sw_load_env_file(const char *path)
{
    if (!path || !*path)
        return -1;
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    char line[512];
    int applied = 0;
    while (fgets(line, (int)sizeof(line), f)) {
        trim_inplace(line);
        if (!line[0] || line[0] == '#' || line[0] == ';')
            continue;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        trim_inplace(key);
        trim_inplace(val);
        if (env_set_if_missing(key, val))
            ++applied;
    }
    fclose(f);
    return applied;
}

void rct1sw_enhancements_init(void)
{
    const char *env_file = getenv("RCT1SW_ENV_FILE");
    if (env_file && *env_file)
        rct1sw_load_env_file(env_file);

    s_enh.widescreen_mode = parse_widescreen_env();
    s_enh.switch_labels   = parse_bool_env("RCT1SW_SWITCH_LABELS");
    s_enh.joycon_preview  = parse_bool_env("RCT1SW_JOYCON_PREVIEW");
    s_enh.touch_cursor    = parse_bool_env("RCT1SW_TOUCH_CURSOR");
    s_enh.fast_forward    = parse_fast_forward_env();
    s_enh.uncapped_fps    = parse_bool_env("RCT1SW_UNCAPPED_FPS");
    s_enh.fps_hud         = parse_bool_env("RCT1SW_FPS_HUD");
    s_enh.cpu_boost       = parse_bool_env("RCT1SW_CPU_BOOST");
}

const Rct1swEnhancements *rct1sw_enhancements_get(void)
{
    return &s_enh;
}

void rct1sw_enhancements_set_widescreen(int mode)
{
    if (mode < RCT1SW_WS_OFF || mode > RCT1SW_WS_1080P)
        mode = RCT1SW_WS_OFF;
    s_enh.widescreen_mode = mode;
}

void rct1sw_enhancements_set_touch_cursor(int on)
{
    s_enh.touch_cursor = on ? 1 : 0;
}

void rct1sw_enhancements_set_fast_forward(int mult)
{
    if (mult < 1) mult = 1;
    if (mult > 4) mult = 4;
    s_enh.fast_forward = mult;
}

void rct1sw_enhancements_set_uncapped_fps(int on)
{
    s_enh.uncapped_fps = on ? 1 : 0;
}

void rct1sw_enhancements_set_fps_hud(int on)
{
    s_enh.fps_hud = on ? 1 : 0;
}

void rct1sw_enhancements_set_cpu_boost(int on)
{
    s_enh.cpu_boost = on ? 1 : 0;
}

/* Static .bss buffers so Switch Horizon fs IPC never touches stack or guest RAM. */
static char s_env_preserved[4096];
static char s_env_out[8192];

int rct1sw_save_env_file(const char *path)
{
    if (!path || !*path)
        return 0;

    /* Preserve any non-managed lines (e.g. RECOMP_* debug flags) from existing file. */
    size_t pres_len = 0;
    s_env_preserved[0] = '\0';
    FILE *in = fopen(path, "r");
    if (in) {
        char line[512];
        while (fgets(line, (int)sizeof(line), in)) {
            char tmp[512];
            strncpy(tmp, line, sizeof(tmp) - 1);
            tmp[sizeof(tmp) - 1] = '\0';
            trim_inplace(tmp);
            if (!tmp[0] || tmp[0] == '#' || tmp[0] == ';')
                continue;
            if (strncmp(tmp, "RECOMP_", 7) == 0) {
                size_t l = strlen(tmp);
                if (pres_len + l + 2 < sizeof(s_env_preserved)) {
                    memcpy(s_env_preserved + pres_len, tmp, l);
                    pres_len += l;
                    s_env_preserved[pres_len++] = '\n';
                    s_env_preserved[pres_len] = '\0';
                }
            }
        }
        fclose(in);
    }

    const char *ws = (s_enh.widescreen_mode == RCT1SW_WS_1080P) ? "1080p" :
                     (s_enh.widescreen_mode == RCT1SW_WS_720P)  ? "720p"  : "0";
    int n = snprintf(s_env_out, sizeof(s_env_out),
                     "# rct1-sw settings (saved from in-game menu: L+ZL+R+ZR)\n"
                     "RCT1SW_FPS_HUD=%d\n"
                     "RCT1SW_CPU_BOOST=%d\n"
                     "RCT1SW_WIDESCREEN=%s\n"
                     "RCT1SW_TOUCH_CURSOR=%d\n"
                     "RCT1SW_FAST_FORWARD=%d\n"
                     "RCT1SW_UNCAPPED_FPS=%d\n"
                     "RCT1SW_SWITCH_LABELS=%d\n"
                     "RCT1SW_JOYCON_PREVIEW=%d\n"
                     "%s",
                     s_enh.fps_hud,
                     s_enh.cpu_boost,
                     ws,
                     s_enh.touch_cursor,
                     s_enh.fast_forward,
                     s_enh.uncapped_fps,
                     s_enh.switch_labels,
                     s_enh.joycon_preview,
                     s_env_preserved);
    if (n <= 0 || (size_t)n >= sizeof(s_env_out))
        return 0;

    FILE *out = fopen(path, "w");
    if (!out)
        return 0;
    size_t wrote = fwrite(s_env_out, 1, (size_t)n, out);
    fclose(out);
    return wrote == (size_t)n ? 1 : 0;
}

int rct1sw_enhancements_any_enabled(void)
{
    return s_enh.widescreen_mode != RCT1SW_WS_OFF ||
           s_enh.switch_labels   != 0 ||
           s_enh.joycon_preview  != 0 ||
           s_enh.touch_cursor    != 0 ||
           s_enh.fast_forward    != 1 ||
           s_enh.uncapped_fps    != 0 ||
           s_enh.fps_hud         != 0 ||
           s_enh.cpu_boost       != 0;
}

void rct1sw_enhancements_log(void)
{
    if (!rct1sw_enhancements_any_enabled()) {
        printf("[ENH] all OFF (oracle-exact)\n");
        return;
    }
    const char *ws = (s_enh.widescreen_mode == RCT1SW_WS_1080P) ? "1080p" :
                     (s_enh.widescreen_mode == RCT1SW_WS_720P)  ? "720p"  : "off";
    printf("[ENH] widescreen=%s switch_labels=%d joycon_preview=%d "
           "touch_cursor=%d fast_forward=%dx uncapped_fps=%d fps_hud=%d%s\n",
           ws, s_enh.switch_labels, s_enh.joycon_preview,
           s_enh.touch_cursor, s_enh.fast_forward, s_enh.uncapped_fps,
           s_enh.fps_hud, s_enh.cpu_boost ? " cpu_boost=1" : "");
}

void rct1sw_widescreen_target_size(uint32_t *out_w, uint32_t *out_h)
{
    uint32_t w = 640u, h = 480u;
    if (s_enh.widescreen_mode == RCT1SW_WS_720P) {
        w = 1280u;
        h = 720u;
    } else if (s_enh.widescreen_mode == RCT1SW_WS_1080P) {
        w = 1920u;
        h = 1080u;
    }
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}

void rct1sw_widescreen_viewport(uint32_t win_w, uint32_t win_h,
                                uint32_t src_w, uint32_t src_h,
                                int32_t *vp_x, int32_t *vp_y,
                                uint32_t *vp_w, uint32_t *vp_h)
{
    if (!win_w || !win_h || !src_w || !src_h) {
        if (vp_x) *vp_x = 0;
        if (vp_y) *vp_y = 0;
        if (vp_w) *vp_w = win_w;
        if (vp_h) *vp_h = win_h;
        return;
    }
    uint32_t w, h;
    if ((uint64_t)win_w * src_h <= (uint64_t)win_h * src_w) {
        w = win_w;
        h = (uint32_t)(((uint64_t)win_w * src_h) / src_w);
    } else {
        h = win_h;
        w = (uint32_t)(((uint64_t)win_h * src_w) / src_h);
    }
    if (!w) w = 1;
    if (!h) h = 1;
    if (vp_x) *vp_x = (int32_t)((win_w - w) / 2u);
    if (vp_y) *vp_y = (int32_t)((win_h - h) / 2u);
    if (vp_w) *vp_w = w;
    if (vp_h) *vp_h = h;
}

int rct1sw_window_to_guest_coords(int32_t client_x, int32_t client_y,
                                  uint32_t win_w, uint32_t win_h,
                                  float *out_gx, float *out_gy)
{
    int32_t vx = 0, vy = 0;
    uint32_t vw = 0, vh = 0;
    rct1sw_widescreen_viewport(win_w, win_h, 640u, 480u, &vx, &vy, &vw, &vh);
    if (!vw || !vh)
        return 0;
    if (client_x < vx || client_x >= vx + (int32_t)vw ||
        client_y < vy || client_y >= vy + (int32_t)vh)
        return 0;
    float gx = ((float)(client_x - vx) + 0.5f) * (640.0f / (float)vw);
    float gy = ((float)(client_y - vy) + 0.5f) * (480.0f / (float)vh);
    if (gx < 0.0f) gx = 0.0f;
    if (gx > 639.0f) gx = 639.0f;
    if (gy < 0.0f) gy = 0.0f;
    if (gy > 479.0f) gy = 479.0f;
    if (out_gx) *out_gx = gx;
    if (out_gy) *out_gy = gy;
    return 1;
}
