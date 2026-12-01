#ifndef METALSLUG_3DS_AUDIO_NDSP_H
#define METALSLUG_3DS_AUDIO_NDSP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Counts observed by the 3DS NDSP output module. `underruns` counts calls
 * where the stream had already started and NDSP stopped playing / emptied its
 * queue. `dsp_dropped_frames` is libctru's lifetime count of DSP drops. */
typedef struct {
    uint64_t buffers_sent;
    uint64_t buffers_discarded;
    uint64_t underruns;
    uint64_t boot_underruns;
    uint64_t runtime_underruns;
    uint64_t recovery_events;
    uint32_t dsp_dropped_frames;
    uint32_t dsp_late_frames;
    uint32_t dsp_fifo_empty;
    uint64_t frames_sent;          /* Output PCM frames, excluding priming silence. */
    uint64_t frames_discarded;     /* Output PCM frames dropped when queue is full. */
    uint32_t output_rate;
    uint32_t output_channels;
    uint64_t input_frames_discarded;
    uint32_t max_queued_frames;
    uint32_t current_queued_frames;
    uint32_t worker_cpu_us;
    uint32_t ym_worker_cpu_us;
    uint32_t ym_worker_cpu_max_us;
    int worker_core;
    bool open_dsp;
} audio_ndsp_stats_t;

/* audio-off.flag skips all DSP services; dsp-original.flag selects ndspInit.
 * Both are read from sdmc:/3ds/MetalSlug-Old3DS/.
 * Owns NDSP initialization and its channel. Returns false and logs the
 * libctru error if NDSP or linear-memory allocation fails. */
bool audio_ndsp_init(void);

/* Resample interleaved YM2610 stereo PCM16 to the configured output rate.
 * Input phase is preserved across calls; a full NDSP queue drops without waiting. */
void audio_ndsp_submit(const int16_t *stereo_pcm16, size_t frames);

/* Wake the Core 1 audio worker for YM2610 offload synthesis or yield Core 0. */
void audio_ndsp_kick(void);
void audio_ndsp_yield(void);

/* Mark the end of BIOS/boot setup so subsequent underruns count as runtime. */
void audio_ndsp_mark_runtime(void);

/* Pause or resume NDSP playback (e.g. APT suspend/HOME menu). */
void audio_ndsp_set_paused(bool paused);

/* Mute or unmute audio output while preserving stream timing. */
void audio_ndsp_set_muted(bool muted);

/* Snapshot counters, including libctru's current DSP dropped-frame count. */
audio_ndsp_stats_t audio_ndsp_stats(void);

/* Lock-free snapshot of queued output PCM frames on NDSP. */
uint32_t audio_ndsp_queued_frames(void);
bool audio_ndsp_v8_mode(void);

/* Stop the stream, release the linear buffers, and exit NDSP if initialized. */
void audio_ndsp_shutdown(void);

#endif
