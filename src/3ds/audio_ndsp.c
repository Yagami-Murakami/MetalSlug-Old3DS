#include "../../neogeorecomp/src/ng_internal.h"
#include "audio_ndsp.h"

#include <3ds.h>
#include <3ds/allocator/linear.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(MSLUG_HAVE_OPENDSP)
#include <opendsp.h>
#endif

#define AUDIO_NDSP_CHANNEL        0
#define AUDIO_NDSP_BUFFER_COUNT   32u
#define AUDIO_NDSP_FRAMES         1024u
#define AUDIO_NDSP_PRIME_BUFFERS  4u   /* ~66.8 ms initial jitter cushion */
#define AUDIO_NDSP_BYTES          (AUDIO_NDSP_FRAMES * 2u * sizeof(int16_t))
#define AUDIO_SRC_RING_FRAMES     32768u /* power of 2 (~0.59s at 55555 Hz) */
/* The YM2610 generates 500000/9 stereo frames per second. */
#define AUDIO_SOURCE_NUMERATOR    500000u
#define AUDIO_SOURCE_DENOMINATOR  9u
#define AUDIO_ROOT                "sdmc:/3ds/MetalSlug-Old3DS/"

static uint32_t s_output_rate;
static unsigned s_output_channels;
static size_t s_submit_frames = 368u;
static uint32_t s_resample_phase;
static int32_t s_sum_left, s_sum_right;
static unsigned s_sum_count;
static int16_t s_accum[AUDIO_NDSP_FRAMES * 2];
static size_t s_accum_frames;

/* Lock-free single-producer (Core 0) / single-consumer (Core 1) source ring. */
static int16_t *s_src_ring;
static volatile uint32_t s_src_write;
static volatile uint32_t s_src_read;

/* ceil(65536 / c) reciprocals for c = 1..15 to avoid runtime __aeabi_idiv. */
static const uint32_t k_recip16[16] = {
    0u, 65536u, 32768u, 21846u, 16384u, 13108u, 10923u, 9363u,
    8192u, 7282u, 6554u, 5958u, 5462u, 5042u, 4682u, 4369u
};

static bool flag_present(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

static ndspWaveBuf s_wave[AUDIO_NDSP_BUFFER_COUNT];
static int16_t *s_storage;
static int16_t *s_silence;
static audio_ndsp_stats_t s_stats;
static unsigned s_next;
static bool s_ndsp_initialized;
static bool s_open_dsp;
static bool s_ready;
static bool s_stream_started;
static bool s_v8_ndsp_mode;
static bool s_paused;
static bool s_dsp_sleeping;
static bool s_dsp_hook_registered;
static dspHookCookie s_dsp_hook;
static void dsp_hook_cb(DSP_HookType hook);
static volatile bool s_muted;
static unsigned s_submit_trace_count;

/* Core 1 worker thread state */
static Thread s_worker_thread;
static LightEvent s_work_event;
static LightLock s_worker_work_lock;
static volatile bool s_worker_stop;
static volatile bool s_in_runtime;
static volatile int s_worker_core = -1;
static volatile uint32_t s_worker_cpu_us;
static volatile uint32_t s_ym_worker_cpu_us;
static volatile uint32_t s_ym_worker_cpu_max_us;
static uint64_t s_worker_ticks_accum;
static uint64_t s_ym_ticks_accum;
static uint64_t s_ym_max_step_ticks;
static int16_t s_ym_offload_buf[AUDIO_NDSP_FRAMES * 2u];

static void ndsp_wake_callback(void *arg) {
    (void)arg;
    LightEvent_Signal(&s_work_event);
}

static unsigned queued_frames_and_active(unsigned *active_bufs_out) {
    unsigned frames = 0;
    unsigned active = 0;
    const u32 pos = s_ndsp_initialized ? ndspChnGetSamplePos(AUDIO_NDSP_CHANNEL) : 0;

    __sync_synchronize();
    for (unsigned i = 0; i < AUDIO_NDSP_BUFFER_COUNT; i++) {
        const u8 status = s_wave[i].status;
        if (status == NDSP_WBUF_QUEUED) {
            frames += s_wave[i].nsamples;
            active++;
        } else if (status == NDSP_WBUF_PLAYING) {
            active++;
            if (s_wave[i].nsamples > pos)
                frames += s_wave[i].nsamples - pos;
        }
    }
    __sync_synchronize();
    if (active_bufs_out)
        *active_bufs_out = active;
    return frames;
}

static void close_dsp(void) {
#if defined(MSLUG_HAVE_OPENDSP)
    if (s_open_dsp)
        opendspExit();
    else
#endif
        ndspExit();
    s_open_dsp = false;
    s_ndsp_initialized = false;
}

static int find_reusable_buffer(void) {
    __sync_synchronize();
    for (unsigned n = 0; n < AUDIO_NDSP_BUFFER_COUNT; n++) {
        unsigned i = (s_next + n) % AUDIO_NDSP_BUFFER_COUNT;
        if (s_wave[i].status == NDSP_WBUF_FREE ||
            s_wave[i].status == NDSP_WBUF_DONE) {
            s_next = (i + 1u) % AUDIO_NDSP_BUFFER_COUNT;
            __sync_synchronize();
            return (int)i;
        }
    }
    __sync_synchronize();
    return -1;
}

static void apply_channel_format(void) {
    ndspChnSetInterp(AUDIO_NDSP_CHANNEL, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(AUDIO_NDSP_CHANNEL, (float)s_output_rate);
    ndspChnSetFormat(AUDIO_NDSP_CHANNEL, s_output_channels == 1u ?
                     NDSP_FORMAT_MONO_PCM16 : NDSP_FORMAT_STEREO_PCM16);
}

static bool queue_frames(const int16_t *src, size_t frames) {
    if (!frames || frames > AUDIO_NDSP_FRAMES)
        return false;

    int slot = find_reusable_buffer();
    if (slot < 0) {
        s_stats.buffers_discarded++;
        return false;
    }

    int16_t *dst;
    if ((!src || s_muted) && s_silence) {
        dst = s_silence;
    } else {
        dst = s_storage + (size_t)slot * AUDIO_NDSP_FRAMES * 2u;
        const size_t bytes = frames * s_output_channels * sizeof(*dst);
        if (src && !s_muted)
            memcpy(dst, src, bytes);
        else
            memset(dst, 0, bytes);

        /* Kernel cache flush directly from Core 1 avoids cross-core IPC contention
         * on gsp::Gpu handle while making linear PCM visible to the DSP DMA. */
        const u32 flush_size = (u32)((bytes + 31u) & ~31u);
        Result result = svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)dst, flush_size);
        if (R_FAILED(result)) {
            fprintf(stderr, "[audio_ndsp] svcFlushProcessDataCache failed: 0x%08lX\n",
                    (unsigned long)result);
            s_stats.buffers_discarded++;
            memset(&s_wave[slot], 0, sizeof(s_wave[slot]));
            return false;
        }
    }

    ndspWaveBuf *wave = &s_wave[slot];
    memset(wave, 0, sizeof(*wave));
    wave->data_pcm16 = dst;
    wave->nsamples = (u32)frames;
    wave->looping = false;
    ndspChnWaveBufAdd(AUDIO_NDSP_CHANNEL, wave);
    __sync_synchronize();

    s_stats.buffers_sent++;
    return true;
}

static void poll_opendsp_stats(void) {
#if defined(MSLUG_HAVE_OPENDSP)
    if (s_open_dsp && s_ndsp_initialized) {
        opendspStats st;
        memset(&st, 0, sizeof(st));
        st.struct_size = sizeof(st);
        if (R_SUCCEEDED(opendspGetStats(&st, false))) {
            s_stats.dsp_late_frames = st.late_frames;
            s_stats.dsp_fifo_empty = st.fifo_empty;
        }
    }
#endif
}

static void submit_converted(const int16_t *samples, size_t frames) {
    if (!frames)
        return;

    if (!s_stream_started) {
        size_t prime_frames = s_submit_frames;
        if (prime_frames > AUDIO_NDSP_FRAMES)
            prime_frames = AUDIO_NDSP_FRAMES;
        for (unsigned p = 0; p < AUDIO_NDSP_PRIME_BUFFERS; p++) {
            if (!queue_frames(NULL, prime_frames))
                break;
            s_stream_started = true;
        }
    } else {
        unsigned active_bufs = 0;
        unsigned q = queued_frames_and_active(&active_bufs);
        if (q == 0 && active_bufs == 0) {
            if (s_in_runtime)
                s_stats.runtime_underruns++;
            else
                s_stats.boot_underruns++;
            s_stats.underruns = s_stats.boot_underruns + s_stats.runtime_underruns;

            if (s_v8_ndsp_mode) {
                apply_channel_format();
            } else {
                size_t rec_frames = s_submit_frames;
                if (rec_frames > AUDIO_NDSP_FRAMES)
                    rec_frames = AUDIO_NDSP_FRAMES;
                unsigned primed = 0;
                for (unsigned p = 0; p < 2u; p++) {
                    if (queue_frames(NULL, rec_frames))
                        primed++;
                }
                if (primed > 0)
                    s_stats.recovery_events++;
            }
        }
    }

    if (queue_frames(samples, frames))
        s_stats.frames_sent += frames;
    else
        s_stats.frames_discarded += frames;

    unsigned active_bufs = 0;
    unsigned pending = queued_frames_and_active(&active_bufs);
    __atomic_store_n(&s_stats.current_queued_frames, pending, __ATOMIC_RELAXED);
    if (pending > s_stats.max_queued_frames)
        s_stats.max_queued_frames = pending;
    if (s_ndsp_initialized) {
        s_stats.dsp_dropped_frames = ndspGetDroppedFrames();
        if ((s_stats.buffers_sent & 31u) == 0u)
            poll_opendsp_stats();
    }
}

static inline int16_t clamp_i16(int32_t v) {
    if (v < -32768) return -32768;
    if (v > 32767) return 32767;
    return (int16_t)v;
}

static void process_source_chunk(const int16_t *stereo_pcm16, size_t frames) {
    const uint32_t increment = s_output_rate * AUDIO_SOURCE_DENOMINATOR;
    const unsigned ch = s_output_channels;
    size_t out_idx = s_accum_frames;

    for (size_t i = 0; i < frames; i++) {
        s_sum_left += stereo_pcm16[i * 2u];
        s_sum_right += stereo_pcm16[i * 2u + 1u];
        s_sum_count++;
        s_resample_phase += increment;
        if (s_resample_phase < AUDIO_SOURCE_NUMERATOR)
            continue;
        s_resample_phase -= AUDIO_SOURCE_NUMERATOR;

        int32_t left, right;
        if (s_sum_count == 1u) {
            left = s_sum_left;
            right = s_sum_right;
        } else if (s_sum_count == 2u) {
            left = s_sum_left >> 1;
            right = s_sum_right >> 1;
        } else if (s_sum_count < 16u) {
            const uint32_t recip = k_recip16[s_sum_count];
            left = (int32_t)(((int64_t)s_sum_left * recip) >> 16);
            right = (int32_t)(((int64_t)s_sum_right * recip) >> 16);
        } else {
            left = s_sum_left / (int32_t)s_sum_count;
            right = s_sum_right / (int32_t)s_sum_count;
        }

        if (ch == 1u) {
            s_accum[out_idx] = clamp_i16((left + right) >> 1);
        } else {
            s_accum[out_idx * 2u] = clamp_i16(left);
            s_accum[out_idx * 2u + 1u] = clamp_i16(right);
        }
        s_sum_left = s_sum_right = 0;
        s_sum_count = 0;
        out_idx++;
        if (out_idx >= s_submit_frames) {
            submit_converted(s_accum, out_idx);
            out_idx = 0;
        }
    }
    s_accum_frames = out_idx;
}

static void audio_worker_main(void *arg) {
    (void)arg;
    s_worker_core = svcGetProcessorID();

    while (true) {
        __sync_synchronize();
        if (s_worker_stop)
            break;

        bool did_work = false;
        bool did_ym = false;
        const bool worker_quiesced =
            __atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE);

        if (!worker_quiesced && s_src_ring) {
            LightLock_Lock(&s_worker_work_lock);
            const size_t max_step = s_v8_ndsp_mode ? 512u : AUDIO_NDSP_FRAMES;
            while (!__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) &&
                   !__atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE) &&
                   !s_worker_stop &&
                   ng_audio_offload_active() && ng_audio_offload_pending()) {
                const uint64_t ym_t0 = svcGetSystemTick();
                const size_t n = ng_audio_offload_step(s_ym_offload_buf, max_step);
                const uint64_t ym_t1 = svcGetSystemTick();
                const uint64_t dt = ym_t1 - ym_t0;
                s_ym_ticks_accum += dt;
                if (dt > s_ym_max_step_ticks)
                    s_ym_max_step_ticks = dt;
                did_ym = true;
                if (n > 0) {
                    did_work = true;
                    process_source_chunk(s_ym_offload_buf, n);
                    s_worker_ticks_accum += svcGetSystemTick() - ym_t1;
                }
            }

            for (;;) {
                if (__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) ||
                    __atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE) ||
                    s_worker_stop)
                    break;
                const uint32_t r = s_src_read;
                const uint32_t w = s_src_write;
                __sync_synchronize();
                const uint32_t avail = w - r;
                if (avail == 0)
                    break;

                did_work = true;
                const uint32_t mask = AUDIO_SRC_RING_FRAMES - 1u;
                const uint32_t idx = r & mask;
                uint32_t chunk = AUDIO_SRC_RING_FRAMES - idx;
                if (chunk > avail)
                    chunk = avail;
                if (chunk > 2048u)
                    chunk = 2048u;

                const uint64_t rs_t0 = svcGetSystemTick();
                process_source_chunk(s_src_ring + (size_t)idx * 2u, chunk);
                s_worker_ticks_accum += svcGetSystemTick() - rs_t0;
                __sync_synchronize();
                s_src_read = r + chunk;
            }

            if (s_v8_ndsp_mode && s_accum_frames >= 128u &&
                !__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) &&
                !__atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE)) {
                unsigned active_bufs = 0;
                queued_frames_and_active(&active_bufs);
                if (active_bufs < 2u) {
                    const uint64_t rs_t0 = svcGetSystemTick();
                    submit_converted(s_accum, s_accum_frames);
                    s_worker_ticks_accum += svcGetSystemTick() - rs_t0;
                    s_accum_frames = 0;
                    did_work = true;
                }
            }
            LightLock_Unlock(&s_worker_work_lock);
        }

        if (did_ym) {
            s_ym_worker_cpu_us = (uint32_t)(s_ym_ticks_accum * 1000000ULL / SYSCLOCK_ARM11);
            s_ym_worker_cpu_max_us = (uint32_t)(s_ym_max_step_ticks * 1000000ULL / SYSCLOCK_ARM11);
        }
        if (did_work) {
            s_worker_cpu_us = (uint32_t)(s_worker_ticks_accum * 1000000ULL / SYSCLOCK_ARM11);
        } else if (!worker_quiesced && !did_ym && s_ndsp_initialized) {
            LightLock_Lock(&s_worker_work_lock);
            if (!__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) &&
                !__atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE)) {
                unsigned active_bufs = 0;
                const unsigned pending = queued_frames_and_active(&active_bufs);
                __atomic_store_n(&s_stats.current_queued_frames, pending, __ATOMIC_RELAXED);
                s_stats.dsp_dropped_frames = ndspGetDroppedFrames();
                poll_opendsp_stats();
            }
            LightLock_Unlock(&s_worker_work_lock);
        }

        __sync_synchronize();
        if (s_worker_stop)
            break;

        /* Re-check ring and YM offload queue before blocking so we never miss a signal. */
        if (!__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE) &&
            (s_src_write != s_src_read || ng_audio_offload_pending()))
            continue;

        LightEvent_WaitTimeout(&s_work_event,
                               worker_quiesced ? 50000000LL : 10000000LL);
    }
}

bool audio_ndsp_v8_mode(void) {
    return s_v8_ndsp_mode;
}

bool audio_ndsp_init(void) {
    if (s_ready)
        return true;

    memset(&s_stats, 0, sizeof(s_stats));
    s_stats.worker_core = -1;
#ifdef MSLUG_AUDIO_V8_DEFAULT
    s_v8_ndsp_mode = !flag_present(AUDIO_ROOT "audio-v9-ndsp.flag");
#else
    s_v8_ndsp_mode = flag_present(AUDIO_ROOT "audio-v8-ndsp.flag");
#endif
    if (flag_present(AUDIO_ROOT "audio-off.flag")) {
        fprintf(stderr, "[audio_ndsp] disabled by audio-off.flag; DSP initialization skipped\n");
        fflush(stderr);
        return false;
    }
    const bool original_dsp = flag_present(AUDIO_ROOT "dsp-original.flag");
    fprintf(stderr, "[audio_ndsp] initializing backend=%s sync=%s\n",
            original_dsp ? "dspfirm" : "OpenDSP",
            s_v8_ndsp_mode ? "v8" : "v9");
    fflush(stderr);

    /* Old 3DS real-hardware default: 22050 Hz stereo with Core 1 worker + 32 waveBufs.
     * profile-audio-quality.flag selects 32728 Hz unless overridden by an explicit rate flag. */
    s_output_rate = flag_present(AUDIO_ROOT "profile-audio-quality.flag") ? 32728u : 22050u;
    if (flag_present(AUDIO_ROOT "audio-22050.flag"))
        s_output_rate = 22050u;
    if (flag_present(AUDIO_ROOT "audio-32000.flag"))
        s_output_rate = 32000u;
    if (flag_present(AUDIO_ROOT "audio-32728.flag"))
        s_output_rate = 32728u;
    s_submit_frames = (size_t)((s_output_rate * 167u + 5000u) / 10000u);
    if (s_submit_frames < 128u)
        s_submit_frames = 128u;
    if (s_submit_frames > AUDIO_NDSP_FRAMES)
        s_submit_frames = AUDIO_NDSP_FRAMES;

    s_output_channels = 2u;
    if (flag_present(AUDIO_ROOT "audio-mono.flag"))
        s_output_channels = 1u;
    if (flag_present(AUDIO_ROOT "audio-stereo.flag"))
        s_output_channels = 2u;

    s_stats.output_rate = s_output_rate;
    s_stats.output_channels = s_output_channels;
    s_resample_phase = 0;
    s_sum_left = s_sum_right = 0;
    s_sum_count = 0;
    s_accum_frames = 0;
    s_src_write = s_src_read = 0;
    memset(s_wave, 0, sizeof(s_wave));
    s_next = 0;
    s_stream_started = false;
    s_in_runtime = false;
    s_paused = false;
    s_muted = false;
    s_submit_trace_count = 0;
    s_worker_ticks_accum = 0;
    s_ym_ticks_accum = 0;
    s_ym_max_step_ticks = 0;
    s_worker_cpu_us = 0;
    s_ym_worker_cpu_us = 0;
    s_ym_worker_cpu_max_us = 0;
    s_worker_core = -1;

    Result result = -1;
#if defined(MSLUG_HAVE_OPENDSP)
    if (!original_dsp) {
        result = opendspInit();
        s_open_dsp = R_SUCCEEDED(result);
    }
    fprintf(stderr, "[audio_ndsp] OpenDSP call %s result=0x%08lX\n",
            original_dsp ? "skipped" : "returned", (unsigned long)result);
    fflush(stderr);
    if (s_open_dsp) {
        u16 version = 0;
        u32 caps = 0;
        Result version_result = opendspGetFirmwareVersion(&version);
        Result caps_result = opendspGetCapabilities(&caps);
        fprintf(stderr, "[audio_ndsp] embedded OpenDSP v%u.%u loaded (ver=0x%08lX caps=0x%08lX)\n",
                (unsigned)(version >> 8), (unsigned)(version & 0xFF),
                (unsigned long)version_result, (unsigned long)caps_result);
    } else if (!original_dsp) {
        fprintf(stderr, "[audio_ndsp] OpenDSP init failed: 0x%08lX; retrying standard NDSP\n",
                (unsigned long)result);
        ndspUseComponent(NULL, 0, 0xFF, 0xFF);
    }
#endif
    if (!s_open_dsp) {
        fprintf(stderr, "[audio_ndsp] calling ndspInit for original DSP component\n");
        fflush(stderr);
        result = ndspInit();
        fprintf(stderr, "[audio_ndsp] ndspInit returned 0x%08lX\n", (unsigned long)result);
        fflush(stderr);
    }
    if (R_FAILED(result)) {
        fprintf(stderr, "[audio_ndsp] ndspInit failed: 0x%08lX\n",
                (unsigned long)result);
        if (result == MAKERESULT(RL_PERMANENT, RS_NOTFOUND, RM_DSP, RD_NOT_FOUND))
            fprintf(stderr, "[audio_ndsp] no DSP component (sdmc:/3ds/dspfirm.cdc or embedded OpenDSP)\n");
        return false;
    }
    s_ndsp_initialized = true;
    s_stats.open_dsp = s_open_dsp;
    __atomic_store_n(&s_dsp_sleeping, false, __ATOMIC_RELEASE);

    s_storage = (int16_t *)linearMemAlign(AUDIO_NDSP_BUFFER_COUNT * AUDIO_NDSP_BYTES, 128);
    s_silence = (int16_t *)linearMemAlign(AUDIO_NDSP_BYTES, 128);
    s_src_ring = (int16_t *)malloc((size_t)AUDIO_SRC_RING_FRAMES * 2u * sizeof(int16_t));
    if (!s_storage || !s_silence || !s_src_ring) {
        fprintf(stderr, "[audio_ndsp] allocation failed (storage=%p silence=%p ring=%p)\n",
                (void *)s_storage, (void *)s_silence, (void *)s_src_ring);
        if (s_storage) { linearFree(s_storage); s_storage = NULL; }
        if (s_silence) { linearFree(s_silence); s_silence = NULL; }
        if (s_src_ring) { free(s_src_ring); s_src_ring = NULL; }
        close_dsp();
        return false;
    }
    memset(s_storage, 0, AUDIO_NDSP_BUFFER_COUNT * AUDIO_NDSP_BYTES);
    memset(s_silence, 0, AUDIO_NDSP_BYTES);
    Result silence_flush = svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_silence, AUDIO_NDSP_BYTES);
    if (R_FAILED(silence_flush)) {
        fprintf(stderr, "[audio_ndsp] silence buffer flush failed: 0x%08lX\n", (unsigned long)silence_flush);
        fflush(stderr);
        linearFree(s_storage); s_storage = NULL;
        linearFree(s_silence); s_silence = NULL;
        free(s_src_ring); s_src_ring = NULL;
        close_dsp();
        return false;
    }

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspSetClippingMode(NDSP_CLIP_SOFT);
    ndspChnReset(AUDIO_NDSP_CHANNEL);
    apply_channel_format();

    float mix[12] = {1.0f, 1.0f};
    ndspChnSetMix(AUDIO_NDSP_CHANNEL, mix);
    ndspChnSetPaused(AUDIO_NDSP_CHANNEL, false);

    LightEvent_Init(&s_work_event, RESET_ONESHOT);
    LightLock_Init(&s_worker_work_lock);
    ndspSetCallback(ndsp_wake_callback, NULL);

    s_worker_stop = false;
    /* Pinned to Core 1 (requires APT_SetAppCpuTimeLimit); fallback to -2 if denied. */
    s_worker_thread = threadCreate(audio_worker_main, NULL, 16u * 1024u, 0x24, 1, false);
    if (!s_worker_thread) {
        fprintf(stderr, "[audio_ndsp] Core 1 threadCreate failed; retrying default core\n");
        fflush(stderr);
        s_worker_thread = threadCreate(audio_worker_main, NULL, 16u * 1024u, 0x24, -2, false);
    }
    if (!s_worker_thread) {
        fprintf(stderr, "[audio_ndsp] worker threadCreate failed\n");
        fflush(stderr);
        ndspSetCallback(NULL, NULL);
        linearFree(s_storage); s_storage = NULL;
        linearFree(s_silence); s_silence = NULL;
        free(s_src_ring); s_src_ring = NULL;
        close_dsp();
        return false;
    }

    dspHook(&s_dsp_hook, dsp_hook_cb);
    s_dsp_hook_registered = true;
    s_ready = true;
    s_stats.dsp_dropped_frames = ndspGetDroppedFrames();
    fprintf(stderr,
            "[audio_ndsp] initialized OK: backend=%s input=500000/9 Hz output=%lu Hz "
            "channels=%u buffers=%ux%u submit=%lu core1_req=1\n",
            s_open_dsp ? "OpenDSP" : "dspfirm",
            (unsigned long)s_output_rate, s_output_channels,
            (unsigned)AUDIO_NDSP_BUFFER_COUNT, (unsigned)AUDIO_NDSP_FRAMES,
            (unsigned long)s_submit_frames);
    fflush(stderr);
    return true;
}

void audio_ndsp_submit(const int16_t *stereo_pcm16, size_t frames) {
    const bool trace = s_submit_trace_count < 3;
    if (trace) {
        fprintf(stderr, "[audio-first] submit=%u input_frames=%lu ready=%u paused=%u core=%d\n",
                s_submit_trace_count, (unsigned long)frames, s_ready, s_paused, s_worker_core);
        fflush(stderr);
    }
    s_submit_trace_count++;
    if (!frames) return;
    if (!s_ready || !stereo_pcm16 || !s_src_ring) {
        s_stats.input_frames_discarded += frames;
        return;
    }
    if (__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE))
        return;

    const uint32_t w = s_src_write;
    const uint32_t r = s_src_read;
    __sync_synchronize();
    const uint32_t free_frames = AUDIO_SRC_RING_FRAMES - (w - r);
    size_t to_copy = frames;
    if (to_copy > free_frames) {
        s_stats.input_frames_discarded += to_copy - free_frames;
        to_copy = free_frames;
    }
    if (to_copy == 0)
        return;

    const uint32_t mask = AUDIO_SRC_RING_FRAMES - 1u;
    const uint32_t idx = w & mask;
    size_t first = AUDIO_SRC_RING_FRAMES - idx;
    if (first > to_copy)
        first = to_copy;
    memcpy(s_src_ring + (size_t)idx * 2u, stereo_pcm16, first * 2u * sizeof(int16_t));
    if (to_copy > first)
        memcpy(s_src_ring, stereo_pcm16 + first * 2u, (to_copy - first) * 2u * sizeof(int16_t));

    __sync_synchronize();
    s_src_write = w + (uint32_t)to_copy;
    LightEvent_Signal(&s_work_event);
}

static void dsp_hook_cb(DSP_HookType hook) {
    switch (hook) {
    case DSPHOOK_ONSLEEP:
    case DSPHOOK_ONCANCEL:
        __atomic_store_n(&s_dsp_sleeping, true, __ATOMIC_RELEASE);
        break;
    case DSPHOOK_ONWAKEUP:
        __atomic_store_n(&s_dsp_sleeping, false, __ATOMIC_RELEASE);
        if (!__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) && s_ready) {
            if (s_ndsp_initialized)
                ndspChnSetPaused(AUDIO_NDSP_CHANNEL, false);
            LightEvent_Signal(&s_work_event);
        }
        break;
    }
}

void audio_ndsp_kick(void) {
    if (s_ready &&
        !__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE))
        LightEvent_Signal(&s_work_event);
}

void audio_ndsp_yield(void) {
    svcSleepThread(100000LL);
}

void audio_ndsp_set_paused(bool paused) {
    if (__atomic_load_n(&s_paused, __ATOMIC_ACQUIRE) == paused)
        return;
    __atomic_store_n(&s_paused, paused, __ATOMIC_RELEASE);
    if (paused) {
        if (s_worker_thread) {
            LightLock_Lock(&s_worker_work_lock);
            LightLock_Unlock(&s_worker_work_lock);
        }
        if (s_ndsp_initialized && !__atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE))
            ndspChnSetPaused(AUDIO_NDSP_CHANNEL, true);
    } else if (!__atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE)) {
        if (s_ndsp_initialized)
            ndspChnSetPaused(AUDIO_NDSP_CHANNEL, false);
        LightEvent_Signal(&s_work_event);
    }
}

void audio_ndsp_set_muted(bool muted) {
    if (s_muted == muted)
        return;
    s_muted = muted;
    if (s_ndsp_initialized) {
        float mix[12] = {muted ? 0.0f : 1.0f, muted ? 0.0f : 1.0f};
        ndspChnSetMix(AUDIO_NDSP_CHANNEL, mix);
    }
}

void audio_ndsp_mark_runtime(void) {
    s_in_runtime = true;
    __sync_synchronize();
}

audio_ndsp_stats_t audio_ndsp_stats(void) {
    audio_ndsp_stats_t result = s_stats;
    result.worker_cpu_us = s_worker_cpu_us;
    result.ym_worker_cpu_us = s_ym_worker_cpu_us;
    result.ym_worker_cpu_max_us = s_ym_worker_cpu_max_us;
    result.worker_core = s_worker_core;
    return result;
}

void audio_ndsp_shutdown(void) {
    s_ready = false;
    if (s_ndsp_initialized)
        ndspSetCallback(NULL, NULL);
    if (s_worker_thread) {
        s_worker_stop = true;
        __sync_synchronize();
        LightEvent_Signal(&s_work_event);
        threadJoin(s_worker_thread, U64_MAX);
        threadFree(s_worker_thread);
        s_worker_thread = NULL;
    }
    if (s_ndsp_initialized) {
        if (!__atomic_load_n(&s_dsp_sleeping, __ATOMIC_ACQUIRE)) {
            poll_opendsp_stats();
            ndspChnSetPaused(AUDIO_NDSP_CHANNEL, true);
            ndspChnWaveBufClear(AUDIO_NDSP_CHANNEL);
            ndspChnReset(AUDIO_NDSP_CHANNEL);
            s_stats.dsp_dropped_frames = ndspGetDroppedFrames();
        }
        if (s_dsp_hook_registered) {
            dspUnhook(&s_dsp_hook);
            s_dsp_hook_registered = false;
        }
        close_dsp();
    }
    if (s_storage) {
        linearFree(s_storage);
        s_storage = NULL;
    }
    if (s_silence) {
        linearFree(s_silence);
        s_silence = NULL;
    }
    if (s_src_ring) {
        free(s_src_ring);
        s_src_ring = NULL;
    }
    memset(s_wave, 0, sizeof(s_wave));
    s_stream_started = false;
    s_paused = false;
    s_worker_core = -1;
}

uint32_t audio_ndsp_queued_frames(void) {
    return __atomic_load_n(&s_stats.current_queued_frames, __ATOMIC_RELAXED);
}
