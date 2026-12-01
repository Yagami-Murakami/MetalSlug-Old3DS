#!/usr/bin/env python3
"""Validate local MAME ZIPs and stage ROM members under the filenames used by the core."""

from __future__ import annotations

import argparse
import os
import sys
import tempfile
from pathlib import Path
from zipfile import BadZipFile, ZipFile
from zlib import crc32


GAME_ROMS = {
    "201-p1.p1": (0x200000, "08d8daa5"),
    "201-s1.s1": (0x020000, "2f55958d"),
    "201-c1.c1": (0x400000, "72813676"),
    "201-c2.c2": (0x400000, "96f62574"),
    "201-c3.c3": (0x400000, "5121456a"),
    "201-c4.c4": (0x400000, "f4ad59a3"),
    "201-m1.m1": (0x020000, "c28b3253"),
    "201-v1.v1": (0x400000, "23d22ed1"),
    "201-v2.v2": (0x400000, "472cf9db"),
}
BIOS_ROMS = {
    "sp-s2.sp1": (0x020000, "9036d879"),
    "sfix.sfix": (0x020000, "c2ea0cfd"),
    "sm1.sm1": (0x020000, "94416d67"),
    "000-lo.lo": (0x020000, "5a86cff2"),
}


def find_verified_members(archive_path: Path, expected: dict[str, tuple[int, str]]) -> dict[str, bytes]:
    result: dict[str, bytes] = {}
    with ZipFile(archive_path) as archive:
        for info in archive.infolist():
            if info.is_dir():
                continue
            for output_name, (wanted_size, wanted_crc) in expected.items():
                if output_name in result or info.file_size != wanted_size:
                    continue
                # ZIP metadata is an inexpensive filter; CRC is recomputed from
                # the decompressed bytes before any output file is written.
                if info.CRC != int(wanted_crc, 16):
                    continue
                data = archive.read(info)
                actual_crc = f"{crc32(data) & 0xFFFFFFFF:08x}"
                if actual_crc == wanted_crc and len(data) == wanted_size:
                    result[output_name] = data
                    print(f"OK  {output_name}: {len(data)} bytes CRC32 {actual_crc} ({info.filename})")
        missing = sorted(set(expected) - set(result))
        if missing:
            raise ValueError(
                f"{archive_path}: ROMs ausentes ou com CRC/tamanho incorreto: "
                + ", ".join(missing)
            )
    return result


def stage_files(output_dir: Path, files: dict[str, bytes]) -> None:
    output_dir.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        dest = output_dir / name
        if dest.exists():
            actual_crc = f"{crc32(dest.read_bytes()) & 0xFFFFFFFF:08x}"
            wanted_crc = f"{crc32(data) & 0xFFFFFFFF:08x}"
            if actual_crc == wanted_crc:
                print(f"SKIP {dest}: já validado")
                continue
            raise FileExistsError(f"{dest} já existe e não corresponde; preservado sem sobrescrever")

        fd, temp_name = tempfile.mkstemp(prefix=f".{name}.", dir=output_dir)
        try:
            with os.fdopen(fd, "wb") as stream:
                stream.write(data)
                stream.flush()
                os.fsync(stream.fileno())
            os.replace(temp_name, dest)
        except BaseException:
            try:
                os.unlink(temp_name)
            except FileNotFoundError:
                pass
            raise
        print(f"STAGED {dest}")


def main() -> int:
    project = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-zip", type=Path, default=project / "mslug.zip")
    parser.add_argument("--bios-zip", type=Path, default=project / "neogeo.zip")
    parser.add_argument("--output", type=Path, default=project / "roms")
    args = parser.parse_args()

    try:
        if not args.game_zip.is_file():
            raise FileNotFoundError(f"arquivo de jogo não encontrado: {args.game_zip}")
        if not args.bios_zip.is_file():
            raise FileNotFoundError(f"BIOS não encontrado: {args.bios_zip}")
        game = find_verified_members(args.game_zip, GAME_ROMS)
        bios = find_verified_members(args.bios_zip, BIOS_ROMS)
        stage_files(args.output, {**game, **bios})
    except (OSError, BadZipFile, ValueError) as exc:
        print(f"Erro: {exc}", file=sys.stderr)
        return 1

    print(f"13 ROMs validadas e disponíveis em {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
