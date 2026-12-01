#!/usr/bin/env bash
set -euo pipefail

# Initialize upstream submodules and apply the reviewed Nintendo Old 3DS patches
# cleanly and idempotently.

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PATCH_DIR="$ROOT_DIR/patches"

cd "$ROOT_DIR"

if [[ ! -f "$ROOT_DIR/neogeorecomp/CMakeLists.txt" ]]; then
    echo "[apply_patches] Initializing neogeorecomp submodules..."
    git submodule update --init --recursive
fi

apply_one() {
    local repo_dir="$1"
    local patch_file="$2"
    local label="$3"

    if [[ ! -f "$patch_file" ]]; then
        echo "ERROR: Missing patch $patch_file" >&2
        exit 1
    fi

    if git -C "$repo_dir" apply --reverse --check "$patch_file" >/dev/null 2>&1; then
        echo "[apply_patches] $label: already applied"
        return 0
    fi

    if git -C "$repo_dir" apply --check "$patch_file" >/dev/null 2>&1; then
        echo "[apply_patches] $label: applying..."
        git -C "$repo_dir" apply "$patch_file"
        return 0
    fi

    echo "ERROR: $label failed git apply --check for $patch_file" >&2
    exit 1
}

apply_one "$ROOT_DIR/neogeorecomp/ext/ymfm" "$PATCH_DIR/ymfm-3ds.patch" "neogeorecomp/ext/ymfm"
apply_one "$ROOT_DIR/neogeorecomp/ext/z80" "$PATCH_DIR/z80-3ds.patch" "neogeorecomp/ext/z80"
apply_one "$ROOT_DIR/neogeorecomp" "$PATCH_DIR/neogeorecomp-3ds.patch" "neogeorecomp"

echo "[apply_patches] All submodule patches ready."
