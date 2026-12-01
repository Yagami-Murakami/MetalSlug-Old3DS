#ifndef METALSLUG_3DS_VIDEO_PICA_H
#define METALSLUG_3DS_VIDEO_PICA_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    VIDEO_BEZEL_OFF = 0,
    VIDEO_BEZEL_DEFAULT = 1,
    VIDEO_BEZEL_ALT = 2,
} video_bezel_mode_t;

bool video_pica_set_resolution(unsigned width, unsigned height);
void video_pica_set_pixel_format(bool rgb565);
void video_pica_set_linear_filter(bool linear);
void video_pica_set_fix_overlay(bool enabled);
void video_pica_set_one_to_one(bool enabled);
void video_pica_set_crop_304(bool enabled);
void video_pica_set_gpu_sprites(bool enabled);
void video_pica_set_bezel_mode(video_bezel_mode_t mode);

bool video_pica_init(void);
bool video_pica_gpu_sprites_active(void);
bool video_pica_is_c3d_exp(void);
bool video_pica_build_gpu_scene(void);
bool video_pica_present(const void *framebuffer);
void video_pica_wait_extra_vblank(void);
void video_pica_log_profile(void);
void video_pica_get_timings(double *swizzle_us, double *flush_us, double *upload_us,
                            double *vsync_us, double *submit_us, double *gpu_draw_us,
                            uint32_t *frames, uint32_t *dma_bytes);
void video_pica_get_cumulative_ticks(uint64_t *swizzle_flush_ticks,
                                     uint64_t *gpu_wait_ticks,
                                     uint64_t *submit_ticks);
void video_pica_shutdown(void);

#endif
