/*
 * platform_3ds.c — libctru, HID, PICA200 presentation, NDSP output, and
 * Old 3DS Performance profile + separated CPU/GPU/audio/transfer telemetry.
 * Desktop platform.c and window_sdl.c remain unchanged.
 */
#include "../../neogeorecomp/src/ng_internal.h"
#include "../../neogeorecomp/src/ng_profile_3ds.h"
#include "audio_ndsp.h"
#include "video_pica.h"
#include <3ds.h>
#include <3ds/allocator/linear.h>
#include <3ds/allocator/vram.h>
#include <malloc.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MSLUG_SD_ROOT "sdmc:/3ds/MetalSlug-Old3DS"

static uint64_t s_started_ms;
static uint64_t s_previous_frame_tick;
static uint64_t s_next_frame_tick;
static uint64_t s_total_frame_ticks;
static uint64_t s_max_frame_ticks;
static uint32_t s_frame_periods;
static uint32_t s_simulated_frames;
static uint32_t s_rendered_frames;
static uint32_t s_presented_frames;
static uint32_t s_present_failures;
static uint32_t s_app_free_after_core;
static uint32_t s_heap_free_after_core;
static uint32_t s_linear_free_after_core;
static uint32_t s_vram_free_after_core;
static uint32_t s_app_free_after_frontend;
static uint32_t s_heap_free_after_frontend;
static uint32_t s_linear_free_after_frontend;
static uint32_t s_vram_free_after_frontend;
static int s_audio_ready;
static int s_platform_ready;
static aptHookCookie s_apt_cookie;
static bool s_apt_hooked;

/* Old 3DS real-hardware default profile: crisp 1:1 320x224 centered in 400x240,
 * 16-bit RGB565 double-buffered linear textures, frameskip 1, 22.05 kHz Core 1 audio. */
int ng_render_width = 320, ng_render_height = 224, ng_frame_skip = 1;
int ng_use_rgb565 = 1, ng_fix_pica_overlay = 0, ng_gpu_sprites = 1;
typedef enum {
    PROFILE_FULL_SPEED = 0,
    PROFILE_BALANCED = 1,
    PROFILE_AUDIO_QUALITY = 2
} mslug_profile_t;

static const char *const k_profile_names[3] = {
    "FULL SPEED",
    "BALANCED",
    "AUDIO QUALITY"
};

enum { FRAME_HIST_BINS = 256 };
static uint32_t s_period_hist[FRAME_HIST_BINS];

static bool s_one_to_one = true;
static bool s_crop_304 = false;
static bool s_skip_extra_vblank;
static bool s_adaptive_fs = false;
static bool s_audio_guard = false;
static bool s_zero_lag = false;
static bool s_presented_this_frame = false;
static bool s_console_ready = false;
static bool s_quiet_logs = false;
static bool s_flush_lines = false;
static mslug_profile_t s_active_profile = PROFILE_BALANCED;
static uint64_t s_frame_begin_tick;
static uint64_t s_lag_debt;
static uint32_t s_consec_skips;
static uint32_t s_adaptive_skips;
static uint32_t s_audio_guard_skips;
static uint32_t s_audio_guard_min_frames = 768u;
static uint32_t s_audio_max_q_frames = 2205u;
static uint32_t s_profile_samples;
static uint32_t s_render_profile_samples;
static uint32_t s_last_profile_frame;
static uint64_t s_audio_submit_ticks;
static uint64_t s_vblank_ticks;
static uint64_t s_hud_last_tick;
static uint32_t s_hud_last_sim;
static uint32_t s_hud_last_pres;
static uint32_t s_hud_last_rnd;
static uint32_t s_hud_last_samples;
static uint32_t s_hud_last_rsamples;
static uint64_t s_hud_last_m68k;
static uint64_t s_hud_last_z80;
static uint64_t s_hud_last_ym;
static uint64_t s_hud_last_spr;
static uint64_t s_hud_last_fix;
static uint64_t s_hud_last_swz;
static uint64_t s_hud_last_gpuwait;
static uint64_t s_hud_last_submit;
static uint64_t s_hud_last_vblank;
static uint32_t s_hud_last_worker_us;
static uint32_t s_hud_last_ym_worker_us;
static bool s_hud_enabled = true;
static bool s_audio_off;
static bool s_audio_core0;
static bool s_ym_half;
uint64_t ng_profile_ticks[NG_PROFILE_PHASES];
bool ng_profile_sample = true;
bool ng_profile_render_sample = true;
bool ng_profile_legacy_z80;
bool ng_profile_legacy_sprites;
bool ng_profile_ym2610_fast;

static uint32_t get_heap_free_bytes(uint32_t *used_out) {
    struct mallinfo mi = mallinfo();
    u32 total = envGetHeapSize();
    u32 used = (u32)mi.uordblks;
    if (used_out)
        *used_out = used;
    u32 free_in_arena = (u32)mi.fordblks;
    u32 unmapped = total > (u32)mi.arena ? (total - (u32)mi.arena) : 0u;
    return unmapped + free_in_arena;
}

static unsigned long profile_average(uint64_t ticks, uint32_t count) {
    return count ? (unsigned long)(ticks * 1000000u / ((uint64_t)SYSCLOCK_ARM11 * count)) : 0;
}

static unsigned long hist_percentile_us(unsigned pct) {
    if (!s_frame_periods)
        return 0;
    const uint64_t target = ((uint64_t)s_frame_periods * pct + 99u) / 100u;
    uint64_t acc = 0;
    for (unsigned i = 0; i < FRAME_HIST_BINS; i++) {
        acc += s_period_hist[i];
        if (acc >= target)
            return (unsigned long)i * 500ul;
    }
    return (unsigned long)(FRAME_HIST_BINS - 1u) * 500ul;
}

static void apply_runtime_profile(mslug_profile_t p) {
    s_active_profile = p;
    s_lag_debt = 0;
    s_consec_skips = 0;
    switch (p) {
    case PROFILE_FULL_SPEED:
        ng_frame_skip = 0;
        s_adaptive_fs = false;
        s_audio_guard = false;
        ng_profile_ym2610_fast = true;
        break;
    case PROFILE_AUDIO_QUALITY:
        ng_frame_skip = 1;
        s_adaptive_fs = true;
        s_audio_guard = true;
        ng_profile_ym2610_fast = false;
        break;
    case PROFILE_BALANCED:
    default:
        /* V9.1 safe default on Old 3DS hardware: Frame skip 1 (~29.6 Hz render, ~59.19 Hz sim). */
        ng_frame_skip = 1;
        s_adaptive_fs = false;
        s_audio_guard = false;
        ng_profile_ym2610_fast = true;
        break;
    }
}

static void apt_hook_cb(APT_HookType hook, void *param) {
    (void)param;
    switch (hook) {
    case APTHOOK_ONSUSPEND:
    case APTHOOK_ONSLEEP:
    case APTHOOK_ONEXIT:
        audio_ndsp_set_paused(true);
        break;
    case APTHOOK_ONRESTORE:
    case APTHOOK_ONWAKEUP:
        /* Discard suspend wall-clock delta so frame pacing and HUD counters stay accurate. */
        s_previous_frame_tick = 0;
        s_next_frame_tick = 0;
        s_lag_debt = 0;
        s_hud_last_tick = svcGetSystemTick();
        s_hud_last_sim = s_simulated_frames;
        audio_ndsp_set_paused(false);
        break;
    default:
        break;
    }
}

static void log_profile(uint64_t tick) {
    uint64_t elapsed_ms = osGetTime() - s_started_ms;
    if (!elapsed_ms)
        return;
    audio_ndsp_stats_t audio = audio_ndsp_stats();
    uint32_t heap_used = 0;
    uint32_t heap_free = get_heap_free_bytes(&heap_used);
    double swizzle_us = 0, flush_us = 0, upload_us = 0, vsync_us = 0, submit_us = 0, gpu_draw_us = 0;
    uint32_t pica_frames = 0, dma_bytes = 0;
    video_pica_get_timings(&swizzle_us, &flush_us, &upload_us, &vsync_us, &submit_us,
                           &gpu_draw_us, &pica_frames, &dma_bytes);

    unsigned long m68k_us = profile_average(ng_profile_ticks[NG_PROFILE_M68K], s_profile_samples);
    unsigned long z80_us = profile_average(ng_profile_ticks[NG_PROFILE_Z80], s_profile_samples);
    unsigned long ym_us = profile_average(ng_profile_ticks[NG_PROFILE_YM2610], s_profile_samples);
    unsigned long spr_us = profile_average(ng_profile_ticks[NG_PROFILE_SPRITES], s_render_profile_samples);
    unsigned long fix_us = profile_average(ng_profile_ticks[NG_PROFILE_FIX], s_render_profile_samples);
    unsigned long sub_aud_us = profile_average(s_audio_submit_ticks, s_simulated_frames);
    unsigned long extra_vbl_us = profile_average(s_vblank_ticks, s_simulated_frames);

    fprintf(stderr,
            "[profile] guest_ms=%llu guest_tick=%llu sim=%lu render=%lu failures=%lu "
            "period_avg_us=%lu period_p50_us=%lu period_p95_us=%lu period_p99_us=%lu period_max_us=%lu "
            "sim_samples=%lu render_samples=%lu "
            "m68k_us=%lu z80_us=%lu ym2610_pcm_us=%lu ym2610_c1_us=%lu ym_c1_max_us=%lu "
            "sprites_us=%lu fix_us=%lu "
            "submit_audio_us=%lu ndsp_worker_core=%d ndsp_worker_us=%lu extra_vblank_us=%lu "
            "heap_used=%lu heap_free=%lu linear_free=%lu vram_free=%lu "
            "audio_buffers=%llu drops=%llu underruns=%llu boot_underruns=%llu "
            "runtime_underruns=%llu recovery_events=%llu dsp_dropped=%lu "
            "dsp_late=%lu dsp_fifo_empty=%lu "
            "pcm_sent=%llu pcm_dropped=%llu queued_pcm=%lu max_queued_pcm=%lu max_queue_us=%lu\n",
            (unsigned long long)elapsed_ms, (unsigned long long)tick,
            (unsigned long)s_simulated_frames, (unsigned long)s_presented_frames,
            (unsigned long)s_present_failures, profile_average(s_total_frame_ticks, s_frame_periods),
            hist_percentile_us(50u), hist_percentile_us(95u), hist_percentile_us(99u),
            profile_average(s_max_frame_ticks, 1),
            (unsigned long)s_profile_samples, (unsigned long)s_render_profile_samples,
            m68k_us, z80_us, ym_us,
            (unsigned long)(s_simulated_frames ? audio.ym_worker_cpu_us / s_simulated_frames : 0u),
            (unsigned long)audio.ym_worker_cpu_max_us,
            spr_us, fix_us, sub_aud_us,
            audio.worker_core, (unsigned long)(s_simulated_frames ? audio.worker_cpu_us / s_simulated_frames : 0u),
            extra_vbl_us,
            (unsigned long)heap_used, (unsigned long)heap_free,
            (unsigned long)linearSpaceFree(), (unsigned long)vramSpaceFree(),
            (unsigned long long)audio.buffers_sent, (unsigned long long)audio.buffers_discarded,
            (unsigned long long)audio.underruns, (unsigned long long)audio.boot_underruns,
            (unsigned long long)audio.runtime_underruns, (unsigned long long)audio.recovery_events,
            (unsigned long)audio.dsp_dropped_frames,
            (unsigned long)audio.dsp_late_frames, (unsigned long)audio.dsp_fifo_empty,
            (unsigned long long)audio.frames_sent, (unsigned long long)audio.frames_discarded,
            (unsigned long)audio.current_queued_frames, (unsigned long)audio.max_queued_frames,
            audio.output_rate ? (unsigned long)((uint64_t)audio.max_queued_frames * 1000000u / audio.output_rate) : 0ul);

    fprintf(stderr,
            "[breakdown] cpu_sim_us=%lu cpu_render_us=%lu audio_total_us=%lu "
            "mem_xfer_us=%.1f gpu_draw_us=%.1f gpu_vsync_us=%.1f gpu_submit_us=%.1f\n",
            m68k_us + z80_us, spr_us + fix_us, ym_us + sub_aud_us,
            swizzle_us + flush_us + upload_us, gpu_draw_us, vsync_us, submit_us);
    video_pica_log_profile();
    fflush(stderr);
}

static void update_bottom_console_hud(uint64_t now_tick) {
    const uint32_t d_sim = s_simulated_frames - s_hud_last_sim;
    if (d_sim == 0)
        return;
    const uint64_t dt_ticks = now_tick - s_hud_last_tick;
    if (dt_ticks == 0)
        return;

    const double dt_s = (double)dt_ticks / (double)SYSCLOCK_ARM11;
    const double sim_fps = (double)d_sim / dt_s;
    const uint32_t d_pres = s_presented_frames - s_hud_last_pres;
    const uint32_t d_rnd = s_rendered_frames - s_hud_last_rnd;
    const double vid_fps = (double)d_pres / dt_s;
    const double frame_ms = (dt_s * 1000.0) / (double)d_sim;

    const uint32_t d_samples = s_profile_samples - s_hud_last_samples;
    const uint32_t d_rsamples = s_render_profile_samples - s_hud_last_rsamples;

    const double tick_to_ms = 1000.0 / (double)SYSCLOCK_ARM11;
    const double m68k_ms = d_samples ? (double)(ng_profile_ticks[NG_PROFILE_M68K] - s_hud_last_m68k) * tick_to_ms / d_samples : 0.0;
    const double z80_ms = d_samples ? (double)(ng_profile_ticks[NG_PROFILE_Z80] - s_hud_last_z80) * tick_to_ms / d_samples : 0.0;
    const double ym_ms = d_samples ? (double)(ng_profile_ticks[NG_PROFILE_YM2610] - s_hud_last_ym) * tick_to_ms / d_samples : 0.0;

    const double spr_rnd_ms = d_rsamples ? (double)(ng_profile_ticks[NG_PROFILE_SPRITES] - s_hud_last_spr) * tick_to_ms / d_rsamples : 0.0;
    const double fix_rnd_ms = d_rsamples ? (double)(ng_profile_ticks[NG_PROFILE_FIX] - s_hud_last_fix) * tick_to_ms / d_rsamples : 0.0;
    const double rnd_per_sim_ms = (spr_rnd_ms + fix_rnd_ms) * ((double)d_rnd / (double)d_sim);
    const double cpu_ms = m68k_ms + z80_ms + rnd_per_sim_ms;

    uint64_t swz_ticks = 0, gpuwait_ticks = 0, submit_ticks = 0;
    video_pica_get_cumulative_ticks(&swz_ticks, &gpuwait_ticks, &submit_ticks);
    const double swz_ms = (double)(swz_ticks - s_hud_last_swz) * tick_to_ms / (double)d_sim;
    const double sub_ms = (double)(submit_ticks - s_hud_last_submit) * tick_to_ms / (double)d_sim;
    const double gpu_wait_ms = (double)((gpuwait_ticks - s_hud_last_gpuwait) + (s_vblank_ticks - s_hud_last_vblank)) * tick_to_ms / (double)d_sim;

    audio_ndsp_stats_t audio = audio_ndsp_stats();
    const double ndsp_ms = (double)(audio.worker_cpu_us - s_hud_last_worker_us) / (1000.0 * (double)d_sim);
    const double ym_c1_ms = (double)(audio.ym_worker_cpu_us - s_hud_last_ym_worker_us) / (1000.0 * (double)d_sim);
    const bool offload = ng_audio_offload_active();
    const char *audio_tag = !s_audio_ready ? "OFF" : (offload ? "OF1" : "C0 ");

    const char *scale_tag = s_crop_304 ? "304" : (s_one_to_one ? "1:1" : "Str");
    const unsigned view_w = (s_crop_304 && ng_render_width == 320) ? 304u : (unsigned)ng_render_width;
    const uint32_t heap_free = get_heap_free_bytes(NULL);
    const uint32_t lin_free_k = linearSpaceFree() >> 10;

    const char *prof_short = s_active_profile == PROFILE_FULL_SPEED ? "FULL SPD"
                         : (s_active_profile == PROFILE_AUDIO_QUALITY ? "AUD QUAL" : "BALANCED");
    printf("\x1b[14;1H"
           "-- Old3DS %-8s %ux%d %-3s FS:%c --\x1b[K\n"
           "Sim:%5.1f FPS Vid:%5.1f FPS %5.1fms\x1b[K\n"
           "CPU: %5.2fms (68k:%4.1f Z80:%4.1f R:%4.1f)\x1b[K\n"
           "Aud(%-3s C%c) YM:%4.1f ND:%4.2f U:%llu Q:%lu\x1b[K\n"
           "GPU(%s) W:%4.1f S:%4.2f Fl:%4.2f Skp:%lu\x1b[K\n"
           "%5luHz ch:%lu Lin:%4luK Heap:%4.1fM\x1b[K\n"
           "[FULL SPD][BALANCED][AUD QUAL][HUD OFF]\x1b[K\n",
           prof_short, view_w, ng_render_height, scale_tag,
           s_adaptive_fs ? 'A' : (char)('0' + ng_frame_skip),
           sim_fps, vid_fps, frame_ms,
           cpu_ms,
           m68k_ms, z80_ms, rnd_per_sim_ms,
           audio_tag,
           audio.worker_core >= 0 ? (char)('0' + audio.worker_core) : '-',
           offload ? ym_c1_ms : ym_ms, ndsp_ms,
           (unsigned long long)audio.underruns, (unsigned long)audio.current_queued_frames,
           ng_gpu_sprites ? "HW" : "SW",
           gpu_wait_ms, sub_ms, swz_ms, (unsigned long)s_adaptive_skips,
           (unsigned long)audio.output_rate, (unsigned long)audio.output_channels,
           (unsigned long)lin_free_k, (double)heap_free / (1024.0 * 1024.0));

    u16 bw = 0, bh = 0;
    u8 *bot = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &bw, &bh);
    if (bot && bw && bh)
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)bot, (u32)bw * bh * 2u);

    s_hud_last_tick = now_tick;
    s_hud_last_sim = s_simulated_frames;
    s_hud_last_pres = s_presented_frames;
    s_hud_last_rnd = s_rendered_frames;
    s_hud_last_samples = s_profile_samples;
    s_hud_last_rsamples = s_render_profile_samples;
    s_hud_last_m68k = ng_profile_ticks[NG_PROFILE_M68K];
    s_hud_last_z80 = ng_profile_ticks[NG_PROFILE_Z80];
    s_hud_last_ym = ng_profile_ticks[NG_PROFILE_YM2610];
    s_hud_last_spr = ng_profile_ticks[NG_PROFILE_SPRITES];
    s_hud_last_fix = ng_profile_ticks[NG_PROFILE_FIX];
    s_hud_last_swz = swz_ticks;
    s_hud_last_gpuwait = gpuwait_ticks;
    s_hud_last_submit = submit_ticks;
    s_hud_last_vblank = s_vblank_ticks;
    s_hud_last_worker_us = audio.worker_cpu_us;
    s_hud_last_ym_worker_us = audio.ym_worker_cpu_us;
}

void *platform_crom_alloc(size_t size) {
    if (size == 0) {
        fprintf(stderr, "[memory] rejected zero-byte C-ROM allocation\n");
        fflush(stderr);
        return NULL;
    }

    /* C-ROM is accessed exclusively by the CPU tile decoder; place it on the
     * regular application heap so 64 MiB CIA linear RAM remains ample. */
    void *memory = malloc(size);
    if (!memory) {
        fprintf(stderr,
                "[memory] malloc failed for C-ROM (%lu bytes; heap_free=%lu linear_free=%lu)\n",
                (unsigned long)size,
                (unsigned long)get_heap_free_bytes(NULL),
                (unsigned long)linearSpaceFree());
        fflush(stderr);
    }
    return memory;
}

void platform_crom_free(void *memory) {
    if (memory)
        free(memory);
}

bool platform_range_writable(const void *memory, size_t size) {
    if (!memory || size == 0)
        return false;

    const uintptr_t address = (uintptr_t)memory;
#if UINTPTR_MAX > UINT32_MAX
    if ((uint64_t)address > UINT32_MAX)
        return false;
#endif
    if ((uint64_t)size > (uint64_t)UINT32_MAX + 1u - (uint64_t)address)
        return false;

    const uint64_t range_end = (uint64_t)address + (uint64_t)size;
    if (range_end <= (uint64_t)address || range_end > (uint64_t)UINT32_MAX + 1u)
        return false;

    MemInfo info = {0};
    PageInfo page = {0};
    if (R_FAILED(svcQueryMemory(&info, &page, (u32)address)))
        return false;

    if (info.size == 0 || info.state == MEMSTATE_FREE ||
        info.state == MEMSTATE_RESERVED || info.state == MEMSTATE_IO ||
        (info.perm & MEMPERM_WRITE) == 0)
        return false;

    const uint64_t region_start = info.base_addr;
    const uint64_t region_end = region_start + info.size;
    return (uint64_t)address >= region_start && range_end <= region_end;
}

void platform_mem_checkpoint(const char *stage) {
    uint32_t heap_used = 0;
    uint32_t heap_free = get_heap_free_bytes(&heap_used);
    fprintf(stderr,
            "[memory] %s app_free=%lu heap_size=%lu heap_used=%lu heap_free=%lu "
            "linear_heap_size=%lu linear_free=%lu vram_free=%lu bytes\n",
            stage ? stage : "(unknown)",
            (unsigned long)osGetMemRegionFree(MEMREGION_APPLICATION),
            (unsigned long)envGetHeapSize(),
            (unsigned long)heap_used,
            (unsigned long)heap_free,
            (unsigned long)envGetLinearHeapSize(),
            (unsigned long)linearSpaceFree(),
            (unsigned long)vramSpaceFree());
    fflush(stderr);
}

void platform_early_init(void) {
    /* V9 default profile: BALANCED (320x224 1:1 Pixel Perfect, Adaptive FS, GPU Sprites, 22050Hz stereo). */
    ng_render_width = 320;
    ng_render_height = 224;
    ng_use_rgb565 = 1;
    ng_fix_pica_overlay = 0;
    s_one_to_one = true;
    s_crop_304 = false;

    mslug_profile_t base_profile = PROFILE_BALANCED;
    if (access(MSLUG_SD_ROOT "/profile-full-speed.flag", F_OK) == 0)
        base_profile = PROFILE_FULL_SPEED;
    if (access(MSLUG_SD_ROOT "/profile-balanced.flag", F_OK) == 0)
        base_profile = PROFILE_BALANCED;
    if (access(MSLUG_SD_ROOT "/profile-audio-quality.flag", F_OK) == 0)
        base_profile = PROFILE_AUDIO_QUALITY;
    apply_runtime_profile(base_profile);

    if (access(MSLUG_SD_ROOT "/video-256.flag", F_OK) == 0) {
        ng_render_width = 256;
        ng_render_height = 180;
        s_one_to_one = false;
    }
    if (access(MSLUG_SD_ROOT "/video-160.flag", F_OK) == 0) {
        ng_render_width = 160;
        ng_render_height = 112;
        s_one_to_one = false;
    }
    if (access(MSLUG_SD_ROOT "/video-320.flag", F_OK) == 0) {
        ng_render_width = 320;
        ng_render_height = 224;
        s_one_to_one = true;
        s_crop_304 = false;
    }
    if (access(MSLUG_SD_ROOT "/video-304.flag", F_OK) == 0) {
        ng_render_width = 320;
        ng_render_height = 224;
        s_one_to_one = true;
        s_crop_304 = true;
    }
    if (access(MSLUG_SD_ROOT "/video-1to1.flag", F_OK) == 0)
        s_one_to_one = true;
    if (access(MSLUG_SD_ROOT "/video-stretch.flag", F_OK) == 0)
        s_one_to_one = false;

    if (access(MSLUG_SD_ROOT "/frameskip-1.flag", F_OK) == 0) { ng_frame_skip = 1; s_adaptive_fs = false; }
    if (access(MSLUG_SD_ROOT "/frameskip-0.flag", F_OK) == 0) { ng_frame_skip = 0; s_adaptive_fs = false; }
    if (access(MSLUG_SD_ROOT "/frameskip-2.flag", F_OK) == 0) { ng_frame_skip = 2; s_adaptive_fs = false; }
    if (access(MSLUG_SD_ROOT "/frameskip-adaptive.flag", F_OK) == 0) { ng_frame_skip = 0; s_adaptive_fs = true; }

    if (access(MSLUG_SD_ROOT "/video-rgba8.flag", F_OK) == 0 ||
        access(MSLUG_SD_ROOT "/video-v3.flag", F_OK) == 0 ||
        access(MSLUG_SD_ROOT "/video-fast-swizzle.flag", F_OK) == 0 ||
        access(MSLUG_SD_ROOT "/video-linear.flag", F_OK) == 0) {
        ng_use_rgb565 = 0;
        ng_fix_pica_overlay = 0;
    }
    if (access(MSLUG_SD_ROOT "/fix-cpu.flag", F_OK) == 0)
        ng_fix_pica_overlay = 0;

    bool linear_filter = access(MSLUG_SD_ROOT "/video-filter-linear.flag", F_OK) == 0;
    ng_gpu_sprites = (access(MSLUG_SD_ROOT "/sw-sprites.flag", F_OK) != 0 && ng_use_rgb565) ? 1 : 0;
    video_bezel_mode_t bezel_mode = VIDEO_BEZEL_DEFAULT;
    if (access(MSLUG_SD_ROOT "/bezel-alt.flag", F_OK) == 0)
        bezel_mode = VIDEO_BEZEL_ALT;
    if (access(MSLUG_SD_ROOT "/bezel-off.flag", F_OK) == 0)
        bezel_mode = VIDEO_BEZEL_OFF;

    video_pica_set_resolution((unsigned)ng_render_width, (unsigned)ng_render_height);
    video_pica_set_pixel_format(ng_use_rgb565 != 0);
    video_pica_set_linear_filter(linear_filter);
    video_pica_set_fix_overlay(ng_fix_pica_overlay != 0);
    video_pica_set_one_to_one(s_one_to_one);
    video_pica_set_crop_304(s_crop_304);
    video_pica_set_gpu_sprites(ng_gpu_sprites != 0);
    video_pica_set_bezel_mode(bezel_mode);

    ng_profile_legacy_z80 = access(MSLUG_SD_ROOT "/z80-v3.flag", F_OK) == 0;
    ng_profile_legacy_sprites = access(MSLUG_SD_ROOT "/sprites-v3.flag", F_OK) == 0;
    if (access(MSLUG_SD_ROOT "/audio-exact.flag", F_OK) == 0)
        ng_profile_ym2610_fast = false;
    if (access(MSLUG_SD_ROOT "/audio-fast.flag", F_OK) == 0)
        ng_profile_ym2610_fast = true;
    {
        extern bool ng_z80_interp_mode;
        ng_z80_interp_mode = access(MSLUG_SD_ROOT "/z80-interp.flag", F_OK) == 0;
    }
    s_audio_off = access(MSLUG_SD_ROOT "/audio-off.flag", F_OK) == 0;
    s_audio_core0 = access(MSLUG_SD_ROOT "/audio-core0.flag", F_OK) == 0;
    s_ym_half = access(MSLUG_SD_ROOT "/ym-half.flag", F_OK) == 0;
    s_zero_lag = access(MSLUG_SD_ROOT "/zero-lag-present.flag", F_OK) == 0;
    if (access(MSLUG_SD_ROOT "/v8-sync.flag", F_OK) == 0)
        s_zero_lag = false;
    ng_audio_set_half_rate(s_ym_half);
    ng_audio_set_offload_kick_cb(audio_ndsp_kick, audio_ndsp_yield);

    fprintf(stderr,
            "[settings] profile=%s resolution=%dx%d crop304=%d one_to_one=%d "
            "frameskip=%d adaptive_fs=%d audio_guard=%d zero_lag=%d fmt=%s fix_pica=%d filter=%s gpu_sprites=%d bezel=%d\n",
            k_profile_names[s_active_profile], ng_render_width, ng_render_height,
            s_crop_304 ? 1 : 0, s_one_to_one ? 1 : 0, ng_frame_skip,
            s_adaptive_fs ? 1 : 0, s_audio_guard ? 1 : 0, s_zero_lag ? 1 : 0,
            ng_use_rgb565 ? "RGB565" : "RGBA8",
            ng_fix_pica_overlay, linear_filter ? "linear" : "nearest", ng_gpu_sprites,
            (int)bezel_mode);
    {
        extern bool ng_z80_interp_mode;
        fprintf(stderr,
                "[profile] z80_recomp=%d z80_modulo=%d sprite_controls_uncached=%d ym2610_fast_ssg=%d "
                "audio_off=%d audio_core0=%d ym_half=%d gpu_sprites=%d\n",
                !ng_z80_interp_mode, ng_profile_legacy_z80, ng_profile_legacy_sprites,
                ng_profile_ym2610_fast, s_audio_off ? 1 : 0, s_audio_core0 ? 1 : 0,
                s_ym_half ? 1 : 0, ng_gpu_sprites);
    }
    platform_mem_checkpoint("early_init");
}

static bool s_audio_runtime_marked;

int platform_init(const char *title, int scale, int headless, const char *record_path) {
    (void)title;
    (void)scale;
    (void)headless;
    if (record_path) {
        fprintf(stderr, "recording is unavailable on 3DS\n");
        return -1;
    }

    s_app_free_after_core = osGetMemRegionFree(MEMREGION_APPLICATION);
    s_heap_free_after_core = get_heap_free_bytes(NULL);
    s_linear_free_after_core = linearSpaceFree();
    s_vram_free_after_core = vramSpaceFree();
    fprintf(stderr,
            "3DS memory after core: app_free=%lu heap_free=%lu linear_free=%lu vram_free=%lu bytes\n",
            (unsigned long)s_app_free_after_core,
            (unsigned long)s_heap_free_after_core,
            (unsigned long)s_linear_free_after_core,
            (unsigned long)s_vram_free_after_core);

    extern void mslug_diag(const char *stage);
    mslug_diag("GPU: iniciando");
    if (!video_pica_init()) {
        fprintf(stderr, "PICA200 initialization failed\n");
        return -1;
    }
    ng_gpu_sprites = video_pica_gpu_sprites_active() ? 1 : 0;
    fprintf(stderr, "[video] active_gpu_sprites=%d c3d_exp=%d\n",
            ng_gpu_sprites, video_pica_is_c3d_exp() ? 1 : 0);
    mslug_diag("8. GPU inicializada");
    mslug_diag("Audio: iniciando");
    s_audio_ready = audio_ndsp_init();
    if (!s_audio_ready)
        fprintf(stderr, "warning: NDSP initialization failed; continuing without sound\n");
    {
        const bool offload_ym = !s_audio_off && s_audio_ready && !s_audio_core0;
        const bool synth_disabled = s_audio_off || !s_audio_ready;
        const bool v8_audio_sync = audio_ndsp_v8_mode();
        ng_audio_set_v8_sync(v8_audio_sync);
        ng_audio_set_mode(offload_ym, synth_disabled);
        fprintf(stderr, "[audio] mode=%s half_rate=%d offload=%d synth=%d v8_sync=%d\n",
                synth_disabled ? "disabled" : (offload_ym ? "core1-offload" : "core0"),
                s_ym_half ? 1 : 0, offload_ym ? 1 : 0, synth_disabled ? 0 : 1,
                v8_audio_sync ? 1 : 0);
    }
    mslug_diag(s_audio_ready ? "9. Audio inicializado" : "9. Audio indisponivel ou desativado");

    aptHook(&s_apt_cookie, apt_hook_cb, NULL);
    s_apt_hooked = true;

    s_console_ready = access(MSLUG_SD_ROOT "/hud-off.flag", F_OK) != 0;
    s_hud_enabled = s_console_ready;
    s_quiet_logs = access(MSLUG_SD_ROOT "/quiet-logs.flag", F_OK) == 0;
#ifdef MSLUG_DIAGNOSTIC_BUILD
    s_flush_lines = true;
#else
    s_flush_lines = access(MSLUG_SD_ROOT "/flush-lines.flag", F_OK) == 0;
#endif
    s_skip_extra_vblank = access(MSLUG_SD_ROOT "/extra-vblank.flag", F_OK) != 0;
    fprintf(stderr, "[profile] extra_vblank=%d hud=%d quiet_logs=%d core_sampling=1/16 render_sampling=1/8\n",
            !s_skip_extra_vblank, s_hud_enabled ? 1 : 0, s_quiet_logs ? 1 : 0);
    if (s_audio_ready) {
        const uint32_t rate = audio_ndsp_stats().output_rate;
        s_audio_guard_min_frames = rate ? (rate / 30u) : 768u;
        s_audio_max_q_frames = rate ? (rate / 10u) : 2205u;
    }
    s_started_ms = osGetTime();
    s_hud_last_tick = svcGetSystemTick();
    s_audio_runtime_marked = false;
    s_frame_begin_tick = 0;
    s_lag_debt = 0;
    s_consec_skips = 0;
    s_adaptive_skips = 0;
    s_audio_guard_skips = 0;
    s_previous_frame_tick = 0;
    s_next_frame_tick = 0;
    memset(s_period_hist, 0, sizeof(s_period_hist));
    s_app_free_after_frontend = osGetMemRegionFree(MEMREGION_APPLICATION);
    s_heap_free_after_frontend = get_heap_free_bytes(NULL);
    s_linear_free_after_frontend = linearSpaceFree();
    s_vram_free_after_frontend = vramSpaceFree();
    fprintf(stderr,
            "3DS memory after frontend: app_free=%lu heap_free=%lu linear_free=%lu vram_free=%lu bytes\n",
            (unsigned long)s_app_free_after_frontend,
            (unsigned long)s_heap_free_after_frontend,
            (unsigned long)s_linear_free_after_frontend,
            (unsigned long)s_vram_free_after_frontend);
    fflush(stderr);
    if (!s_flush_lines)
        setvbuf(stderr, NULL, _IOFBF, 4096);
    s_platform_ready = 1;
    return 0;
}

static void read_hid(ng_input_t *in) {
    hidScanInput();
    const u32 keys = hidKeysHeld();
    if (keys & KEY_DUP) in->p1 |= NG_UP;
    if (keys & KEY_DDOWN) in->p1 |= NG_DOWN;
    if (keys & KEY_DLEFT) in->p1 |= NG_LEFT;
    if (keys & KEY_DRIGHT) in->p1 |= NG_RIGHT;
    if (keys & KEY_A) in->p1 |= NG_A;
    if (keys & KEY_B) in->p1 |= NG_B;
    if (keys & KEY_X) in->p1 |= NG_C;
    if (keys & KEY_Y) in->p1 |= NG_D;
    in->start1 = (keys & KEY_START) != 0;
    in->select1 = (keys & KEY_SELECT) != 0;
    in->coin1 = (keys & KEY_L) != 0;
    in->coin2 = (keys & KEY_R) != 0;

    circlePosition circle = {0};
    hidCircleRead(&circle);
    if (circle.dy > 40) in->p1 |= NG_UP;
    if (circle.dy < -40) in->p1 |= NG_DOWN;
    if (circle.dx < -40) in->p1 |= NG_LEFT;
    if (circle.dx > 40) in->p1 |= NG_RIGHT;

    if (s_console_ready && (hidKeysDown() & KEY_TOUCH)) {
        touchPosition tp = {0};
        hidTouchRead(&tp);
        if (!s_hud_enabled) {
            s_hud_enabled = true;
            s_hud_last_sim = 0;
        } else if (tp.px >= 240u) {
            s_hud_enabled = false;
            printf("\x1b[14;1H\x1b[J");
            u16 bw = 0, bh = 0;
            u8 *bot = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &bw, &bh);
            if (bot && bw && bh)
                svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)bot, (u32)bw * bh * 2u);
        } else {
            mslug_profile_t next_p = tp.px < 80u ? PROFILE_FULL_SPEED
                                 : (tp.px < 160u ? PROFILE_BALANCED : PROFILE_AUDIO_QUALITY);
            apply_runtime_profile(next_p);
            s_hud_last_sim = 0;
            fprintf(stderr, "[profile-switch] profile=%s\n", k_profile_names[next_p]);
        }
    }
}

bool platform_3ds_should_draw(long frame) {
    if (frame == 0) {
        s_consec_skips = 0;
        return true;
    }
    if (s_audio_guard && s_audio_ready && frame >= 60 && s_consec_skips < 2u) {
        const uint32_t q = audio_ndsp_queued_frames();
        if (q > 0 && q < s_audio_guard_min_frames) {
            s_consec_skips++;
            s_adaptive_skips++;
            s_audio_guard_skips++;
            return false;
        }
    }
    if (!s_adaptive_fs)
        return (frame % (ng_frame_skip + 1)) == 0;

    const uint64_t frame_period = (uint64_t)SYSCLOCK_ARM11 * NG_CLOCKS_PER_FRAME / 12000000u;
    if (s_lag_debt >= (frame_period * 3u) / 4u && s_consec_skips < 2u) {
        s_consec_skips++;
        s_adaptive_skips++;
        return false;
    }
    s_consec_skips = 0;
    return true;
}

bool platform_3ds_begin_frame(ng_input_t *in) {
    static unsigned calls;
    const bool trace = calls++ < 4;
    if (trace) { fprintf(stderr, "[boot-frame] call=%u apt begin\n", calls); fflush(stderr); }
    if (!aptMainLoop())
        return false;

    s_presented_this_frame = false;
    const uint64_t frame_tick = svcGetSystemTick();
    s_frame_begin_tick = frame_tick;
    if (s_previous_frame_tick) {
        uint64_t period = frame_tick - s_previous_frame_tick;
        s_total_frame_ticks += period;
        s_frame_periods++;
        if (period > s_max_frame_ticks)
            s_max_frame_ticks = period;
        uint32_t bin = (uint32_t)((period * 2000ull) / SYSCLOCK_ARM11);
        if (bin >= FRAME_HIST_BINS)
            bin = FRAME_HIST_BINS - 1u;
        s_period_hist[bin]++;
    }
    s_previous_frame_tick = frame_tick;

    if (trace) { fprintf(stderr, "[boot-frame] call=%u hid begin\n", calls); fflush(stderr); }
    if (in)
        read_hid(in);
    if (trace) { fprintf(stderr, "[boot-frame] call=%u hid done\n", calls); fflush(stderr); }
    return true;
}

bool platform_3ds_zero_lag_enabled(void) {
    return s_zero_lag;
}

bool platform_3ds_present_frame(const void *fb) {
    static unsigned calls;
    const bool trace = calls++ < 4;
    if (!fb) {
        s_presented_this_frame = false;
        return false;
    }
    if (trace) { fprintf(stderr, "[boot-frame] start=%u present begin fb=%p\n", calls, fb); fflush(stderr); }
    bool presented = video_pica_present(fb);
    if (trace) { fprintf(stderr, "[boot-frame] start=%u present done=%d\n", calls, presented); fflush(stderr); }
    if (presented)
        s_presented_frames++;
    else
        s_present_failures++;
    s_presented_this_frame = presented;
    if (!s_skip_extra_vblank && presented) {
        uint64_t wait_start = svcGetSystemTick();
        gspWaitForVBlank();
        s_vblank_ticks += svcGetSystemTick() - wait_start;
    }
    return presented;
}

bool platform_3ds_end_frame(const void *fb, bool draw) {
    static unsigned calls;
    const bool trace = calls++ < 4;
    if (!s_audio_runtime_marked && s_simulated_frames >= 30u) {
        audio_ndsp_mark_runtime();
        s_audio_runtime_marked = true;
    }

    if (draw && fb) {
        if (trace) { fprintf(stderr, "[boot-frame] end=%u present begin draw=1 fb=%p\n", calls, fb); fflush(stderr); }
        bool presented = video_pica_present(fb);
        if (trace) { fprintf(stderr, "[boot-frame] end=%u present done=%d\n", calls, presented); fflush(stderr); }
        if (presented)
            s_presented_frames++;
        else
            s_present_failures++;
        s_presented_this_frame = presented;
        if (!s_skip_extra_vblank && presented) {
            uint64_t wait_start = svcGetSystemTick();
            gspWaitForVBlank();
            s_vblank_ticks += svcGetSystemTick() - wait_start;
        }
    } else if (trace) {
        fprintf(stderr, "[boot-frame] end=%u present begin draw=%d fb=%p\n", calls, draw ? 1 : 0, fb);
        fflush(stderr);
    }

    const bool did_present = s_presented_this_frame;
    uint64_t now = svcGetSystemTick();
    const uint64_t frame_period = (uint64_t)SYSCLOCK_ARM11 * NG_CLOCKS_PER_FRAME / 12000000u;
    if (s_adaptive_fs && s_frame_begin_tick) {
        const uint64_t elapsed = now - s_frame_begin_tick;
        if (elapsed > frame_period) {
            uint64_t overtime = elapsed - frame_period;
            if (overtime > frame_period)
                overtime = frame_period;
            s_lag_debt += overtime;
            if (s_lag_debt > frame_period * 2u)
                s_lag_debt = frame_period * 2u;
        } else {
            const uint64_t credit = frame_period - elapsed;
            s_lag_debt = (s_lag_debt > credit) ? (s_lag_debt - credit) : 0;
        }
    }

    if (s_next_frame_tick && now < s_next_frame_tick) {
        if (!did_present) {
            if (!s_adaptive_fs || s_lag_debt == 0) {
                uint64_t delay = s_next_frame_tick - now;
                svcSleepThread((s64)(delay * 1000000000ull / SYSCLOCK_ARM11));
                now = svcGetSystemTick();
            }
        } else if ((s_next_frame_tick - now >= frame_period) ||
                   (s_audio_ready && audio_ndsp_queued_frames() > s_audio_max_q_frames)) {
            video_pica_wait_extra_vblank();
            now = svcGetSystemTick();
        }
    } else if (did_present && s_audio_ready && audio_ndsp_queued_frames() > s_audio_max_q_frames) {
        video_pica_wait_extra_vblank();
        now = svcGetSystemTick();
    }
    if (!s_next_frame_tick || now > s_next_frame_tick + frame_period)
        s_next_frame_tick = now;
    s_next_frame_tick += frame_period;
    if (s_next_frame_tick > now + frame_period * 2u)
        s_next_frame_tick = now + frame_period;

    if (!s_quiet_logs && s_simulated_frames != s_last_profile_frame && (s_simulated_frames % 240u) == 0u) {
        log_profile(now);
        s_last_profile_frame = s_simulated_frames;
    }
    if (s_hud_enabled && s_simulated_frames >= s_hud_last_sim + 60u)
        update_bottom_console_hud(now);
    if (trace) { fprintf(stderr, "[boot-frame] end=%u return\n", calls); fflush(stderr); }
    return aptMainLoop();
}

bool platform_frame(const uint32_t *fb, ng_input_t *in) {
    if (!platform_3ds_begin_frame(in))
        return false;
    return platform_3ds_end_frame(fb, fb != NULL);
}

void ng_profile_frame_complete(void) {
    s_simulated_frames++;
    if (ng_profile_sample)
        s_profile_samples++;
    ng_profile_sample = (s_simulated_frames & 15u) == 0u;
}

void ng_profile_render_complete(void) {
    s_rendered_frames++;
    if (ng_profile_render_sample)
        s_render_profile_samples++;
    ng_profile_render_sample = (s_rendered_frames & 7u) == 0u;
}

void platform_audio(const int16_t *samples, size_t frames) {
    if (s_audio_ready) {
        uint64_t start = svcGetSystemTick();
        if (ng_audio_offload_active())
            audio_ndsp_kick();
        else
            audio_ndsp_submit(samples, frames);
        s_audio_submit_ticks += svcGetSystemTick() - start;
    }
}

int platform_wav(const char *path) {
    fprintf(stderr, "WAV output is unavailable on 3DS: %s\n", path ? path : "(null)");
    return -1;
}

void platform_mute(void) {
    audio_ndsp_set_muted(true);
}

int write_png(const char *path, const uint32_t *argb, int width, int height) {
    (void)argb;
    (void)width;
    (void)height;
    fprintf(stderr, "PNG output is unavailable on 3DS: %s\n", path ? path : "(null)");
    return -1;
}

void platform_shutdown(void) {
    if (!s_platform_ready)
        return;

    log_profile(svcGetSystemTick());
    uint64_t elapsed_ms = osGetTime() - s_started_ms;
    audio_ndsp_stats_t audio = audio_ndsp_stats();
    uint64_t sim_fps_x100 = elapsed_ms
        ? ((uint64_t)s_simulated_frames * 100000u) / elapsed_ms
        : 0;
    uint64_t render_fps_x100 = elapsed_ms
        ? ((uint64_t)s_presented_frames * 100000u) / elapsed_ms
        : 0;
    uint32_t app_free_before_cleanup = osGetMemRegionFree(MEMREGION_APPLICATION);
    uint32_t heap_free_before_cleanup = get_heap_free_bytes(NULL);
    uint32_t linear_free_before_cleanup = linearSpaceFree();
    uint32_t vram_free_before_cleanup = vramSpaceFree();
    uint64_t avg_frame_us = s_frame_periods
        ? (s_total_frame_ticks * 1000000u) / ((uint64_t)SYSCLOCK_ARM11 * s_frame_periods)
        : 0;
    uint64_t max_frame_us = (s_max_frame_ticks * 1000000u) / SYSCLOCK_ARM11;
    fprintf(stderr,
            "3DS metrics: profile=%s simulated_frames=%lu presented=%lu adaptive_skips=%lu audio_guard_skips=%lu elapsed_ms=%llu "
            "sim_fps=%llu.%02llu render_fps=%llu.%02llu avg_frame_us=%llu p50_frame_us=%lu p95_frame_us=%lu p99_frame_us=%lu max_frame_us=%llu "
            "present_failures=%lu "
            "app_free_after_core=%lu heap_free_after_core=%lu linear_free_after_core=%lu vram_free_after_core=%lu "
            "app_free_after_frontend=%lu heap_free_after_frontend=%lu linear_free_after_frontend=%lu vram_free_after_frontend=%lu "
            "app_free_before_cleanup=%lu heap_free_before_cleanup=%lu linear_free_before_cleanup=%lu vram_free_before_cleanup=%lu "
            "audio_buffers=%llu audio_dropped=%llu audio_underruns=%llu "
            "boot_underruns=%llu runtime_underruns=%llu recovery_events=%llu "
            "ym_c1_max_us=%lu dsp_dropped_frames=%lu dsp_late=%lu dsp_fifo_empty=%lu "
            "pcm_sent=%llu pcm_dropped=%llu output_rate=%lu output_channels=%lu\n",
            k_profile_names[s_active_profile],
            (unsigned long)s_simulated_frames,
            (unsigned long)s_presented_frames,
            (unsigned long)s_adaptive_skips,
            (unsigned long)s_audio_guard_skips,
            (unsigned long long)elapsed_ms,
            (unsigned long long)(sim_fps_x100 / 100),
            (unsigned long long)(sim_fps_x100 % 100),
            (unsigned long long)(render_fps_x100 / 100),
            (unsigned long long)(render_fps_x100 % 100),
            (unsigned long long)avg_frame_us,
            hist_percentile_us(50u),
            hist_percentile_us(95u),
            hist_percentile_us(99u),
            (unsigned long long)max_frame_us,
            (unsigned long)s_present_failures,
            (unsigned long)s_app_free_after_core,
            (unsigned long)s_heap_free_after_core,
            (unsigned long)s_linear_free_after_core,
            (unsigned long)s_vram_free_after_core,
            (unsigned long)s_app_free_after_frontend,
            (unsigned long)s_heap_free_after_frontend,
            (unsigned long)s_linear_free_after_frontend,
            (unsigned long)s_vram_free_after_frontend,
            (unsigned long)app_free_before_cleanup,
            (unsigned long)heap_free_before_cleanup,
            (unsigned long)linear_free_before_cleanup,
            (unsigned long)vram_free_before_cleanup,
            (unsigned long long)audio.buffers_sent,
            (unsigned long long)audio.buffers_discarded,
            (unsigned long long)audio.underruns,
            (unsigned long long)audio.boot_underruns,
            (unsigned long long)audio.runtime_underruns,
            (unsigned long long)audio.recovery_events,
            (unsigned long)audio.ym_worker_cpu_max_us,
            (unsigned long)audio.dsp_dropped_frames,
            (unsigned long)audio.dsp_late_frames,
            (unsigned long)audio.dsp_fifo_empty,
            (unsigned long long)audio.frames_sent,
            (unsigned long long)audio.frames_discarded,
            (unsigned long)audio.output_rate,
            (unsigned long)audio.output_channels);

    if (s_apt_hooked) {
        aptUnhook(&s_apt_cookie);
        s_apt_hooked = false;
    }
    ng_audio_set_mode(false, false);
    video_pica_shutdown();
    audio_ndsp_shutdown();
    fprintf(stderr,
            "3DS memory after frontend cleanup: app_free=%lu heap_free=%lu linear_free=%lu vram_free=%lu bytes\n",
            (unsigned long)osGetMemRegionFree(MEMREGION_APPLICATION),
            (unsigned long)get_heap_free_bytes(NULL),
            (unsigned long)linearSpaceFree(),
            (unsigned long)vramSpaceFree());
    fflush(stderr);
    s_audio_ready = 0;
    s_platform_ready = 0;
}
