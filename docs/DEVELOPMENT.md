# Development History & Hardware Results / Histórico Técnico e Resultados

This port adapts [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) and NeoGeoRecomp to fit within the `64 MiB` application RAM, `6 MiB` VRAM, and `268 MHz` dual-core ARM11 MPCore budget of the original Nintendo 3DS without overclocking.

## Milestones / Marcos do Port

| Version | Summary / Resumo | Validation Status / Validação |
| --- | --- | --- |
| **V1–V4** | Initial ARMv6K recompilation bring-up, C-ROM streaming, 1,000-tile cache, RGB565 Morton upload (`1:1` `320×224`), linear `6 MiB` heap. | Linux `--verify` 19,000f; Azahar Old 3DS boot. |
| **V5–V6** | GPU/GX deadlock diagnosis on physical hardware (`irq_p3d=0`), fallback restoration to Citro2D (`C2D_Init` + `C2D_CreateScreenTarget`). | Physical Old 3DS display working (`0` GX stalls). |
| **V7–V8** | `320×224` Pixel Perfect `1:1`, double buffering, Z80 static recompiler (`src/z80recomp.c`), GPU sprite/FIX atlases, Core 1 `OpenDSP` SPSC audio offload, LTO (`10.2 MiB` `.text`). | Physical Old 3DS gameplay (`~59.2` sim FPS bursts, `FS=1`). |
| **V9** | M68000 hot/cold split (`--hot`), SSG integer reciprocals, experimental pure-Citro3D sprite renderer + adaptive frameskip. | Passed Azahar; **regressed on physical Old 3DS** (black screen + choppy audio from `C3D_FrameBegin` `irq_p3d=0` timeouts starting frame 3). |
| **V9.1 HardwareFix** *(Reference Baseline)* | Restored V8 Citro2D GPU Sprites, `FS=1`, and V8 present sync while keeping V9 68k/Z80/YM2610/SPSC optimizations (`video-c3d-exp.flag` kept strictly opt-in). | **Validated on physical Old 3DS** (extended session, `0` present failures). |
| **V9.2** | Added static VRAM pixel-art bezel (`400×240`, `64 KiB` VRAM, `bezel-off.flag`/`bezel-alt.flag`), `48×48` HOME icon, `256×128` HOME banner, and `dspHook` suspend/resume hardening. | Linux `ctest` + `--verify` (`14.05M` blocks) + Azahar 11-case QA matrix passed; physical Old 3DS HOME/gameplay check pending. |

---

## V9 vs V9.1 Physical Hardware Root Cause

- In the physical `V9` `port.log`, initialization (`Core 1 limit=75%`, `OpenDSP v1.2` `22050 Hz` stereo, M68k `33,679` entries, Z80) and Frame 0 finished cleanly, then Frame 3+ timed out every 2 s inside `C3D_FrameBegin(C3D_FRAME_NONBLOCK)` with `irq_psc0=1 irq_p3d=0 irq_ppf=2` (`185` failures across `480` sim frames). Each 2 s Core 0 stall caused `1:1` Core 1 audio underruns.
- Restoring the validated **Citro2D** backend (`GPU_RB_RGBA8` + `GPU_RB_DEPTH16` screen target) eliminated GX stalls completely on real hardware.

---

## Physical Old 3DS Session — V9.1 HardwareFix (Developer `port.log`)

| Metric | Value | Notes |
| --- | ---: | --- |
| Simulated frames | `90,354` | ~25+ minutes of active gameplay |
| Presented frames (`FS=1`) | `45,176` | ~1:2 vs simulated frames |
| Presentation failures | **`0`** | Zero GX / P3D timeouts |
| Average active frame period | **`17.327 ms`** | Estimated **`~57.7 FPS`** active simulation rate |
| Median / p95 / p99 frame period | `16.5 ms` / `25.5 ms` / `30 ms` | Measured via ARM11 system ticks |
| Free heap before cleanup | `18,850,336 B` | Out of ~46 MiB application heap |
| Free linear RAM before cleanup | `2,059,264 B` | Out of 6 MiB linear heap |
| Audio boot / runtime underruns | `6` / `386` | `0` PCM dropped; residual underruns still tracked |
| Exit code | **`0`** | Clean exit |

*Note: Global wall-clock FPS (`30.81`) reflects a large timestamp jump during system suspend/pause rather than active CPU speed. Full multi-mission endurance remains an open test item.*
