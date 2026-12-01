# Installation & Reproducible Build Guide / Guia de Instalação e Compilação

## Part 1 — Prerequisites on Linux / Pré-requisitos no Linux

1. **System packages (Ubuntu/Debian example):**
   ```sh
   sudo apt-get update
   sudo apt-get install -y git cmake ninja-build build-essential python3 python3-pil libsdl2-dev
   ```
2. **devkitPro / devkitARM (Nintendo 3DS toolchain):**
   Install `3ds-dev` via `dkp-pacman`:
   ```sh
   export DEVKITPRO=/opt/devkitpro
   export DEVKITARM=$DEVKITPRO/devkitARM
   export PATH="$DEVKITPRO/tools/bin:$DEVKITARM/bin:$PATH"
   ```
   Required tools: `arm-none-eabi-gcc`, `libctru`, `citro2d`, `citro3d`, `picasso`, `tex3ds`, `3dsxtool`, `bannertool`, `makerom`.
3. **(Optional, recommended) OpenDSP (`libopendsp.a`):**
   Allows audio playback on physical 3DS consoles without needing a dumped `sdmc:/3ds/dspfirm.cdc` (`BSD 2-Clause`, see [LICENSES/OpenDSP.txt](../LICENSES/OpenDSP.txt)):
   ```sh
   git clone https://github.com/Cellenseres/OpenDSP.git /tmp/OpenDSP
   git -C /tmp/OpenDSP apply /path/to/MetalSlug-Old3DS/patches/opendsp-0001-mailbox-not-touched-while-the-DSP-sleeps.patch
   make -C /tmp/OpenDSP/library
   export MSLUG_OPENDSP_INCLUDE_DIR=/tmp/OpenDSP/library/include
   export MSLUG_OPENDSP_LIBRARY=/tmp/OpenDSP/library/lib/libopendsp.a
   ```
   If omitted, the 3DS build automatically falls back to standard `libctru` `ndspInit()` (requires `sdmc:/3ds/dspfirm.cdc` on physical hardware).

---

## Part 2 — Clone, Patch Submodules, and Prepare ROMs / Clonagem, Patches e ROMs

1. Clone recursively and apply the reviewed 3DS modifications to `neogeorecomp`, `ext/ymfm`, and `ext/z80`:
   ```sh
   git clone --recursive https://github.com/Yagami-Murakami/MetalSlug-Old3DS.git
   cd MetalSlug-Old3DS
   ./scripts/apply_patches.sh
   ```
2. Supply your own legally dumped MAME sets `mslug.zip` and `neogeo.zip`. Validate CRCs and stage all 13 files using [`scripts/stage_roms.py`](../scripts/stage_roms.py):
   ```sh
   python3 scripts/stage_roms.py --game-zip /path/to/mslug.zip --bios-zip /path/to/neogeo.zip --output ./roms
   ```
   Exact sizes and CRC32/SHA-256 reference sums are listed in [`V9.1-ROM-SHA256SUMS.txt`](V9.1-ROM-SHA256SUMS.txt) and [`game-notes.md`](game-notes.md). Note that `201-p1.p1` is `2 MiB` on disk and `src/game.c` maps its two `1 MiB` (`1,048,576 B`) halves into the 68000 `$200000` and `$000000` banks.

---

## Part 3 — Build from Scratch (Linux Host + Old 3DS `.3dsx` / `.cia`)

### Option A — Single Reproducible Command (`scripts/build_old3ds.sh`)

For the physically validated **`V9.1-HardwareFix`** baseline (Title ID `0xD35A1`):
```sh
./scripts/build_old3ds.sh --rom-dir ./roms --verify-frames 1801
```
Output binaries are written locally to `dist/MetalSlug-Old3DS-v9.1-HardwareFix.3dsx` and `dist/MetalSlug-Old3DS-v9.1-HardwareFix.cia`. Use `--debug` for the Diagnostic build (`0xD35A2`).

### Option B — Manual Two-Stage CMake Commands

1. **Stage 1 — Linux host build (generates `build-host/generated/` & Musashi opcode table, runs tests):**
   ```sh
   cmake -S . -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Release -DMSLUG_ROM_DIR="$PWD/roms" -DNEOGEORECOMP_BUILD_TESTS=ON
   cmake --build build-host -j"$(nproc)"
   ctest --test-dir build-host --output-on-failure
   ```
2. **Stage 2 — Old 3DS ARM11 cross-compilation (`V9.1` or `V9.2`):**
   ```sh
   cmake -S 3ds -B build-3ds -G Ninja \
     -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake" \
     -DMSLUG_GENERATED_DIR="$PWD/build-host/generated" \
     -DMSLUG_MUSASHI_GENERATED_DIR="$PWD/build-host/neogeorecomp_build/musashi_gen" \
     -DMSLUG_OPENDSP_INCLUDE_DIR="$MSLUG_OPENDSP_INCLUDE_DIR" \
     -DMSLUG_OPENDSP_LIBRARY="$MSLUG_OPENDSP_LIBRARY" \
     -DMSLUG_BUILD_VARIANT="v9.2" \
     -DMSLUG_PACKAGE_BASENAME="MetalSlug-Old3DS-v9.2"
   cmake --build build-3ds -j"$(nproc)"
   ```
   (Pass `-DMSLUG_BANNER_AUDIO="$PWD/..."` only if you want an optional short PCM16 mono `.wav` instead of the generated minimal silent banner audio.)

---

## Part 4 — SD Card Setup & Installation / Preparo do Cartão SD e Instalação

1. Copy the locally built `.3dsx` and the 13 validated ROMs onto your Nintendo 3DS SD card:
   ```text
   sdmc:/3ds/MetalSlug-Old3DS/
     MetalSlug-Old3DS.3dsx
     roms/
       000-lo.lo
       201-c1.c1  201-c2.c2  201-c3.c3  201-c4.c4
       201-m1.m1  201-p1.p1  201-s1.s1
       201-v1.v1  201-v2.v2
       sfix.sfix  sm1.sm1    sp-s2.sp1
   ```
2. **To run via CIA (recommended for `64 MiB` mode and Core 1 stability):** install your locally generated `.cia` using FBI (`sdmc:/install/...cia`), then launch **Metal Slug** from the HOME Menu.
3. **To run via Homebrew Launcher:** open `sdmc:/3ds/MetalSlug-Old3DS/*.3dsx`.
4. **Controls (3DS -> Neo Geo):** D-Pad / Circle Pad = Joystick; `A`/`B`/`X`/`Y` = Neo Geo `A`/`B`/`C`/`D`; `L`/`R` = Coin/Service; `Start`/`Select` = Start/Coin. Bottom screen touch strip switches `[FULL SPD] | [BALANCED] | [AUD QUAL] | [HUD OFF]`.
5. **Clean first boot:** remove old `.flag` files from `sdmc:/3ds/MetalSlug-Old3DS/` before baseline tests. See [`V9.1-FLAGS.md`](V9.1-FLAGS.md) and [`V9.2-VISUAL.md`](V9.2-VISUAL.md) for optional flags (`bezel-off.flag`, `bezel-alt.flag`, `audio-v8-ndsp.flag`, `ym-half.flag`). Diagnostic logs are written to `sdmc:/3ds/MetalSlug-Old3DS/port.log`. Never attach ROMs, BIOS files, or generated C files to issue reports.
