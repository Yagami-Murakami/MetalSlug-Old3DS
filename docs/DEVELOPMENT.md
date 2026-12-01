# Development history / Histórico técnico

This port adapts the upstream PC static recompilation project for the memory and CPU budget of the original Nintendo 3DS.

## Architecture

- ARM11: statically recompiled Motorola 68000 and Z80 routines; fallback execution where necessary.
- PICA200: Citro2D sprite atlas and FIX layer composition; nearest-neighbor scaling, 320 × 224 at 1:1.
- Audio: YM2610 synthesis on Core 1, SPSC queues and OpenDSP/NDSP output.
- Local ROM validation and code generation; no overclock.

## Milestones

| Version | Change | Validation |
| --- | --- | --- |
| V5 | Graphics and audio optimization | Physical black-screen regression |
| V6 | Citro2D fallback and GX diagnostics | Working physical presentation |
| V7 | Pixel-perfect image and profiling | Physical gameplay |
| V8 | Z80 static recompilation, GPU sprites, audio offload and LTO | Working physical gameplay |
| V9 | Hot/cold 68000 compilation and experimental direct Citro3D | Passed Azahar, failed on physical hardware |
| V9.1 | Restored Citro2D while preserving compatible CPU/audio optimizations | Extended physical session |
| V9.2 | Decorative bezel and HOME Menu artwork | Planned/under validation |

The V9 physical log showed repeated two-second GX frame-begin timeouts. V9.1 restored the known working Citro2D path. Direct Citro3D is experimental and not the default.

## V9.1 physical session (developer-provided port.log)

| Metric | Value |
| --- | ---: |
| Simulated frames | 90,354 |
| Presented frames | 45,176 |
| Presentation failures | 0 |
| Average frame period | 17.327 ms |
| Median frame period | 16.5 ms |
| p95 frame period | 25.5 ms |
| p99 frame period | 30 ms |
| Reported wall-clock simulation FPS | 30.81 |
| Estimated active simulation rate from average period | 57.7 FPS |
| Free heap before cleanup | 18,850,336 bytes |
| Free linear memory before cleanup | 2,059,264 bytes |
| Boot / runtime audio underruns | 6 / 386 |
| PCM dropped | 0 |
| Exit code | 0 |

The wall-clock timer contains a large discontinuity consistent with a pause/suspension or timing issue. The active-rate estimate is not a guarantee of sustained performance. Full mission coverage is not established. Azahar benchmarks are kept separate from physical hardware results.

## Reproduction and contributions

The reviewed source import is pending. Future tests should use the same input scripts, compare versioned builds, identify the hardware model, document flags and include sanitized logs. Preserve the V9.1 baseline and test one change at a time.

Original project: https://github.com/sp00nznet/metalslug
