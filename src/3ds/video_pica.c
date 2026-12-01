/*
 * video_pica.c - uploads the Neo Geo software-rendered frame and presents it
 * through Citro3D/Citro2D on the PICA200.
 *
 * V5 defaults to 16-bit RGB565 textures to halve memory bandwidth and VRAM/RAM
 * usage, eliminates idle VSync stalls when a VBlank has already elapsed, and
 * optionally renders the 320x224 Neo Geo FIX layer via a PICA200 RGBA5551 tile
 * atlas so HUD/menu text remains crisp even at 256x180 and 160x112.
 */
#include "video_pica.h"
#include "ng_internal.h"
#include "ng_profile_3ds.h"

#include <3ds.h>
#include <3ds/allocator/linear.h>
#include <citro2d.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum {
    GAME_WIDTH = 320,
    GAME_HEIGHT = 224,
    TOP_WIDTH = 400,
    TOP_HEIGHT = 240,
    FIX_ATLAS_W = 512,
    FIX_ATLAS_H = 256,
    FIX_ATLAS_COLS = FIX_ATLAS_W / 8, /* 64 */
    FIX_ATLAS_SLOTS = (FIX_ATLAS_W / 8) * (FIX_ATLAS_H / 8), /* 2048 */
    FIX_HASH_SIZE = 4096,
    FIX_MAX_QUADS = 40 * 28, /* 1120 */
    SPR_ATLAS_W = 1024,
    SPR_ATLAS_H = 512,
    SPR_ATLAS_COLS = SPR_ATLAS_W / 16, /* 64 */
    SPR_ATLAS_SLOTS = (SPR_ATLAS_W / 16) * (SPR_ATLAS_H / 16), /* 2048 */
    SPR_HASH_SIZE = 4096,
    SPR_MAX_CMDS = 6144,
    ATLAS_HASH_EMPTY = 0xFFFFu,
    ATLAS_HASH_TOMB = 0xFFFEu,
};

#define NG_GPU_FRAME_SENTINEL ((const void *)(uintptr_t)1)

static bool s_c3d_started;
static unsigned s_width = GAME_WIDTH;
static unsigned s_height = GAME_HEIGHT;
static unsigned s_texture_width = 512;
static unsigned s_texture_height = 256;
static bool s_rgb565 = true;
static bool s_linear_filter = false;
static bool s_fix_overlay = true;
static bool s_one_to_one = true;
static bool s_crop_304 = false;
static bool s_gpu_sprites_pref = true;
static video_bezel_mode_t s_bezel_mode = VIDEO_BEZEL_DEFAULT;

#define UPLOAD_BYTES ((size_t)s_texture_width * s_texture_height * (s_rgb565 ? 2u : 4u))

bool video_pica_set_resolution(unsigned width, unsigned height) {
    if (!((width == 320 && height == 224) ||
          (width == 256 && height == 180) ||
          (width == 160 && height == 112)))
        return false;
    if (s_c3d_started)
        return false;
    s_width = width;
    s_height = height;
    s_texture_width = width > 256 ? 512 : 256;
    s_texture_height = height > 128 ? 256 : 128;
    return true;
}

void video_pica_set_pixel_format(bool rgb565) {
    if (!s_c3d_started)
        s_rgb565 = rgb565;
}

void video_pica_set_linear_filter(bool linear) {
    if (!s_c3d_started)
        s_linear_filter = linear;
}

void video_pica_set_fix_overlay(bool enabled) {
    if (!s_c3d_started)
        s_fix_overlay = enabled;
}

void video_pica_set_one_to_one(bool enabled) {
    if (!s_c3d_started)
        s_one_to_one = enabled;
}

void video_pica_set_crop_304(bool enabled) {
    if (!s_c3d_started)
        s_crop_304 = enabled;
}

void video_pica_set_gpu_sprites(bool enabled) {
    if (!s_c3d_started)
        s_gpu_sprites_pref = enabled;
}

void video_pica_set_bezel_mode(video_bezel_mode_t mode) {
    if (!s_c3d_started)
        s_bezel_mode = mode;
}

extern const uint8_t _binary_bezel_default_t3x_start[];
extern const uint8_t _binary_bezel_default_t3x_end[];
extern const uint8_t _binary_bezel_alt_t3x_start[];
extern const uint8_t _binary_bezel_alt_t3x_end[];

static Tex3DS_Texture s_bezel_t3x;
static C3D_Tex s_bezel_tex;
static C2D_Image s_bezel_images[4];
static bool s_bezel_ready;

static C3D_RenderTarget *s_top_target;
static C3D_Tex s_frame_textures[2];
static Tex3DS_SubTexture s_frame_subtextures[2];
static C2D_Image s_frame_images[2];
static void *s_upload_bufs[2];
static unsigned s_back_buf;
static DVLB_s *s_shader;
static shaderProgram_s s_program;
static bool s_program_ready;
static void *s_vertices;
static C3D_BufInfo s_bg_buf;
static bool s_c2d_started;
static bool s_texture_ready[2];

/* PICA200 FIX layer tile atlas (RGBA5551, 8x8 Morton tiles). */
static C3D_Tex s_fix_atlas;
static bool s_fix_atlas_ready;
static void *s_fix_vertices;
static C3D_BufInfo s_fix_buf;
static uint32_t s_fix_keys[FIX_ATLAS_SLOTS];
static uint8_t s_fix_empty[FIX_ATLAS_SLOTS];
static uint16_t s_fix_hash[FIX_HASH_SIZE];
static uint16_t s_fix_used;
static uint32_t s_fix_pal_rev;
static bool s_fix_atlas_dirty;
static float s_quad_x0, s_quad_x1, s_quad_y0, s_quad_y1;

/* PICA200 GPU sprite + incremental FIX tile state (VIDEO_GPU_SPRITES). */
typedef struct {
    int16_t x, y;
    uint16_t slot;
    uint8_t w, h, r0, r1, hflip, vflip;
} ng_gpu_spr_cmd_t;

typedef struct {
    uint16_t slot;
    uint8_t col, row;
} ng_gpu_fix_cmd_t;

typedef struct {
    int16_t x, y, u, v;
} gpu_short_vtx_t;

enum {
    GPU_SHORT_MAX_QUADS = 1u + SPR_MAX_CMDS + FIX_MAX_QUADS, /* 7265 <= 16383 (65532 verts < 65535) */
    SPR_ATLAS_ROW_BYTES = SPR_ATLAS_W * 16u * 2u,             /* 32768 B per ty row */
    FIX_ATLAS_ROW_BYTES = FIX_ATLAS_W * 8u * 2u,              /* 8192 B per ty row */
};

static int s_u_proj = -1;
static int s_u_uvscale = -1;
static uint8_t *s_gpu_c3d_slab;
static gpu_short_vtx_t *s_gpu_vbos[2];
static uint16_t *s_quad_ibo;
static C3D_BufInfo s_gpu_bufs[2];
static unsigned s_gpu_vbo_idx;
static uint8_t *s_spr_stage;
static uint8_t *s_fix_stage;
static uint32_t s_spr_dirty_rows;
static uint32_t s_fix_dirty_rows;
static uint32_t s_spr_reset_seq;
static uint32_t s_fix_cached_map_rev;
static uint32_t s_fix_cached_pal_rev;
static int s_fix_cached_use_bios = -1;
static uint32_t s_fix_cached_reset_seq;
static bool s_fix_cache_valid;
static uint32_t s_dma_bytes_last_frame;
static uint64_t s_dma_bytes_total;
static uint32_t s_draw_calls_last_frame;
static uint64_t s_pending_flush_ticks;
static uint32_t s_pending_spr_quads;
static uint32_t s_pending_fix_quads;
static bool s_has_pending_scene;
static bool s_c3d_depth;
static bool s_trace_gx;

static C3D_Tex s_spr_atlas;
static bool s_spr_atlas_ready;
static uint64_t s_spr_slot_key[SPR_ATLAS_SLOTS];
static uint32_t s_spr_slot_draw[SPR_ATLAS_SLOTS];
static uint8_t s_spr_empty[SPR_ATLAS_SLOTS];
static uint16_t s_spr_hash[SPR_HASH_SIZE];
static uint16_t s_spr_cursor;
static uint16_t s_spr_tomb_cnt;
static uint16_t s_spr_dirty_slots[SPR_ATLAS_SLOTS];

static uint64_t s_fix2_slot_key[FIX_ATLAS_SLOTS];
static uint32_t s_fix2_slot_draw[FIX_ATLAS_SLOTS];
static uint8_t s_fix2_empty[FIX_ATLAS_SLOTS];
static uint16_t s_fix2_hash[FIX_HASH_SIZE];
static uint16_t s_fix2_cursor;
static uint16_t s_fix2_tomb_cnt;

static ng_gpu_spr_cmd_t s_spr_cmds[SPR_MAX_CMDS];
static ng_gpu_fix_cmd_t s_fix_cmds[FIX_MAX_QUADS];
static unsigned s_spr_cmd_count;
static unsigned s_fix_cmd_count;
static u32 s_gpu_backdrop_c2d;
static uint32_t s_gpu_draw_seq = 2;
static uint32_t s_gpu_fallbacks;
static uint32_t s_fb_midframe, s_fb_spr_slot, s_fb_fix;
static bool s_strict_midframe;

typedef enum {
    VIDEO_V3,
    VIDEO_FAST_SWIZZLE,
    VIDEO_LINEAR_TEXTURE,
    VIDEO_STATIC_QUAD,
    VIDEO_GPU_SPRITES,
    VIDEO_GPU_SPRITES_C3D,
} video_mode;

static video_mode s_mode;
static const char *const s_mode_name[] = {
    "v3", "fast-swizzle", "linear-texture", "static-quad", "gpu-sprites", "gpu-sprites-c3d"
};

enum pica_phase {
    PHASE_SWIZZLE, PHASE_FLUSH, PHASE_UPLOAD, PHASE_VSYNC, PHASE_SUBMIT, PHASE_COUNT
};
static uint64_t s_ticks[PHASE_COUNT];
static uint32_t s_frames;
static uint32_t s_gpu_samples;
static double s_gpu_ms;
static u32 s_last_vblank;
/* Callbacks run on libctru's GSP event thread after gxCmdQueueInterrupt.
 * Each counter has a single writer. Do not block or log in these callbacks. */
static volatile u32 s_gx_psc0, s_gx_p3d, s_gx_ppf;
static bool s_gx_callbacks_installed;
static void count_gx_event(void *data) {
    volatile u32 *counter = (volatile u32 *)data;
    ++*counter;
}

static void remove_gx_callbacks(void) {
    if (!s_gx_callbacks_installed) return;
    gspSetEventCallback(GSPGPU_EVENT_PSC0, NULL, NULL, false);
    gspSetEventCallback(GSPGPU_EVENT_P3D, NULL, NULL, false);
    gspSetEventCallback(GSPGPU_EVENT_PPF, NULL, NULL, false);
    s_gx_callbacks_installed = false;
}

static bool flag_present(const char *path) {
    FILE *flag = fopen(path, "rb");
    if (!flag)
        return false;
    fclose(flag);
    return true;
}

static void read_video_mode(void) {
    if (flag_present("sdmc:/3ds/MetalSlug-Old3DS/video-v3.flag"))
        s_mode = VIDEO_V3;
    else if (flag_present("sdmc:/3ds/MetalSlug-Old3DS/video-fast-swizzle.flag"))
        s_mode = VIDEO_FAST_SWIZZLE;
    else if (flag_present("sdmc:/3ds/MetalSlug-Old3DS/video-linear.flag") ||
             flag_present("sdmc:/3ds/MetalSlug-Old3DS/sw-sprites.flag"))
        s_mode = VIDEO_LINEAR_TEXTURE;
    else if (flag_present("sdmc:/3ds/MetalSlug-Old3DS/video-static-quad.flag"))
        s_mode = VIDEO_STATIC_QUAD;
    else if (flag_present("sdmc:/3ds/MetalSlug-Old3DS/video-c3d-exp.flag"))
        s_mode = VIDEO_GPU_SPRITES_C3D;
    else if (s_gpu_sprites_pref)
#ifdef MSLUG_VIDEO_DEFAULT_C3D_EXP
        s_mode = VIDEO_GPU_SPRITES_C3D;
#else
        s_mode = VIDEO_GPU_SPRITES;
#endif
    else
        s_mode = VIDEO_LINEAR_TEXTURE;

    s_strict_midframe = flag_present("sdmc:/3ds/MetalSlug-Old3DS/strict-midframe.flag");
    s_c3d_depth = flag_present("sdmc:/3ds/MetalSlug-Old3DS/c3d-depth.flag");
    s_trace_gx = flag_present("sdmc:/3ds/MetalSlug-Old3DS/trace-gx.flag");

    /* The caller chooses the pixel format consistently with the core and LCD.
     * Citro2D accepts both RGB565 and RGBA8 textures. */
}

bool video_pica_gpu_sprites_active(void) {
    return (s_mode == VIDEO_GPU_SPRITES || s_mode == VIDEO_GPU_SPRITES_C3D) &&
           s_spr_atlas_ready && s_fix_atlas_ready;
}

bool video_pica_is_c3d_exp(void) {
    return s_mode == VIDEO_GPU_SPRITES_C3D;
}

extern const uint32_t _binary_mslug_video_shbin_start[];
extern const uint32_t _binary_mslug_video_shbin_end[];

typedef struct {
    float x, y, z, u, v;
} quad_vertex;

static void fix_atlas_reset(uint32_t pal_rev) {
    memset(s_fix_hash, 0xFF, sizeof(s_fix_hash));
    s_fix_used = 0;
    s_fix_pal_rev = pal_rev;
    s_fix_atlas_dirty = true;
}

static void pica_checkpoint(const char *stage) {
    fprintf(stderr, "[pica-init] %s\n", stage);
    fflush(stderr);
}

static bool static_quad_init(void) {
    pica_checkpoint("shader_begin");
    const unsigned crop_x = (s_crop_304 && s_width == GAME_WIDTH) ? 8u : 0u;
    const unsigned view_w = s_width - crop_x * 2u;
    float x0, x1, y0, y1;
    if (s_one_to_one) {
        x0 = ((float)TOP_WIDTH - (float)view_w) * 0.5f;
        x1 = x0 + (float)view_w;
        y0 = ((float)TOP_HEIGHT - (float)s_height) * 0.5f;
        y1 = y0 + (float)s_height;
    } else {
        const float target_w = (s_crop_304 && s_width == GAME_WIDTH) ? 304.0f : (float)GAME_WIDTH;
        const float scale = (float)TOP_HEIGHT / (float)GAME_HEIGHT;
        x0 = ((float)TOP_WIDTH - target_w * scale) * 0.5f;
        x1 = (float)TOP_WIDTH - x0;
        y0 = 0.0f;
        y1 = (float)TOP_HEIGHT;
    }
    s_quad_x0 = x0;
    s_quad_x1 = x1;
    s_quad_y0 = y0;
    s_quad_y1 = y1;
    const float u_pad = s_linear_filter ? (0.5f / (float)s_texture_width) : 0.0f;
    const float v_pad = s_linear_filter ? (0.5f / (float)s_texture_height) : 0.0f;
    const float u0 = (float)crop_x / (float)s_texture_width + u_pad;
    const float u1 = (float)(crop_x + view_w) / (float)s_texture_width - u_pad;
    const float v0 = 1.0f - v_pad;
    const float v1 = 1.0f - (float)s_height / (float)s_texture_height + v_pad;
    const quad_vertex vertices[] = {
        {x0, y0, 0, u0, v0},
        {x0, y1, 0, u0, v1},
        {x1, y0, 0, u1, v0},
        {x1, y1, 0, u1, v1},
    };

    const uintptr_t shbin_start = (uintptr_t)_binary_mslug_video_shbin_start;
    const uintptr_t shbin_end = (uintptr_t)_binary_mslug_video_shbin_end;
    s_shader = DVLB_ParseFile((u32 *)shbin_start, (u32)(shbin_end - shbin_start));
    if (!s_shader || R_FAILED(shaderProgramInit(&s_program)))
        return false;
    s_program_ready = true;
    if (R_FAILED(shaderProgramSetVsh(&s_program, &s_shader->DVLE[0])))
        return false;
    C3D_BindProgram(&s_program);
    pica_checkpoint("shader_ready");

    const int location = shaderInstanceGetUniformLocation(s_program.vertexShader, "projection");
    if (location < 0)
        return false;
    C3D_Mtx projection;
    Mtx_OrthoTilt(&projection, 0, TOP_WIDTH, TOP_HEIGHT, 0, 1, -1, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, location, &projection);

    pica_checkpoint("quad_alloc_begin");
    s_vertices = linearAlloc(sizeof(vertices));
    if (!s_vertices)
        return false;
    memcpy(s_vertices, vertices, sizeof(vertices));
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_vertices, sizeof(vertices));

    C3D_AttrInfo *attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2);

    BufInfo_Init(&s_bg_buf);
    if (BufInfo_Add(&s_bg_buf, s_vertices, sizeof(quad_vertex), 2, 0x10) < 0)
        return false;

    pica_checkpoint("quad_alloc_ready");
    if (s_fix_overlay) {
        pica_checkpoint("fix_atlas_alloc_begin");
        if (!C3D_TexInit(&s_fix_atlas, FIX_ATLAS_W, FIX_ATLAS_H, GPU_RGBA5551))
            return false;
        s_fix_atlas_ready = true;
        pica_checkpoint("fix_atlas_alloc_ready");
        memset(s_fix_atlas.data, 0, (size_t)FIX_ATLAS_W * FIX_ATLAS_H * 2u);
        C3D_TexSetFilter(&s_fix_atlas, GPU_NEAREST, GPU_NEAREST);
        C3D_TexSetWrap(&s_fix_atlas, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

        pica_checkpoint("fix_vertices_alloc_begin");
        s_fix_vertices = linearAlloc(FIX_MAX_QUADS * 6u * sizeof(quad_vertex));
        if (!s_fix_vertices)
            return false;
        BufInfo_Init(&s_fix_buf);
        if (BufInfo_Add(&s_fix_buf, s_fix_vertices, sizeof(quad_vertex), 2, 0x10) < 0)
            return false;
        fix_atlas_reset(UINT32_MAX);
        pica_checkpoint("fix_vertices_alloc_ready");
    }

    C3D_SetBufInfo(&s_bg_buf);
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    return true;
}

/* PICA stores texture pixels in row-major 8x8 Morton tiles. */
static unsigned morton8x8(unsigned x, unsigned y) {
    return (x & 1u) | ((y & 1u) << 1) |
           ((x & 2u) << 1) | ((y & 2u) << 2) |
           ((x & 4u) << 2) | ((y & 4u) << 3);
}

bool video_pica_init(void) {
    if (s_c3d_started || s_c2d_started || s_texture_ready[0] || s_texture_ready[1] ||
        s_upload_bufs[0] || s_upload_bufs[1] || s_top_target)
        video_pica_shutdown();

    pica_checkpoint("stereo_disable_begin");
    gfxSet3D(false);
    pica_checkpoint("c3d_init_begin");
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) {
        pica_checkpoint("c3d_init_failed");
        return false;
    }
    s_c3d_started = true;
    s_gx_psc0 = s_gx_p3d = s_gx_ppf = 0;
    gspSetEventCallback(GSPGPU_EVENT_PSC0, count_gx_event, (void *)&s_gx_psc0, false);
    gspSetEventCallback(GSPGPU_EVENT_P3D, count_gx_event, (void *)&s_gx_p3d, false);
    gspSetEventCallback(GSPGPU_EVENT_PPF, count_gx_event, (void *)&s_gx_ppf, false);
    s_gx_callbacks_installed = true;
    pica_checkpoint("c3d_init_ready");

    read_video_mode();
    memset(s_ticks, 0, sizeof(s_ticks));
    s_frames = s_gpu_samples = 0;
    s_gpu_ms = 0;
    s_last_vblank = C3D_FrameCounter(0);

    if (s_mode == VIDEO_STATIC_QUAD) {
        const GPU_COLORBUF rb_fmt = s_rgb565 ? GPU_RB_RGB565 : GPU_RB_RGBA8;
        const u32 in_fmt = s_rgb565 ? GX_TRANSFER_FMT_RGB565 : GX_TRANSFER_FMT_RGBA8;
        const u32 out_fmt = (gfxGetScreenFormat(GFX_TOP) == GSP_RGB565_OES)
            ? GX_TRANSFER_FMT_RGB565 : GX_TRANSFER_FMT_RGB8;
        pica_checkpoint("target_alloc_begin");
        s_top_target = C3D_RenderTargetCreate(TOP_HEIGHT, TOP_WIDTH, rb_fmt, -1);
        if (!s_top_target) {
            pica_checkpoint("target_alloc_failed");
            video_pica_shutdown();
            return false;
        }
        pica_checkpoint("target_alloc_ready");
        if (!static_quad_init()) {
            pica_checkpoint("quad_or_fix_init_failed");
            video_pica_shutdown();
            return false;
        }
        s_u_uvscale = shaderInstanceGetUniformLocation(s_program.vertexShader, "uv_scale");
        if (s_u_uvscale >= 0)
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_u_uvscale, 1.0f, 1.0f, 0.0f, 0.0f);
        C3D_RenderTargetSetOutput(s_top_target, GFX_TOP, GFX_LEFT,
            GX_TRANSFER_IN_FORMAT(in_fmt) | GX_TRANSFER_OUT_FORMAT(out_fmt));
    } else if (s_mode == VIDEO_GPU_SPRITES) {
        pica_checkpoint("c2d_init_begin");
        if (!C2D_Init(7424u)) {
            pica_checkpoint("c2d_init_failed");
            video_pica_shutdown();
            return false;
        }
        s_c2d_started = true;
        pica_checkpoint("c2d_init_ready");
        C2D_Prepare();

        pica_checkpoint("target_alloc_begin");
        s_top_target = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
        if (!s_top_target) {
            pica_checkpoint("target_alloc_failed");
            video_pica_shutdown();
            return false;
        }
        if (gfxGetScreenFormat(GFX_TOP) == GSP_RGB565_OES) {
            C3D_RenderTargetSetOutput(s_top_target, GFX_TOP, GFX_LEFT,
                GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565));
        }

        pica_checkpoint("gpu_spr_atlas_begin");
        if (!C3D_TexInit(&s_spr_atlas, SPR_ATLAS_W, SPR_ATLAS_H, GPU_RGBA5551)) {
            pica_checkpoint("gpu_spr_atlas_failed");
            video_pica_shutdown();
            return false;
        }
        s_spr_atlas_ready = true;
        memset(s_spr_atlas.data, 0, (size_t)SPR_ATLAS_W * SPR_ATLAS_H * 2u);
        GSPGPU_FlushDataCache(s_spr_atlas.data, (u32)((size_t)SPR_ATLAS_W * SPR_ATLAS_H * 2u));
        C3D_TexSetFilter(&s_spr_atlas, GPU_NEAREST, GPU_NEAREST);
        C3D_TexSetWrap(&s_spr_atlas, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

        if (!C3D_TexInit(&s_fix_atlas, FIX_ATLAS_W, FIX_ATLAS_H, GPU_RGBA5551)) {
            pica_checkpoint("gpu_fix_atlas_failed");
            video_pica_shutdown();
            return false;
        }
        s_fix_atlas_ready = true;
        memset(s_fix_atlas.data, 0, (size_t)FIX_ATLAS_W * FIX_ATLAS_H * 2u);
        GSPGPU_FlushDataCache(s_fix_atlas.data, (u32)((size_t)FIX_ATLAS_W * FIX_ATLAS_H * 2u));
        C3D_TexSetFilter(&s_fix_atlas, GPU_NEAREST, GPU_NEAREST);
        C3D_TexSetWrap(&s_fix_atlas, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

        s_spr_dirty_rows = 0u;
        s_fix_dirty_rows = 0u;
        s_spr_reset_seq = 1u;
        s_fix_cached_reset_seq = 0u;
        s_fix_cache_valid = false;
        s_dma_bytes_last_frame = 0u;
        s_dma_bytes_total = 0u;
        s_draw_calls_last_frame = 0u;
        s_pending_flush_ticks = 0u;
        s_pending_spr_quads = 0u;
        s_pending_fix_quads = 0u;
        s_has_pending_scene = false;

        memset(s_spr_hash, 0xFF, sizeof(s_spr_hash));
        memset(s_spr_slot_key, 0, sizeof(s_spr_slot_key));
        memset(s_spr_slot_draw, 0, sizeof(s_spr_slot_draw));
        memset(s_spr_empty, 0, sizeof(s_spr_empty));
        s_spr_cursor = 0;
        s_spr_tomb_cnt = 0;

        memset(s_fix2_hash, 0xFF, sizeof(s_fix2_hash));
        memset(s_fix2_slot_key, 0, sizeof(s_fix2_slot_key));
        memset(s_fix2_slot_draw, 0, sizeof(s_fix2_slot_draw));
        memset(s_fix2_empty, 0, sizeof(s_fix2_empty));
        s_fix2_cursor = 0;
        s_fix2_tomb_cnt = 0;

        s_spr_cmd_count = 0;
        s_fix_cmd_count = 0;
        s_gpu_draw_seq = 2;
        s_gpu_fallbacks = 0;
        s_fb_midframe = 0;
        s_fb_spr_slot = 0;
        s_fb_fix = 0;
        pica_checkpoint("gpu_spr_atlas_ready");
    } else if (s_mode == VIDEO_GPU_SPRITES_C3D) {
        const GPU_COLORBUF c3d_rb = s_c3d_depth ? GPU_RB_RGBA8 : GPU_RB_RGB565;
        const u32 c3d_in = s_c3d_depth ? GX_TRANSFER_FMT_RGBA8 : GX_TRANSFER_FMT_RGB565;
        const u32 out_fmt = (gfxGetScreenFormat(GFX_TOP) == GSP_RGB565_OES)
            ? GX_TRANSFER_FMT_RGB565 : GX_TRANSFER_FMT_RGB8;
        pica_checkpoint("gpu_short_target_begin");
        s_top_target = s_c3d_depth
            ? C3D_RenderTargetCreate(TOP_HEIGHT, TOP_WIDTH, c3d_rb, GPU_RB_DEPTH16)
            : C3D_RenderTargetCreate(TOP_HEIGHT, TOP_WIDTH, c3d_rb, -1);
        if (!s_top_target) {
            pica_checkpoint("target_alloc_failed");
            video_pica_shutdown();
            return false;
        }
        C3D_RenderTargetSetOutput(s_top_target, GFX_TOP, GFX_LEFT,
            GX_TRANSFER_IN_FORMAT(c3d_in) | GX_TRANSFER_OUT_FORMAT(out_fmt));

        const uintptr_t shbin_start = (uintptr_t)_binary_mslug_video_shbin_start;
        const uintptr_t shbin_end = (uintptr_t)_binary_mslug_video_shbin_end;
        s_shader = DVLB_ParseFile((u32 *)shbin_start, (u32)(shbin_end - shbin_start));
        if (!s_shader || R_FAILED(shaderProgramInit(&s_program))) {
            video_pica_shutdown();
            return false;
        }
        s_program_ready = true;
        if (R_FAILED(shaderProgramSetVsh(&s_program, &s_shader->DVLE[0]))) {
            video_pica_shutdown();
            return false;
        }
        C3D_BindProgram(&s_program);
        s_u_proj = shaderInstanceGetUniformLocation(s_program.vertexShader, "projection");
        s_u_uvscale = shaderInstanceGetUniformLocation(s_program.vertexShader, "uv_scale");
        if (s_u_proj < 0 || s_u_uvscale < 0) {
            video_pica_shutdown();
            return false;
        }

        C3D_AttrInfo *attr = C3D_GetAttrInfo();
        AttrInfo_Init(attr);
        AttrInfo_AddLoader(attr, 0, GPU_SHORT, 2);
        AttrInfo_AddLoader(attr, 1, GPU_SHORT, 2);

        const size_t vbo_bytes = ((size_t)GPU_SHORT_MAX_QUADS * 4u * sizeof(gpu_short_vtx_t) + 127u) & ~127u;
        const size_t ibo_bytes = ((size_t)GPU_SHORT_MAX_QUADS * 6u * sizeof(uint16_t) + 127u) & ~127u;
        s_gpu_c3d_slab = (uint8_t *)linearMemAlign(vbo_bytes * 2u + ibo_bytes, 128);
        if (!s_gpu_c3d_slab) {
            video_pica_shutdown();
            return false;
        }
        memset(s_gpu_c3d_slab, 0, vbo_bytes * 2u);
        s_gpu_vbos[0] = (gpu_short_vtx_t *)s_gpu_c3d_slab;
        s_gpu_vbos[1] = (gpu_short_vtx_t *)(s_gpu_c3d_slab + vbo_bytes);
        s_quad_ibo = (uint16_t *)(s_gpu_c3d_slab + vbo_bytes * 2u);
        for (uint32_t q = 0; q < GPU_SHORT_MAX_QUADS; q++) {
            const uint16_t base = (uint16_t)(q * 4u);
            s_quad_ibo[q * 6u + 0u] = base + 0u;
            s_quad_ibo[q * 6u + 1u] = base + 1u;
            s_quad_ibo[q * 6u + 2u] = base + 2u;
            s_quad_ibo[q * 6u + 3u] = base + 2u;
            s_quad_ibo[q * 6u + 4u] = base + 1u;
            s_quad_ibo[q * 6u + 5u] = base + 3u;
        }
        GSPGPU_FlushDataCache(s_gpu_c3d_slab, (u32)(vbo_bytes * 2u + ibo_bytes));
        for (unsigned b = 0; b < 2u; b++) {
            BufInfo_Init(&s_gpu_bufs[b]);
            if (BufInfo_Add(&s_gpu_bufs[b], s_gpu_vbos[b], sizeof(gpu_short_vtx_t), 2, 0x10) < 0) {
                video_pica_shutdown();
                return false;
            }
        }
        s_gpu_vbo_idx = 0;

        pica_checkpoint("gpu_spr_atlas_begin");
        const size_t spr_bytes = (size_t)SPR_ATLAS_W * SPR_ATLAS_H * 2u;
        s_spr_stage = (uint8_t *)linearMemAlign(spr_bytes, 128);
        if (!s_spr_stage || !C3D_TexInitVRAM(&s_spr_atlas, SPR_ATLAS_W, SPR_ATLAS_H, GPU_RGBA5551)) {
            pica_checkpoint("gpu_spr_atlas_failed");
            video_pica_shutdown();
            return false;
        }
        s_spr_atlas_ready = true;
        memset(s_spr_stage, 0, spr_bytes);
        GSPGPU_FlushDataCache(s_spr_stage, (u32)spr_bytes);
        C3D_TexSetFilter(&s_spr_atlas, GPU_NEAREST, GPU_NEAREST);
        C3D_TexSetWrap(&s_spr_atlas, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

        const size_t fix_bytes = (size_t)FIX_ATLAS_W * FIX_ATLAS_H * 2u;
        s_fix_stage = (uint8_t *)linearMemAlign(fix_bytes, 128);
        if (!s_fix_stage || !C3D_TexInitVRAM(&s_fix_atlas, FIX_ATLAS_W, FIX_ATLAS_H, GPU_RGBA5551)) {
            pica_checkpoint("gpu_fix_atlas_failed");
            video_pica_shutdown();
            return false;
        }
        s_fix_atlas_ready = true;
        memset(s_fix_stage, 0, fix_bytes);
        GSPGPU_FlushDataCache(s_fix_stage, (u32)fix_bytes);
        C3D_TexSetFilter(&s_fix_atlas, GPU_NEAREST, GPU_NEAREST);
        C3D_TexSetWrap(&s_fix_atlas, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

        s_spr_dirty_rows = 0u;
        s_fix_dirty_rows = 0u;
        s_spr_reset_seq = 1u;
        s_fix_cached_reset_seq = 0u;
        s_fix_cache_valid = false;
        s_dma_bytes_last_frame = 0u;
        s_dma_bytes_total = 0u;
        s_draw_calls_last_frame = 3u;
        s_pending_flush_ticks = 0u;
        s_pending_spr_quads = 0u;
        s_pending_fix_quads = 0u;
        s_has_pending_scene = false;

        memset(s_spr_hash, 0xFF, sizeof(s_spr_hash));
        memset(s_spr_slot_key, 0, sizeof(s_spr_slot_key));
        memset(s_spr_slot_draw, 0, sizeof(s_spr_slot_draw));
        memset(s_spr_empty, 0, sizeof(s_spr_empty));
        s_spr_cursor = 0;
        s_spr_tomb_cnt = 0;

        memset(s_fix2_hash, 0xFF, sizeof(s_fix2_hash));
        memset(s_fix2_slot_key, 0, sizeof(s_fix2_slot_key));
        memset(s_fix2_slot_draw, 0, sizeof(s_fix2_slot_draw));
        memset(s_fix2_empty, 0, sizeof(s_fix2_empty));
        s_fix2_cursor = 0;
        s_fix2_tomb_cnt = 0;

        s_spr_cmd_count = 0;
        s_fix_cmd_count = 0;
        s_gpu_draw_seq = 2;
        s_gpu_fallbacks = 0;
        s_fb_midframe = 0;
        s_fb_spr_slot = 0;
        s_fb_fix = 0;
        pica_checkpoint("gpu_spr_atlas_ready");
    } else {
        s_fix_overlay = false;
        pica_checkpoint("c2d_init_begin");
        if (!C2D_Init(16u)) {
            pica_checkpoint("c2d_init_failed");
            video_pica_shutdown();
            return false;
        }
        s_c2d_started = true;
        pica_checkpoint("c2d_init_ready");
        C2D_Prepare();

        pica_checkpoint("target_alloc_begin");
        s_top_target = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
        if (!s_top_target) {
            pica_checkpoint("target_alloc_failed");
            video_pica_shutdown();
            return false;
        }
        /* C2D_CreateScreenTarget uses an RGBA8 renderbuffer and normally
         * converts to RGB8. Select RGB565 when the LCD framebuffer is RGB565;
         * writing RGB8 into that smaller framebuffer corrupts linear memory. */
        if (gfxGetScreenFormat(GFX_TOP) == GSP_RGB565_OES) {
            C3D_RenderTargetSetOutput(s_top_target, GFX_TOP, GFX_LEFT,
                GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565));
        }
    }

    pica_checkpoint("frame_texture_alloc_begin");
    const bool vram = s_mode <= VIDEO_FAST_SWIZZLE;
    const GPU_TEXCOLOR tex_fmt = s_rgb565 ? GPU_RGB565 : GPU_RGBA8;
    const GPU_TEXTURE_FILTER_PARAM filter = s_linear_filter ? GPU_LINEAR : GPU_NEAREST;
    const size_t tex_bytes = UPLOAD_BYTES;
    const unsigned crop_x = (s_crop_304 && s_width == GAME_WIDTH) ? 8u : 0u;
    const unsigned view_w = s_width - crop_x * 2u;
    const unsigned tex_count = (s_mode == VIDEO_GPU_SPRITES) ? 1u : 2u;

    for (unsigned i = 0; i < tex_count; i++) {
        if (vram) {
            void *stage = linearMemAlign(tex_bytes, 128);
            if (!stage) {
                pica_checkpoint("staging_alloc_failed");
                video_pica_shutdown();
                return false;
            }
            memset(stage, 0, tex_bytes);
            GSPGPU_FlushDataCache(stage, (u32)tex_bytes);
            s_upload_bufs[i] = stage;
        }

        const bool texture_ok = vram ?
            C3D_TexInitVRAM(&s_frame_textures[i], s_texture_width, s_texture_height, tex_fmt) :
            C3D_TexInit(&s_frame_textures[i], s_texture_width, s_texture_height, tex_fmt);
        if (!texture_ok) {
            pica_checkpoint("frame_texture_alloc_failed");
            video_pica_shutdown();
            return false;
        }
        s_texture_ready[i] = true;

        if (!vram) {
            /* Guarantee 128-byte aligned linear memory for zero-stall DMA double buffering. */
            void *aligned = linearMemAlign(tex_bytes, 128);
            if (!aligned) {
                pica_checkpoint("linear_texture_alloc_failed");
                video_pica_shutdown();
                return false;
            }
            linearFree(s_frame_textures[i].data);
            s_frame_textures[i].data = aligned;
            memset(aligned, 0, tex_bytes);
            GSPGPU_FlushDataCache(aligned, (u32)tex_bytes);
        }

        C3D_TexSetFilter(&s_frame_textures[i], filter, filter);
        C3D_TexSetWrap(&s_frame_textures[i], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

        s_frame_subtextures[i].width = (u16)view_w;
        s_frame_subtextures[i].height = (u16)s_height;
        s_frame_subtextures[i].left = (float)crop_x / (float)s_texture_width;
        s_frame_subtextures[i].top = 1.0f;
        s_frame_subtextures[i].right = (float)(crop_x + view_w) / (float)s_texture_width;
        s_frame_subtextures[i].bottom = 1.0f - (float)s_height / (float)s_texture_height;
        s_frame_images[i].tex = &s_frame_textures[i];
        s_frame_images[i].subtex = &s_frame_subtextures[i];
    }
    s_back_buf = 0;
    pica_checkpoint("frame_texture_alloc_ready");

    if (s_c2d_started && s_bezel_mode != VIDEO_BEZEL_OFF &&
        s_one_to_one && s_width == GAME_WIDTH && s_height == GAME_HEIGHT) {
        const bool alt = (s_bezel_mode == VIDEO_BEZEL_ALT);
        const uint8_t *t3x_start = alt ? _binary_bezel_alt_t3x_start : _binary_bezel_default_t3x_start;
        const uint8_t *t3x_end = alt ? _binary_bezel_alt_t3x_end : _binary_bezel_default_t3x_end;
        const size_t t3x_size = (size_t)(t3x_end - t3x_start);
        s_bezel_t3x = Tex3DS_TextureImport(t3x_start, t3x_size, &s_bezel_tex, NULL, true);
        if (s_bezel_t3x && Tex3DS_GetNumSubTextures(s_bezel_t3x) == 4u) {
            C3D_TexSetFilter(&s_bezel_tex, GPU_NEAREST, GPU_NEAREST);
            C3D_TexSetWrap(&s_bezel_tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
            for (size_t i = 0; i < 4u; i++) {
                s_bezel_images[i].tex = &s_bezel_tex;
                s_bezel_images[i].subtex = Tex3DS_GetSubTexture(s_bezel_t3x, i);
            }
            s_bezel_ready = true;
        } else {
            fprintf(stderr, "[pica] bezel import failed or invalid subtextures; falling back to black margins\n");
            if (s_bezel_t3x) {
                Tex3DS_TextureFree(s_bezel_t3x);
                s_bezel_t3x = NULL;
                C3D_TexDelete(&s_bezel_tex);
                memset(&s_bezel_tex, 0, sizeof(s_bezel_tex));
            }
        }
    }

    fprintf(stderr,
            "[pica] mode=%s fmt=%s filter=%s fix_overlay=%d double_buf=2(align128) "
            "one_to_one=%d crop_304=%d bezel=%d active_bezel=%d resolution=%ux%u view=%ux%u texture=%ux%u\n",
            s_mode_name[s_mode], s_rgb565 ? "RGB565" : "RGBA8",
            s_linear_filter ? "linear" : "nearest",
            s_fix_overlay ? 1 : 0, s_one_to_one ? 1 : 0, crop_x ? 1 : 0,
            (int)s_bezel_mode, s_bezel_ready ? 1 : 0,
            s_width, s_height, view_w, s_height, s_texture_width, s_texture_height);
    pica_checkpoint("gpu_init_complete");
    return true;
}

static void swizzle_v3(uint32_t *dst_buf, const uint32_t *argb320x224) {
    for (unsigned tile_y = 0; tile_y < GAME_HEIGHT; tile_y += 8) {
        for (unsigned tile_x = 0; tile_x < GAME_WIDTH; tile_x += 8) {
            const size_t tile_index =
                (size_t)(tile_y / 8u) * (s_texture_width / 8u) + tile_x / 8u;
            uint8_t *dst_tile = (uint8_t *)dst_buf + tile_index * 64u * 4u;
            for (unsigned y = 0; y < 8; y++) {
                const uint32_t *src = argb320x224 +
                    (size_t)(tile_y + y) * GAME_WIDTH + tile_x;
                for (unsigned x = 0; x < 8; x++) {
                    const uint32_t pixel = src[x];
                    uint8_t *dst = dst_tile + morton8x8(x, y) * 4u;
                    dst[0] = (uint8_t)(pixel >> 24);
                    dst[1] = (uint8_t)pixel;
                    dst[2] = (uint8_t)(pixel >> 8);
                    dst[3] = (uint8_t)(pixel >> 16);
                }
            }
        }
    }
}

static inline uint32_t pica_rgba8(uint32_t argb) {
    return (argb << 8) | (argb >> 24);
}

static void swizzle_compact_rgba8(uint32_t *texture, const uint32_t *frame) {
    static const uint8_t y_offsets[] = {0, 2, 8, 10, 32, 34, 40, 42};
    const unsigned tiles_x = s_width >> 3;
    const unsigned tex_tiles_x = s_texture_width >> 3;
    const unsigned tiles_y = (s_height + 7u) >> 3;
    for (unsigned tile_y = 0; tile_y < tiles_y; tile_y++) {
        unsigned rows = s_height - tile_y * 8u;
        if (rows > 8u) rows = 8u;
        for (unsigned tile_x = 0; tile_x < tiles_x; tile_x++) {
            uint32_t *tile = texture + (tile_y * tex_tiles_x + tile_x) * 64u;
            const uint32_t *src = frame + (size_t)tile_y * 8u * s_width + tile_x * 8u;
            for (unsigned y = 0; y < rows; y++, src += s_width) {
                uint32_t *dst = tile + y_offsets[y];
                dst[0] = pica_rgba8(src[0]);
                dst[1] = pica_rgba8(src[1]);
                dst[4] = pica_rgba8(src[2]);
                dst[5] = pica_rgba8(src[3]);
                dst[16] = pica_rgba8(src[4]);
                dst[17] = pica_rgba8(src[5]);
                dst[20] = pica_rgba8(src[6]);
                dst[21] = pica_rgba8(src[7]);
            }
        }
    }
}

/* Swizzle RGB565 directly as 32-bit pixel pairs (4 stores per 8-pixel row). */
static void swizzle_compact_rgb565(uint32_t *texture32, const uint16_t *frame) {
    static const uint8_t y_word_off[] = {0, 1, 4, 5, 16, 17, 20, 21};
    const unsigned tiles_x = s_width >> 3;
    const unsigned tex_tiles_x = s_texture_width >> 3;
    const unsigned tiles_y = (s_height + 7u) >> 3;
    const unsigned row_words = s_width >> 1;
    const uint32_t *frame32 = (const uint32_t *)frame;

    for (unsigned tile_y = 0; tile_y < tiles_y; tile_y++) {
        unsigned rows = s_height - tile_y * 8u;
        if (rows > 8u) rows = 8u;
        const uint32_t *src_row = frame32 + (size_t)tile_y * 8u * row_words;
        for (unsigned tile_x = 0; tile_x < tiles_x; tile_x++) {
            uint32_t *tile = texture32 + (tile_y * tex_tiles_x + tile_x) * 32u;
            const uint32_t *src = src_row + tile_x * 4u;
            for (unsigned y = 0; y < rows; y++, src += row_words) {
                uint32_t *dst = tile + y_word_off[y];
                dst[0] = src[0];
                dst[2] = src[1];
                dst[8] = src[2];
                dst[10] = src[3];
            }
        }
    }
}

static uint8_t encode_fix_tile_morton(uint16_t *dst, const uint8_t *px, const uint16_t *pal) {
    static const uint8_t y_half_off[] = {0, 2, 8, 10, 32, 34, 40, 42};
    uint8_t non_empty = 0;
    for (unsigned y = 0; y < 8; y++, px += 8) {
        uint16_t *d = dst + y_half_off[y];
        uint16_t c0 = px[0] ? (non_empty = 1, pal[px[0]]) : 0;
        uint16_t c1 = px[1] ? (non_empty = 1, pal[px[1]]) : 0;
        uint16_t c2 = px[2] ? (non_empty = 1, pal[px[2]]) : 0;
        uint16_t c3 = px[3] ? (non_empty = 1, pal[px[3]]) : 0;
        uint16_t c4 = px[4] ? (non_empty = 1, pal[px[4]]) : 0;
        uint16_t c5 = px[5] ? (non_empty = 1, pal[px[5]]) : 0;
        uint16_t c6 = px[6] ? (non_empty = 1, pal[px[6]]) : 0;
        uint16_t c7 = px[7] ? (non_empty = 1, pal[px[7]]) : 0;
        d[0] = c0; d[1] = c1; d[4] = c2; d[5] = c3;
        d[16] = c4; d[17] = c5; d[20] = c6; d[21] = c7;
    }
    return non_empty;
}

static void encode_spr_8x8_morton(uint16_t *dst_blk, const uint8_t *px_row, const uint16_t *pal) {
    static const uint8_t y_half_off[] = {0, 2, 8, 10, 32, 34, 40, 42};
    for (unsigned y = 0; y < 8; y++, px_row += 16) {
        uint32_t *d32 = (uint32_t *)(dst_blk + y_half_off[y]);
        d32[0]  = (uint32_t)pal[px_row[0]] | ((uint32_t)pal[px_row[1]] << 16);
        d32[2]  = (uint32_t)pal[px_row[2]] | ((uint32_t)pal[px_row[3]] << 16);
        d32[8]  = (uint32_t)pal[px_row[4]] | ((uint32_t)pal[px_row[5]] << 16);
        d32[10] = (uint32_t)pal[px_row[6]] | ((uint32_t)pal[px_row[7]] << 16);
    }
}

static void encode_spr_tile_morton(uint16_t slot, const uint8_t *px16, const uint16_t *pal) {
    const uint32_t tx = slot & (SPR_ATLAS_COLS - 1u);
    const uint32_t ty = slot >> 6;
    const uint32_t b0 = (ty << 8) | (tx << 1);
    uint16_t *atlas_base = (uint16_t *)(s_spr_stage ? s_spr_stage : (uint8_t *)s_spr_atlas.data);
    uint16_t *tl = atlas_base + (b0 << 6);
    encode_spr_8x8_morton(tl,          px16,          pal);
    encode_spr_8x8_morton(tl + 64u,    px16 + 8,      pal);
    encode_spr_8x8_morton(tl + 8192u,  px16 + 8 * 16, pal);
    encode_spr_8x8_morton(tl + 8256u,  px16 + 8 * 16 + 8, pal);
}

static uint16_t s_fix_dirty_slots[FIX_ATLAS_SLOTS];
static uint32_t s_gpu_spr_hits, s_gpu_spr_misses, s_gpu_spr_quads, s_gpu_fix_quads;

static int atlas_cache_get_or_alloc(uint64_t *keys, uint32_t *draw_ids, uint16_t *hash,
                                    uint16_t *cursor, uint16_t *tomb_cnt, uint16_t slots,
                                    uint16_t hash_size, uint64_t key, uint32_t draw_seq,
                                    bool *out_is_new) {
    const uint32_t mask = (uint32_t)hash_size - 1u;
    uint32_t h = (uint32_t)(((key ^ (key >> 32)) * 2654435761u) >> 20) & mask;
    for (uint32_t probe = 0; probe < hash_size; probe++) {
        uint16_t slot = hash[h];
        if (slot == ATLAS_HASH_EMPTY)
            break;
        if (slot != ATLAS_HASH_TOMB && keys[slot] == key) {
            draw_ids[slot] = draw_seq;
            *out_is_new = false;
            return (int)slot;
        }
        h = (h + 1u) & mask;
    }

    uint16_t victim = ATLAS_HASH_EMPTY;
    uint16_t cur = *cursor;
    for (uint16_t tries = 0; tries < slots; tries++) {
        if (keys[cur] == 0 || (uint32_t)(draw_seq - draw_ids[cur]) >= 2u) {
            victim = cur;
            cur = (cur + 1u) & (slots - 1u);
            break;
        }
        cur = (cur + 1u) & (slots - 1u);
    }
    *cursor = cur;
    if (victim == ATLAS_HASH_EMPTY)
        return -2;

    if (keys[victim] != 0) {
        const uint64_t old_key = keys[victim];
        uint32_t oh = (uint32_t)(((old_key ^ (old_key >> 32)) * 2654435761u) >> 20) & mask;
        for (uint32_t probe = 0; probe < hash_size; probe++) {
            uint16_t s = hash[oh];
            if (s == ATLAS_HASH_EMPTY)
                break;
            if (s == victim) {
                hash[oh] = ATLAS_HASH_TOMB;
                (*tomb_cnt)++;
                break;
            }
            oh = (oh + 1u) & mask;
        }
        keys[victim] = 0;
    }

    if (*tomb_cnt > (uint16_t)(hash_size >> 2)) {
        memset(hash, 0xFF, (size_t)hash_size * sizeof(uint16_t));
        *tomb_cnt = 0;
        for (uint16_t s = 0; s < slots; s++) {
            const uint64_t rk = keys[s];
            if (!rk) continue;
            uint32_t rh = (uint32_t)(((rk ^ (rk >> 32)) * 2654435761u) >> 20) & mask;
            while (hash[rh] != ATLAS_HASH_EMPTY)
                rh = (rh + 1u) & mask;
            hash[rh] = s;
        }
    }

    h = (uint32_t)(((key ^ (key >> 32)) * 2654435761u) >> 20) & mask;
    while (hash[h] != ATLAS_HASH_EMPTY && hash[h] != ATLAS_HASH_TOMB)
        h = (h + 1u) & mask;
    if (hash[h] == ATLAS_HASH_TOMB)
        (*tomb_cnt)--;
    hash[h] = victim;
    keys[victim] = key;
    draw_ids[victim] = draw_seq;
    *out_is_new = true;
    return (int)victim;
}

typedef struct {
    uint16_t index, x, y;
    uint8_t rows, zoom_x, zoom_y;
} gpu_spr_ctl_t;

static inline int gpu_sprite_tile_row(const gpu_spr_ctl_t *st, const uint8_t *zoom_rom,
                                      int scanline, uint32_t *tm_out) {
    int sprite_line = (scanline - (int)st->y) & 0x1FF;
    if (sprite_line >= (int)st->rows * 16) return -1;
    int zoom_line = sprite_line & 0xFF;
    int invert = sprite_line & 0x100;
    if (invert) zoom_line ^= 0xFF;
    if (st->rows > 0x20) {
        int repeat = ((int)st->zoom_y + 1) << 1;
        if (zoom_line >= repeat) {
            int d = zoom_line - repeat;
            zoom_line = (d < repeat) ? d : (repeat == 2 ? (zoom_line & 1) : (d % repeat));
        }
        if (zoom_line > (int)st->zoom_y) {
            zoom_line = (((int)st->zoom_y + 1) << 1) - 1 - zoom_line;
            invert = !invert;
        }
    }
    int yt = zoom_rom[((uint32_t)st->zoom_y << 8) | (uint32_t)zoom_line];
    int tile = yt >> 4, tile_row = yt & 0x0F;
    if (invert) { tile_row ^= 0x0F; tile ^= 0x1F; }
    *tm_out = ((uint32_t)st->index << 6) | ((uint32_t)tile << 1);
    return tile_row;
}

static bool gpu_queue_sprite_tile(const ng_video_gpu_state_t *gpu, uint32_t tm,
                                  int16_t x, int16_t y, uint8_t w, uint8_t h,
                                  uint8_t r0, uint8_t r1, uint8_t vflip_run,
                                  unsigned *dirty_cnt) {
    const uint16_t attr = lspc_vram[tm + 1u];
    uint32_t code = lspc_vram[tm] | (((uint32_t)attr << 12) & 0xF0000u);
    if (attr & 0x0008u) code = (code & ~7u) | (gpu->anim_counter & 7u);
    else if (attr & 0x0004u) code = (code & ~3u) | (gpu->anim_counter & 3u);
    code &= gpu->spr_tiles_mask;

    const uint32_t pal_idx = (uint32_t)(attr >> 8);
    const uint32_t pgen = gpu->pal_gen[pal_idx] ^ (gpu->pal_bank_gen << 16);
    const uint64_t key = ((uint64_t)pgen << 32) | ((uint64_t)pal_idx << 24) |
                         (uint64_t)code | (1ULL << 63);

    bool is_new = false;
    const int slot = atlas_cache_get_or_alloc(
        s_spr_slot_key, s_spr_slot_draw, s_spr_hash, &s_spr_cursor,
        &s_spr_tomb_cnt, SPR_ATLAS_SLOTS, SPR_HASH_SIZE, key, s_gpu_draw_seq, &is_new);
    if (slot < 0)
        return false;

    if (is_new) {
        s_gpu_spr_misses++;
        uint16_t nonempty = 0;
        const uint8_t *px = video_get_sprite_tile(code, &nonempty);
        if (!nonempty) {
            s_spr_empty[slot] = 1;
        } else {
            s_spr_empty[slot] = 0;
            encode_spr_tile_morton((uint16_t)slot, px, gpu->pens5551 + (pal_idx << 4));
            s_spr_dirty_slots[(*dirty_cnt)++] = (uint16_t)slot;
        }
    } else {
        s_gpu_spr_hits++;
    }

    if (s_spr_empty[slot])
        return true;
    if (s_spr_cmd_count >= SPR_MAX_CMDS)
        return false;

    ng_gpu_spr_cmd_t *cmd = &s_spr_cmds[s_spr_cmd_count++];
    cmd->x = x;
    cmd->y = y;
    cmd->slot = (uint16_t)slot;
    cmd->w = w;
    cmd->h = h;
    cmd->r0 = r0;
    cmd->r1 = r1;
    cmd->hflip = (attr & 1u) ? 1u : 0u;
    cmd->vflip = (vflip_run == 2u) ? ((attr & 2u) ? 1u : 0u) : (vflip_run & 1u);
    return true;
}

static void flush_dirty_atlas_rows(uint8_t *base, uint32_t row_mask, uint32_t row_bytes, bool use_gsp) {
    uint32_t m = row_mask;
    while (m) {
        const unsigned r0 = (unsigned)__builtin_ctz(m);
        const uint32_t shifted = m >> r0;
        unsigned len = (shifted == 0xFFFFFFFFu) ? 32u : (unsigned)__builtin_ctz(~shifted);
        if (r0 + len > 32u)
            len = 32u - r0;
        if (use_gsp) {
            GSPGPU_FlushDataCache(base + (size_t)r0 * row_bytes,
                                  (u32)((size_t)len * row_bytes));
        } else {
            svcFlushProcessDataCache(CUR_PROCESS_HANDLE,
                                     (u32)(base + (size_t)r0 * row_bytes),
                                     (u32)((size_t)len * row_bytes));
        }
        const uint32_t clear_mask = (len >= 32u) ? 0xFFFFFFFFu : (((1u << len) - 1u) << r0);
        m &= ~clear_mask;
    }
}

static void upload_dirty_atlas_to_vram(uint8_t *stage, void *vram_dst, uint32_t *dirty_rows,
                                       uint32_t row_bytes, uint32_t *dma_bytes_acc) {
    uint32_t m = *dirty_rows;
    if (!m || !stage || !vram_dst)
        return;
    *dirty_rows = 0;

    /* Coalesce contiguous runs into at most 2 C3D_SyncTextureCopy entries so the
     * 32-entry gxQueue never saturates while keeping VRAM transfers minimal. */
    uint32_t run_r0[3], run_len[3];
    int nruns = 0;
    uint32_t tmp = m;
    while (tmp) {
        const unsigned r0 = (unsigned)__builtin_ctz(tmp);
        const uint32_t shifted = tmp >> r0;
        unsigned len = (shifted == 0xFFFFFFFFu) ? 32u : (unsigned)__builtin_ctz(~shifted);
        if (r0 + len > 32u)
            len = 32u - r0;
        if (nruns < 3) {
            run_r0[nruns] = r0;
            run_len[nruns] = len;
            nruns++;
        } else {
            break;
        }
        const uint32_t clear_mask = (len >= 32u) ? 0xFFFFFFFFu : (((1u << len) - 1u) << r0);
        tmp &= ~clear_mask;
    }

    if (nruns <= 2 && tmp == 0) {
        for (int i = 0; i < nruns; i++) {
            const size_t off = (size_t)run_r0[i] * row_bytes;
            const u32 sz = (u32)((size_t)run_len[i] * row_bytes);
            C3D_SyncTextureCopy((u32 *)(stage + off), 0, (u32 *)((uint8_t *)vram_dst + off), 0, sz, 8);
            *dma_bytes_acc += sz;
        }
    } else {
        const unsigned r0 = (unsigned)__builtin_ctz(m);
        const unsigned r1 = 31u - (unsigned)__builtin_clz(m);
        const size_t off = (size_t)r0 * row_bytes;
        const u32 sz = (u32)((size_t)(r1 - r0 + 1u) * row_bytes);
        C3D_SyncTextureCopy((u32 *)(stage + off), 0, (u32 *)((uint8_t *)vram_dst + off), 0, sz, 8);
        *dma_bytes_acc += sz;
    }
}

bool video_pica_build_gpu_scene(void) {
    if ((s_mode != VIDEO_GPU_SPRITES && s_mode != VIDEO_GPU_SPRITES_C3D) ||
        !s_spr_atlas_ready || !s_fix_atlas_ready)
        return false;

    ng_video_gpu_state_t gpu;
    video_get_gpu_state(&gpu);
    if (!gpu.pens5551 || !gpu.pens32 || !gpu.zoom_rom)
        return false;
    if (gpu.midframe_dirty && s_strict_midframe) {
        s_gpu_fallbacks++;
        s_fb_midframe++;
        s_has_pending_scene = false;
        return false;
    }

    const bool use_c3d = (s_mode == VIDEO_GPU_SPRITES_C3D);
    const uint32_t bg = gpu.pens32[0xFFF];
    s_gpu_backdrop_c2d = C2D_Color32((u8)(bg >> 16), (u8)(bg >> 8), (u8)bg, 255u);
    s_spr_cmd_count = 0;
    s_fix_cmd_count = 0;
    s_pending_flush_ticks = 0;
    s_has_pending_scene = false;

    unsigned spr_dirty_cnt = 0;
    bool build_ok = true;

    {
        NG_PROFILE_RENDER_BEGIN(spr_t);
        uint8_t line_cnt[GAME_HEIGHT];
        memset(line_cnt, 0, sizeof(line_cnt));
        gpu_spr_ctl_t st = {0};

        for (unsigned i = 0; i < 381u; i++) {
            const uint16_t ctl = lspc_vram[0x8200u + i];
            const uint16_t zoom = lspc_vram[0x8000u + i];
            if (ctl & 0x40u) {
                st.x = (uint16_t)((st.x + st.zoom_x + 1u) & 0x1FFu);
            } else {
                st.y = (uint16_t)(0x200u - (ctl >> 7));
                st.x = (uint16_t)(lspc_vram[0x8400u + i] >> 7);
                st.zoom_y = (uint8_t)(zoom & 0xFFu);
                st.rows = (uint8_t)(ctl & 0x3Fu);
            }
            st.zoom_x = (uint8_t)((zoom >> 8) & 0x0Fu);
            st.index = (uint16_t)i;
            if (!st.rows)
                continue;

            const unsigned height = (unsigned)st.rows * 16u;
            int span_s[2], span_e[2], nspan = 0;
            if (height >= 512u) {
                span_s[0] = NG_FIRST_VISIBLE;
                span_e[0] = NG_VBLANK_LINE - 1;
                nspan = 1;
            } else {
                const int y0 = (int)(st.y & 0x1FFu);
                const int y1 = y0 + (int)height - 1;
                if (y1 >= NG_FIRST_VISIBLE && y0 < NG_VBLANK_LINE) {
                    span_s[nspan] = y0 < NG_FIRST_VISIBLE ? NG_FIRST_VISIBLE : y0;
                    span_e[nspan] = y1 >= NG_VBLANK_LINE ? (NG_VBLANK_LINE - 1) : y1;
                    nspan++;
                }
                if (y1 >= 512) {
                    const int wy1 = y1 - 512;
                    if (wy1 >= NG_FIRST_VISIBLE) {
                        span_s[nspan] = NG_FIRST_VISIBLE;
                        span_e[nspan] = wy1 >= NG_VBLANK_LINE ? (NG_VBLANK_LINE - 1) : wy1;
                        nspan++;
                    }
                }
            }
            if (nspan == 0)
                continue;

            bool any_under = false;
            bool any_capped = false;
            uint32_t capped_bits[7] = {0};
            for (int sp = 0; sp < nspan; sp++) {
                for (int s = span_s[sp]; s <= span_e[sp]; s++) {
                    const unsigned sy = (unsigned)(s - NG_FIRST_VISIBLE);
                    if (line_cnt[sy] < 96u) {
                        line_cnt[sy]++;
                        any_under = true;
                    } else {
                        capped_bits[sy >> 5] |= (1u << (sy & 31u));
                        any_capped = true;
                    }
                }
            }
            if (!any_under)
                continue;
            if (st.x >= 0x140u && st.x <= 0x1F0u)
                continue;

            const int px_s = (st.x > 0x1F0u) ? ((int)st.x - 512) : (int)st.x;
            const int draw_w = (int)st.zoom_x + 1;
            if (px_s >= GAME_WIDTH || px_s + draw_w <= 0)
                continue;

            if (st.zoom_y == 0xFFu && st.rows <= 0x20u && !any_capped) {
                for (uint32_t t = 0; t < st.rows; t++) {
                    const int y_tile = ((int)st.y + (int)t * 16) & 0x1FF;
                    if (y_tile >= NG_VBLANK_LINE && y_tile <= 496)
                        continue;
                    const int ty_scr = (y_tile > 496) ? (y_tile - 512 - NG_FIRST_VISIBLE) : (y_tile - NG_FIRST_VISIBLE);
                    const uint32_t tm = ((uint32_t)st.index << 6) | (t << 1);
                    if (!gpu_queue_sprite_tile(&gpu, tm, (int16_t)px_s, (int16_t)ty_scr,
                                               (uint8_t)draw_w, 16u, 0u, 15u, 2u, &spr_dirty_cnt)) {
                        build_ok = false;
                        break;
                    }
                }
            } else {
                for (int sp = 0; sp < nspan && build_ok; sp++) {
                    bool run_active = false;
                    uint32_t run_tm = 0;
                    int run_y0 = 0, run_h = 0, run_r0 = 0, run_prev_r = 0, run_dir = 0;

                    for (int s = span_s[sp]; s <= span_e[sp]; s++) {
                        const int sy = s - NG_FIRST_VISIBLE;
                        if (any_capped && (capped_bits[(unsigned)sy >> 5] & (1u << ((unsigned)sy & 31u)))) {
                            if (run_active) {
                                const uint8_t vflip = (run_prev_r < run_r0) ? 1u : 0u;
                                const uint8_t rmin = (uint8_t)(vflip ? run_prev_r : run_r0);
                                const uint8_t rmax = (uint8_t)(vflip ? run_r0 : run_prev_r);
                                if (!gpu_queue_sprite_tile(&gpu, run_tm, (int16_t)px_s, (int16_t)run_y0,
                                                           (uint8_t)draw_w, (uint8_t)run_h,
                                                           rmin, rmax, vflip, &spr_dirty_cnt)) {
                                    build_ok = false;
                                    break;
                                }
                                run_active = false;
                            }
                            continue;
                        }
                        uint32_t tm = 0;
                        int tr = gpu_sprite_tile_row(&st, gpu.zoom_rom, s, &tm);
                        if (tr < 0)
                            continue;
                        const uint16_t attr = lspc_vram[tm + 1u];
                        if (attr & 2u)
                            tr ^= 0x0F;

                        if (run_active && tm == run_tm && sy == run_y0 + run_h &&
                            ((run_dir == 0) ||
                             (run_dir > 0 && tr >= run_prev_r) ||
                             (run_dir < 0 && tr <= run_prev_r))) {
                            if (run_dir == 0 && tr != run_prev_r)
                                run_dir = (tr > run_prev_r) ? 1 : -1;
                            run_prev_r = tr;
                            run_h++;
                        } else {
                            if (run_active) {
                                const uint8_t vflip = (run_prev_r < run_r0) ? 1u : 0u;
                                const uint8_t rmin = (uint8_t)(vflip ? run_prev_r : run_r0);
                                const uint8_t rmax = (uint8_t)(vflip ? run_r0 : run_prev_r);
                                if (!gpu_queue_sprite_tile(&gpu, run_tm, (int16_t)px_s, (int16_t)run_y0,
                                                           (uint8_t)draw_w, (uint8_t)run_h,
                                                           rmin, rmax, vflip, &spr_dirty_cnt)) {
                                    build_ok = false;
                                    break;
                                }
                            }
                            run_active = true;
                            run_tm = tm;
                            run_y0 = sy;
                            run_h = 1;
                            run_r0 = tr;
                            run_prev_r = tr;
                            run_dir = 0;
                        }
                    }
                    if (build_ok && run_active) {
                        const uint8_t vflip = (run_prev_r < run_r0) ? 1u : 0u;
                        const uint8_t rmin = (uint8_t)(vflip ? run_prev_r : run_r0);
                        const uint8_t rmax = (uint8_t)(vflip ? run_r0 : run_prev_r);
                        if (!gpu_queue_sprite_tile(&gpu, run_tm, (int16_t)px_s, (int16_t)run_y0,
                                                   (uint8_t)draw_w, (uint8_t)run_h,
                                                   rmin, rmax, vflip, &spr_dirty_cnt)) {
                            build_ok = false;
                        }
                    }
                }
            }
            if (!build_ok)
                break;
        }
        NG_PROFILE_RENDER_END(spr_t, NG_PROFILE_SPRITES);
    }

    if (!build_ok) {
        s_gpu_fallbacks++;
        s_fb_spr_slot++;
        s_gpu_draw_seq++;
        return false;
    }

    if (spr_dirty_cnt > 0) {
        const uint64_t f0 = svcGetSystemTick();
        uint32_t spr_flush_mask = 0;
        for (unsigned d = 0; d < spr_dirty_cnt; d++)
            spr_flush_mask |= 1u << (s_spr_dirty_slots[d] >> 6);
        uint8_t *spr_base = use_c3d ? s_spr_stage : (uint8_t *)s_spr_atlas.data;
        flush_dirty_atlas_rows(spr_base, spr_flush_mask, SPR_ATLAS_ROW_BYTES, !use_c3d);
        if (use_c3d)
            s_spr_dirty_rows |= spr_flush_mask;
        s_pending_flush_ticks += svcGetSystemTick() - f0;
    }

    unsigned fix_dirty_cnt = 0;
    uint8_t *const fix_base = use_c3d ? s_fix_stage : (uint8_t *)s_fix_atlas.data;
    {
        NG_PROFILE_RENDER_BEGIN(fix_t);
        ng_fix_state_t fix;
        video_get_fix_state(&fix);
        if (fix.gfx && fix.pens5551 && (!fix.midframe_dirty || !s_strict_midframe)) {
            if (s_fix_cache_valid &&
                s_fix_cached_reset_seq == s_spr_reset_seq &&
                s_fix_cached_map_rev == lspc_fix_map_revision &&
                s_fix_cached_pal_rev == fix.pal_revision &&
                s_fix_cached_use_bios == fix.use_bios) {
                for (unsigned i = 0; i < s_fix_cmd_count; i++)
                    s_fix2_slot_draw[s_fix_cmds[i].slot] = s_gpu_draw_seq;
            } else {
                s_fix_cmd_count = 0;
                for (unsigned row = 0; row < 28u; row++) {
                    const uint16_t *map_col = lspc_vram + 0x7000u + (2u + row);
                    for (unsigned col = 0; col < 40u; col++) {
                        const uint16_t e = map_col[col << 5];
                        const uint32_t code = e & 0x0FFFu;
                        if (code >= fix.tiles || (fix.nz && !fix.nz[code]))
                            continue;
                        const uint32_t pal_idx = (uint32_t)(e >> 12);
                        const uint32_t pgen = gpu.pal_gen[pal_idx] ^ (gpu.pal_bank_gen << 16);
                        const uint64_t fkey = ((uint64_t)pgen << 32) |
                                              ((uint64_t)(fix.use_bios ? 1u : 0u) << 16) |
                                              ((uint64_t)pal_idx << 12) | (uint64_t)code | (1ULL << 63);
                        bool is_new = false;
                        const int slot = atlas_cache_get_or_alloc(
                            s_fix2_slot_key, s_fix2_slot_draw, s_fix2_hash, &s_fix2_cursor,
                            &s_fix2_tomb_cnt, FIX_ATLAS_SLOTS, FIX_HASH_SIZE, fkey, s_gpu_draw_seq, &is_new);
                        if (slot < 0) {
                            build_ok = false;
                            break;
                        }
                        if (is_new) {
                            const uint8_t *px = fix.gfx + (size_t)code * 64u;
                            const uint16_t *pal = fix.pens5551 + (pal_idx << 4);
                            uint16_t *dst = (uint16_t *)fix_base + (size_t)slot * 64u;
                            s_fix2_empty[slot] = !encode_fix_tile_morton(dst, px, pal);
                            if (!s_fix2_empty[slot])
                                s_fix_dirty_slots[fix_dirty_cnt++] = (uint16_t)slot;
                        }
                        if (!s_fix2_empty[slot]) {
                            ng_gpu_fix_cmd_t *fc = &s_fix_cmds[s_fix_cmd_count++];
                            fc->slot = (uint16_t)slot;
                            fc->col = (uint8_t)col;
                            fc->row = (uint8_t)row;
                        }
                    }
                    if (!build_ok)
                        break;
                }
                if (build_ok) {
                    s_fix_cached_map_rev = lspc_fix_map_revision;
                    s_fix_cached_pal_rev = fix.pal_revision;
                    s_fix_cached_use_bios = fix.use_bios;
                    s_fix_cached_reset_seq = s_spr_reset_seq;
                    s_fix_cache_valid = true;
                } else {
                    s_fix_cache_valid = false;
                }
            }
        } else {
            s_fix_cache_valid = false;
        }
        if (fix_dirty_cnt > 0) {
            const uint64_t f0 = svcGetSystemTick();
            uint32_t fix_flush_mask = 0;
            for (unsigned d = 0; d < fix_dirty_cnt; d++)
                fix_flush_mask |= 1u << (s_fix_dirty_slots[d] >> 6);
            flush_dirty_atlas_rows(fix_base, fix_flush_mask, FIX_ATLAS_ROW_BYTES, !use_c3d);
            if (use_c3d)
                s_fix_dirty_rows |= fix_flush_mask;
            s_pending_flush_ticks += svcGetSystemTick() - f0;
        }
        NG_PROFILE_RENDER_END(fix_t, NG_PROFILE_FIX);
    }

    if (!build_ok) {
        s_gpu_fallbacks++;
        s_fb_fix++;
        s_gpu_draw_seq++;
        return false;
    }

    s_pending_spr_quads = s_spr_cmd_count;
    s_pending_fix_quads = s_fix_cmd_count;
    s_has_pending_scene = true;
    return true;
}

static int fix_atlas_lookup_or_insert(const ng_fix_state_t *fix, uint32_t code, uint32_t pal_idx,
                                      uint8_t *out_empty) {
    const uint32_t key = ((uint32_t)(fix->use_bios ? 1u : 0u) << 16) |
                         ((pal_idx & 0xFu) << 12) | (code & 0xFFFu);
    uint32_t h = ((key * 2654435761u) >> 20) & (FIX_HASH_SIZE - 1u);
    for (unsigned probe = 0; probe < FIX_HASH_SIZE; probe++) {
        uint16_t slot = s_fix_hash[h];
        if (slot == 0xFFFFu) {
            if (s_fix_used >= FIX_ATLAS_SLOTS) {
                fix_atlas_reset(fix->pal_revision);
                h = ((key * 2654435761u) >> 20) & (FIX_HASH_SIZE - 1u);
                slot = s_fix_hash[h];
                (void)slot;
            }
            slot = s_fix_used++;
            s_fix_keys[slot] = key;
            s_fix_hash[h] = slot;

            const uint8_t *px = fix->gfx + (size_t)code * 64u;
            const uint16_t *pal = fix->pens5551 + (pal_idx << 4);
            uint16_t *dst = (uint16_t *)s_fix_atlas.data + (size_t)slot * 64u;
            const uint8_t non_empty = encode_fix_tile_morton(dst, px, pal);
            s_fix_empty[slot] = !non_empty;
            s_fix_atlas_dirty = true;
            *out_empty = s_fix_empty[slot];
            return (int)slot;
        }
        if (s_fix_keys[slot] == key) {
            *out_empty = s_fix_empty[slot];
            return (int)slot;
        }
        h = (h + 1u) & (FIX_HASH_SIZE - 1u);
    }
    return -1;
}

static unsigned build_fix_vertices(void) {
    if (!s_fix_overlay || !s_fix_atlas_ready || !s_fix_vertices)
        return 0;

    ng_fix_state_t fix;
    video_get_fix_state(&fix);
    if (!fix.gfx || !fix.pens5551 || fix.midframe_dirty)
        return 0;

    if (s_fix_pal_rev != fix.pal_revision || s_fix_used > FIX_ATLAS_SLOTS - FIX_MAX_QUADS)
        fix_atlas_reset(fix.pal_revision);

    const float dx = (s_quad_x1 - s_quad_x0) / 40.0f;
    const float dy = (s_quad_y1 - s_quad_y0) / 28.0f;
    const float du = 8.0f / (float)FIX_ATLAS_W;
    const float dv = 8.0f / (float)FIX_ATLAS_H;

    quad_vertex *v = (quad_vertex *)s_fix_vertices;
    unsigned quads = 0;

    for (unsigned row = 0; row < 28; row++) {
        const float y0 = s_quad_y0 + (float)row * dy;
        const float y1 = s_quad_y0 + (float)(row + 1u) * dy;
        const uint16_t *map_col = lspc_vram + 0x7000u + (2u + row);
        for (unsigned col = 0; col < 40; col++) {
            const uint16_t e = map_col[col << 5];
            const uint32_t code = e & 0x0FFFu;
            if (code >= fix.tiles)
                continue;
            uint8_t empty = 1;
            const int slot = fix_atlas_lookup_or_insert(&fix, code, (uint32_t)(e >> 12), &empty);
            if (slot < 0 || empty)
                continue;

            const unsigned tx = (unsigned)slot & (FIX_ATLAS_COLS - 1u);
            const unsigned ty = (unsigned)slot / FIX_ATLAS_COLS;
            const float u0 = (float)tx * du;
            const float u1 = u0 + du;
            const float vt = 1.0f - (float)ty * dv;
            const float vb = vt - dv;
            const float x0 = s_quad_x0 + (float)col * dx;
            const float x1 = s_quad_x0 + (float)(col + 1u) * dx;

            v[0] = (quad_vertex){x0, y0, 0, u0, vt};
            v[1] = (quad_vertex){x0, y1, 0, u0, vb};
            v[2] = (quad_vertex){x1, y0, 0, u1, vt};
            v[3] = (quad_vertex){x1, y0, 0, u1, vt};
            v[4] = (quad_vertex){x0, y1, 0, u0, vb};
            v[5] = (quad_vertex){x1, y1, 0, u1, vb};
            v += 6;
            quads++;
        }
    }

    if (s_fix_atlas_dirty) {
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_fix_atlas.data,
                                 (u32)(FIX_ATLAS_W * FIX_ATLAS_H * 2u));
        s_fix_atlas_dirty = false;
    }
    if (quads) {
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_fix_vertices,
                                 (u32)(quads * 6u * sizeof(quad_vertex)));
    }
    return quads;
}

static uint64_t finish_phase(enum pica_phase phase, uint64_t start) {
    const uint64_t end = svcGetSystemTick();
    s_ticks[phase] += end - start;
    return end;
}

/* Do not use C3D_FRAME_SYNCDRAW here: it waits without a timeout for
 * both screens' VBlank callbacks, then waits indefinitely for the GX queue.
 * The caller writes directly into the texture only after this succeeds, so
 * a pending GPU read is never raced by a CPU write. */
static bool begin_frame(void) {
    const uint64_t start = svcGetSystemTick();
    const uint64_t vblank_limit = (uint64_t)SYSCLOCK_ARM11 / 10u;
    const uint64_t queue_limit = (uint64_t)SYSCLOCK_ARM11 * 2u;
    const u32 initial_vblank = C3D_FrameCounter(0);
    const u32 initial_bottom = C3D_FrameCounter(1);

    /* Pace against the top display only. Polling is bounded so a missing
     * callback is reported instead of freezing the application forever. */
    while (s_frames && C3D_FrameCounter(0) == s_last_vblank &&
           svcGetSystemTick() - start < vblank_limit)
        svcSleepThread(200000);

    if (s_frames && C3D_FrameCounter(0) == s_last_vblank) {
        fprintf(stderr, "[pica] top VBlank timeout: top=%lu bottom=%lu previous=%lu\n",
                (unsigned long)C3D_FrameCounter(0),
                (unsigned long)C3D_FrameCounter(1),
                (unsigned long)s_last_vblank);
        fflush(stderr);
    }

    const uint64_t queue_start = svcGetSystemTick();
    bool ready;
    while (!(ready = C3D_FrameBegin(C3D_FRAME_NONBLOCK))) {
        if (svcGetSystemTick() - queue_start >= queue_limit) {
            fprintf(stderr,
                    "[pica] GX queue timeout: top=%lu->%lu bottom=%lu->%lu frames=%lu "
                    "irq_psc0=%lu irq_p3d=%lu irq_ppf=%lu\n",
                    (unsigned long)initial_vblank, (unsigned long)C3D_FrameCounter(0),
                    (unsigned long)initial_bottom, (unsigned long)C3D_FrameCounter(1),
                    (unsigned long)s_frames,
                    (unsigned long)s_gx_psc0, (unsigned long)s_gx_p3d,
                    (unsigned long)s_gx_ppf);
            fflush(stderr);
            break;
        }
        svcSleepThread(200000);
    }
    finish_phase(PHASE_VSYNC, start);
    if (ready && s_frames) {
        s_gpu_ms += C3D_GetDrawingTime();
        s_gpu_samples++;
    }
    return ready;
}

void video_pica_wait_extra_vblank(void) {
    gspWaitForVBlank();
    s_last_vblank = C3D_FrameCounter(0);
}

static bool should_trace_gx(void) {
#ifdef MSLUG_DIAGNOSTIC_BUILD
    return s_trace_gx || s_frames < 5u;
#else
    return s_trace_gx || s_frames < 3u;
#endif
}

static void commit_pending_gpu_scene(void) {
    if (!s_has_pending_scene)
        return;
    s_ticks[PHASE_FLUSH] += s_pending_flush_ticks;
    s_gpu_spr_quads += s_pending_spr_quads;
    s_gpu_fix_quads += s_pending_fix_quads;
    s_gpu_draw_seq++;
    s_pending_flush_ticks = 0;
    s_has_pending_scene = false;
}

static void draw_c2d_borders(float clip_x0, float clip_x1,
                             float clip_y0, float clip_y1, float view_h) {
    const u32 black = C2D_Color32(0, 0, 0, 255);
    if (s_bezel_ready) {
        /* Top (400x8), Bottom (400x8), Left (40x224), Right (40x224) opaque strips. */
        C2D_DrawImageAt(s_bezel_images[0], 0.0f, 0.0f, 0.0f, NULL, 1.0f, 1.0f);
        C2D_DrawImageAt(s_bezel_images[1], 0.0f, 232.0f, 0.0f, NULL, 1.0f, 1.0f);
        C2D_DrawImageAt(s_bezel_images[2], 0.0f, 8.0f, 0.0f, NULL, 1.0f, 1.0f);
        C2D_DrawImageAt(s_bezel_images[3], 360.0f, 8.0f, 0.0f, NULL, 1.0f, 1.0f);
        /* In video-304 1:1 mode, mask the 8px inner overscan strips cleanly in black. */
        if (clip_x0 > 40.0f) {
            C2D_DrawRectSolid(40.0f, 8.0f, 0.0f, clip_x0 - 40.0f, view_h, black);
            C2D_DrawRectSolid(clip_x1, 8.0f, 0.0f, 360.0f - clip_x1, view_h, black);
        }
        return;
    }
    if (clip_y0 > 0.0f) {
        C2D_DrawRectSolid(0.0f, 0.0f, 0.0f, (float)TOP_WIDTH, clip_y0, black);
        C2D_DrawRectSolid(0.0f, clip_y1, 0.0f, (float)TOP_WIDTH, (float)TOP_HEIGHT - clip_y1, black);
    }
    if (clip_x0 > 0.0f) {
        C2D_DrawRectSolid(0.0f, clip_y0, 0.0f, clip_x0, view_h, black);
        C2D_DrawRectSolid(clip_x1, clip_y0, 0.0f, (float)TOP_WIDTH - clip_x1, view_h, black);
    }
}

bool video_pica_present(const void *framebuffer) {
    if (!s_top_target || !framebuffer)
        return false;

    if (s_mode == VIDEO_GPU_SPRITES && framebuffer == NG_GPU_FRAME_SENTINEL) {
        if (!s_spr_atlas_ready || !s_fix_atlas_ready)
            return false;
        const bool trace = should_trace_gx();
        if (trace) pica_checkpoint("gpu_scene_begin");
        if (!begin_frame()) {
            if (trace) pica_checkpoint("frame_begin_failed");
            return false;
        }
        if (trace) pica_checkpoint("frame_begin_ready");
        commit_pending_gpu_scene();

        const uint64_t start = svcGetSystemTick();
        if (trace) pica_checkpoint("c2d_draw_begin");
        C2D_TargetClear(s_top_target, C2D_Color32(0, 0, 0, 255));
        C2D_SceneBegin(s_top_target);

        const float scale = s_one_to_one ? 1.0f : ((float)TOP_HEIGHT / (float)GAME_HEIGHT);
        const float view_src_w = (s_crop_304 && s_width == GAME_WIDTH) ? 304.0f : (float)GAME_WIDTH;
        const float full_w = (float)GAME_WIDTH * scale;
        const float view_w = view_src_w * scale;
        const float view_h = (float)GAME_HEIGHT * scale;
        const float ox = ((float)TOP_WIDTH - full_w) * 0.5f;
        const float oy = ((float)TOP_HEIGHT - view_h) * 0.5f;
        const float clip_x0 = ((float)TOP_WIDTH - view_w) * 0.5f;
        const float clip_x1 = clip_x0 + view_w;
        const float clip_y0 = oy;
        const float clip_y1 = oy + view_h;

        bool drawn = C2D_DrawRectSolid(clip_x0, clip_y0, 0.0f, view_w, view_h, s_gpu_backdrop_c2d);

        const float spr_du = 16.0f / (float)SPR_ATLAS_W;
        const float spr_dv = 16.0f / (float)SPR_ATLAS_H;
        const float spr_px_v = spr_dv / 16.0f;
        for (unsigned i = 0; i < s_spr_cmd_count; i++) {
            const ng_gpu_spr_cmd_t *c = &s_spr_cmds[i];
            const unsigned tx = c->slot & (SPR_ATLAS_COLS - 1u);
            const unsigned ty = c->slot >> 6;
            const float tile_top = 1.0f - (float)ty * spr_dv;
            Tex3DS_SubTexture sub;
            sub.width = c->w;
            sub.height = c->h;
            sub.left = (float)tx * spr_du;
            sub.right = sub.left + spr_du;
            if (c->r0 == c->r1) {
                sub.top = tile_top - ((float)c->r0 + 0.25f) * spr_px_v;
                sub.bottom = tile_top - ((float)c->r0 + 0.75f) * spr_px_v;
            } else {
                sub.top = tile_top - (float)c->r0 * spr_px_v;
                sub.bottom = tile_top - (float)(c->r1 + 1u) * spr_px_v;
            }
            const C2D_Image img = {&s_spr_atlas, &sub};
            const float sx = ox + (float)c->x * scale;
            const float sy = oy + (float)c->y * scale;
            const float sw = (float)c->w * scale;
            const float sh = (float)c->h * scale;
            const C2D_DrawParams dp = {
                {sx, sy, c->hflip ? -sw : sw, c->vflip ? -sh : sh},
                {0.0f, 0.0f}, 0.0f, 0.0f
            };
            if (!C2D_DrawImage(img, &dp, NULL))
                drawn = false;
        }

        const float fix_du = 8.0f / (float)FIX_ATLAS_W;
        const float fix_dv = 8.0f / (float)FIX_ATLAS_H;
        const float fix_px = 8.0f * scale;
        for (unsigned i = 0; i < s_fix_cmd_count; i++) {
            const ng_gpu_fix_cmd_t *f = &s_fix_cmds[i];
            const unsigned tx = f->slot & (FIX_ATLAS_COLS - 1u);
            const unsigned ty = f->slot >> 6;
            Tex3DS_SubTexture sub;
            sub.width = 8u;
            sub.height = 8u;
            sub.left = (float)tx * fix_du;
            sub.right = sub.left + fix_du;
            sub.top = 1.0f - (float)ty * fix_dv;
            sub.bottom = sub.top - fix_dv;
            const C2D_Image img = {&s_fix_atlas, &sub};
            const C2D_DrawParams dp = {
                {ox + (float)(f->col * 8u) * scale, oy + (float)(f->row * 8u) * scale, fix_px, fix_px},
                {0.0f, 0.0f}, 0.0f, 0.0f
            };
            if (!C2D_DrawImage(img, &dp, NULL))
                drawn = false;
        }

        draw_c2d_borders(clip_x0, clip_x1, clip_y0, clip_y1, view_h);

        if (trace) pica_checkpoint("frame_end_begin");
        C3D_FrameEnd(0);
        if (trace) pica_checkpoint("frame_end_complete");
        s_last_vblank = C3D_FrameCounter(0);
        finish_phase(PHASE_SUBMIT, start);
        s_frames++;
        if (trace) {
            fprintf(stderr, "[pica-first] gpu_present_complete=%d spr_quads=%u fix_quads=%u frames=%lu\n",
                    drawn, s_spr_cmd_count, s_fix_cmd_count, (unsigned long)s_frames);
            fflush(stderr);
        }
        return drawn;
    }

    if (s_mode == VIDEO_GPU_SPRITES_C3D && framebuffer == NG_GPU_FRAME_SENTINEL) {
        if (!s_spr_atlas_ready || !s_fix_atlas_ready || !s_gpu_vbos[0] || !s_quad_ibo)
            return false;
        const bool trace = should_trace_gx();
        if (trace) pica_checkpoint("gpu_scene_begin");

        const unsigned vbo_idx = s_gpu_vbo_idx & 1u;
        gpu_short_vtx_t *vbo = s_gpu_vbos[vbo_idx];
        const uint64_t build_start = svcGetSystemTick();

        const int view_src_w = (s_crop_304 && s_width == GAME_WIDTH) ? 304 : GAME_WIDTH;
        int clip_x0, clip_x1, clip_y0, clip_y1, ox16, oy16;
        if (s_one_to_one) {
            clip_x0 = (TOP_WIDTH - view_src_w) >> 1;
            clip_x1 = clip_x0 + view_src_w;
            clip_y0 = (TOP_HEIGHT - GAME_HEIGHT) >> 1;
            clip_y1 = clip_y0 + GAME_HEIGHT;
            ox16 = ((TOP_WIDTH - GAME_WIDTH) >> 1) << 4;
            oy16 = clip_y0 << 4;
        } else {
            /* Scale 240 / 224 = 15 / 14; in 1/16px coords width is (view_src_w * 240 / 224). */
            const int scaled_view_w = (view_src_w * TOP_HEIGHT + (GAME_HEIGHT / 2)) / GAME_HEIGHT;
            const int scaled_full_w16 = (GAME_WIDTH * TOP_HEIGHT * 16 + (GAME_HEIGHT / 2)) / GAME_HEIGHT;
            clip_x0 = (TOP_WIDTH - scaled_view_w) >> 1;
            clip_x1 = clip_x0 + scaled_view_w;
            clip_y0 = 0;
            clip_y1 = TOP_HEIGHT;
            ox16 = ((TOP_WIDTH * 16) - scaled_full_w16) >> 1;
            oy16 = 0;
        }
        const int16_t cx0_16 = (int16_t)(clip_x0 << 4);
        const int16_t cx1_16 = (int16_t)(clip_x1 << 4);
        const int16_t cy0_16 = (int16_t)(clip_y0 << 4);
        const int16_t cy1_16 = (int16_t)(clip_y1 << 4);

        /* Quad 0: backdrop inside scissored game viewport. */
        gpu_short_vtx_t *vp = vbo;
        vp[0] = (gpu_short_vtx_t){cx0_16, cy0_16, 0, 0};
        vp[1] = (gpu_short_vtx_t){cx0_16, cy1_16, 0, 0};
        vp[2] = (gpu_short_vtx_t){cx1_16, cy0_16, 0, 0};
        vp[3] = (gpu_short_vtx_t){cx1_16, cy1_16, 0, 0};
        vp += 4;

        /* Sprite quads. */
        const unsigned spr_cnt = s_spr_cmd_count;
        if (s_one_to_one) {
            for (unsigned i = 0; i < spr_cnt; i++) {
                const ng_gpu_spr_cmd_t *c = &s_spr_cmds[i];
                const int16_t x0 = (int16_t)(ox16 + ((int)c->x << 4));
                const int16_t x1 = (int16_t)(x0 + ((int)c->w << 4));
                const int16_t y0 = (int16_t)(oy16 + ((int)c->y << 4));
                const int16_t y1 = (int16_t)(y0 + ((int)c->h << 4));
                const int tx = (int)(c->slot & (SPR_ATLAS_COLS - 1u));
                const int ty = (int)(c->slot >> 6);
                const int16_t u0 = (int16_t)(tx << 8);
                const int16_t u1 = (int16_t)(u0 + 256);
                const int tile_v = ((int)SPR_ATLAS_H - (ty << 4)) << 4;
                int16_t vt, vb;
                if (c->r0 == c->r1) {
                    vt = (int16_t)(tile_v - ((int)c->r0 << 4) - 4);
                    vb = (int16_t)(tile_v - ((int)c->r0 << 4) - 12);
                } else {
                    vt = (int16_t)(tile_v - ((int)c->r0 << 4));
                    vb = (int16_t)(tile_v - (((int)c->r1 + 1) << 4));
                }
                const int16_t ua = c->hflip ? u1 : u0;
                const int16_t ub = c->hflip ? u0 : u1;
                const int16_t va = c->vflip ? vb : vt;
                const int16_t vb2 = c->vflip ? vt : vb;
                vp[0] = (gpu_short_vtx_t){x0, y0, ua, va};
                vp[1] = (gpu_short_vtx_t){x0, y1, ua, vb2};
                vp[2] = (gpu_short_vtx_t){x1, y0, ub, va};
                vp[3] = (gpu_short_vtx_t){x1, y1, ub, vb2};
                vp += 4;
            }
        } else {
            /* Fixed-point 120/7 (15*16/14 * 65536 = 1123474) maps game coords to 1/16px. */
            const int32_t k_stretch = 1123474;
            for (unsigned i = 0; i < spr_cnt; i++) {
                const ng_gpu_spr_cmd_t *c = &s_spr_cmds[i];
                const int16_t x0 = (int16_t)(ox16 + (((int32_t)c->x * k_stretch + 32768) >> 16));
                const int16_t x1 = (int16_t)(ox16 + ((((int32_t)c->x + (int32_t)c->w) * k_stretch + 32768) >> 16));
                const int16_t y0 = (int16_t)(oy16 + (((int32_t)c->y * k_stretch + 32768) >> 16));
                const int16_t y1 = (int16_t)(oy16 + ((((int32_t)c->y + (int32_t)c->h) * k_stretch + 32768) >> 16));
                const int tx = (int)(c->slot & (SPR_ATLAS_COLS - 1u));
                const int ty = (int)(c->slot >> 6);
                const int16_t u0 = (int16_t)(tx << 8);
                const int16_t u1 = (int16_t)(u0 + 256);
                const int tile_v = ((int)SPR_ATLAS_H - (ty << 4)) << 4;
                int16_t vt, vb;
                if (c->r0 == c->r1) {
                    vt = (int16_t)(tile_v - ((int)c->r0 << 4) - 4);
                    vb = (int16_t)(tile_v - ((int)c->r0 << 4) - 12);
                } else {
                    vt = (int16_t)(tile_v - ((int)c->r0 << 4));
                    vb = (int16_t)(tile_v - (((int)c->r1 + 1) << 4));
                }
                const int16_t ua = c->hflip ? u1 : u0;
                const int16_t ub = c->hflip ? u0 : u1;
                const int16_t va = c->vflip ? vb : vt;
                const int16_t vb2 = c->vflip ? vt : vb;
                vp[0] = (gpu_short_vtx_t){x0, y0, ua, va};
                vp[1] = (gpu_short_vtx_t){x0, y1, ua, vb2};
                vp[2] = (gpu_short_vtx_t){x1, y0, ub, va};
                vp[3] = (gpu_short_vtx_t){x1, y1, ub, vb2};
                vp += 4;
            }
        }

        /* FIX quads. */
        const unsigned fix_cnt = s_fix_cmd_count;
        if (s_one_to_one) {
            for (unsigned i = 0; i < fix_cnt; i++) {
                const ng_gpu_fix_cmd_t *f = &s_fix_cmds[i];
                const int16_t x0 = (int16_t)(ox16 + ((int)f->col << 7));
                const int16_t x1 = (int16_t)(x0 + 128);
                const int16_t y0 = (int16_t)(oy16 + ((int)f->row << 7));
                const int16_t y1 = (int16_t)(y0 + 128);
                const int tx = (int)(f->slot & (FIX_ATLAS_COLS - 1u));
                const int ty = (int)(f->slot >> 6);
                const int16_t u0 = (int16_t)(tx << 7);
                const int16_t u1 = (int16_t)(u0 + 128);
                const int16_t vt = (int16_t)(((int)FIX_ATLAS_H - (ty << 3)) << 4);
                const int16_t vb = (int16_t)(vt - 128);
                vp[0] = (gpu_short_vtx_t){x0, y0, u0, vt};
                vp[1] = (gpu_short_vtx_t){x0, y1, u0, vb};
                vp[2] = (gpu_short_vtx_t){x1, y0, u1, vt};
                vp[3] = (gpu_short_vtx_t){x1, y1, u1, vb};
                vp += 4;
            }
        } else {
            const int32_t k_stretch = 1123474;
            for (unsigned i = 0; i < fix_cnt; i++) {
                const ng_gpu_fix_cmd_t *f = &s_fix_cmds[i];
                const int gx = (int)f->col << 3;
                const int gy = (int)f->row << 3;
                const int16_t x0 = (int16_t)(ox16 + ((gx * k_stretch + 32768) >> 16));
                const int16_t x1 = (int16_t)(ox16 + (((gx + 8) * k_stretch + 32768) >> 16));
                const int16_t y0 = (int16_t)(oy16 + ((gy * k_stretch + 32768) >> 16));
                const int16_t y1 = (int16_t)(oy16 + (((gy + 8) * k_stretch + 32768) >> 16));
                const int tx = (int)(f->slot & (FIX_ATLAS_COLS - 1u));
                const int ty = (int)(f->slot >> 6);
                const int16_t u0 = (int16_t)(tx << 7);
                const int16_t u1 = (int16_t)(u0 + 128);
                const int16_t vt = (int16_t)(((int)FIX_ATLAS_H - (ty << 3)) << 4);
                const int16_t vb = (int16_t)(vt - 128);
                vp[0] = (gpu_short_vtx_t){x0, y0, u0, vt};
                vp[1] = (gpu_short_vtx_t){x0, y1, u0, vb};
                vp[2] = (gpu_short_vtx_t){x1, y0, u1, vt};
                vp[3] = (gpu_short_vtx_t){x1, y1, u1, vb};
                vp += 4;
            }
        }

        const uint32_t total_quads = 1u + spr_cnt + fix_cnt;
        const u32 vbo_flush_bytes = (u32)(((size_t)total_quads * 4u * sizeof(gpu_short_vtx_t) + 127u) & ~127u);
        const uint64_t flush_start = svcGetSystemTick();
        GSPGPU_FlushDataCache(vbo, vbo_flush_bytes);
        const uint64_t flush_end = svcGetSystemTick();

        if (!begin_frame()) {
            if (trace) pica_checkpoint("frame_begin_failed");
            return false;
        }
        if (trace) pica_checkpoint("frame_begin_ready");
        s_ticks[PHASE_SWIZZLE] += flush_start - build_start;
        s_ticks[PHASE_FLUSH] += flush_end - flush_start;
        commit_pending_gpu_scene();

        const uint64_t upload_start = svcGetSystemTick();
        uint32_t frame_dma = 0;
        if (trace && (s_spr_dirty_rows || s_fix_dirty_rows)) pica_checkpoint("c3d_sync_tex_begin");
        upload_dirty_atlas_to_vram(s_spr_stage, s_spr_atlas.data, &s_spr_dirty_rows,
                                   SPR_ATLAS_ROW_BYTES, &frame_dma);
        upload_dirty_atlas_to_vram(s_fix_stage, s_fix_atlas.data, &s_fix_dirty_rows,
                                   FIX_ATLAS_ROW_BYTES, &frame_dma);
        if (trace && frame_dma) pica_checkpoint("c3d_sync_tex_done");
        s_dma_bytes_last_frame = frame_dma;
        s_dma_bytes_total += frame_dma;
        const uint64_t draw_start = svcGetSystemTick();
        s_ticks[PHASE_UPLOAD] += draw_start - upload_start;

        if (trace) pica_checkpoint("c3d_draw_begin");
        C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
        C3D_RenderTargetClear(s_top_target, s_c3d_depth ? C3D_CLEAR_ALL : C3D_CLEAR_COLOR, 0x00000000u, 0);
        const bool drawn = C3D_FrameDrawOn(s_top_target);
        if (drawn) {
            C3D_Mtx projection;
            Mtx_OrthoTilt(&projection, 0.0f, (float)(TOP_WIDTH * 16), (float)(TOP_HEIGHT * 16), 0.0f, 1.0f, -1.0f, true);
            C3D_BindProgram(&s_program);
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_u_proj, &projection);
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_u_uvscale, 1.0f, 1.0f, 0.0f, 0.0f);

            C3D_AttrInfo *attr = C3D_GetAttrInfo();
            AttrInfo_Init(attr);
            AttrInfo_AddLoader(attr, 0, GPU_SHORT, 2);
            AttrInfo_AddLoader(attr, 1, GPU_SHORT, 2);
            C3D_SetBufInfo(&s_gpu_bufs[vbo_idx]);
            C3D_CullFace(GPU_CULL_NONE);
            if (!s_c3d_depth)
                C3D_EarlyDepthTest(false, GPU_EARLYDEPTH_GREATER, 0);
            C3D_DepthTest(s_c3d_depth, GPU_ALWAYS, s_c3d_depth ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);

            C3D_SetScissor(GPU_SCISSOR_NORMAL,
                           (u32)(TOP_HEIGHT - clip_y1), (u32)(TOP_WIDTH - clip_x1),
                           (u32)(TOP_HEIGHT - clip_y0), (u32)(TOP_WIDTH - clip_x0));

            /* Draw Call 1: solid backdrop rectangle. */
            C3D_TexEnv *env = C3D_GetTexEnv(0);
            C3D_TexEnvInit(env);
            C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, 0, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
            C3D_TexEnvColor(env, s_gpu_backdrop_c2d);
            C3D_AlphaTest(false, GPU_ALWAYS, 0);
            C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, s_quad_ibo);
            unsigned dc = 1u;

            if (spr_cnt > 0 || fix_cnt > 0) {
                env = C3D_GetTexEnv(0);
                C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, 0, 0);
                C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
                C3D_AlphaTest(true, GPU_GREATER, 0);
            }

            /* Draw Call 2: sprites batch. */
            if (spr_cnt > 0) {
                C3D_FVUnifSet(GPU_VERTEX_SHADER, s_u_uvscale,
                              1.0f / (float)(SPR_ATLAS_W * 16),
                              1.0f / (float)(SPR_ATLAS_H * 16), 0.0f, 0.0f);
                C3D_TexBind(0, &s_spr_atlas);
                C3D_DrawElements(GPU_TRIANGLES, (int)(spr_cnt * 6u),
                                 C3D_UNSIGNED_SHORT, s_quad_ibo + 6u);
                dc++;
            }

            /* Draw Call 3: FIX layer batch. */
            if (fix_cnt > 0) {
                C3D_FVUnifSet(GPU_VERTEX_SHADER, s_u_uvscale,
                              1.0f / (float)(FIX_ATLAS_W * 16),
                              1.0f / (float)(FIX_ATLAS_H * 16), 0.0f, 0.0f);
                C3D_TexBind(0, &s_fix_atlas);
                C3D_DrawElements(GPU_TRIANGLES, (int)(fix_cnt * 6u),
                                 C3D_UNSIGNED_SHORT, s_quad_ibo + (1u + spr_cnt) * 6u);
                dc++;
            }

            s_draw_calls_last_frame = dc;
            C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
        }

        if (trace) pica_checkpoint("frame_end_begin");
        C3D_FrameEnd(0);
        if (trace) pica_checkpoint("frame_end_complete");
        s_last_vblank = C3D_FrameCounter(0);
        finish_phase(PHASE_SUBMIT, draw_start);
        s_gpu_vbo_idx ^= 1u;
        s_frames++;
        if (trace) {
            fprintf(stderr, "[pica-first] gpu_present_complete=%d spr_quads=%u fix_quads=%u frames=%lu\n",
                    drawn, spr_cnt, fix_cnt, (unsigned long)s_frames);
            fflush(stderr);
        }
        return drawn;
    }

    if (!s_texture_ready[0] || (s_mode != VIDEO_GPU_SPRITES && !s_texture_ready[1]))
        return false;

    const bool vram = s_mode <= VIDEO_FAST_SWIZZLE;
    const unsigned buf = (s_mode == VIDEO_GPU_SPRITES) ? 0u : (s_back_buf & 1u);
    const bool trace = should_trace_gx();
    if (trace) pica_checkpoint("present_begin");

    /* Double-buffered presentation: prepare and flush the inactive back buffer
     * BEFORE waiting on GX queue, so CPU work overlaps previous-frame GPU draw. */
    void *pixels = vram ? s_upload_bufs[buf] : s_frame_textures[buf].data;
    if (!pixels)
        return false;

    uint64_t start = svcGetSystemTick();
    if (s_rgb565)
        swizzle_compact_rgb565((uint32_t *)pixels, (const uint16_t *)framebuffer);
    else if (s_mode == VIDEO_V3 && s_width == GAME_WIDTH && s_height == GAME_HEIGHT)
        swizzle_v3((uint32_t *)pixels, (const uint32_t *)framebuffer);
    else
        swizzle_compact_rgba8((uint32_t *)pixels, (const uint32_t *)framebuffer);
    start = finish_phase(PHASE_SWIZZLE, start);
    if (trace) pica_checkpoint("swizzle_complete");

    const size_t used_rows_bytes =
        (size_t)((s_height + 7u) / 8u) * (s_texture_width / 8u) * 64u * (s_rgb565 ? 2u : 4u);
    const u32 flush_bytes = (u32)((used_rows_bytes + 127u) & ~127u);
    const Result flushed = GSPGPU_FlushDataCache(pixels, flush_bytes);
    start = finish_phase(PHASE_FLUSH, start);
    if (trace) {
        fprintf(stderr, "[pica-first] buf=%u texture_flush result=0x%08lx ptr=%p\n",
                buf, (unsigned long)flushed, pixels);
        fflush(stderr);
    }
    if (R_FAILED(flushed))
        return false;

    if (vram) {
        C3D_TexUpload(&s_frame_textures[buf], pixels);
        finish_phase(PHASE_UPLOAD, start);
    }

    if (trace) pica_checkpoint("frame_begin_wait");
    if (!begin_frame()) {
        if (trace) pica_checkpoint("frame_begin_failed");
        return false;
    }
    if (trace) pica_checkpoint("frame_begin_ready");

    if (trace) pica_checkpoint("draw_begin");
    start = svcGetSystemTick();
    bool drawn;
    if (s_mode == VIDEO_GPU_SPRITES_C3D) {
        const unsigned vbo_idx = s_gpu_vbo_idx & 1u;
        gpu_short_vtx_t *vbo = s_gpu_vbos[vbo_idx];
        const unsigned crop_x = (s_crop_304 && s_width == GAME_WIDTH) ? 8u : 0u;
        const unsigned view_w = s_width - crop_x * 2u;
        int x0, x1, y0, y1;
        if (s_one_to_one) {
            x0 = (int)((TOP_WIDTH - view_w) >> 1) << 4;
            x1 = x0 + ((int)view_w << 4);
            y0 = (int)((TOP_HEIGHT - s_height) >> 1) << 4;
            y1 = y0 + ((int)s_height << 4);
        } else {
            const int target_w = (s_crop_304 && s_width == GAME_WIDTH) ? 304 : GAME_WIDTH;
            const int scaled_w16 = (target_w * TOP_HEIGHT * 16 + (GAME_HEIGHT / 2)) / GAME_HEIGHT;
            x0 = ((TOP_WIDTH * 16) - scaled_w16) >> 1;
            x1 = x0 + scaled_w16;
            y0 = 0;
            y1 = TOP_HEIGHT << 4;
        }
        const int16_t u0 = (int16_t)(crop_x << 4);
        const int16_t u1 = (int16_t)((crop_x + view_w) << 4);
        const int16_t vt = (int16_t)(s_texture_height << 4);
        const int16_t vb = (int16_t)((s_texture_height - s_height) << 4);
        vbo[0] = (gpu_short_vtx_t){(int16_t)x0, (int16_t)y0, u0, vt};
        vbo[1] = (gpu_short_vtx_t){(int16_t)x0, (int16_t)y1, u0, vb};
        vbo[2] = (gpu_short_vtx_t){(int16_t)x1, (int16_t)y0, u1, vt};
        vbo[3] = (gpu_short_vtx_t){(int16_t)x1, (int16_t)y1, u1, vb};
        GSPGPU_FlushDataCache(vbo, 128u);

        C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
        C3D_RenderTargetClear(s_top_target, s_c3d_depth ? C3D_CLEAR_ALL : C3D_CLEAR_COLOR, 0x00000000u, 0);
        drawn = C3D_FrameDrawOn(s_top_target);
        if (drawn) {
            C3D_Mtx projection;
            Mtx_OrthoTilt(&projection, 0.0f, (float)(TOP_WIDTH * 16), (float)(TOP_HEIGHT * 16), 0.0f, 1.0f, -1.0f, true);
            C3D_BindProgram(&s_program);
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_u_proj, &projection);
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_u_uvscale,
                          1.0f / (float)(s_texture_width * 16),
                          1.0f / (float)(s_texture_height * 16), 0.0f, 0.0f);
            C3D_AttrInfo *attr = C3D_GetAttrInfo();
            AttrInfo_Init(attr);
            AttrInfo_AddLoader(attr, 0, GPU_SHORT, 2);
            AttrInfo_AddLoader(attr, 1, GPU_SHORT, 2);
            C3D_SetBufInfo(&s_gpu_bufs[vbo_idx]);
            C3D_TexEnv *env = C3D_GetTexEnv(0);
            C3D_TexEnvInit(env);
            C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, 0, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
            C3D_CullFace(GPU_CULL_NONE);
            if (!s_c3d_depth)
                C3D_EarlyDepthTest(false, GPU_EARLYDEPTH_GREATER, 0);
            C3D_DepthTest(s_c3d_depth, GPU_ALWAYS, s_c3d_depth ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
            C3D_AlphaTest(false, GPU_ALWAYS, 0);
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
            C3D_TexBind(0, &s_frame_textures[buf]);
            C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, s_quad_ibo);
        }
        if (trace) pica_checkpoint("frame_end_begin");
        C3D_FrameEnd(0);
        if (trace) pica_checkpoint("frame_end_complete");
        s_last_vblank = C3D_FrameCounter(0);
        s_gpu_vbo_idx ^= 1u;
    } else if (s_mode == VIDEO_STATIC_QUAD) {
        const unsigned fix_quads = build_fix_vertices();
        C3D_RenderTargetClear(s_top_target, C3D_CLEAR_COLOR, 0x00000000u, 0);
        drawn = C3D_FrameDrawOn(s_top_target);
        if (drawn) {
            C3D_SetBufInfo(&s_bg_buf);
            C3D_AlphaTest(false, GPU_ALWAYS, 0);
            C3D_TexBind(0, &s_frame_textures[buf]);
            C3D_DrawArrays(GPU_TRIANGLE_STRIP, 0, 4);

            if (fix_quads > 0) {
                C3D_SetBufInfo(&s_fix_buf);
                C3D_AlphaTest(true, GPU_GREATER, 0);
                C3D_TexBind(0, &s_fix_atlas);
                C3D_DrawArrays(GPU_TRIANGLES, 0, (int)(fix_quads * 6u));
            }
        }
        if (trace) pica_checkpoint("frame_end_begin");
        C3D_FrameEnd(GX_CMDLIST_FLUSH);
        if (trace) pica_checkpoint("frame_end_complete");
        s_last_vblank = C3D_FrameCounter(0);
    } else {
        C2D_TargetClear(s_top_target, C2D_Color32(0, 0, 0, 255));
        C2D_SceneBegin(s_top_target);
        if (s_one_to_one) {
            const float draw_w = (float)s_frame_subtextures[buf].width;
            const float draw_h = (float)s_frame_subtextures[buf].height;
            const float x = ((float)TOP_WIDTH - draw_w) * 0.5f;
            const float y = ((float)TOP_HEIGHT - draw_h) * 0.5f;
            drawn = C2D_DrawImageAt(s_frame_images[buf], x, y, 0.0f, NULL, 1.0f, 1.0f);
            if (s_bezel_ready)
                draw_c2d_borders(x, x + draw_w, y, y + draw_h, draw_h);
        } else {
            const float scale_y = (float)TOP_HEIGHT / (float)s_height;
            const float target_w = (s_crop_304 && s_width == GAME_WIDTH) ? 304.0f : (float)GAME_WIDTH;
            const float width = target_w * (float)TOP_HEIGHT / (float)GAME_HEIGHT;
            const float scale_x = width / (float)s_frame_subtextures[buf].width;
            const float x = ((float)TOP_WIDTH - width) * 0.5f;
            drawn = C2D_DrawImageAt(s_frame_images[buf], x, 0.0f, 0.0f, NULL, scale_x, scale_y);
        }
        if (trace) pica_checkpoint("frame_end_begin");
        C3D_FrameEnd(0);
        if (trace) pica_checkpoint("frame_end_complete");
        s_last_vblank = C3D_FrameCounter(0);
    }
    finish_phase(PHASE_SUBMIT, start);
    s_back_buf ^= 1u;
    s_frames++;
    if (trace) {
        fprintf(stderr, "[pica-first] present_complete=%d buf=%u frames=%lu\n",
                drawn, buf, (unsigned long)s_frames);
        fflush(stderr);
    }
    return drawn;
}

void video_pica_get_timings(double *swizzle_us, double *flush_us, double *upload_us,
                            double *vsync_us, double *submit_us, double *gpu_draw_us,
                            uint32_t *frames, uint32_t *dma_bytes) {
    const double to_us = s_frames ? 1000000.0 / (SYSCLOCK_ARM11 * (double)s_frames) : 0.0;
    if (swizzle_us) *swizzle_us = s_ticks[PHASE_SWIZZLE] * to_us;
    if (flush_us) *flush_us = s_ticks[PHASE_FLUSH] * to_us;
    if (upload_us) *upload_us = s_ticks[PHASE_UPLOAD] * to_us;
    if (vsync_us) *vsync_us = s_ticks[PHASE_VSYNC] * to_us;
    if (submit_us) *submit_us = s_ticks[PHASE_SUBMIT] * to_us;
    if (gpu_draw_us) *gpu_draw_us = s_gpu_samples ? 1000.0 * s_gpu_ms / s_gpu_samples : 0.0;
    if (frames) *frames = s_frames;
    if (dma_bytes)
        *dma_bytes = s_mode <= VIDEO_FAST_SWIZZLE
            ? (uint32_t)UPLOAD_BYTES
            : (s_frames ? (uint32_t)(s_dma_bytes_total / s_frames) : 0u);
}

void video_pica_get_cumulative_ticks(uint64_t *swizzle_flush_ticks,
                                     uint64_t *gpu_wait_ticks,
                                     uint64_t *submit_ticks) {
    if (swizzle_flush_ticks)
        *swizzle_flush_ticks = s_ticks[PHASE_SWIZZLE] + s_ticks[PHASE_FLUSH] + s_ticks[PHASE_UPLOAD];
    if (gpu_wait_ticks)
        *gpu_wait_ticks = s_ticks[PHASE_VSYNC];
    if (submit_ticks)
        *submit_ticks = s_ticks[PHASE_SUBMIT];
}

void video_pica_log_profile(void) {
    if (!s_frames)
        return;
    double swizzle_us, flush_us, upload_us, vsync_us, submit_us, gpu_draw_us;
    uint32_t frames, dma_bytes;
    video_pica_get_timings(&swizzle_us, &flush_us, &upload_us, &vsync_us, &submit_us,
                           &gpu_draw_us, &frames, &dma_bytes);
    const bool is_gpu_spr = (s_mode == VIDEO_GPU_SPRITES || s_mode == VIDEO_GPU_SPRITES_C3D);
    fprintf(stderr,
        "[pica] mode=%s fmt=%s frames=%" PRIu32 " swizzle_us=%.1f flush_us=%.1f "
        "upload_us=%.1f begin_us=%.1f submit_us=%.1f gpu_queue_us=%.1f "
        "gpu_samples=%" PRIu32 " texture_dma_bytes_per_frame=%" PRIu32 " draw_calls_per_frame=%" PRIu32 "\n",
        s_mode_name[s_mode], s_rgb565 ? "RGB565" : "RGBA8", frames,
        swizzle_us, flush_us, upload_us, vsync_us, submit_us, gpu_draw_us,
        s_gpu_samples, dma_bytes,
        s_mode == VIDEO_GPU_SPRITES_C3D ? s_draw_calls_last_frame : (uint32_t)(s_fix_overlay ? 2u : 1u));
    if (is_gpu_spr) {
        fprintf(stderr,
            "[pica-spr] avg_spr_quads=%.1f avg_fix_quads=%.1f cache_hits=%" PRIu32 " cache_misses=%" PRIu32
            " fallbacks=%" PRIu32 " fb_mid=%" PRIu32 " fb_spr=%" PRIu32 " fb_fix=%" PRIu32 "\n",
            (double)s_gpu_spr_quads / (double)frames,
            (double)s_gpu_fix_quads / (double)frames,
            s_gpu_spr_hits, s_gpu_spr_misses, s_gpu_fallbacks,
            s_fb_midframe, s_fb_spr_slot, s_fb_fix);
    }
}

void video_pica_shutdown(void) {
    remove_gx_callbacks();
    if (s_top_target) {
        C3D_RenderTargetDelete(s_top_target);
        s_top_target = NULL;
    }
    if (s_c2d_started) {
        C2D_Fini();
        s_c2d_started = false;
    }
    if (s_c3d_started) {
        C3D_Fini();
        s_c3d_started = false;
    }
    if (s_program_ready) {
        shaderProgramFree(&s_program);
        s_program_ready = false;
    }
    if (s_shader) {
        DVLB_Free(s_shader);
        s_shader = NULL;
    }
    if (s_vertices) {
        linearFree(s_vertices);
        s_vertices = NULL;
    }
    if (s_fix_vertices) {
        linearFree(s_fix_vertices);
        s_fix_vertices = NULL;
    }
    if (s_gpu_c3d_slab) {
        linearFree(s_gpu_c3d_slab);
        s_gpu_c3d_slab = NULL;
    }
    s_gpu_vbos[0] = NULL;
    s_gpu_vbos[1] = NULL;
    s_quad_ibo = NULL;
    if (s_spr_stage) {
        linearFree(s_spr_stage);
        s_spr_stage = NULL;
    }
    if (s_fix_stage) {
        linearFree(s_fix_stage);
        s_fix_stage = NULL;
    }
    s_u_proj = -1;
    s_u_uvscale = -1;
    s_spr_dirty_rows = 0;
    s_fix_dirty_rows = 0;
    s_pending_flush_ticks = 0;
    s_pending_spr_quads = 0;
    s_pending_fix_quads = 0;
    s_has_pending_scene = false;
    s_fix_cache_valid = false;
    if (s_bezel_ready) {
        if (s_bezel_t3x) {
            Tex3DS_TextureFree(s_bezel_t3x);
            s_bezel_t3x = NULL;
        }
        C3D_TexDelete(&s_bezel_tex);
        memset(&s_bezel_tex, 0, sizeof(s_bezel_tex));
        memset(s_bezel_images, 0, sizeof(s_bezel_images));
        s_bezel_ready = false;
    }
    if (s_spr_atlas_ready) {
        C3D_TexDelete(&s_spr_atlas);
        s_spr_atlas_ready = false;
    }
    if (s_fix_atlas_ready) {
        C3D_TexDelete(&s_fix_atlas);
        s_fix_atlas_ready = false;
    }
    for (unsigned i = 0; i < 2u; i++) {
        if (s_texture_ready[i]) {
            C3D_TexDelete(&s_frame_textures[i]);
            s_texture_ready[i] = false;
        }
        if (s_upload_bufs[i]) {
            linearFree(s_upload_bufs[i]);
            s_upload_bufs[i] = NULL;
        }
    }

    memset(s_frame_textures, 0, sizeof(s_frame_textures));
    memset(s_frame_subtextures, 0, sizeof(s_frame_subtextures));
    memset(s_frame_images, 0, sizeof(s_frame_images));
    memset(&s_spr_atlas, 0, sizeof(s_spr_atlas));
    memset(&s_fix_atlas, 0, sizeof(s_fix_atlas));
    s_fix_used = 0;
    s_spr_cmd_count = 0;
    s_fix_cmd_count = 0;
    s_back_buf = 0;
}
