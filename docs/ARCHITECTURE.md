# System Architecture / Arquitetura do Sistema — Metal Slug Native Old 3DS

> Detailed technical overview of the subsystems adapted for the Old Nintendo 3DS (`64 MiB` `SystemMode`, `6 MiB` VRAM, dual-core ARM11 MPCore @ `268 MHz`, PICA200 GPU, hardware DSP).

---

## 1. ARM11 MPCore & Memory Budget / Arquitetura ARM11 e Orçamento de Memória

- **Target CPU:** ARMv6K (`-march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -mword-relocations`).
- **Core Assignment:**
  - **Core 0:** Main Neo Geo game loop (recompiled Motorola 68000, LSPC sprite/FIX scene builder, Citro2D/PICA200 command submission, HID input, APT lifecycle).
  - **Core 1 (`APT_SetAppCpuTimeLimit(75)` when supported by firmware):** Dedicated audio synthesis and NDSP worker thread (`audio_worker_main` pinned to core 1, fallback `-2`). Configurable via `core1-30.flag`, `core1-80.flag`, or `audio-core0.flag`.
- **Old 3DS `64 MiB` `MEMREGION_APPLICATION` Split (`src/3ds/main_3ds.c`):**
  - Linear heap (`__ctru_linear_heap_size`) explicitly reserved at **`6 MiB`** (`6,291,456 B`) for LCD framebuffers, Citro2D VBO/IBO, sprite/FIX atlases, and NDSP audio buffers.
  - Application heap (`malloc`): **`~46 MiB`** (`48,234,496 B`), holding `201-p1.p1` (`2 MiB`), streamed `C-ROM` (`16 MiB`), `V-ROM` (`8 MiB`), `S-ROM`/`M1`/`BIOS`, leaving **`~17.9 MiB`** (`~18.8 MB`) heap free during gameplay.
  - VRAM (`6 MiB`): holds the Citro2D framebuffer target + depth buffer (`576,000 B`) and the optional static `V9.2` bezel atlas (`65,536 B`).

---

## 2. Motorola 68000 Static Recompilation / Recompilação Estática 68000

- **Build-time Generator (`mslug_recomp` / `neogeorecomp/tools/m68krecomp/recomp.c`):**
  - Reads the user-supplied `201-p1.p1` (`2 MiB` byte-swapped into two `1 MiB` banks mapped at `$000000` and `$200000` per `src/game.c`) and emits 16 C translation units (`recomp_00.c`..`recomp_15.c`) plus `recomp_table.c` and `recomp_common.h`.
  - Supports **hot/cold block splitting (`--hot`)**: frequently hit entry points go into the `-O2` unit while cold paths go into `-Os` + `-flto=auto`, keeping ARM11 `.text` at **`~10.2 MiB`** (`10,225,836 B` in V9.1) to fit comfortably inside the 64 MiB RAM budget alongside ROMs.
- **Runtime Dispatch (`neogeorecomp/src/exec.c`) & Fallback:**
  - Page-mapped indirect jump table (`3,870` dispatch pages, `33,679` entry points) executes native ARM11 functions for recompiled 68k basic blocks.
  - Rare unvisited jump targets or edge instructions fall back seamlessly to the **Musashi** M68K interpreter (`m68k_execute` / `m68kcpu.c`), verified byte-for-byte via desktop `--verify` (`14+ million` blocks checked, `0` mismatches).

---

## 3. Z80 Sound CPU Static Recompiler / Recompilador Estático Z80

- **Build-time Generator (`src/z80recomp.c` -> `mslug_z80recomp`):**
  - Reads `201-m1.m1` (the `32 KiB` sound CPU window) at build time and emits `z80_recomp_mslug.inc` containing direct C translations for basic blocks (`FLOW_JP`, `FLOW_CALL`, `FLOW_RET`, `FLOW_DJNZ`, `CB`/`ED`/`DD`/`FD` prefixes) with FNV-1a verification against loaded M1 ROM bytes.
  - Preserves exact Z80 cycle accounting, interrupt (`IRQ`) and non-maskable interrupt (`NMI`) checks between blocks.
- **Fallback:** Whenever execution leaves the recompiled static region (e.g., BIOS startup in `sm1.sm1`, `HALT`, post-`EI`, or runtime-disabled via `z80-interp.flag`), execution transfers transparently to `z80_step` (`neogeorecomp/ext/z80/z80.c`) without losing register or timing parity.

---

## 4. PICA200 & Citro2D Video Pipeline / Vídeo PICA200 e Citro2D

- **Why Citro2D (`V9.1-HardwareFix` default) over direct Citro3D (`V9`):**
  - Direct raw `C3D_FrameBegin(C3D_FRAME_NONBLOCK)` with `GPU_RB_RGB565` and `depthFmt=-1` stalled PICA200 hardware (`irq_psc0=1 irq_p3d=0 irq_ppf=2`) from frame 3 onward on physical Old 3DS units, even though Azahar did not reproduce the stall.
  - **`VIDEO_GPU_SPRITES` (Citro2D default)** uses `C2D_Init(7424u)`, `C2D_Prepare()`, `C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT)` (`GPU_RB_RGBA8` + `GPU_RB_DEPTH16`), and a `1024×512` `GPU_RGBA5551` sprite tile atlas + `512×256` `GPU_RGBA5551` FIX atlas in linear memory with dirty-row cache flushing (`GSPGPU_FlushDataCache`) and `1:1` nearest-neighbor output (`320×224` centered at `x=40, y=8`).
- **Static Bezel (`V9.2`):**
  - 4 opaque `RGB565` edge strips (`400×8` top/bottom, `40×224` left/right) packed by `tex3ds` into a `64×512` VRAM atlas (`64 KiB`) replace the 4 solid black `C2D_DrawRectSolid` margin quads without touching the `320×224` game center or increasing object count.
- **Fallback & Experimental Modes:**
  - `sw-sprites.flag` selects software tile composition into a `512×256 RGB565` texture (`VIDEO_LINEAR_TEXTURE`).
  - `video-c3d-exp.flag` exposes the experimental direct Citro3D path (`mslug_video.v.pica` + `GPU_SHORT` contiguous slab + disabled `EarlyDepthTest`), strictly opt-in.

---

## 5. YM2610 (`ymfm`) & OpenDSP / NDSP Audio

- **YM2610 Synthesis (`neogeorecomp/src/ym2610.cpp`, `ext/ymfm/`):**
  - Synthesizes OPNB FM (4 channels), SSG (3 square/noise channels), ADPCM-A (6 channels), and ADPCM-B (1 channel) using Neo Geo native clock (`500000/9 Hz` ≈ `55,555.56 Hz`).
  - Optimized for ARM11 with precomputed SSG integer reciprocals, active-channel bitmasking (skipping silent slots), contiguous ADPCM channel loops, and optional half-rate mode (`ym-half.flag`).
- **Core 1 Offload & NDSP Output (`src/3ds/audio_ndsp.c`, `neogeorecomp/src/audio.c`):**
  - Core 0 submits YM2610 register writes and PCM jobs through a lock-free SPSC queue to Core 1, which synthesizes and polyphase-resamples directly to **`22050 Hz` stereo** (or `32728 Hz` via `audio-32728.flag` / `profile-audio-quality.flag`) across `32` `ndspWaveBuf` blocks (`1024` frames max capacity, `368`-frame submission chunks).
  - Supports **OpenDSP** (BSD-2-Clause, [`LICENSES/OpenDSP.txt`](../LICENSES/OpenDSP.txt)) with [`dspHook`](../src/3ds/audio_ndsp.c) sleep/wakeup coordination and `LightLock` quiescing when entering/leaving the 3DS HOME Menu, plus `dsp-original.flag` fallback for `sdmc:/3ds/dspfirm.cdc`.

---

## Resumo em Português (Arquitetura)

- **ARM11 MPCore (`268 MHz`, sem overclock):** Core 0 executa 68000 recompilado + cena LSPC + submissão Citro2D + HID; Core 1 (`75%` via APT) sintetiza YM2610 e alimenta `OpenDSP`/`NDSP` via fila SPSC sem alocações em gameplay. O orçamento de `64 MiB` reserva `6 MiB` de RAM linear e ~`46 MiB` de heap (`~17,9 MiB` livres em jogo).
- **Motorola 68000:** `mslug_recomp` gera 16 unidades C com separação *hot/cold* (`-O2`/`-Os` + LTO) a partir da `201-p1.p1` do usuário e fallback contínuo no Musashi.
- **Z80:** `mslug_z80recomp` recompila estaticamente o driver `201-m1.m1` com verificação FNV-1a, controle exato de NMI/IRQ e fallback para `z80_step`.
- **PICA200 + Citro2D:** Padrão `V9.1-HardwareFix` (`320×224` Pixel Perfect `1:1`, `FS=1`, double buffering e atlas `RGBA5551` com dirty-row flush), evitando o travamento físico `irq_p3d=0` do Citro3D direto; na `V9.2`, o bezel ocupa as 4 margens com apenas `64 KiB` de VRAM estática.
- **YM2610 + OpenDSP:** `ymfm` otimizado com recíprocos inteiros no SSG, máscara de canais ativos, reamostragem polifásica para `22050 Hz` estéreo no Core 1 e hooks `DSPHOOK_ONSLEEP`/`ONWAKEUP` para retorno seguro pelo Menu HOME.
