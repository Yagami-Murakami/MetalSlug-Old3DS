# Metal Slug Native — Old Nintendo 3DS

[Português (Brasil)](README.pt-BR.md)

An unofficial, community-developed port of the Metal Slug (1996) static recompilation project, optimized for the original Nintendo 3DS. Based on [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) and NeoGeoRecomp.

> **Publication in progress:** this repository currently documents the locally developed port. The reviewed source tree and reproducible Nintendo 3DS build instructions have not yet been uploaded. There is no playable download here yet.

## Features

- Static recompilation of Motorola 68000 and Z80 code to native ARM11 executables, with fallback paths.
- PICA200 hardware-accelerated sprites through Citro2D.
- Original 320 × 224 pixel-perfect image, centered on the 400 × 240 top screen.
- YM2610 sound synthesis with Core 1 offload and OpenDSP/NDSP output.
- No overclock required.
- CIA and 3DSX builds generated locally from your own ROM dumps.

## Physical hardware validation

The V9.1 HardwareFix baseline was tested on a real Old 3DS. The recorded session completed 90,354 simulated frames and 45,176 presentations, with zero presentation failures and a clean exit. Average measured frame period was 17.327 ms (approximately 57.7 FPS during active execution). Wall-clock FPS was lower because the log contains a large timing discontinuity; the active-rate figure is an estimate, not a sustained 60 FPS claim. Audio underruns remain an area for improvement. Full mission coverage has not been established.

See [development history and results](docs/DEVELOPMENT.md).

## Requirements and local build workflow

Once the reviewed source is available:

1. Use a Linux development environment with Git, CMake, Python 3 and the devkitPro/devkitARM Nintendo 3DS toolchain.
2. Clone this repository recursively to initialize its dependencies.
3. Supply your own legally obtained Metal Slug and Neo Geo system ROM dumps (MAME sets `mslug.zip` and `neogeo.zip`). The project does not provide them.
4. Validate the files, generate the recompiled code locally and build the CIA or 3DSX using the port's build scripts. Exact verified build commands will accompany the source import.
5. Prepare the SD card using the staging script. See [installation guide](docs/INSTALLATION.md).

## Roadmap

- Publish audited source and reproducible build instructions.
- Preserve the physically validated V9.1 baseline.
- Validate the V9.2 decorative bezel and new HOME Menu artwork.
- Improve audio buffering and timing measurements.
- Test all missions on real hardware.

## Credits and distribution

Original static recompilation: [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) and its NeoGeoRecomp dependencies. Nintendo 3DS adaptation and physical testing: Yagami-Murakami, with AI-assisted development.

The upstream project uses MIT licensing for its own code. Original notices and all third-party licenses must accompany imported source. See [publication policy](docs/PUBLICATION.md).

Metal Slug belongs to its respective rights holders (SNK). This is an unofficial fan project, not endorsed by SNK or Nintendo. No game ROMs, BIOS files, ROM-derived generated source, or ROM-derived executables are distributed.

## V9.1 reference package

- [HardwareFix details and A/B variants](docs/V9.1-HardwareFix.md)
- [Optional configuration flags](docs/V9.1-FLAGS.md)
- [Reference ROM checksums](docs/V9.1-ROM-SHA256SUMS.txt)
- [OpenDSP license](LICENSES/OpenDSP.txt)
