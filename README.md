<p align="center">
  <img src="assets/v9.2/banner.png" width="512" alt="Metal Slug Native — original HOME Menu artwork">
</p>

<h1 align="center">METAL SLUG NATIVE</h1>
<p align="center"><strong>Static recompilation for the original Nintendo 3DS</strong></p>

<p align="center">
  <a href="docs/V9.1-HardwareFix.md"><img src="https://img.shields.io/badge/Old_3DS-V9.1_HardwareFix-48613b?style=flat-square" alt="V9.1 HardwareFix"></a>
  <a href="docs/ARCHITECTURE.md"><img src="https://img.shields.io/badge/ARM11-PICA200-c89b42?style=flat-square" alt="ARM11 and PICA200"></a>
  <a href="docs/V9.2-VISUAL.md"><img src="https://img.shields.io/badge/Pixel_Perfect-320x224-48613b?style=flat-square" alt="320x224"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-657b83?style=flat-square" alt="MIT"></a>
</p>

<div align="center">

**English** · [Português (Brasil)](README.pt-BR.md)

[Demo](#physical-hardware-demo) · [Build](docs/INSTALLATION.md) · [Architecture](docs/ARCHITECTURE.md) · [Changelog](CHANGELOG.md) · [Contribute](CONTRIBUTING.md)

</div>

---

An unofficial, community-developed static recompilation port of Metal Slug (1996, Neo Geo MVS) for the original Nintendo 3DS (`ARM11 MPCore @ 268 MHz`, no overclock). Based on [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) and [NeoGeoRecomp](https://github.com/sp00nznet/neogeorecomp).

> **Bring-Your-Own-ROM source distribution:** This repository contains the reviewed source code, static recompilers, submodule patches, original UI artwork, and reproducible Linux build scripts. No commercial ROMs, BIOS files, ROM-derived C files, or compiled `.cia`/`.3dsx` binaries are distributed here.

## Physical hardware demo

The developer's 28.5-second recording shows the title screen, tutorial and gameplay on a **real original Nintendo 3DS**, with the decorative bezel and lower-screen performance HUD.

**[Demonstration gallery and GIF information](assets/demo/README.md)**

### V9.2 visual polish

| Military bezel | Alternate tactical bezel |
| :---: | :---: |
| ![Military bezel](assets/v9.2/bezel_default.png) | ![Tactical bezel](assets/v9.2/bezel_alt.png) |

<p align="center">
  <img src="assets/v9.2/icon.png" width="96" alt="HOME Menu icon">
  &nbsp;
  <img src="assets/v9.2/banner.png" width="384" alt="HOME Menu banner">
</p>

<p align="center"><em>Original interface artwork — not gameplay screenshots.</em></p>

The recording demonstrates the bezel on physical hardware. Extended V9.2 validation, including HOME Menu and audio testing, remains open. [V9.2 technical report](docs/V9.2-VISUAL.md).

## Highlights

- **Stable physical baseline (`V9.1-HardwareFix`):** Citro2D hardware-accelerated sprite & FIX composition, `320 × 224` Pixel Perfect `1:1` centered on `400 × 240`, double buffering, fixed `Frame Skip 1`, and Core 1 `OpenDSP/NDSP` audio.
- **Motorola 68000 ARM11 pipeline:** hot/cold code generation (`mslug_recomp --hot`), Musashi runtime fallback for rare/unvisited entries, and ARMv6K `-O2`/`-Os` + LTO.
- **Z80 sound CPU static recompiler:** [`src/z80recomp.c`](src/z80recomp.c) compiles the Neo Geo `201-m1.m1` driver statically with NMI checks and seamless `z80_step` fallback.
- **YM2610 & Core 1 audio offload:** optimized FM/SSG/ADPCM synthesis on `ymfm` running via an SPSC ring queue on Core 1 (`22050 Hz` stereo) through `OpenDSP` (`dspHook`-hardened suspend/resume) or standard `dspfirm.cdc`.
- **Optional `V9.2` presentation artwork:** original military arcade bezel (`400 × 240`, `64 KiB` VRAM via `tex3ds`, toggleable with `bezel-off.flag` / `bezel-alt.flag`), `48 × 48` HOME Menu icon, and `256 × 128` HOME banner.

## Physical Hardware Validation (`V9.1-HardwareFix` Reference)

| Metric | Physical hardware result |
| :--- | ---: |
| Simulated frames | **90,354** |
| Presented frames | **45,176** |
| Presentation failures | **0** |
| Average active frame period | **17.327 ms** |
| Estimated active simulation FPS | **~57.7** |
| Free heap | 18,850,336 B |
| Free linear RAM | 2,059,264 B |
| Audio underruns (boot / runtime) | 6 / 386 |

The session ended cleanly (`exit: 0`), without overclock. The active-rate estimate is based on the mean frame period; the wall-clock timer recorded a discontinuity. This is not a sustained 60 FPS claim. Audio improvements and full mission coverage remain open.

[Technical history](docs/DEVELOPMENT.md) · [System architecture](docs/ARCHITECTURE.md)

## Building from Source on Linux (Zero to 3DS)

> This is a source distribution, not a ready-to-play download. Supply your own dumps. An independent clean-clone build still needs confirmation.

1. Install Linux build tools (`git`, `cmake`, `ninja`, `gcc`/`g++`, `python3`, `libsdl2-dev`, Python `Pillow`) and **devkitPro / devkitARM** (`3ds-dev`: `libctru`, `citro2d`, `citro3d`, `picasso`, `tex3ds`, `3dsxtool`, `bannertool`, `makerom`).
2. Clone with submodules and apply the reviewed 3DS patches:
   ```sh
   git clone --recursive https://github.com/Yagami-Murakami/MetalSlug-Old3DS.git
   cd MetalSlug-Old3DS
   ./scripts/apply_patches.sh
   ```
3. Stage and verify your own MAME ROM sets (`mslug.zip` and `neogeo.zip`), build on Linux, run conformance tests, and compile Old 3DS packages locally:
   ```sh
   export DEVKITPRO=/opt/devkitpro
   ./scripts/build_old3ds.sh --game-zip /path/to/mslug.zip --bios-zip /path/to/neogeo.zip --verify-frames 1801
   ```
   Full step-by-step instructions (including optional `OpenDSP` build and SD card setup) are in [Installation & Build Guide](docs/INSTALLATION.md).

## Documentation Map

- [System Architecture (EN / PT-BR)](docs/ARCHITECTURE.md) — ARM11, PICA200, Citro2D, Z80, 68000, YM2610 & OpenDSP
- [Installation & Build Guide (EN / PT-BR)](docs/INSTALLATION.md) — Linux build, ROM staging, SD layout, troubleshooting
- [Development History & Physical Test Results (EN / PT-BR)](docs/DEVELOPMENT.md)
- [V9.1 HardwareFix Reference & A/B Variants](docs/V9.1-HardwareFix.md) · [Optional Flags](docs/V9.1-FLAGS.md) · [ROM Checksums](docs/V9.1-ROM-SHA256SUMS.txt)
- [V9.2 Visual Polish Report (EN / PT-BR)](docs/V9.2-VISUAL.md)
- [Publication Policy](docs/PUBLICATION.md)

## Credits and Licenses

- **Upstream static recompilation & NeoGeoRecomp:** [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) & [sp00nznet/neogeorecomp](https://github.com/sp00nznet/neogeorecomp) — MIT License ([`LICENSE`](LICENSE), [`LICENSES/neogeorecomp.txt`](LICENSES/neogeorecomp.txt)).
- **Musashi (68000 fallback/oracle):** Karl Stenerud — MIT License ([`LICENSES/Musashi.txt`](LICENSES/Musashi.txt)).
- **z80 (sound CPU fallback):** Nicolas Allemand (`superzazu/z80`) — MIT License ([`LICENSES/z80.txt`](LICENSES/z80.txt)).
- **ymfm (YM2610 synthesis):** Aaron Giles — BSD 3-Clause License ([`LICENSES/ymfm.txt`](LICENSES/ymfm.txt)).
- **OpenDSP (3DS DSP audio firmware):** Cellenseres — BSD 2-Clause License ([`LICENSES/OpenDSP.txt`](LICENSES/OpenDSP.txt)).
- **Nintendo Old 3DS port & hardware testing:** Yagami-Murakami, with AI-assisted development.

Metal Slug and Neo Geo are trademarks of SNK Corporation; Nintendo 3DS is a trademark of Nintendo. This is an unofficial fan preservation/technical port with no commercial ROMs, BIOS or ROM-derived executable code distributed.
