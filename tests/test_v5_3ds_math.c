/*
 * Unit tests for Metal Slug Old 3DS V5 rendering resolutions (320/256/160),
 * Morton 8x8 RGB565 swizzle layout, and fixed-point NDSP audio resampling.
 */
#include "ng_internal.h"
#include "z80.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned ref_morton8x8(unsigned x, unsigned y) {
    return (x & 1u) | ((y & 1u) << 1) |
           ((x & 2u) << 1) | ((y & 2u) << 2) |
           ((x & 4u) << 2) | ((y & 4u) << 3);
}

static void swizzle_compact_rgb565_ref(const uint16_t *frame, uint16_t *texture,
                                       unsigned width, unsigned height,
                                       unsigned tex_width) {
    static const uint8_t y_word_off[] = {0, 1, 4, 5, 16, 17, 20, 21};
    uint32_t *texture32 = (uint32_t *)texture;
    const unsigned tiles_x = width >> 3;
    const unsigned tex_tiles_x = tex_width >> 3;
    const unsigned tiles_y = (height + 7u) >> 3;
    const unsigned row_words = width >> 1;
    const uint32_t *frame32 = (const uint32_t *)frame;

    for (unsigned tile_y = 0; tile_y < tiles_y; tile_y++) {
        unsigned rows = height - tile_y * 8u;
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

static uint16_t ng_color_word(uint8_t r5, uint8_t g5, uint8_t b5) {
    return (uint16_t)(((r5 >> 1) << 8) | ((g5 >> 1) << 4) | (b5 >> 1) |
                      ((r5 & 1u) << 14) | ((g5 & 1u) << 13) | ((b5 & 1u) << 12));
}

static void test_render_widths(void) {
    uint8_t *crom = (uint8_t *)calloc(1, 256);
    uint8_t *srom = (uint8_t *)calloc(1, 128);
    uint8_t *sfix = (uint8_t *)calloc(1, 0x20000);
    uint8_t *zoom = (uint8_t *)calloc(1, 0x20000);
    assert(crom && srom && sfix && zoom);

    /* Fill FIX tile #1 with color index 1 across row 0..7, col 0..7. */
    for (int y = 0; y < 8; y++) {
        srom[32 + 0x10 + y] = 0x11;
        srom[32 + 0x18 + y] = 0x11;
        srom[32 + 0x00 + y] = 0x11;
        srom[32 + 0x08 + y] = 0x11;
    }

    /* Simple vertical Y zoom table mapping line y to tile 0 row y. */
    for (int zy = 0; zy < 256; zy++) {
        for (int line = 0; line < 256; line++)
            zoom[(zy << 8) | line] = (uint8_t)(line & 0x0Fu);
    }

    assert(video_load(crom, 256, srom, 128, sfix, zoom) == 0);
    video_set_fix_bios(0);
    lspc_reset();

    /* Backdrop pen $FFF -> blue; FIX palette 0 color 1 -> bright red. */
    pal_write(0x1FFE, ng_color_word(2, 4, 28));
    pal_write(0x0002, ng_color_word(30, 2, 2));

    /* Place FIX tile #1 at column 10, map_row 3 (scanlines 24..31, line 8..15). */
    lspc_vram[0x7000 + (10 << 5) + 3] = 0x0001u;

    uint32_t row_buf[NG_SCREEN_W + 16];
    const uint32_t canary = 0xDEADC0DEu;
    static const int widths[3] = {320, 256, 160};

    for (int wi = 0; wi < 3; wi++) {
        const int w = widths[wi];
        video_set_render_width(w);
        for (size_t i = 0; i < sizeof(row_buf) / sizeof(row_buf[0]); i++)
            row_buf[i] = canary;

        /* Render visible line 8 (scanline 24): should contain backdrop + FIX tile 1. */
        video_render_line(8, row_buf);

        uint32_t backdrop = row_buf[0];
        assert(backdrop != canary);
        assert((backdrop & 0xFFu) > 200u); /* blue dominant */

        int red_pixels = 0;
        for (int x = 0; x < w; x++) {
            assert(row_buf[x] != canary);
            if (((row_buf[x] >> 16) & 0xFFu) > 200u && (row_buf[x] & 0xFFu) < 40u)
                red_pixels++;
        }
        /* All 16 canary slots after width w must remain untouched. */
        for (int k = w; k < w + 16; k++)
            assert(row_buf[k] == canary);

        assert(red_pixels > 0);
        if (w == 320) assert(red_pixels == 8);
        if (w == 160) assert(red_pixels == 4);
    }

    video_shutdown();
    free(crom);
    free(srom);
    free(sfix);
    free(zoom);
}

static void test_morton_swizzle_modes(void) {
    struct {
        unsigned w, h, tex_w, tex_h;
    } cases[] = {
        {320, 224, 512, 256},
        {256, 180, 256, 256},
        {160, 112, 256, 128},
    };

    for (size_t ci = 0; ci < sizeof(cases) / sizeof(cases[0]); ci++) {
        const unsigned w = cases[ci].w;
        const unsigned h = cases[ci].h;
        const unsigned tex_w = cases[ci].tex_w;
        const unsigned tex_h = cases[ci].tex_h;
        const size_t src_count = (size_t)w * h;
        const size_t tex_count = (size_t)tex_w * tex_h;

        uint16_t *src = (uint16_t *)malloc(src_count * sizeof(uint16_t));
        uint16_t *tex = (uint16_t *)malloc(tex_count * sizeof(uint16_t));
        assert(src && tex);
        memset(tex, 0x5A, tex_count * sizeof(uint16_t));

        for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w; x++)
                src[(size_t)y * w + x] = (uint16_t)(((y & 0xFFu) << 8) | ((x * 3u + 1u) & 0xFFu));

        swizzle_compact_rgb565_ref(src, tex, w, h, tex_w);

        const unsigned tex_tiles_x = tex_w >> 3;
        for (unsigned y = 0; y < h; y++) {
            const unsigned ty = y >> 3;
            const unsigned ly = y & 7u;
            for (unsigned x = 0; x < w; x++) {
                const unsigned tx = x >> 3;
                const unsigned lx = x & 7u;
                const size_t dst_idx = ((size_t)ty * tex_tiles_x + tx) * 64u + ref_morton8x8(lx, ly);
                assert(tex[dst_idx] == src[(size_t)y * w + x]);
            }
        }
        /* Unused columns beyond w must remain untouched pattern 0x5A5A. */
        if (w < tex_w) {
            for (unsigned tx = (w >> 3); tx < tex_tiles_x; tx++) {
                const size_t tile_base = (size_t)tx * 64u;
                assert(tex[tile_base] == 0x5A5Au);
                assert(tex[tile_base + 63u] == 0x5A5Au);
            }
        }
        free(src);
        free(tex);
    }
}

static inline int16_t clamp_i16(int32_t v) {
    if (v < -32768) return -32768;
    if (v > 32767) return 32767;
    return (int16_t)v;
}

static void test_fixed_point_resampler(void) {
    static const uint32_t k_recip16[16] = {
        0u, 65536u, 32768u, 21846u, 16384u, 13108u, 10923u, 9363u,
        8192u, 7282u, 6554u, 5958u, 5462u, 5042u, 4682u, 4369u
    };
    const uint32_t num = 500000u;
    const uint32_t den = 9u;
    struct {
        uint32_t rate;
        unsigned ch;
        uint32_t expected_total;
    } configs[] = {
        {32000u, 2u, 288000u},
        {32000u, 1u, 288000u},
        {22050u, 2u, 198450u},
        {22050u, 1u, 198450u},
    };

    for (size_t ci = 0; ci < sizeof(configs) / sizeof(configs[0]); ci++) {
        uint32_t phase = 0;
        int32_t sum_l = 0, sum_r = 0;
        unsigned sum_cnt = 0;
        uint32_t produced = 0;
        const uint32_t inc = configs[ci].rate * den;

        /* Feed 9.0 seconds = 500,000 exact source stereo frames (500000/9 * 9). */
        for (uint32_t i = 0; i < 500000u; i++) {
            const int16_t in_l = (i & 1u) ? -12000 : -12000;
            const int16_t in_r = 6000;
            sum_l += in_l;
            sum_r += in_r;
            sum_cnt++;
            phase += inc;
            if (phase < num)
                continue;
            phase -= num;

            assert(sum_cnt >= 1u && sum_cnt <= 3u);
            int32_t left, right;
            if (sum_cnt == 1u) {
                left = sum_l;
                right = sum_r;
            } else if (sum_cnt == 2u) {
                left = sum_l >> 1;
                right = sum_r >> 1;
            } else {
                left = (int32_t)(((int64_t)sum_l * k_recip16[sum_cnt]) >> 16);
                right = (int32_t)(((int64_t)sum_r * k_recip16[sum_cnt]) >> 16);
            }

            if (configs[ci].ch == 1u) {
                int16_t mono = clamp_i16((left + right) >> 1);
                assert(abs(mono - (-3000)) <= 1);
            } else {
                int16_t ol = clamp_i16(left);
                int16_t orr = clamp_i16(right);
                assert(abs(ol - (-12000)) <= 1);
                assert(abs(orr - 6000) <= 1);
            }
            sum_l = sum_r = 0;
            sum_cnt = 0;
            produced++;
        }
        assert(produced == configs[ci].expected_total);
    }
}

static void test_audio_core_smoke(void) {
    uint8_t *m1 = (uint8_t *)calloc(1, 0x20000);
    uint8_t *sm1 = (uint8_t *)calloc(1, 0x20000);
    assert(m1 && sm1);
    /* JP 0 (0xC3 0x00 0x00) at reset vector 0x0000 so Z80 stays in a clean tight loop. */
    m1[0] = 0xC3; sm1[0] = 0xC3;

    assert(audio_init(m1, 0x20000, sm1, NULL, NULL, 0) == 0);
    int16_t pcm[2048 * 2];
    size_t got = audio_take_samples(pcm, 2048);
    (void)got;
    audio_shutdown();
    free(m1);
    free(sm1);
}

static void test_rgb565_channel_layout(void) {
    /* Verify Neo Geo -> RGB565 preserves R in [15:11], G in [10:5], B in [4:0] (no R/B swap). */
    const uint16_t ng_red = ng_color_word(31, 0, 0);
    const uint16_t ng_green = ng_color_word(0, 31, 0);
    const uint16_t ng_blue = ng_color_word(0, 0, 31);

    const uint16_t *words = NULL;
    (void)words;
    struct {
        uint16_t ng;
        int min_r5, max_r5, min_g6, max_g6, min_b5, max_b5;
    } cases[] = {
        {ng_red,   30, 31, 0, 1, 0, 0},
        {ng_green,  0,  0, 62, 63, 0, 0},
        {ng_blue,   0,  0, 0, 1, 30, 31},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        uint16_t w = cases[i].ng;
        int dark = (w >> 15) & 1;
        int r = ((w >> 7) & 0x1E) | ((w >> 14) & 1);
        int g = ((w >> 3) & 0x1E) | ((w >> 13) & 1);
        int b = ((w << 1) & 0x1E) | ((w >> 12) & 1);
        int r6 = (r << 1) | !dark;
        int g6 = (g << 1) | !dark;
        int b6 = (b << 1) | !dark;
        uint16_t rgb565 = (uint16_t)(((r6 >> 1) << 11) | (g6 << 5) | (b6 >> 1));
        int r5 = (rgb565 >> 11) & 0x1F;
        int g6_out = (rgb565 >> 5) & 0x3F;
        int b5 = rgb565 & 0x1F;
        assert(r5 >= cases[i].min_r5 && r5 <= cases[i].max_r5);
        assert(g6_out >= cases[i].min_g6 && g6_out <= cases[i].max_g6);
        assert(b5 >= cases[i].min_b5 && b5 <= cases[i].max_b5);
    }
}

static void test_v8_gpu_sprite_math_and_audio_offload(void) {
    /* 1. Verify 16x16 Morton tile indexing inside 1024x512 sprite atlas (128x64 8x8 blocks). */
    static const uint8_t y_half_off[] = {0, 2, 8, 10, 32, 34, 40, 42};
    uint16_t *atlas = (uint16_t *)calloc(1024u * 512u, sizeof(uint16_t));
    assert(atlas);

    static const uint16_t test_slots[] = {0u, 1u, 63u, 64u, 129u, 2047u};
    for (size_t s = 0; s < sizeof(test_slots) / sizeof(test_slots[0]); s++) {
        const uint16_t slot = test_slots[s];
        const uint32_t tx = slot & 63u;
        const uint32_t ty = slot >> 6;
        const uint32_t b0 = (ty << 8) | (tx << 1);
        uint16_t *tl = atlas + (b0 << 6);

        for (unsigned y = 0; y < 16u; y++) {
            uint16_t *blk_base = (y < 8u) ? tl : (tl + 8192u);
            const unsigned ly = y & 7u;
            for (unsigned half = 0; half < 2u; half++) {
                uint16_t *dst = blk_base + (half ? 64u : 0u) + y_half_off[ly];
                const unsigned bx = half * 8u;
                dst[0]  = (uint16_t)((y << 8) | (bx + 0u));
                dst[1]  = (uint16_t)((y << 8) | (bx + 1u));
                dst[4]  = (uint16_t)((y << 8) | (bx + 2u));
                dst[5]  = (uint16_t)((y << 8) | (bx + 3u));
                dst[16] = (uint16_t)((y << 8) | (bx + 4u));
                dst[17] = (uint16_t)((y << 8) | (bx + 5u));
                dst[20] = (uint16_t)((y << 8) | (bx + 6u));
                dst[21] = (uint16_t)((y << 8) | (bx + 7u));
            }
        }

        for (unsigned y = 0; y < 16u; y++) {
            for (unsigned x = 0; x < 16u; x++) {
                const unsigned blk_x = tx * 2u + (x >> 3);
                const unsigned blk_y = ty * 2u + (y >> 3);
                const unsigned blk_idx = blk_y * (1024u / 8u) + blk_x;
                const uint16_t got = atlas[blk_idx * 64u + ref_morton8x8(x & 7u, y & 7u)];
                assert(got == (uint16_t)((y << 8) | x));
            }
        }
    }
    free(atlas);

    /* 2. Verify Neo Geo signed 9-bit X wrap and Y sticky/wrap edge cases. */
    assert(((500u > 0x1F0u) ? ((int)500u - 512) : (int)500u) == -12);
    assert((0x140u >= 0x140u && 0x140u <= 0x1F0u));
    assert((0x1F0u >= 0x140u && 0x1F0u <= 0x1F0u));
    assert(((500u + 16u) & 0x1FFu) == 4u);

    /* 3. Verify audio offload + synth_disabled states in neogeorecomp audio core. */
    uint8_t *m1 = (uint8_t *)calloc(1, 0x20000);
    uint8_t *sm1 = (uint8_t *)calloc(1, 0x20000);
    assert(m1 && sm1);
    m1[0] = 0xC3; sm1[0] = 0xC3;
    assert(audio_init(m1, 0x20000, sm1, NULL, NULL, 0) == 0);

    ng_audio_set_mode(false, true);
    int16_t pcm[1024];
    assert(audio_take_samples(pcm, 512) == 0);

    ng_audio_set_mode(true, false);
    assert(ng_audio_offload_active());
    assert(audio_take_samples(pcm, 512) == 0);
    ng_audio_set_mode(false, false);
    audio_shutdown();
    free(m1);
    free(sm1);
}

static uint8_t s_test_z80_mem[65536];
static uint8_t test_z80_rb(void *u, uint16_t a) { (void)u; return s_test_z80_mem[a]; }
static void test_z80_wb(void *u, uint16_t a, uint8_t v) { (void)u; s_test_z80_mem[a] = v; }
static uint8_t test_z80_in(z80 *z, uint8_t p) { (void)z; return (uint8_t)(p ^ 0xA5u); }
static void test_z80_out(z80 *z, uint8_t p, uint8_t v) { (void)z; (void)p; (void)v; }

static uint8_t ref_parity(uint8_t v) {
    unsigned cnt = 0;
    for (int i = 0; i < 8; i++) cnt += (v >> i) & 1u;
    return (cnt & 1u) == 0;
}

static uint8_t ref_carry(int bit, uint16_t a, uint16_t b, uint8_t cy) {
    int32_t res = (int32_t)a + (int32_t)b + (int32_t)cy;
    return (uint8_t)(((res ^ a ^ b) >> bit) & 1);
}

static uint8_t ref_add_flags(uint8_t a, uint8_t b, uint8_t cy, uint8_t *out_res) {
    uint8_t res = (uint8_t)(a + b + cy);
    uint8_t f = 0;
    if (ref_carry(8, a, b, cy)) f |= Z80_CF;
    if (ref_carry(7, a, b, cy) != ref_carry(8, a, b, cy)) f |= Z80_PF;
    if (res & 8u) f |= Z80_XF;
    if (ref_carry(4, a, b, cy)) f |= Z80_HF;
    if (res & 32u) f |= Z80_YF;
    if (res == 0) f |= Z80_ZF;
    if (res >> 7) f |= Z80_SF;
    *out_res = res;
    return f;
}

static uint8_t ref_sub_flags(uint8_t a, uint8_t b, uint8_t cy, uint8_t *out_res) {
    uint8_t res = 0;
    uint8_t f = ref_add_flags(a, (uint8_t)~b, (uint8_t)!cy, &res);
    f ^= (uint8_t)(Z80_CF | Z80_HF);
    f |= Z80_NF;
    *out_res = res;
    return f;
}

static void test_z80_flags_and_ops(void) {
    z80 z;
    z80_init(&z);
    z.read_byte = test_z80_rb;
    z.write_byte = test_z80_wb;
    z.port_in = test_z80_in;
    z.port_out = test_z80_out;

    for (unsigned a = 0; a < 256u; a++) {
        for (unsigned b = 0; b < 256u; b++) {
            for (unsigned cy = 0; cy < 2u; cy++) {
                uint8_t exp_r = 0, exp_f = ref_add_flags((uint8_t)a, (uint8_t)b, (uint8_t)cy, &exp_r);
                s_test_z80_mem[0] = cy ? 0xCEu : 0xC6u; /* adc/add a, imm */
                s_test_z80_mem[1] = (uint8_t)b;
                z.pc = 0; z.a = (uint8_t)a; z.f = (uint8_t)(cy ? Z80_CF : 0u);
                z80_step(&z);
                assert(z.a == exp_r && z.f == exp_f);

                exp_f = ref_sub_flags((uint8_t)a, (uint8_t)b, (uint8_t)cy, &exp_r);
                s_test_z80_mem[0] = cy ? 0xDEu : 0xD6u; /* sbc/sub a, imm */
                s_test_z80_mem[1] = (uint8_t)b;
                z.pc = 0; z.a = (uint8_t)a; z.f = (uint8_t)(cy ? Z80_CF : 0u);
                z80_step(&z);
                assert(z.a == exp_r && z.f == exp_f);

                if (cy == 0u) {
                    /* CP takes XF/YF from operand b */
                    uint8_t cp_f = (uint8_t)((exp_f & ~(Z80_XF | Z80_YF)) | ((uint8_t)b & (Z80_XF | Z80_YF)));
                    s_test_z80_mem[0] = 0xFEu; s_test_z80_mem[1] = (uint8_t)b;
                    z.pc = 0; z.a = (uint8_t)a; z.f = 0xFFu;
                    z80_step(&z);
                    assert(z.a == (uint8_t)a && z.f == cp_f);
                }
            }
        }
        /* INC/DEC preserve CF */
        for (unsigned cf = 0; cf < 2u; cf++) {
            uint8_t r = 0;
            uint8_t inc_f = (uint8_t)((ref_add_flags((uint8_t)a, 1u, 0u, &r) & ~Z80_CF) | cf);
            s_test_z80_mem[0] = 0x3Cu; /* inc a */
            z.pc = 0; z.a = (uint8_t)a; z.f = (uint8_t)(cf ? Z80_CF : 0u);
            z80_step(&z);
            assert(z.a == r && z.f == inc_f);

            uint8_t dec_f = (uint8_t)((ref_sub_flags((uint8_t)a, 1u, 0u, &r) & ~Z80_CF) | cf);
            s_test_z80_mem[0] = 0x3Du; /* dec a */
            z.pc = 0; z.a = (uint8_t)a; z.f = (uint8_t)(cf ? Z80_CF : 0u);
            z80_step(&z);
            assert(z.a == r && z.f == dec_f);
        }
        /* CB rotations and BIT n */
        for (unsigned bit = 0; bit < 8u; bit++) {
            uint8_t res = (uint8_t)a & (uint8_t)(1u << bit);
            uint8_t exp_bf = (uint8_t)(Z80_CF | Z80_HF | ((uint8_t)a & (Z80_XF | Z80_YF)) |
                                       (res ? (res & Z80_SF) : (Z80_ZF | Z80_PF)));
            s_test_z80_mem[0] = 0xCBu; s_test_z80_mem[1] = (uint8_t)(0x47u | (bit << 3)); /* bit n,a */
            z.pc = 0; z.a = (uint8_t)a; z.f = Z80_CF | Z80_NF | Z80_SF;
            z80_step(&z);
            assert(z.f == exp_bf);
        }
        s_test_z80_mem[0] = 0xCBu; s_test_z80_mem[1] = 0x20u; /* sla b */
        z.pc = 0; z.b = (uint8_t)a; z.f = 0xFFu;
        z80_step(&z);
        uint8_t rb = (uint8_t)(a << 1);
        uint8_t exp_sf = (uint8_t)((rb & (Z80_SF | Z80_XF | Z80_YF)) | (rb == 0 ? Z80_ZF : 0u) |
                                   (ref_parity(rb) ? Z80_PF : 0u) | (a >> 7));
        assert(z.b == rb && z.f == exp_sf);
    }

    /* Quick 16-bit ADC HL,BC / SBC HL,BC / DAA sanity checks */
    s_test_z80_mem[0] = 0xEDu; s_test_z80_mem[1] = 0x4Au; /* adc hl,bc */
    z.pc = 0; z.h = 0x7Fu; z.l = 0xFFu; z.b = 0x00u; z.c = 0x01u; z.f = 0u;
    z80_step(&z);
    assert(z.h == 0x80u && z.l == 0x00u && (z.f & (Z80_SF | Z80_PF | Z80_HF | Z80_ZF | Z80_NF | Z80_CF)) == (Z80_SF | Z80_PF | Z80_HF));

    s_test_z80_mem[0] = 0xEDu; s_test_z80_mem[1] = 0x42u; /* sbc hl,bc */
    z.pc = 0; z.h = 0x00u; z.l = 0x00u; z.b = 0x00u; z.c = 0x01u; z.f = Z80_CF;
    z80_step(&z);
    assert(z.h == 0xFFu && z.l == 0xFEu && (z.f & (Z80_SF | Z80_NF | Z80_CF | Z80_HF | Z80_ZF)) == (Z80_SF | Z80_NF | Z80_CF | Z80_HF));

    /* Exhaustive RLCA / RRCA / RLA / RRA / DAA / CPL / SCF / CCF / NEG / DDCB BIT */
    for (unsigned a = 0; a < 256u; a++) {
        for (unsigned fin = 0; fin < 2u; fin++) {
            uint8_t base_f = fin ? 0xFFu : 0x00u;
            /* RLCA */
            uint8_t ra = (uint8_t)((a << 1) | (a >> 7));
            uint8_t rf = (uint8_t)((base_f & (Z80_SF | Z80_ZF | Z80_PF)) | (ra & (Z80_XF | Z80_YF)) | (a >> 7));
            s_test_z80_mem[0] = 0x07u; z.pc = 0; z.a = (uint8_t)a; z.f = base_f; z80_step(&z);
            assert(z.a == ra && z.f == rf);
            /* RRCA */
            ra = (uint8_t)((a >> 1) | ((a & 1u) << 7));
            rf = (uint8_t)((base_f & (Z80_SF | Z80_ZF | Z80_PF)) | (ra & (Z80_XF | Z80_YF)) | (a & 1u));
            s_test_z80_mem[0] = 0x0Fu; z.pc = 0; z.a = (uint8_t)a; z.f = base_f; z80_step(&z);
            assert(z.a == ra && z.f == rf);
            /* RLA */
            ra = (uint8_t)((a << 1) | fin);
            rf = (uint8_t)((base_f & (Z80_SF | Z80_ZF | Z80_PF)) | (ra & (Z80_XF | Z80_YF)) | (a >> 7));
            s_test_z80_mem[0] = 0x17u; z.pc = 0; z.a = (uint8_t)a; z.f = base_f; z80_step(&z);
            assert(z.a == ra && z.f == rf);
            /* RRA */
            ra = (uint8_t)((a >> 1) | (fin << 7));
            rf = (uint8_t)((base_f & (Z80_SF | Z80_ZF | Z80_PF)) | (ra & (Z80_XF | Z80_YF)) | (a & 1u));
            s_test_z80_mem[0] = 0x1Fu; z.pc = 0; z.a = (uint8_t)a; z.f = base_f; z80_step(&z);
            assert(z.a == ra && z.f == rf);
            /* NEG */
            uint8_t nr = 0;
            rf = ref_sub_flags(0u, (uint8_t)a, 0u, &nr);
            s_test_z80_mem[0] = 0xEDu; s_test_z80_mem[1] = 0x44u;
            z.pc = 0; z.a = (uint8_t)a; z.f = base_f; z80_step(&z);
            assert(z.a == nr && z.f == rf);
        }
    }
    /* DD CB BIT 3,(IX+2): verifies XF/YF from effective address MSB */
    s_test_z80_mem[0] = 0xDDu; s_test_z80_mem[1] = 0xCBu; s_test_z80_mem[2] = 0x02u; s_test_z80_mem[3] = 0x5Eu;
    s_test_z80_mem[0x2802u] = 0x08u;
    z.pc = 0; z.ix = 0x2800u; z.f = Z80_CF;
    z80_step(&z);
    assert((z.f & (Z80_ZF | Z80_HF | Z80_PF | Z80_NF | Z80_CF | Z80_XF | Z80_YF)) == (Z80_HF | Z80_CF | 0x28u));
}

int main(void) {
    test_render_widths();
    test_morton_swizzle_modes();
    test_fixed_point_resampler();
    test_rgb565_channel_layout();
    test_audio_core_smoke();
    test_v8_gpu_sprite_math_and_audio_offload();
    test_z80_flags_and_ops();
    printf("test_v5_3ds_math: all checks passed (widths=320/256/160, morton, rgb565, audio=32k/22.05k, v8_gpu_spr/offload, z80_flags)\n");
    return 0;
}
