/*
 * main_3ds.c — libctru entry point and 64 MiB heap split for Old 3DS.
 *
 * ROMs are read from SD; no ROM or generated game data is packaged here.
 */
#include "../game.h"
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef MSLUG_HAVE_RECOMP
extern const ng_func_entry_t ng_recomp_table[];
extern const size_t ng_recomp_count;
#endif

#define MSLUG_SD_ROOT "sdmc:/3ds/MetalSlug-Old3DS"
#define MSLUG_ROM_DIR MSLUG_SD_ROOT "/roms"

/*
 * libctru's default __system_allocateHeaps splits RAM 50/50 up to 32 MiB linear,
 * leaving only ~20.6 MiB for malloc in 64 MiB CIA mode. Because C-ROM lives in
 * regular malloc in V5, reserve 6 MiB for linear RAM (LCD, PICA, NDSP, OpenDSP)
 * and give the entire remainder to the application heap.
 */
extern char *fake_heap_start;
extern char *fake_heap_end;
extern u32 __ctru_heap, __ctru_heap_size, __ctru_linear_heap, __ctru_linear_heap_size;

void __system_allocateHeaps(void) {
    Handle reslimit = 0;
    s64 max_commit = 0, current_commit = 0;
    ResourceLimitType type = RESLIMIT_COMMIT;
    Result result = svcGetResourceLimit(&reslimit, CUR_PROCESS_HANDLE);
    if (R_SUCCEEDED(result)) {
        result = svcGetResourceLimitLimitValues(&max_commit, reslimit, &type, 1);
        if (R_SUCCEEDED(result))
            result = svcGetResourceLimitCurrentValues(&current_commit, reslimit, &type, 1);
        svcCloseHandle(reslimit);
    }
    /* Pre-main: no filesystem or console exists yet. Do not cast a failed,
     * negative or out-of-range resource-limit result into an allocation. */
    const s64 available = max_commit - current_commit;
    u32 remaining = 26u << 20;
    if (R_SUCCEEDED(result) && available > 0 && available <= 0x10000000LL)
        remaining = (u32)available & ~0xFFFu;
    u32 linear_sz = 6u << 20;
    if (linear_sz > remaining / 2u)
        linear_sz = (remaining / 2u) & ~0xFFFu;
    __ctru_linear_heap_size = linear_sz;
    __ctru_heap_size = remaining - linear_sz;

    if (R_FAILED(svcControlMemory(&__ctru_heap, OS_HEAP_AREA_BEGIN, 0x0,
                                  __ctru_heap_size, MEMOP_ALLOC,
                                  (MemPerm)(MEMPERM_READ | MEMPERM_WRITE))))
        svcBreak(USERBREAK_PANIC);
    if (R_FAILED(svcControlMemory(&__ctru_linear_heap, 0x0, 0x0,
                                  __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR,
                                  (MemPerm)(MEMPERM_READ | MEMPERM_WRITE))))
        svcBreak(USERBREAK_PANIC);

    mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
    fake_heap_start = (char *)__ctru_heap;
    fake_heap_end = fake_heap_start + __ctru_heap_size;
}

static bool s_diag_ready;
void mslug_diag(const char *stage) {
    fprintf(stderr, "[v6] %s\n", stage);
    fflush(stderr);
    if (s_diag_ready) {
        printf("%s\n", stage);
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
}

static bool use_legacy_rgba8_screen(void) {
    return access(MSLUG_SD_ROOT "/video-rgba8.flag", F_OK) == 0 ||
           access(MSLUG_SD_ROOT "/video-v3.flag", F_OK) == 0 ||
           access(MSLUG_SD_ROOT "/video-fast-swizzle.flag", F_OK) == 0 ||
           access(MSLUG_SD_ROOT "/video-linear.flag", F_OK) == 0;
}

static void init_lcd_single_bottom(bool rgba8_mode) {
    const GSPGPU_FramebufferFormat fmt = rgba8_mode ? GSP_BGR8_OES : GSP_RGB565_OES;
    const size_t bpp = rgba8_mode ? 3u : 2u;
    gfxInit(fmt, fmt, false);
    gfxSet3D(false);
    gfxSetDoubleBuffering(GFX_BOTTOM, false);

    u16 w = 0, h = 0;
    u8 *bot = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &w, &h);
    if (bot && w && h) {
        memset(bot, 0, (size_t)w * h * bpp);
        gfxFlushBuffers();
        gfxScreenSwapBuffers(GFX_BOTTOM, false);
    }
}

static aptHookCookie s_core1_apt_cookie;
static u32 s_core1_granted_pct = 30;
static bool s_core1_hook_registered;

static void core1_apt_hook(APT_HookType hook, void *param) {
    (void)param;
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONEXIT) {
        if (s_core1_granted_pct > 30u)
            (void)APT_SetAppCpuTimeLimit(30u);
    } else if (hook == APTHOOK_ONRESTORE) {
        if (s_core1_granted_pct > 30u)
            (void)APT_SetAppCpuTimeLimit(s_core1_granted_pct);
    }
}

static void init_core1_cpu_limit(void) {
    static const u32 k_try[] = { 75u, 70u, 60u, 50u, 40u, 30u, 25u, 20u };
    u32 target = 75u;
    if (access(MSLUG_SD_ROOT "/core1-30.flag", F_OK) == 0)
        target = 30u;
    else if (access(MSLUG_SD_ROOT "/core1-80.flag", F_OK) == 0)
        target = 80u;

    Result core1_res = APT_SetAppCpuTimeLimit(target);
    for (size_t i = 0; R_FAILED(core1_res) && i < sizeof(k_try) / sizeof(k_try[0]); i++) {
        if (k_try[i] < target)
            core1_res = APT_SetAppCpuTimeLimit(k_try[i]);
    }
    u32 core1_pct = 0;
    APT_GetAppCpuTimeLimit(&core1_pct);
    s_core1_granted_pct = core1_pct ? core1_pct : 30u;
    if (s_core1_granted_pct > 30u) {
        aptHook(&s_core1_apt_cookie, core1_apt_hook, NULL);
        s_core1_hook_registered = true;
    }
    fprintf(stderr, "[startup] core1_limit_req=%lu actual=%lu result=0x%08lx\n",
            (unsigned long)target, (unsigned long)core1_pct, (unsigned long)core1_res);
}

int main(void) {
    (void)mkdir(MSLUG_SD_ROOT, 0777);
    (void)mkdir(MSLUG_ROM_DIR, 0777);

    /* Keep startup and runtime errors available after exiting the app. */
#ifndef MSLUG_BUILD_VARIANT
#define MSLUG_BUILD_VARIANT "v9.1"
#endif

    FILE *log = freopen(MSLUG_SD_ROOT "/port.log", "a", stderr);
    if (log)
        setvbuf(stderr, NULL, _IOLBF, 0);
    fprintf(stderr, "\nMetal Slug Old 3DS %s start\n", MSLUG_BUILD_VARIANT);

    /* Keep the NDSP worker (priority 0x18) runnable on Old 3DS core 0. */
    Result priority_result = svcSetThreadPriority(CUR_THREAD_HANDLE, 0x30);
    fprintf(stderr, "[startup] main_thread_priority=0x30 result=0x%08lx\n",
            (unsigned long)priority_result);

    const bool hud_off = access(MSLUG_SD_ROOT "/hud-off.flag", F_OK) == 0;
    const bool quiet_boot = hud_off || access(MSLUG_SD_ROOT "/quiet-logs.flag", F_OK) == 0;
    mslug_diag("1. Aplicativo iniciado");
    mslug_diag("2. Sistema de arquivos iniciado");
    mslug_diag(log ? "3. Logger iniciado" : "3. ERRO: logger indisponivel");
    mslug_diag("4. Memoria inicializada");
    const bool rgba8_mode = use_legacy_rgba8_screen();
    if (!quiet_boot)
        mslug_diag("LCD: iniciando");
    init_lcd_single_bottom(rgba8_mode);
    if (!hud_off) {
        consoleInit(GFX_BOTTOM, NULL);
        s_diag_ready = true;
        mslug_diag("Console inicializado");
    }

    init_core1_cpu_limit();

    static char arg0[] = "MetalSlug-Old3DS";
    static char arg1[] = "--rom-path";
    static char rom_dir[] = MSLUG_ROM_DIR;
    static char arg_frames[] = "--frames";
    static char arg_input[] = "--input";
    static char bench_frames[] = "480";
    static char mission_frames[16] = "2400";
    static char mission_input[] = MSLUG_SD_ROOT "/mission-test.txt";
    static char *argv[] = {arg0, arg1, rom_dir, NULL, NULL, NULL, NULL, NULL};
    int argc = 3;
    if (access(MSLUG_SD_ROOT "/bench.flag", F_OK) == 0) {
        argv[argc++] = arg_frames;
        argv[argc++] = bench_frames;
    } else if (access(mission_input, R_OK) == 0) {
        FILE *ff = fopen(MSLUG_SD_ROOT "/mission-frames.txt", "r");
        if (ff) {
            unsigned long custom_frames = 0;
            if (fscanf(ff, "%lu", &custom_frames) == 1 && custom_frames >= 60ul && custom_frames <= 200000ul)
                snprintf(mission_frames, sizeof(mission_frames), "%lu", custom_frames);
            fclose(ff);
        }
        argv[argc++] = arg_frames;
        argv[argc++] = mission_frames;
        argv[argc++] = arg_input;
        argv[argc++] = mission_input;
    }

#ifdef MSLUG_HAVE_RECOMP
    int result = ng_main(argc, argv, &k_mslug, ng_recomp_table, ng_recomp_count);
#else
    int result = ng_main(argc, argv, &k_mslug, NULL, 0);
#endif

    if (result) { mslug_diag("ERRO: inicializacao falhou. Veja port.log"); svcSleepThread(5000000000LL); }
    if (s_core1_hook_registered) {
        aptUnhook(&s_core1_apt_cookie);
        s_core1_hook_registered = false;
    }
    fprintf(stderr, "Metal Slug Old 3DS exit: %d\n", result);
    fflush(stderr);
    gfxExit();
    return result;
}
