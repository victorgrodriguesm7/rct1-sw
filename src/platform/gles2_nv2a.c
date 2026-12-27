/*
 * OpenGL ES 2.0 NV2A render backend for Nintendo Switch (M7).
 *
 * Implements Nv2aBackend (clear, draw, flip) directly on the Tegra X1 Maxwell
 * GPU via libnx + Mesa/Nouveau EGL + GLES2, with zero CPU rasterization and
 * zero framebuffer readback.
 *
 * Renders NV2A batches into an offscreen FBO matching the guest surface
 * dimensions (640x480) and blits to the Switch display (720p handheld /
 * 1080p docked) on flip() using aspect-preserving 4:3/16:9 viewport math.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "gles2_nv2a.h"
#include "enhancements.h"
#include "joycon_preview.h"
#include "nx_profile.h"
#include "switch_nx.h"

#include <nv2a_backend.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__SWITCH__)

#include <GLES2/gl2.h>
#include <SDL.h>
#include <d3d8_swizzle.h>

extern ptrdiff_t xbox_GetMemoryOffset(void);
extern void xbox_FramebufferWindowSetDirectGL(int enabled);
extern int  xbox_FramebufferWindowAcquireGL(void);
extern void xbox_FramebufferWindowSwapGL(void);
extern void xbox_FramebufferWindowGetDrawableSize(int *out_w, int *out_h);

/* ---- Shaders ------------------------------------------------------------ */

static const char *k_nv2a_vs_src =
    "attribute vec4 aPos;\n"
    "attribute vec4 aCol;\n"
    "attribute vec2 aUV;\n"
    "varying vec4 vCol;\n"
    "varying vec2 vUV;\n"
    "void main() {\n"
    "    gl_Position = aPos;\n"
    "    vCol = aCol;\n"
    "    vUV = aUV;\n"
    "}\n";

/* Note: decoded textures are 0xAARRGGBB (little-endian B,G,R,A bytes) uploaded
 * as GL_RGBA, so `.bgra` swizzles to (R,G,B,A) on the GPU with zero CPU swap. */
static const char *k_nv2a_fs_src =
    "precision mediump float;\n"
    "uniform sampler2D uTex;\n"
    "uniform int uAlphaEnable;\n"
    "uniform int uAlphaFunc;\n"
    "uniform float uAlphaRef;\n"
    "varying vec4 vCol;\n"
    "varying vec2 vUV;\n"
    "void main() {\n"
    "    vec4 t = texture2D(uTex, vUV).bgra;\n"
    "    vec4 c = t * vCol;\n"
    "    if (uAlphaEnable != 0) {\n"
    "        bool pass = true;\n"
    "        if (uAlphaFunc == 0) pass = false;\n"
    "        else if (uAlphaFunc == 1) pass = (c.a < uAlphaRef);\n"
    "        else if (uAlphaFunc == 2) pass = (abs(c.a - uAlphaRef) <= 0.002);\n"
    "        else if (uAlphaFunc == 3) pass = (c.a <= uAlphaRef);\n"
    "        else if (uAlphaFunc == 4) pass = (c.a > uAlphaRef);\n"
    "        else if (uAlphaFunc == 5) pass = (abs(c.a - uAlphaRef) > 0.002);\n"
    "        else if (uAlphaFunc == 6) pass = (c.a >= uAlphaRef);\n"
    "        if (!pass) discard;\n"
    "    }\n"
    "    gl_FragColor = c;\n"
    "}\n";

static const char *k_blit_vs_src =
    "attribute vec2 aPos;\n"
    "attribute vec2 aUV;\n"
    "varying vec2 vUV;\n"
    "void main() {\n"
    "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
    "    vUV = aUV;\n"
    "}\n";

static const char *k_blit_fs_src =
    "precision mediump float;\n"
    "uniform sampler2D uTex;\n"
    "varying vec2 vUV;\n"
    "void main() {\n"
    "    gl_FragColor = vec4(texture2D(uTex, vUV).rgb, 1.0);\n"
    "}\n";

/* ---- Data structures ---------------------------------------------------- */

typedef struct {
    float pos[4];
    float col[4];
    float uv[2];
} GlNv2aVert;

typedef struct {
    uint32_t offset, width, height, pitch, color;
    uint64_t hash;
    uint64_t last_used;
    int      joycon_flag;
    float    vert_dx;
    float    vert_dy;
    GLuint   tex_id;
    GLenum   last_filter;
    GLenum   last_wrap_u;
    GLenum   last_wrap_v;
} GlTexEntry;

#define GL_MAX_TEXTURES  128
#define GL_VBO_RING_SIZE (2u * 1024u * 1024u)
#define FPS_HUD_W        128
#define FPS_HUD_H        16
#define FPS_HUD_BUCKETS  20
#define NX_MENU_W        256
#define NX_MENU_H        148
#ifndef GL_DEPTH_COMPONENT24_OES
#define GL_DEPTH_COMPONENT24_OES 0x81A6
#endif

static struct {
    int        registered;
    int        gl_ready;
    int        gl_failed;
    uint32_t   draws, clears, flips;
    uint64_t   tex_hits, tex_misses;
    char       device_name[128];

    /* Main NV2A shader program */
    GLuint     prog;
    GLint      loc_pos, loc_col, loc_uv;
    GLint      loc_tex, loc_alpha_en, loc_alpha_fn, loc_alpha_ref;

    /* Present blit program */
    GLuint     blit_prog;
    GLint      blit_loc_pos, blit_loc_uv, blit_loc_tex;

    /* Streaming ring VBO for NV2A draws + static VBO for present blit */
    GLuint     vbo;
    size_t     vbo_off;
    GLuint     blit_vbo;
    GlNv2aVert *vbuf;
    size_t     vbuf_cap;

    /* Offscreen FBO (color texture + 16-bit depth renderbuffer) */
    uint32_t   rt_w, rt_h;
    GLuint     fbo;
    GLuint     rt_color_tex;
    GLuint     rt_depth_rb;

    /* 1x1 white dummy texture */
    GLuint     white_tex;

    /* Texture cache */
    GlTexEntry textures[GL_MAX_TEXTURES];
    uint64_t   use_clock;
    uint32_t  *decode_buf;
    size_t     decode_cap;

    /* Cached Morton lookup tables for fast swizzled texture unswizzle */
    uint32_t   swz_w, swz_h;
    uint32_t   swz_mx[4096];
    uint32_t   swz_my[4096];

    /* Last alpha-test uniform cache */
    int        last_alpha_en;
    int        last_alpha_fn;
    float      last_alpha_ref;

    /* On-screen FPS HUD (RCT1SW_FPS_HUD=1, zero SD I/O) */
    GLuint     fps_tex;
    uint64_t   fps_freq;
    uint64_t   fps_bucket_start;
    uint32_t   fps_cur_frames;
    uint32_t   fps_b_frames[FPS_HUD_BUCKETS];
    double     fps_b_sec[FPS_HUD_BUCKETS];
    int        fps_b_head;
    int        fps_b_count;
    int        fps_hud_ready;
    uint32_t   fps_pixels[FPS_HUD_W * FPS_HUD_H];

    /* Integrated in-game Switch overlay menu (L+R+Minus) */
    GLuint     menu_tex;
    int        menu_ready;
    uint32_t   menu_last_ver;
    uint32_t   menu_pixels[NX_MENU_W * NX_MENU_H];
} s_gl;

/* ---- Shader compilation ------------------------------------------------- */

static GLuint compile_shader(GLenum type, const char *src)
{
    GLuint sh = glCreateShader(type);
    if (!sh)
        return 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        fprintf(stderr, "[GLES2] Shader compile error: %s\n", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static GLuint link_program(const char *vs_src, const char *fs_src)
{
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        fprintf(stderr, "[GLES2] Program link error: %s\n", log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

/* ---- Lazy GL initialization on the NV2A executor thread ----------------- */

static int ensure_gl_init(void)
{
    if (s_gl.gl_ready)
        return 1;
    if (s_gl.gl_failed)
        return 0;

    /* Pin NV2A/GLES2 executor thread to core 1 (guest CPU on core 0, APU on core 2). */
    rct1sw_nx_set_thread_core(1);

    if (!xbox_FramebufferWindowAcquireGL()) {
        fprintf(stderr, "[GLES2] Failed to acquire SDL GLES2 context on NV2A thread\n");
        s_gl.gl_failed = 1;
        return 0;
    }

    const char *renderer = (const char *)glGetString(GL_RENDERER);
    const char *version  = (const char *)glGetString(GL_VERSION);
    snprintf(s_gl.device_name, sizeof(s_gl.device_name), "%s (%s)",
             renderer ? renderer : "GLES2", version ? version : "2.0");

    s_gl.prog = link_program(k_nv2a_vs_src, k_nv2a_fs_src);
    s_gl.blit_prog = link_program(k_blit_vs_src, k_blit_fs_src);
    if (!s_gl.prog || !s_gl.blit_prog) {
        s_gl.gl_failed = 1;
        return 0;
    }

    s_gl.loc_pos      = glGetAttribLocation(s_gl.prog, "aPos");
    s_gl.loc_col      = glGetAttribLocation(s_gl.prog, "aCol");
    s_gl.loc_uv       = glGetAttribLocation(s_gl.prog, "aUV");
    s_gl.loc_tex      = glGetUniformLocation(s_gl.prog, "uTex");
    s_gl.loc_alpha_en = glGetUniformLocation(s_gl.prog, "uAlphaEnable");
    s_gl.loc_alpha_fn = glGetUniformLocation(s_gl.prog, "uAlphaFunc");
    s_gl.loc_alpha_ref = glGetUniformLocation(s_gl.prog, "uAlphaRef");

    s_gl.blit_loc_pos = glGetAttribLocation(s_gl.blit_prog, "aPos");
    s_gl.blit_loc_uv  = glGetAttribLocation(s_gl.blit_prog, "aUV");
    s_gl.blit_loc_tex = glGetUniformLocation(s_gl.blit_prog, "uTex");

    glGenBuffers(1, &s_gl.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)GL_VBO_RING_SIZE, NULL, GL_STREAM_DRAW);
    s_gl.vbo_off = 0;

    static const float blit_quad[24] = {
        -1.0f, -1.0f,  0.0f, 0.0f,
         1.0f, -1.0f,  1.0f, 0.0f,
         1.0f,  1.0f,  1.0f, 1.0f,
        -1.0f, -1.0f,  0.0f, 0.0f,
         1.0f,  1.0f,  1.0f, 1.0f,
        -1.0f,  1.0f,  0.0f, 1.0f,
    };
    glGenBuffers(1, &s_gl.blit_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.blit_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(blit_quad), blit_quad, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    /* 1x1 opaque white fallback texture */
    uint32_t white_px = 0xFFFFFFFFu;
    glGenTextures(1, &s_gl.white_tex);
    glBindTexture(GL_TEXTURE_2D, s_gl.white_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white_px);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    s_gl.last_alpha_en = -1;
    s_gl.last_alpha_fn = -1;
    s_gl.last_alpha_ref = -1.0f;

    s_gl.gl_ready = 1;
    fprintf(stderr, "[GLES2] Hardware NV2A backend active on '%s'\n", s_gl.device_name);
    return 1;
}

static int ensure_render_target(uint32_t w, uint32_t h)
{
    if (!w || !h)
        return 0;
    if (s_gl.fbo && s_gl.rt_w == w && s_gl.rt_h == h)
        return 1;

    if (s_gl.fbo) {
        glDeleteFramebuffers(1, &s_gl.fbo);
        s_gl.fbo = 0;
    }
    if (s_gl.rt_color_tex) {
        glDeleteTextures(1, &s_gl.rt_color_tex);
        s_gl.rt_color_tex = 0;
    }
    if (s_gl.rt_depth_rb) {
        glDeleteRenderbuffers(1, &s_gl.rt_depth_rb);
        s_gl.rt_depth_rb = 0;
    }

    glGenTextures(1, &s_gl.rt_color_tex);
    glBindTexture(GL_TEXTURE_2D, s_gl.rt_color_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    glGenRenderbuffers(1, &s_gl.rt_depth_rb);
    glBindRenderbuffer(GL_RENDERBUFFER, s_gl.rt_depth_rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24_OES, (GLsizei)w, (GLsizei)h);

    glGenFramebuffers(1, &s_gl.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_gl.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, s_gl.rt_color_tex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, s_gl.rt_depth_rb);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        /* Fallback to core GLES2 16-bit depth if OES_depth24 is unavailable. */
        glBindRenderbuffer(GL_RENDERBUFFER, s_gl.rt_depth_rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, (GLsizei)w, (GLsizei)h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                  GL_RENDERBUFFER, s_gl.rt_depth_rb);
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    }
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "[GLES2] FBO incomplete (status=0x%X, %ux%u)\n",
                (unsigned)status, w, h);
        return 0;
    }

    s_gl.rt_w = w;
    s_gl.rt_h = h;
    return 1;
}

/* ---- Fast raw-bytes hashing & fast linear texture decode ---------------- */

static inline uint64_t fnv1a64_update(uint64_t h, const uint8_t *p, size_t n)
{
    const uint64_t *p64 = (const uint64_t *)p;
    size_t n64 = n / 8u;
    if (((uintptr_t)p & 7u) == 0u) {
        for (size_t i = 0; i < n64; ++i) {
            h ^= p64[i];
            h *= 1099511628211ULL;
        }
        p += n64 * 8u;
        n &= 7u;
    }
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static int guest_addr_valid(uint32_t va, size_t nbytes)
{
    if (nbytes == 0 || nbytes > 0x04000000u)
        return 0;
    uint32_t low = va & 0x03FFFFFFu;
    if (!((va >= 0x80000000u && va < 0x84000000u) || va < 0x04000000u))
        return 0;
    return (size_t)low + nbytes <= 0x04000000u;
}

/* Compute a content hash directly from guest RAM before decoding.
 * Returns 1 on success (setting *out_hash), or 0 for formats that depend on
 * external state (e.g. palettized 0x0B) where decoded bytes must be hashed. */
static int hash_raw_guest_texture(const Nv2aTexture *tex, uint64_t *out_hash)
{
    uint32_t fmt = tex->color;
    uint32_t w = tex->width, h = tex->height;
    const uint8_t *mem = (const uint8_t *)xbox_GetMemoryOffset();
    uint64_t hash = 14695981039346656037ULL;
    hash ^= ((uint64_t)fmt << 32) | ((uint64_t)w << 16) | h;
    hash *= 1099511628211ULL;

    /* DXT1 (0x0C), DXT3 (0x0E), DXT5 (0x0F) */
    if (fmt == 0x0Cu || fmt == 0x0Eu || fmt == 0x0Fu) {
        size_t bb = (fmt == 0x0Cu) ? 8u : 16u;
        size_t bytes = (size_t)((w + 3u) >> 2) * (size_t)((h + 3u) >> 2) * bb;
        if (!guest_addr_valid(tex->offset, bytes))
            return 0;
        *out_hash = fnv1a64_update(hash, mem + tex->offset, bytes);
        return 1;
    }

    /* Linear 32-bit formats */
    if (fmt == 0x12u || fmt == 0x1Eu || fmt == 0x3Fu || fmt == 0x40u || fmt == 0x41u) {
        size_t row_bytes = (size_t)w * 4u;
        size_t pitch = tex->pitch ? tex->pitch : row_bytes;
        size_t span = (h > 1u) ? (size_t)(h - 1u) * pitch + row_bytes : row_bytes;
        if (!guest_addr_valid(tex->offset, span))
            return 0;
        const uint8_t *base = mem + tex->offset;
        if (pitch == row_bytes) {
            hash = fnv1a64_update(hash, base, span);
        } else {
            for (uint32_t y = 0; y < h; ++y)
                hash = fnv1a64_update(hash, base + (size_t)y * pitch, row_bytes);
        }
        *out_hash = hash;
        return 1;
    }

    /* Linear 16-bit formats */
    if (fmt == 0x10u || fmt == 0x11u || fmt == 0x1Cu || fmt == 0x1Du) {
        size_t row_bytes = (size_t)w * 2u;
        size_t pitch = tex->pitch ? tex->pitch : row_bytes;
        size_t span = (h > 1u) ? (size_t)(h - 1u) * pitch + row_bytes : row_bytes;
        if (!guest_addr_valid(tex->offset, span))
            return 0;
        const uint8_t *base = mem + tex->offset;
        if (pitch == row_bytes) {
            hash = fnv1a64_update(hash, base, span);
        } else {
            for (uint32_t y = 0; y < h; ++y)
                hash = fnv1a64_update(hash, base + (size_t)y * pitch, row_bytes);
        }
        *out_hash = hash;
        return 1;
    }

    /* Linear 8-bit formats */
    if (fmt == 0x13u || fmt == 0x1Bu || fmt == 0x1Fu) {
        size_t row_bytes = (size_t)w;
        size_t pitch = tex->pitch ? tex->pitch : row_bytes;
        size_t span = (h > 1u) ? (size_t)(h - 1u) * pitch + row_bytes : row_bytes;
        if (!guest_addr_valid(tex->offset, span))
            return 0;
        const uint8_t *base = mem + tex->offset;
        if (pitch == row_bytes) {
            hash = fnv1a64_update(hash, base, span);
        } else {
            for (uint32_t y = 0; y < h; ++y)
                hash = fnv1a64_update(hash, base + (size_t)y * pitch, row_bytes);
        }
        *out_hash = hash;
        return 1;
    }

    /* Swizzled 32-bit (0x06 A8R8G8B8, 0x07 X8R8G8B8) */
    if (fmt == 0x06u || fmt == 0x07u) {
        size_t bytes = (size_t)w * h * 4u;
        if (!guest_addr_valid(tex->offset, bytes))
            return 0;
        *out_hash = fnv1a64_update(hash, mem + tex->offset, bytes);
        return 1;
    }

    /* Swizzled 16-bit (0x02 A1R5G5B5, 0x03 X1R5G5B5, 0x04 A4R4G4B4, 0x05 R5G6B5) */
    if (fmt == 0x02u || fmt == 0x03u || fmt == 0x04u || fmt == 0x05u) {
        size_t bytes = (size_t)w * h * 2u;
        if (!guest_addr_valid(tex->offset, bytes))
            return 0;
        *out_hash = fnv1a64_update(hash, mem + tex->offset, bytes);
        return 1;
    }

    /* Swizzled 8-bit palettized (0x0B SZ_I8_A8R8G8B8):
     * Full 1024x512 park viewport changes nearly every frame; hash the full
     * 1 KB palette plus a 64-byte-strided sample of pixel data (8 KB instead
     * of 512 KB) to detect static pause/menu frames in <0.05 ms while avoiding
     * scanning 512 KB on every animated gameplay frame. */
    if (fmt == 0x0Bu) {
        uint32_t pal_va = nv2a_backend_get_palette();
        size_t bytes = (size_t)w * h;
        if (!pal_va || !guest_addr_valid(tex->offset, bytes) || !guest_addr_valid(pal_va, 1024u))
            return 0;
        hash = fnv1a64_update(hash, mem + pal_va, 1024u);
        if (bytes >= 262144u) {
            const uint8_t *p = mem + tex->offset;
            for (size_t off = 0; off + 8u <= bytes; off += 64u) {
                uint64_t v;
                memcpy(&v, p + off, 8u);
                hash ^= v;
                hash *= 1099511628211ULL;
            }
            *out_hash = hash;
        } else {
            *out_hash = fnv1a64_update(hash, mem + tex->offset, bytes);
        }
        return 1;
    }

    return 0;
}

static void ensure_swizzle_tables(uint32_t w, uint32_t h)
{
    if (s_gl.swz_w == w && s_gl.swz_h == h)
        return;
    uint32_t mask_x = 0, mask_y = 0;
    xbox_swizzle_masks(w, h, &mask_x, &mask_y);
    for (uint32_t x = 0; x < w; ++x)
        s_gl.swz_mx[x] = swizzle_deposit(x, mask_x);
    for (uint32_t y = 0; y < h; ++y)
        s_gl.swz_my[y] = swizzle_deposit(y, mask_y);
    s_gl.swz_w = w;
    s_gl.swz_h = h;
}

static inline uint32_t expand_bits(uint32_t v, int bits)
{
    return (v << (8 - bits)) | (v >> (2 * bits - 8));
}

/* Fast scanline decode for common linear/swizzled formats; supports optional
 * top-left sub-rectangle (sub_w x sub_h) for 0x0B so RCT1's 1024x512 park
 * viewport only unswizzles and uploads the visible 640x480 region (-41% work). */
static int fast_decode_texture_rect(const Nv2aTexture *tex, uint32_t *out,
                                    uint32_t sub_w, uint32_t sub_h)
{
    uint32_t fmt = tex->color;
    uint32_t w = tex->width, h = tex->height;
    const uint8_t *mem = (const uint8_t *)xbox_GetMemoryOffset();
    if (!sub_w || sub_w > w) sub_w = w;
    if (!sub_h || sub_h > h) sub_h = h;

    if (fmt == 0x12u || fmt == 0x1Eu) {
        size_t row_bytes = (size_t)w * 4u;
        size_t pitch = tex->pitch ? tex->pitch : row_bytes;
        size_t span = (h > 1u) ? (size_t)(h - 1u) * pitch + row_bytes : row_bytes;
        if (guest_addr_valid(tex->offset, span)) {
            const uint8_t *base = mem + tex->offset;
            for (uint32_t y = 0; y < h; ++y) {
                const uint32_t *src = (const uint32_t *)(base + (size_t)y * pitch);
                uint32_t *dst = out + (size_t)y * w;
                if (fmt == 0x12u) {
                    memcpy(dst, src, row_bytes);
                } else {
                    for (uint32_t x = 0; x < w; ++x)
                        dst[x] = src[x] | 0xFF000000u;
                }
            }
            return 1;
        }
    } else if (fmt == 0x11u) { /* LIN_R5G6B5 */
        size_t row_bytes = (size_t)w * 2u;
        size_t pitch = tex->pitch ? tex->pitch : row_bytes;
        size_t span = (h > 1u) ? (size_t)(h - 1u) * pitch + row_bytes : row_bytes;
        if (guest_addr_valid(tex->offset, span)) {
            const uint8_t *base = mem + tex->offset;
            for (uint32_t y = 0; y < h; ++y) {
                const uint16_t *src = (const uint16_t *)(base + (size_t)y * pitch);
                uint32_t *dst = out + (size_t)y * w;
                for (uint32_t x = 0; x < w; ++x) {
                    uint32_t t = src[x];
                    dst[x] = 0xFF000000u
                           | (expand_bits((t >> 11) & 0x1Fu, 5) << 16)
                           | (expand_bits((t >>  5) & 0x3Fu, 6) <<  8)
                           |  expand_bits( t        & 0x1Fu, 5);
                }
            }
            return 1;
        }
    } else if (fmt == 0x10u || fmt == 0x1Cu) { /* LIN_A1R5G5B5 / LIN_X1R5G5B5 */
        size_t row_bytes = (size_t)w * 2u;
        size_t pitch = tex->pitch ? tex->pitch : row_bytes;
        size_t span = (h > 1u) ? (size_t)(h - 1u) * pitch + row_bytes : row_bytes;
        if (guest_addr_valid(tex->offset, span)) {
            const uint8_t *base = mem + tex->offset;
            for (uint32_t y = 0; y < h; ++y) {
                const uint16_t *src = (const uint16_t *)(base + (size_t)y * pitch);
                uint32_t *dst = out + (size_t)y * w;
                for (uint32_t x = 0; x < w; ++x) {
                    uint32_t t = src[x];
                    uint32_t a = (fmt == 0x1Cu || (t & 0x8000u)) ? 0xFF000000u : 0u;
                    dst[x] = a
                           | (expand_bits((t >> 10) & 0x1Fu, 5) << 16)
                           | (expand_bits((t >>  5) & 0x1Fu, 5) <<  8)
                           |  expand_bits( t        & 0x1Fu, 5);
                }
            }
            return 1;
        }
    } else if (fmt == 0x0Bu) { /* SZ_I8_A8R8G8B8 (RCT1 1024x512 palettized viewport) */
        uint32_t pal_va = nv2a_backend_get_palette();
        size_t bytes = (size_t)w * h;
        if (pal_va && w <= 4096u && h <= 4096u &&
            guest_addr_valid(tex->offset, bytes) && guest_addr_valid(pal_va, 1024u)) {
            ensure_swizzle_tables(w, h);
            const uint8_t *src = mem + tex->offset;
            const uint32_t *pal = (const uint32_t *)(mem + pal_va);
            const uint32_t *mx = s_gl.swz_mx;
            const uint32_t *my_tbl = s_gl.swz_my;
            uint32_t x4 = sub_w & ~3u;
            for (uint32_t y = 0; y < sub_h; ++y) {
                uint32_t my = my_tbl[y];
                uint32_t *dst = out + (size_t)y * sub_w;
                uint32_t x = 0;
                for (; x < x4; x += 4u) {
                    dst[x]      = pal[src[my | mx[x]]];
                    dst[x + 1u] = pal[src[my | mx[x + 1u]]];
                    dst[x + 2u] = pal[src[my | mx[x + 2u]]];
                    dst[x + 3u] = pal[src[my | mx[x + 3u]]];
                }
                for (; x < sub_w; ++x)
                    dst[x] = pal[src[my | mx[x]]];
            }
            return 1;
        }
    } else if (fmt == 0x04u) { /* SZ_A4R4G4B4 (UI/font swizzled textures) */
        size_t bytes = (size_t)w * h * 2u;
        if (w <= 4096u && h <= 4096u && guest_addr_valid(tex->offset, bytes)) {
            ensure_swizzle_tables(w, h);
            const uint16_t *src = (const uint16_t *)(mem + tex->offset);
            const uint32_t *mx = s_gl.swz_mx;
            for (uint32_t y = 0; y < h; ++y) {
                uint32_t my = s_gl.swz_my[y];
                uint32_t *dst = out + (size_t)y * w;
                for (uint32_t x = 0; x < w; ++x) {
                    uint32_t t = src[my | mx[x]];
                    uint32_t a = (t >> 12) & 0x0Fu;
                    uint32_t r = (t >>  8) & 0x0Fu;
                    uint32_t g = (t >>  4) & 0x0Fu;
                    uint32_t b =  t        & 0x0Fu;
                    dst[x] = (a << 28) | (a << 24)
                           | (r << 20) | (r << 16)
                           | (g << 12) | (g <<  8)
                           | (b <<  4) |  b;
                }
            }
            return 1;
        }
    } else if (fmt == 0x05u) { /* SZ_R5G6B5 */
        size_t bytes = (size_t)w * h * 2u;
        if (w <= 4096u && h <= 4096u && guest_addr_valid(tex->offset, bytes)) {
            ensure_swizzle_tables(w, h);
            const uint16_t *src = (const uint16_t *)(mem + tex->offset);
            const uint32_t *mx = s_gl.swz_mx;
            for (uint32_t y = 0; y < h; ++y) {
                uint32_t my = s_gl.swz_my[y];
                uint32_t *dst = out + (size_t)y * w;
                for (uint32_t x = 0; x < w; ++x) {
                    uint32_t t = src[my | mx[x]];
                    dst[x] = 0xFF000000u
                           | (expand_bits((t >> 11) & 0x1Fu, 5) << 16)
                           | (expand_bits((t >>  5) & 0x3Fu, 6) <<  8)
                           |  expand_bits( t        & 0x1Fu, 5);
                }
            }
            return 1;
        }
    } else if (fmt == 0x06u || fmt == 0x07u) { /* SZ_A8R8G8B8 / SZ_X8R8G8B8 */
        size_t bytes = (size_t)w * h * 4u;
        if (w <= 4096u && h <= 4096u && guest_addr_valid(tex->offset, bytes)) {
            ensure_swizzle_tables(w, h);
            const uint32_t *src = (const uint32_t *)(mem + tex->offset);
            const uint32_t *mx = s_gl.swz_mx;
            uint32_t or_mask = (fmt == 0x07u) ? 0xFF000000u : 0u;
            for (uint32_t y = 0; y < h; ++y) {
                uint32_t my = s_gl.swz_my[y];
                uint32_t *dst = out + (size_t)y * w;
                for (uint32_t x = 0; x < w; ++x)
                    dst[x] = src[my | mx[x]] | or_mask;
            }
            return 1;
        }
    }

    return nv2a_backend_decode_texture(tex, out);
}

static GLuint get_texture(const Nv2aTexture *tex, uint32_t sub_w, uint32_t sub_h,
                          float *out_dx, float *out_dy,
                          GLenum *out_filter, GLenum *out_wrap_u, GLenum *out_wrap_v)
{
    if (out_dx) *out_dx = 0.0f;
    if (out_dy) *out_dy = 0.0f;
    if (!tex || !tex->width || !tex->height || tex->width > 4096 || tex->height > 4096)
        return s_gl.white_tex;

    int joycon_on = rct1sw_enhancements_get()->joycon_preview ? 1 : 0;
    uint64_t raw_hash = 0;
    int have_raw_hash = hash_raw_guest_texture(tex, &raw_hash);

    int slot = -1, empty = -1, lru = 0;
    for (int i = 0; i < GL_MAX_TEXTURES; ++i) {
        GlTexEntry *e = &s_gl.textures[i];
        if (e->tex_id && e->offset == tex->offset &&
            e->width == tex->width && e->height == tex->height &&
            e->color == tex->color) {
            slot = i;
            break;
        }
        if (!e->tex_id && empty < 0)
            empty = i;
        if (e->last_used < s_gl.textures[lru].last_used)
            lru = i;
    }

    /* Fast cache hit: raw guest bytes unchanged -> zero decode & zero upload! */
    if (have_raw_hash && slot >= 0 &&
        s_gl.textures[slot].hash == raw_hash &&
        s_gl.textures[slot].joycon_flag == joycon_on) {
        GlTexEntry *e = &s_gl.textures[slot];
        e->last_used = ++s_gl.use_clock;
        s_gl.tex_hits++;
        if (out_dx) *out_dx = e->vert_dx;
        if (out_dy) *out_dy = e->vert_dy;
        if (out_filter) *out_filter = e->last_filter;
        if (out_wrap_u) *out_wrap_u = e->last_wrap_u;
        if (out_wrap_v) *out_wrap_v = e->last_wrap_v;
        return e->tex_id;
    }

    /* Cache miss (or palettized format): decode texture. */
    size_t pixels = (size_t)tex->width * tex->height;
    if (pixels > s_gl.decode_cap) {
        uint32_t *nb = (uint32_t *)realloc(s_gl.decode_buf, pixels * 4u);
        if (!nb)
            return s_gl.white_tex;
        s_gl.decode_buf = nb;
        s_gl.decode_cap = pixels;
    }

    /* Only use sub-rectangle decode/upload for already-allocated 0x0B textures. */
    int use_sub = (slot >= 0 && tex->color == 0x0Bu &&
                   sub_w > 0u && sub_h > 0u &&
                   (sub_w < tex->width || sub_h < tex->height) &&
                   sub_w <= tex->width && sub_h <= tex->height);
    uint32_t dec_w = use_sub ? sub_w : tex->width;
    uint32_t dec_h = use_sub ? sub_h : tex->height;

    if (!fast_decode_texture_rect(tex, s_gl.decode_buf, dec_w, dec_h))
        return s_gl.white_tex;

    float vdx = 0.0f, vdy = 0.0f;
    if (joycon_on) {
        uint32_t nbytes = rct1sw_joycon_candidate_bytes(tex->width, tex->height, tex->color);
        if (nbytes && guest_addr_valid(tex->offset, nbytes)) {
            const uint8_t *raw = (const uint8_t *)((uintptr_t)tex->offset + (uintptr_t)xbox_GetMemoryOffset());
            rct1sw_joycon_maybe_replace_tex(tex->width, tex->height, tex->color, raw,
                                            s_gl.decode_buf, &vdx, &vdy);
        }
    }

    uint64_t final_hash = have_raw_hash
        ? raw_hash
        : fnv1a64_update(14695981039346656037ULL, (const uint8_t *)s_gl.decode_buf, pixels * 4u);

    /* Secondary cache hit for palettized formats whose decoded pixels match */
    if (!have_raw_hash && slot >= 0 &&
        s_gl.textures[slot].hash == final_hash &&
        s_gl.textures[slot].joycon_flag == joycon_on) {
        GlTexEntry *e = &s_gl.textures[slot];
        e->last_used = ++s_gl.use_clock;
        s_gl.tex_hits++;
        if (out_dx) *out_dx = e->vert_dx;
        if (out_dy) *out_dy = e->vert_dy;
        if (out_filter) *out_filter = e->last_filter;
        if (out_wrap_u) *out_wrap_u = e->last_wrap_u;
        if (out_wrap_v) *out_wrap_v = e->last_wrap_v;
        return e->tex_id;
    }

    s_gl.tex_misses++;
    int recreate = 0;
    if (slot < 0) {
        slot = (empty >= 0) ? empty : lru;
        recreate = 1;
    }

    GlTexEntry *e = &s_gl.textures[slot];
    if (recreate) {
        if (!e->tex_id)
            glGenTextures(1, &e->tex_id);
        e->offset = tex->offset;
        e->width = tex->width;
        e->height = tex->height;
        e->color = tex->color;
        e->last_filter = 0;
        e->last_wrap_u = 0;
        e->last_wrap_v = 0;
    }
    e->pitch = tex->pitch;
    e->hash = final_hash;
    e->joycon_flag = joycon_on;
    e->last_used = ++s_gl.use_clock;
    e->vert_dx = vdx;
    e->vert_dy = vdy;

    glBindTexture(GL_TEXTURE_2D, e->tex_id);
    if (recreate) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)tex->width, (GLsizei)tex->height,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, s_gl.decode_buf);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)dec_w, (GLsizei)dec_h,
                        GL_RGBA, GL_UNSIGNED_BYTE, s_gl.decode_buf);
    }

    if (out_dx) *out_dx = vdx;
    if (out_dy) *out_dy = vdy;
    if (out_filter) *out_filter = e->last_filter;
    if (out_wrap_u) *out_wrap_u = e->last_wrap_u;
    if (out_wrap_v) *out_wrap_v = e->last_wrap_v;
    return e->tex_id;
}

/* ---- NV2A -> GLES2 enum mapping ----------------------------------------- */

static GLenum map_blend_factor(uint32_t nv)
{
    switch (nv) {
    case 0x0000: return GL_ZERO;
    case 0x0001: return GL_ONE;
    case 0x0300: return GL_SRC_COLOR;
    case 0x0301: return GL_ONE_MINUS_SRC_COLOR;
    case 0x0302: return GL_SRC_ALPHA;
    case 0x0303: return GL_ONE_MINUS_SRC_ALPHA;
    case 0x0304: return GL_DST_ALPHA;
    case 0x0305: return GL_ONE_MINUS_DST_ALPHA;
    case 0x0306: return GL_DST_COLOR;
    case 0x0307: return GL_ONE_MINUS_DST_COLOR;
    case 0x0308: return GL_SRC_ALPHA_SATURATE;
    case 0x8001: return GL_CONSTANT_COLOR;
    case 0x8002: return GL_ONE_MINUS_CONSTANT_COLOR;
    case 0x8003: return GL_CONSTANT_ALPHA;
    case 0x8004: return GL_ONE_MINUS_CONSTANT_ALPHA;
    default:     return GL_ONE;
    }
}

static GLenum map_blend_eq(uint32_t nv)
{
    switch (nv) {
    case 0x8006: return GL_FUNC_ADD;
    case 0x800A: return GL_FUNC_SUBTRACT;
    case 0x800B: return GL_FUNC_REVERSE_SUBTRACT;
    default:     return GL_FUNC_ADD;
    }
}

static GLenum map_compare_op(uint32_t nv)
{
    switch (nv) {
    case 0x0200: return GL_NEVER;
    case 0x0201: return GL_LESS;
    case 0x0202: return GL_EQUAL;
    case 0x0203: return GL_LEQUAL;
    case 0x0204: return GL_GREATER;
    case 0x0205: return GL_NOTEQUAL;
    case 0x0206: return GL_GEQUAL;
    case 0x0207: return GL_ALWAYS;
    default:     return GL_ALWAYS;
    }
}

/* ---- Nv2aBackend callbacks ---------------------------------------------- */

static void gles2_clear(const Nv2aSurface *s, const Nv2aRenderState *rs,
                        uint32_t flags, uint32_t argb, uint32_t zstencil)
{
    (void)rs;
    if (!s_gl.registered || !s || !s->width || !s->height)
        return;
    if (!ensure_gl_init() || !ensure_render_target(s->width, s->height))
        return;

    glBindFramebuffer(GL_FRAMEBUFFER, s_gl.fbo);
    glViewport(0, 0, (GLsizei)s_gl.rt_w, (GLsizei)s_gl.rt_h);
    glDisable(GL_SCISSOR_TEST);

    GLbitfield mask = 0;
    if (flags & 0xF0u) {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor((float)((argb >> 16) & 0xFFu) / 255.0f,
                     (float)((argb >>  8) & 0xFFu) / 255.0f,
                     (float)( argb        & 0xFFu) / 255.0f,
                     (float)((argb >> 24) & 0xFFu) / 255.0f);
        mask |= GL_COLOR_BUFFER_BIT;
    }
    if (flags & 0x01u) {
        glDepthMask(GL_TRUE);
        glClearDepthf((float)(zstencil >> 8) / 16777215.0f);
        mask |= GL_DEPTH_BUFFER_BIT;
    }
    if (mask)
        glClear(mask);

    s_gl.clears++;
}

static void gles2_draw(const Nv2aSurface *s, const Nv2aBatch *b)
{
    if (!s_gl.registered || !s || !b || !b->count || !b->vertices || !b->state)
        return;
    if (!ensure_gl_init() || !ensure_render_target(s->width, s->height))
        return;

    uint64_t t0 = rct1sw_nx_profile_now_ns();

    glBindFramebuffer(GL_FRAMEBUFFER, s_gl.fbo);
    glViewport(0, 0, (GLsizei)s_gl.rt_w, (GLsizei)s_gl.rt_h);
    glDisable(GL_SCISSOR_TEST);

    uint32_t sub_w = 0u, sub_h = 0u;
    if (b->texture && b->texture->color == 0x0Bu &&
        b->texture->width == 1024u && b->texture->height == 512u &&
        b->count <= 24u) {
        float max_u = 0.0f, max_v = 0.0f;
        for (uint32_t i = 0; i < b->count; ++i) {
            if (b->vertices[i].u > max_u) max_u = b->vertices[i].u;
            if (b->vertices[i].v > max_v) max_v = b->vertices[i].v;
        }
        if (max_u > 0.0f && max_u <= 640.5f && max_v > 0.0f && max_v <= 480.5f) {
            sub_w = 640u;
            sub_h = 480u;
        }
    }

    float tex_dx = 0.0f, tex_dy = 0.0f;
    GLenum cur_filt = 0, cur_wu = 0, cur_wv = 0;
    GLuint tex_id = get_texture(b->texture, sub_w, sub_h, &tex_dx, &tex_dy, &cur_filt, &cur_wu, &cur_wv);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_id);

    if (b->texture && tex_id != s_gl.white_tex) {
        uint32_t mag = (b->texture->filter >> 24) & 0x0Fu;
        GLenum want_filt = (mag == 2u) ? GL_LINEAR : GL_NEAREST;
        int npot = ((b->texture->width & (b->texture->width - 1u)) != 0u) ||
                   ((b->texture->height & (b->texture->height - 1u)) != 0u);
        /* OpenGL ES 2.0 requires GL_CLAMP_TO_EDGE for NPOT textures. */
        GLenum want_wu = (npot || b->texture->addr_u == 3u) ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        GLenum want_wv = (npot || b->texture->addr_v == 3u) ? GL_CLAMP_TO_EDGE : GL_REPEAT;

        if (want_filt != cur_filt) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)want_filt);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)want_filt);
        }
        if (want_wu != cur_wu)
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)want_wu);
        if (want_wv != cur_wv)
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)want_wv);

        /* Record updated sampler parameters on the cached entry */
        for (int i = 0; i < GL_MAX_TEXTURES; ++i) {
            if (s_gl.textures[i].tex_id == tex_id) {
                s_gl.textures[i].last_filter = want_filt;
                s_gl.textures[i].last_wrap_u = want_wu;
                s_gl.textures[i].last_wrap_v = want_wv;
                break;
            }
        }
    }

    /* Render state */
    const Nv2aRenderState *rs = b->state;
    if (rs->blend_enable) {
        glEnable(GL_BLEND);
        glBlendFunc(map_blend_factor(rs->blend_src), map_blend_factor(rs->blend_dst));
        glBlendEquation(map_blend_eq(rs->blend_eq));
        glBlendColor((float)((rs->blend_color >> 16) & 0xFFu) / 255.0f,
                     (float)((rs->blend_color >>  8) & 0xFFu) / 255.0f,
                     (float)( rs->blend_color        & 0xFFu) / 255.0f,
                     (float)((rs->blend_color >> 24) & 0xFFu) / 255.0f);
    } else {
        glDisable(GL_BLEND);
    }

    if (rs->depth_test_enable) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(map_compare_op(rs->depth_func));
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glDepthMask((rs->depth_test_enable && rs->depth_write) ? GL_TRUE : GL_FALSE);

    /* NV2A color_mask == 0 means default (all channels enabled), matching vk_nv2a.c. */
    uint32_t cm = rs->color_mask;
    if (cm == 0u) {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    } else {
        glColorMask((cm & 0x00010000u) ? GL_TRUE : GL_FALSE,
                    (cm & 0x00000100u) ? GL_TRUE : GL_FALSE,
                    (cm & 0x00000001u) ? GL_TRUE : GL_FALSE,
                    (cm & 0x01000000u) ? GL_TRUE : GL_FALSE);
    }

    if (rs->cull_enable && (rs->cull_face == 0x0404u || rs->cull_face == 0x0405u)) {
        glEnable(GL_CULL_FACE);
        glCullFace(rs->cull_face == 0x0404u ? GL_FRONT : GL_BACK);
        /* Screen-space CW in Y-down maps to NDC CW in Y-up (top-left->top-right->bottom-left). */
        glFrontFace(rs->front_face == 0x0900u ? GL_CW : GL_CCW);
    } else {
        glDisable(GL_CULL_FACE);
    }

    /* Convert vertices to GLES2 NDC (+Y up, Z in [-1, 1]) */
    if (b->count > s_gl.vbuf_cap) {
        size_t ncap = b->count < 1024u ? 1024u : b->count * 2u;
        GlNv2aVert *nb = (GlNv2aVert *)realloc(s_gl.vbuf, ncap * sizeof(GlNv2aVert));
        if (!nb)
            return;
        s_gl.vbuf = nb;
        s_gl.vbuf_cap = ncap;
    }

    GlNv2aVert *dst = s_gl.vbuf;
    float inv_w = 2.0f / (float)s->width;
    float inv_h = 2.0f / (float)s->height;
    float inv_tw = (b->texture && b->texture->width) ? (1.0f / (float)b->texture->width) : 0.0f;
    float inv_th = (b->texture && b->texture->height) ? (1.0f / (float)b->texture->height) : 0.0f;
    float z_scale = (rs->depth_max > 1.0f) ? (1.0f / rs->depth_max) : 1.0f;

    for (uint32_t i = 0; i < b->count; ++i) {
        const Nv2aVertex *v = &b->vertices[i];
        float z = v->z * z_scale;
        if (z < 0.0f) z = 0.0f;
        if (z > 1.0f) z = 1.0f;
        dst[i].pos[0] = (v->x + tex_dx) * inv_w - 1.0f;
        dst[i].pos[1] = 1.0f - (v->y + tex_dy) * inv_h;
        dst[i].pos[2] = z * 2.0f - 1.0f;
        dst[i].pos[3] = 1.0f;
        uint32_t d = v->diffuse;
        dst[i].col[0] = (float)((d >> 16) & 0xFFu) / 255.0f;
        dst[i].col[1] = (float)((d >>  8) & 0xFFu) / 255.0f;
        dst[i].col[2] = (float)( d        & 0xFFu) / 255.0f;
        dst[i].col[3] = (float)((d >> 24) & 0xFFu) / 255.0f;
        dst[i].uv[0]  = v->u * inv_tw;
        dst[i].uv[1]  = v->v * inv_th;
    }

    glUseProgram(s_gl.prog);
    glUniform1i(s_gl.loc_tex, 0);

    int a_en = rs->alpha_test_enable ? 1 : 0;
    int a_fn = (rs->alpha_func >= 0x200u && rs->alpha_func <= 0x207u)
               ? (int)(rs->alpha_func - 0x200u) : 7;
    float a_ref = (float)(rs->alpha_ref & 0xFFu) / 255.0f;
    if (a_en != s_gl.last_alpha_en) {
        glUniform1i(s_gl.loc_alpha_en, a_en);
        s_gl.last_alpha_en = a_en;
    }
    if (a_en && a_fn != s_gl.last_alpha_fn) {
        glUniform1i(s_gl.loc_alpha_fn, a_fn);
        s_gl.last_alpha_fn = a_fn;
    }
    if (a_en && a_ref != s_gl.last_alpha_ref) {
        glUniform1f(s_gl.loc_alpha_ref, a_ref);
        s_gl.last_alpha_ref = a_ref;
    }

    size_t vbytes = (size_t)b->count * sizeof(GlNv2aVert);
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    size_t draw_off = 0;
    if (vbytes > GL_VBO_RING_SIZE) {
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)vbytes, s_gl.vbuf, GL_STREAM_DRAW);
        s_gl.vbo_off = GL_VBO_RING_SIZE; /* force re-orphan on next normal draw */
        draw_off = 0;
    } else {
        if (s_gl.vbo_off + vbytes > GL_VBO_RING_SIZE) {
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)GL_VBO_RING_SIZE, NULL, GL_STREAM_DRAW);
            s_gl.vbo_off = 0;
        }
        draw_off = s_gl.vbo_off;
        glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)draw_off, (GLsizeiptr)vbytes, s_gl.vbuf);
        s_gl.vbo_off = (draw_off + vbytes + 15u) & ~(size_t)15u;
    }

    glEnableVertexAttribArray((GLuint)s_gl.loc_pos);
    glEnableVertexAttribArray((GLuint)s_gl.loc_col);
    glEnableVertexAttribArray((GLuint)s_gl.loc_uv);
    glVertexAttribPointer((GLuint)s_gl.loc_pos, 4, GL_FLOAT, GL_FALSE,
                          sizeof(GlNv2aVert), (const void *)(uintptr_t)draw_off);
    glVertexAttribPointer((GLuint)s_gl.loc_col, 4, GL_FLOAT, GL_FALSE,
                          sizeof(GlNv2aVert), (const void *)(uintptr_t)(draw_off + 4 * sizeof(float)));
    glVertexAttribPointer((GLuint)s_gl.loc_uv,  2, GL_FLOAT, GL_FALSE,
                          sizeof(GlNv2aVert), (const void *)(uintptr_t)(draw_off + 8 * sizeof(float)));

    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)b->count);

    glDisableVertexAttribArray((GLuint)s_gl.loc_pos);
    glDisableVertexAttribArray((GLuint)s_gl.loc_col);
    glDisableVertexAttribArray((GLuint)s_gl.loc_uv);

    s_gl.draws++;
    rct1sw_nx_profile_record_draw(rct1sw_nx_profile_now_ns() - t0, b->count / 3u);
}

/* ---- On-screen FPS HUD (RCT1SW_FPS_HUD=1, zero SD I/O) ------------------ */

static const uint8_t *fps_hud_glyph(char ch)
{
    static const uint8_t g_blank[7] = { 0, 0, 0, 0, 0, 0, 0 };
    static const uint8_t g_digits[10][7] = {
        { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, /* 0 */
        { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* 1 */
        { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F }, /* 2 */
        { 0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E }, /* 3 */
        { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, /* 4 */
        { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E }, /* 5 */
        { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E }, /* 6 */
        { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, /* 7 */
        { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, /* 8 */
        { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C }, /* 9 */
    };
    static const uint8_t g_alpha[26][7] = {
        { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, /* A */
        { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E }, /* B */
        { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E }, /* C */
        { 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C }, /* D */
        { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F }, /* E */
        { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 }, /* F */
        { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F }, /* G */
        { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, /* H */
        { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* I */
        { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C }, /* J */
        { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 }, /* K */
        { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F }, /* L */
        { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 }, /* M */
        { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 }, /* N */
        { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, /* O */
        { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 }, /* P */
        { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D }, /* Q */
        { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 }, /* R */
        { 0x0E, 0x11, 0x10, 0x0E, 0x01, 0x11, 0x0E }, /* S */
        { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, /* T */
        { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, /* U */
        { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 }, /* V */
        { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11 }, /* W */
        { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 }, /* X */
        { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 }, /* Y */
        { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F }, /* Z */
    };
    static const uint8_t g_dot[7]   = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C };
    static const uint8_t g_dash[7]  = { 0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x00 };
    static const uint8_t g_colon[7] = { 0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00 };
    static const uint8_t g_slash[7] = { 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10 };
    static const uint8_t g_plus[7]  = { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 };
    static const uint8_t g_gt[7]    = { 0x10, 0x08, 0x04, 0x02, 0x04, 0x08, 0x10 };
    static const uint8_t g_bang[7]  = { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 };
    static const uint8_t g_lp[7]    = { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 };
    static const uint8_t g_rp[7]    = { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 };
    static const uint8_t g_under[7] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F };

    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    if (ch >= '0' && ch <= '9') return g_digits[ch - '0'];
    if (ch >= 'A' && ch <= 'Z') return g_alpha[ch - 'A'];
    switch (ch) {
        case '.': return g_dot;
        case '-': return g_dash;
        case ':': return g_colon;
        case '/': return g_slash;
        case '+': return g_plus;
        case '>': return g_gt;
        case '!': return g_bang;
        case '(': return g_lp;
        case ')': return g_rp;
        case '_': return g_under;
        default:  return g_blank;
    }
}

static void fps_hud_render_texture(double cur_fps, double avg_fps, int valid)
{
    /* RGBA bytes in little-endian: 0xAABBGGRR (blit shader outputs .rgb). */
    const uint32_t bg     = 0xFF1C1612u; /* #12161C */
    const uint32_t border = 0xFF554133u; /* #334155 */
    const uint32_t label  = 0xFFB8A394u; /* #94A3B8 */
    const uint32_t white  = 0xFFF9F5F1u; /* #F1F5F9 */
    uint32_t cur_col = (cur_fps >= 50.0) ? 0xFF80DE4Au  /* #4ADE80 green */
                     : (cur_fps >= 30.0) ? 0xFF15CCFAu  /* #FACC15 amber */
                                         : 0xFF7171F8u; /* #F87171 red */
    if (!valid)
        cur_col = label;

    for (int y = 0; y < FPS_HUD_H; ++y) {
        for (int x = 0; x < FPS_HUD_W; ++x) {
            int is_border = (x == 0 || y == 0 || x == FPS_HUD_W - 1 || y == FPS_HUD_H - 1);
            s_gl.fps_pixels[y * FPS_HUD_W + x] = is_border ? border : bg;
        }
    }

    char text[24];
    if (valid) {
        if (cur_fps > 999.9) cur_fps = 999.9;
        if (avg_fps > 999.9) avg_fps = 999.9;
        snprintf(text, sizeof(text), "FPS %4.1f AVG %4.1f", cur_fps, avg_fps);
    } else {
        snprintf(text, sizeof(text), "FPS --.- AVG --.-");
    }

    int len = (int)strlen(text);
    int total_w = len * 6 - 1;
    int x0 = (FPS_HUD_W - total_w) / 2;
    if (x0 < 3) x0 = 3;
    int y0 = (FPS_HUD_H - 7) / 2;
    const char *avg_pos = strstr(text, "AVG");
    int avg_idx = avg_pos ? (int)(avg_pos - text) : len;

    for (int i = 0; i < len; ++i) {
        const uint8_t *g = fps_hud_glyph(text[i]);
        uint32_t col = label;
        if (i >= 4 && i < avg_idx)
            col = cur_col;
        else if (i >= avg_idx + 4)
            col = white;
        int cx = x0 + i * 6;
        for (int gy = 0; gy < 7; ++gy) {
            uint8_t row = g[gy];
            int ty = (FPS_HUD_H - 1) - (y0 + gy); /* blit_vbo has v=0 at bottom */
            if (ty < 1 || ty >= FPS_HUD_H - 1)
                continue;
            for (int gx = 0; gx < 5; ++gx) {
                if (row & (1u << (4 - gx))) {
                    int tx = cx + gx;
                    if (tx >= 1 && tx < FPS_HUD_W - 1)
                        s_gl.fps_pixels[ty * FPS_HUD_W + tx] = col;
                }
            }
        }
    }

    glBindTexture(GL_TEXTURE_2D, s_gl.fps_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, FPS_HUD_W, FPS_HUD_H,
                    GL_RGBA, GL_UNSIGNED_BYTE, s_gl.fps_pixels);
}

static void fps_hud_tick_and_draw(int dw, int dh)
{
    uint64_t now = SDL_GetPerformanceCounter();
    if (!s_gl.fps_hud_ready) {
        s_gl.fps_freq = SDL_GetPerformanceFrequency();
        if (!s_gl.fps_freq)
            s_gl.fps_freq = 1000000ULL;
        s_gl.fps_bucket_start = now;
        s_gl.fps_cur_frames = 0;
        s_gl.fps_b_head = 0;
        s_gl.fps_b_count = 0;

        glGenTextures(1, &s_gl.fps_tex);
        glBindTexture(GL_TEXTURE_2D, s_gl.fps_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, FPS_HUD_W, FPS_HUD_H, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        fps_hud_render_texture(0.0, 0.0, 0);
        s_gl.fps_hud_ready = 1;
    }

    s_gl.fps_cur_frames++;
    double elapsed = (double)(now - s_gl.fps_bucket_start) / (double)s_gl.fps_freq;
    if (elapsed >= 0.25) {
        s_gl.fps_b_frames[s_gl.fps_b_head] = s_gl.fps_cur_frames;
        s_gl.fps_b_sec[s_gl.fps_b_head] = elapsed;
        s_gl.fps_b_head = (s_gl.fps_b_head + 1) % FPS_HUD_BUCKETS;
        if (s_gl.fps_b_count < FPS_HUD_BUCKETS)
            s_gl.fps_b_count++;
        s_gl.fps_cur_frames = 0;
        s_gl.fps_bucket_start = now;

        /* Current FPS: last 2 buckets (0.5 s) for responsive, steady readout. */
        uint32_t cur_f = 0;
        double cur_s = 0.0;
        int cur_n = s_gl.fps_b_count < 2 ? s_gl.fps_b_count : 2;
        for (int i = 0; i < cur_n; ++i) {
            int idx = (s_gl.fps_b_head - 1 - i + FPS_HUD_BUCKETS) % FPS_HUD_BUCKETS;
            cur_f += s_gl.fps_b_frames[idx];
            cur_s += s_gl.fps_b_sec[idx];
        }

        /* Rolling average: up to 20 buckets (5.0 s). */
        uint32_t avg_f = 0;
        double avg_s = 0.0;
        for (int i = 0; i < s_gl.fps_b_count; ++i) {
            avg_f += s_gl.fps_b_frames[i];
            avg_s += s_gl.fps_b_sec[i];
        }

        double cur_fps = (cur_s > 0.0) ? ((double)cur_f / cur_s) : 0.0;
        double avg_fps = (avg_s > 0.0) ? ((double)avg_f / avg_s) : 0.0;
        fps_hud_render_texture(cur_fps, avg_fps, 1);
    }

    int scale = (dh >= 1000) ? 3 : 2;
    int hud_w = FPS_HUD_W * scale;
    int hud_h = FPS_HUD_H * scale;
    int margin = (dh >= 1000) ? 18 : 12;
    (void)dw;
    glViewport(margin, dh - margin - hud_h, hud_w, hud_h);
    glBindTexture(GL_TEXTURE_2D, s_gl.fps_tex);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

/* ---- Integrated In-Game Switch Overlay Menu (L+ZL+R+ZR) ----------------- */

static void nx_menu_draw_text(int x0, int y0, const char *text, uint32_t col)
{
    for (int i = 0; text[i]; ++i) {
        const uint8_t *g = fps_hud_glyph(text[i]);
        int cx = x0 + i * 6;
        for (int gy = 0; gy < 7; ++gy) {
            uint8_t row = g[gy];
            int ty = (NX_MENU_H - 1) - (y0 + gy); /* blit_vbo has v=0 at bottom */
            if (ty < 1 || ty >= NX_MENU_H - 1) continue;
            for (int gx = 0; gx < 5; ++gx) {
                if (row & (1u << (4 - gx))) {
                    int tx = cx + gx;
                    if (tx >= 1 && tx < NX_MENU_W - 1)
                        s_gl.menu_pixels[ty * NX_MENU_W + tx] = col;
                }
            }
        }
    }
}

static void nx_menu_fill_rect(int x0, int y0, int w, int h, uint32_t col)
{
    for (int gy = 0; gy < h; ++gy) {
        int ty = (NX_MENU_H - 1) - (y0 + gy);
        if (ty < 1 || ty >= NX_MENU_H - 1) continue;
        for (int gx = 0; gx < w; ++gx) {
            int tx = x0 + gx;
            if (tx >= 1 && tx < NX_MENU_W - 1)
                s_gl.menu_pixels[ty * NX_MENU_W + tx] = col;
        }
    }
}

static void nx_menu_render_texture(void)
{
    const uint32_t bg       = 0xEB1E1813u; /* dark slate */
    const uint32_t header   = 0xFF33261Cu; /* title bar */
    const uint32_t border   = 0xFF9E774Fu; /* warm accent border */
    const uint32_t hi_bg    = 0xFF4F3B27u; /* selected row highlight */
    const uint32_t white    = 0xFFF9F5F1u;
    const uint32_t muted    = 0xFFB8A394u;
    const uint32_t green    = 0xFF80DE4Au;
    const uint32_t amber    = 0xFF15CCFAu;
    const uint32_t red      = 0xFF7171F8u;

    for (int y = 0; y < NX_MENU_H; ++y) {
        for (int x = 0; x < NX_MENU_W; ++x) {
            int is_border = (x == 0 || y == 0 || x == NX_MENU_W - 1 || y == NX_MENU_H - 1);
            s_gl.menu_pixels[y * NX_MENU_W + x] = is_border ? border : bg;
        }
    }

    nx_menu_fill_rect(1, 1, NX_MENU_W - 2, 18, header);
    nx_menu_draw_text(10, 6, "RCT1-SW SETTINGS (L+ZL+R+ZR)", amber);

    const Rct1swEnhancements *e = rct1sw_enhancements_get();
    int cur = rct1sw_nx_menu_cursor();
    int flash = rct1sw_nx_menu_saved_flash();

    const char *labels[7] = {
        "FPS HUD",
        "CPU BOOST (1785MHZ)",
        "WIDESCREEN",
        "TOUCH CURSOR",
        "FAST FORWARD",
        "UNCAPPED FPS",
        "SAVE TO RCT1SW_ENV.TXT"
    };
    char vals[7][16];
    uint32_t vcols[7];

    snprintf(vals[0], sizeof(vals[0]), "%s", e->fps_hud ? "ON" : "OFF");
    vcols[0] = e->fps_hud ? green : muted;

    snprintf(vals[1], sizeof(vals[1]), "%s", e->cpu_boost ? "ON" : "OFF");
    vcols[1] = e->cpu_boost ? amber : muted;

    snprintf(vals[2], sizeof(vals[2]), "%s",
             e->widescreen_mode == RCT1SW_WS_1080P ? "1080P" :
             e->widescreen_mode == RCT1SW_WS_720P  ? "720P"  : "OFF");
    vcols[2] = e->widescreen_mode ? green : muted;

    snprintf(vals[3], sizeof(vals[3]), "%s", e->touch_cursor ? "ON" : "OFF");
    vcols[3] = e->touch_cursor ? green : muted;

    snprintf(vals[4], sizeof(vals[4]), "%dX", e->fast_forward);
    vcols[4] = (e->fast_forward > 1) ? amber : muted;

    snprintf(vals[5], sizeof(vals[5]), "%s", e->uncapped_fps ? "ON" : "OFF");
    vcols[5] = e->uncapped_fps ? green : muted;

    if (flash > 0) {
        snprintf(vals[6], sizeof(vals[6]), "SAVED!");
        vcols[6] = green;
    } else if (flash < 0) {
        snprintf(vals[6], sizeof(vals[6]), "ERROR!");
        vcols[6] = red;
    } else {
        snprintf(vals[6], sizeof(vals[6]), "PRESS A");
        vcols[6] = amber;
    }

    for (int i = 0; i < 7; ++i) {
        int ry = 24 + i * 15;
        if (i == cur) {
            nx_menu_fill_rect(4, ry - 2, NX_MENU_W - 8, 12, hi_bg);
            nx_menu_draw_text(8, ry, ">", amber);
        }
        nx_menu_draw_text(18, ry, labels[i], (i == cur) ? white : muted);
        int vlen = (int)strlen(vals[i]);
        int vx = NX_MENU_W - 10 - vlen * 6;
        nx_menu_draw_text(vx, ry, vals[i], vcols[i]);
    }

    nx_menu_fill_rect(1, NX_MENU_H - 16, NX_MENU_W - 2, 15, header);
    nx_menu_draw_text(10, NX_MENU_H - 11, "UP/DN:MOVE  A/LR:SET  B:CLOSE", muted);

    glBindTexture(GL_TEXTURE_2D, s_gl.menu_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, NX_MENU_W, NX_MENU_H,
                    GL_RGBA, GL_UNSIGNED_BYTE, s_gl.menu_pixels);
}

static void nx_menu_draw(int dw, int dh)
{
    if (!s_gl.menu_ready) {
        glGenTextures(1, &s_gl.menu_tex);
        glBindTexture(GL_TEXTURE_2D, s_gl.menu_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, NX_MENU_W, NX_MENU_H, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        s_gl.menu_ready = 1;
        s_gl.menu_last_ver = 0u;
    }

    uint32_t ver = rct1sw_nx_menu_version();
    if (ver != s_gl.menu_last_ver) {
        nx_menu_render_texture();
        s_gl.menu_last_ver = ver;
    }

    int scale = (dh >= 1000) ? 3 : 2;
    int mw = NX_MENU_W * scale;
    int mh = NX_MENU_H * scale;
    int mx = (dw - mw) / 2;
    int my = (dh - mh) / 2;
    glViewport(mx, my, mw, mh);
    glBindTexture(GL_TEXTURE_2D, s_gl.menu_tex);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

static void gles2_flip(void)
{
    if (!s_gl.registered || !s_gl.gl_ready || !s_gl.rt_color_tex)
        return;

    uint64_t t0 = rct1sw_nx_profile_now_ns();

    int dw = 1280, dh = 720;
    xbox_FramebufferWindowGetDrawableSize(&dw, &dh);
    if (dw <= 0) dw = 1280;
    if (dh <= 0) dh = 720;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glViewport(0, 0, dw, dh);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    int32_t vx = 0, vy = 0;
    uint32_t vw = (uint32_t)dw, vh = (uint32_t)dh;
    rct1sw_widescreen_viewport((uint32_t)dw, (uint32_t)dh,
                               s_gl.rt_w ? s_gl.rt_w : 640u,
                               s_gl.rt_h ? s_gl.rt_h : 480u,
                               &vx, &vy, &vw, &vh);
    glViewport(vx, vy, (GLsizei)vw, (GLsizei)vh);

    glUseProgram(s_gl.blit_prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_gl.rt_color_tex);
    glUniform1i(s_gl.blit_loc_tex, 0);

    glBindBuffer(GL_ARRAY_BUFFER, s_gl.blit_vbo);
    glEnableVertexAttribArray((GLuint)s_gl.blit_loc_pos);
    glEnableVertexAttribArray((GLuint)s_gl.blit_loc_uv);
    glVertexAttribPointer((GLuint)s_gl.blit_loc_pos, 2, GL_FLOAT, GL_FALSE,
                          4 * sizeof(float), (const void *)0);
    glVertexAttribPointer((GLuint)s_gl.blit_loc_uv,  2, GL_FLOAT, GL_FALSE,
                          4 * sizeof(float), (const void *)(2 * sizeof(float)));
    glDrawArrays(GL_TRIANGLES, 0, 6);
    /* Draw on-screen FPS HUD in top-left corner when RCT1SW_FPS_HUD=1. */
    if (rct1sw_enhancements_get()->fps_hud)
        fps_hud_tick_and_draw(dw, dh);
    /* Draw integrated settings overlay menu when toggled via L+ZL+R+ZR. */
    if (rct1sw_nx_menu_is_open())
        nx_menu_draw(dw, dh);

    glDisableVertexAttribArray((GLuint)s_gl.blit_loc_pos);
    glDisableVertexAttribArray((GLuint)s_gl.blit_loc_uv);

    /* Orphan the streaming NV2A ring VBO once per frame for the next frame. */
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)GL_VBO_RING_SIZE, NULL, GL_STREAM_DRAW);
    s_gl.vbo_off = 0;

    xbox_FramebufferWindowSwapGL();

    if (s_gl.flips == 0 || s_gl.flips == 60) {
        uint32_t center_px = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, s_gl.fbo);
        glReadPixels((GLint)(s_gl.rt_w / 2u), (GLint)(s_gl.rt_h / 2u),
                     1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &center_px);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        fprintf(stderr,
                "[GLES2] flip #%u drawable=%dx%d vp=(%d,%d,%u,%u) fbo=%ux%u center=0x%08X glErr=0x%X\n",
                s_gl.flips + 1u, dw, dh, (int)vx, (int)vy, vw, vh,
                s_gl.rt_w, s_gl.rt_h, center_px, (unsigned)glGetError());
    }

    s_gl.flips++;
    rct1sw_nx_profile_record_flip(rct1sw_nx_profile_now_ns() - t0,
                                  s_gl.tex_hits, s_gl.tex_misses);
}

static const Nv2aBackend s_gles2_backend = {
    gles2_clear,
    gles2_draw,
    gles2_flip,
};

int gles2_nv2a_init(void)
{
    if (s_gl.registered)
        return 1;
    memset(&s_gl, 0, sizeof(s_gl));
    snprintf(s_gl.device_name, sizeof(s_gl.device_name), "Switch GLES2 (pending)");
    xbox_FramebufferWindowSetDirectGL(1);
    nv2a_backend_register(&s_gles2_backend);
    s_gl.registered = 1;
    fprintf(stderr, "[GLES2] Registered direct hardware NV2A OpenGL ES 2.0 backend\n");
    return 1;
}

void gles2_nv2a_print_summary(void)
{
    if (!s_gl.registered)
        return;
    fprintf(stderr,
            "[GLES2] Summary: device='%s' draws=%u clears=%u flips=%u "
            "tex_hits=%llu tex_misses=%llu\n",
            s_gl.device_name, s_gl.draws, s_gl.clears, s_gl.flips,
            (unsigned long long)s_gl.tex_hits,
            (unsigned long long)s_gl.tex_misses);
}

void gles2_nv2a_shutdown(void)
{
    if (s_gl.registered) {
        nv2a_backend_register(NULL);
        gles2_nv2a_print_summary();
    }
    free(s_gl.vbuf);
    free(s_gl.decode_buf);
    memset(&s_gl, 0, sizeof(s_gl));
}

int gles2_nv2a_active(void) { return s_gl.registered; }
uint32_t gles2_nv2a_draw_count(void) { return s_gl.draws; }
uint32_t gles2_nv2a_clear_count(void) { return s_gl.clears; }
uint32_t gles2_nv2a_flip_count(void) { return s_gl.flips; }
const char *gles2_nv2a_device_name(void) { return s_gl.device_name; }

#else /* Non-Switch host */

int gles2_nv2a_init(void) { return 0; }
void gles2_nv2a_print_summary(void) {}
void gles2_nv2a_shutdown(void) {}
int gles2_nv2a_active(void) { return 0; }
uint32_t gles2_nv2a_draw_count(void) { return 0; }
uint32_t gles2_nv2a_clear_count(void) { return 0; }
uint32_t gles2_nv2a_flip_count(void) { return 0; }
const char *gles2_nv2a_device_name(void) { return ""; }

#endif /* __SWITCH__ */
