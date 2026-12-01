#!/usr/bin/env bash
set -euo pipefail

# Reproducible Linux host generation + Nintendo Old 3DS ARM11 build script.
# Supply your own legally obtained ROMs (staged directory or mslug.zip + neogeo.zip).

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ROM_DIR=""
GAME_ZIP=""
BIOS_ZIP=""
HOST_BUILD="$ROOT_DIR/build-host"
ARM_BUILD="$ROOT_DIR/build-3ds"
DIST_DIR="$ROOT_DIR/dist"
VARIANT="v9.1-HardwareFix"
PACKAGE_BASENAME="MetalSlug-Old3DS-v9.1-HardwareFix"
RSF_PATH="$ROOT_DIR/3ds/MetalSlug-Old3DS.rsf"
OPENDSP_INC="${MSLUG_OPENDSP_INCLUDE_DIR:-}"
OPENDSP_LIB="${MSLUG_OPENDSP_LIBRARY:-}"
DIAG_BUILD="OFF"
RUN_VERIFY="0"

usage() {
    cat <<EOF
Usage: $0 [options]
  --rom-dir DIR          Directory with already staged 13 ROM/BIOS files
  --game-zip FILE        MAME mslug.zip (used with --bios-zip via stage_roms.py)
  --bios-zip FILE        MAME neogeo.zip
  --host-build DIR       Linux host build directory (default: ./build-host)
  --arm-build DIR        3DS build directory (default: ./build-3ds)
  --dist-dir DIR         Output directory for .3dsx/.cia (default: ./dist)
  --opendsp-inc DIR      OpenDSP include directory (optional)
  --opendsp-lib FILE     OpenDSP ARMv6K static library libopendsp.a (optional)
  --variant NAME         Variant label printed in port.log (default: v9.1-HardwareFix)
  --basename NAME        Output package basename (default: MetalSlug-Old3DS-v9.1-HardwareFix)
  --debug                Build Diagnostic edition (0xD35A2, MSLUG_DIAGNOSTIC_BUILD=ON)
  --verify-frames N      Run headless --verify for N frames on Linux before 3DS build
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --rom-dir) ROM_DIR="$2"; shift 2 ;;
        --game-zip) GAME_ZIP="$2"; shift 2 ;;
        --bios-zip) BIOS_ZIP="$2"; shift 2 ;;
        --host-build) HOST_BUILD="$2"; shift 2 ;;
        --arm-build) ARM_BUILD="$2"; shift 2 ;;
        --dist-dir) DIST_DIR="$2"; shift 2 ;;
        --opendsp-inc) OPENDSP_INC="$2"; shift 2 ;;
        --opendsp-lib) OPENDSP_LIB="$2"; shift 2 ;;
        --variant) VARIANT="$2"; shift 2 ;;
        --basename) PACKAGE_BASENAME="$2"; shift 2 ;;
        --debug)
            DIAG_BUILD="ON"
            VARIANT="v9.1-Debug"
            PACKAGE_BASENAME="MetalSlug-Old3DS-Debug"
            RSF_PATH="$ROOT_DIR/3ds/MetalSlug-Old3DS-Debug.rsf"
            shift ;;
        --verify-frames) RUN_VERIFY="$2"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage; exit 1 ;;
    esac
done

if [[ -z "${DEVKITPRO:-}" ]]; then
    echo "ERROR: DEVKITPRO is not set (example: export DEVKITPRO=/opt/devkitpro)" >&2
    exit 1
fi
TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake"
if [[ ! -f "$TOOLCHAIN_FILE" ]]; then
    echo "ERROR: Missing $TOOLCHAIN_FILE" >&2
    exit 1
fi

"$ROOT_DIR/scripts/apply_patches.sh"

if [[ -z "$ROM_DIR" ]]; then
    if [[ -n "$GAME_ZIP" && -n "$BIOS_ZIP" ]]; then
        ROM_DIR="$ROOT_DIR/roms"
        python3 "$ROOT_DIR/scripts/stage_roms.py" \
            --game-zip "$GAME_ZIP" \
            --bios-zip "$BIOS_ZIP" \
            --output "$ROM_DIR"
    else
        echo "ERROR: Provide either --rom-dir DIR or both --game-zip and --bios-zip" >&2
        exit 1
    fi
fi

CMAKE_GEN=()
if command -v ninja >/dev/null 2>&1; then
    CMAKE_GEN=(-G Ninja)
fi

echo "=== Step 1: Linux host code generation & tests ==="
cmake -S "$ROOT_DIR" -B "$HOST_BUILD" "${CMAKE_GEN[@]}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DMSLUG_ROM_DIR="$ROM_DIR" \
    -DNEOGEORECOMP_BUILD_TESTS=ON
cmake --build "$HOST_BUILD" -j"$(nproc)"
ctest --test-dir "$HOST_BUILD" --output-on-failure

if [[ "$RUN_VERIFY" -gt 0 ]]; then
    echo "=== Running Linux --verify for $RUN_VERIFY frames ==="
    "$HOST_BUILD/metalslug" --rom-path "$ROM_DIR" --headless --verify \
        --frames "$RUN_VERIFY" --input "$ROOT_DIR/tests/play_long.txt"
fi

echo "=== Step 2: Old Nintendo 3DS ARM11 build ==="
ARM_ARGS=(
    -S "$ROOT_DIR/3ds"
    -B "$ARM_BUILD"
    "${CMAKE_GEN[@]}"
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE"
    -DMSLUG_GENERATED_DIR="$HOST_BUILD/generated"
    -DMSLUG_MUSASHI_GENERATED_DIR="$HOST_BUILD/neogeorecomp_build/musashi_gen"
    -DMSLUG_DIST_DIR="$DIST_DIR"
    -DMSLUG_BUILD_VARIANT="$VARIANT"
    -DMSLUG_PACKAGE_BASENAME="$PACKAGE_BASENAME"
    -DMSLUG_RSF="$RSF_PATH"
    -DMSLUG_DIAGNOSTIC_BUILD="$DIAG_BUILD"
)
if [[ -n "$OPENDSP_INC" && -n "$OPENDSP_LIB" ]]; then
    ARM_ARGS+=(
        -DMSLUG_OPENDSP_INCLUDE_DIR="$OPENDSP_INC"
        -DMSLUG_OPENDSP_LIBRARY="$OPENDSP_LIB"
    )
fi

cmake "${ARM_ARGS[@]}"
cmake --build "$ARM_BUILD" -j"$(nproc)"

echo "=== Build complete ==="
ls -lh "$DIST_DIR/$PACKAGE_BASENAME".*
