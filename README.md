<h1 align="center">Metal Slug Native</h1>

<p align="center"><strong>Static recompilation for the original Nintendo 3DS</strong><br>
ARM11 · PICA200 · No overclock</p>

<p align="center">
  <a href="docs/V9.1-HardwareFix.md"><img src="https://img.shields.io/badge/Old_3DS-Hardware_tested-48613b?style=flat-square" alt="Hardware tested"></a>
  <a href="docs/V9.2-VISUAL.md"><img src="https://img.shields.io/badge/Visual-V9.2-c89b42?style=flat-square" alt="V9.2 visual update"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-48613b?style=flat-square" alt="MIT license"></a>
  <a href="docs/PUBLICATION.md"><img src="https://img.shields.io/badge/ROMs-Bring_your_own-555555?style=flat-square" alt="Bring your own ROMs"></a>
</p>

<div align="center">

**English** · [Português (Brasil)](README.pt-BR.md)

</div>

<p align="center">
  <a href="assets/demo/old3ds-gameplay.gif"><img src="assets/demo/old3ds-gameplay.gif" width="400" alt="Metal Slug running on a physical Nintendo 3DS"></a>
</p>
<p align="center"><em>Real Old 3DS gameplay · V9.2 bezel · 28.5 s silent loop</em></p>

<div align="center">

[Overview](#-overview) · [Performance](#-real-hardware-performance) · [Installation](#-build--installation) · [Documentation](#-documentation) · [Contribute](CONTRIBUTING.md)

</div>

---

## 🎮 Overview

Metal Slug Native is an unofficial port of **Metal Slug (1996, Neo Geo MVS)** for the original Nintendo 3DS, based on [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) and [NeoGeoRecomp](https://github.com/sp00nznet/neogeorecomp).

The goal is to leverage the 268 MHz ARM11 and PICA200 GPU while preserving the game's original resolution, audio and gameplay, without overclocking. The recording above is real console footage, not an emulator render.

> [!IMPORTANT]
> This is a **source-only project**, not a ready-to-play download. Supply your own legally obtained Metal Slug and Neo Geo system dumps. No ROMs, BIOS, ROM-derived generated code or derived executables are distributed.

## ⚡ Real hardware performance

<table>
  <tr>
    <td align="center"><strong>90,354</strong><br>Simulated frames</td>
    <td align="center"><strong>0</strong><br>Presentation failures</td>
    <td align="center"><strong>~57.7 FPS</strong><br>Estimated active simulation</td>
  </tr>
</table>

**Reference: V9.1 HardwareFix**, tested on a physical Old 3DS.

| Metric | Result |
| :--- | ---: |
| Presented frames | 45,176 |
| Average active frame period | 17.327 ms |
| Free heap | 18,850,336 B |
| Free linear RAM | 2,059,264 B |
| Audio underruns (boot / runtime) | 6 / 386 |
| Exit | Clean (exit: 0) |

Active simulation FPS is estimated from the mean frame period because the wall-clock log contains a timing discontinuity. This is not a sustained 60 FPS rendering claim. Full mission coverage and audio underrun reduction remain open.

[Full history and measurements →](docs/DEVELOPMENT.md)

## 🛠️ Architecture & features

| Component | Implementation |
| :--- | :--- |
| Motorola 68000 | Static ARM11 recompilation, hot/cold split, Musashi fallback, LTO |
| Z80 | [Static recompiler](src/z80recomp.c) with NMI handling and fallback |
| PICA200 GPU | Citro2D sprites and FIX layer, texture caching, double buffering |
| Video | 320 × 224 pixel perfect, 1:1 on a 400 × 240 screen; frame skip 1 on stable baseline |
| YM2610 | FM/SSG/ADPCM via ymfm, SPSC queue and Core 1 offload |
| Audio | OpenDSP/NDSP, 22,050 Hz stereo; dspfirm.cdc alternative |
| V9.2 | Optional arcade bezel (64 KiB VRAM), 48 × 48 HOME icon, 256 × 128 banner |

V9.1 restored Citro2D after the V9 physical GPU regression. V9.2 adds visual polish while retaining that architecture. The recording demonstrates the bezel on physical hardware; long-duration V9.2 validation and comparative performance testing remain pending.

[System architecture](docs/ARCHITECTURE.md) · [V9.1 fix](docs/V9.1-HardwareFix.md) · [V9.2 details](docs/V9.2-VISUAL.md)

## 📦 Build & installation

### 1. Prerequisites

Linux, Git, CMake, Ninja, GCC/G++, Python 3, Pillow and SDL2; devkitPro/devkitARM with the 3ds-dev group (libctru, Citro2D, Citro3D, picasso, tex3ds, 3dsxtool, bannertool, makerom). See the [full guide](docs/INSTALLATION.md) for toolchain setup and optional OpenDSP.

### 2. Clone and apply patches

```bash
git clone --recursive https://github.com/Yagami-Murakami/MetalSlug-Old3DS.git
cd MetalSlug-Old3DS
./scripts/apply_patches.sh
```

### 3. Build using your own dumps

```bash
export DEVKITPRO=/opt/devkitpro
./scripts/build_old3ds.sh \
  --game-zip /path/to/mslug.zip \
  --bios-zip /path/to/neogeo.zip \
  --verify-frames 1801
```

The script stages and validates input files, generates code locally, runs tests and builds the 3DS packages. An independent clean-clone build still needs confirmation.

### 4. Run on Nintendo 3DS

CIA and 3DSX files are generated locally in `dist/`. Copy staged ROMs to `sdmc:/3ds/MetalSlug-Old3DS/roms/`. Install the CIA with a compatible title installer such as FBI, or launch the 3DSX through Homebrew Launcher on a homebrew-capable console.

Start without old flags. See the [installation guide](docs/INSTALLATION.md) for SD layout, controls and troubleshooting.

## 📚 Documentation

| Guide | Contents |
| :--- | :--- |
| [Installation](docs/INSTALLATION.md) | Dependencies, build, SD card |
| [Architecture](docs/ARCHITECTURE.md) | ARM11, GPU, recompilers, audio |
| [Development history](docs/DEVELOPMENT.md) | Milestones and benchmarks |
| [V9.1 HardwareFix](docs/V9.1-HardwareFix.md) | Physical fixes and variants |
| [Flags](docs/V9.1-FLAGS.md) · [Checksums](docs/V9.1-ROM-SHA256SUMS.txt) | Configuration and dump validation |
| [V9.2 visual report](docs/V9.2-VISUAL.md) · [Demo](assets/demo/README.md) | Bezel, HOME Menu, real footage |
| [Changelog](CHANGELOG.md) · [Roadmap](ROADMAP.md) | Releases and upcoming goals |
| [Publication policy](docs/PUBLICATION.md) | Source, licenses and distribution |

## 🚀 Contributing

Contributions, bug reports and physical hardware tests are welcome. Include the console model, build version, flags and a sanitized port.log. Do not attach ROMs, BIOS or generated code.

[Contribution guide](CONTRIBUTING.md) · [Open an issue](https://github.com/Yagami-Murakami/MetalSlug-Old3DS/issues)

## 🤝 Credits & licenses

- **Upstream static recompilation & NeoGeoRecomp:** [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) & [sp00nznet/neogeorecomp](https://github.com/sp00nznet/neogeorecomp) — MIT License ([`LICENSE`](LICENSE), [`LICENSES/neogeorecomp.txt`](LICENSES/neogeorecomp.txt)).
- **Musashi (68000 fallback/oracle):** Karl Stenerud — MIT License ([`LICENSES/Musashi.txt`](LICENSES/Musashi.txt)).
- **z80 (sound CPU fallback):** Nicolas Allemand (`superzazu/z80`) — MIT License ([`LICENSES/z80.txt`](LICENSES/z80.txt)).
- **ymfm (YM2610 synthesis):** Aaron Giles — BSD 3-Clause License ([`LICENSES/ymfm.txt`](LICENSES/ymfm.txt)).
- **OpenDSP (3DS DSP audio firmware):** Cellenseres — BSD 2-Clause License ([`LICENSES/OpenDSP.txt`](LICENSES/OpenDSP.txt)).
- **Nintendo Old 3DS port & hardware testing:** Yagami-Murakami, with AI-assisted development.

Metal Slug and Neo Geo are trademarks of SNK Corporation; Nintendo 3DS is a trademark of Nintendo. This is an unofficial fan preservation/technical port with no commercial ROMs, BIOS or ROM-derived executable code distributed.
