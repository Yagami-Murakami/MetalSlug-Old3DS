# Installation / Instalação

> Source and build scripts for this Nintendo 3DS port are pending publication. The following describes the tested local layout, not a downloadable release.

## Requirements / Requisitos

- Nintendo 3DS with a homebrew-capable environment; CIA installation requires a compatible custom firmware environment and title installer.
- SD card and your own legally obtained Metal Slug and Neo Geo system dumps (MAME sets mslug and neogeo).
- Local compilation with devkitPro/devkitARM and the reviewed source, when available.

## Expected SD layout / Estrutura esperada

```text
sdmc:/3ds/MetalSlug-Old3DS/
  MetalSlug-Old3DS-v9.1-HardwareFix.3dsx
  roms/
    201-p1.p1
    201-s1.s1
    201-m1.m1
    201-c1.c1
    201-c2.c2
    201-c3.c3
    201-c4.c4
    201-v1.v1
    201-v2.v2
    sp-s2.sp1
    sfix.sfix
    sm1.sm1
    000-lo.lo
```

The local port uses scripts/stage_roms.py to validate and extract the required files. Confirm its arguments and ROM checksums after the source import. ROM names alone do not establish the correct dump revision; consult the upstream game notes at https://github.com/sp00nznet/metalslug.

After building locally, copy the 3DSX and staged ROM folder to the SD card, then launch through Homebrew Launcher. Alternatively, install your locally generated CIA with a compatible title installer (e.g. FBI). Do not overwrite your only working build without a backup.

## Troubleshooting / Solução de problemas

Start V9.1 with no optional flags; keep a backup of previous settings. Citro2D and frame skip 1 are the validated default. If needed, test a single flag at a time:

| Flag | Purpose |
| --- | --- |
| audio-v8-ndsp.flag | V8 audio synchronization for comparison |
| ym-half.flag | Reduced FM synthesis cost |
| audio-off.flag | Audio isolation |
| audio-core0.flag | Disable audio offload |
| sw-sprites.flag | Software sprite fallback |
| video-c3d-exp.flag | Experimental direct Citro3D; not recommended for normal physical testing |

The application writes port.log in the game folder. When reporting an issue, include hardware model, build version, flags and sanitized log. Back up your SD card before changes.

Never attach ROMs, BIOS files or generated game code to issues.
