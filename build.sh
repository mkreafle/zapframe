#!/bin/bash
# Builds the Flatpak and writes a single-file bundle to dist/. Usage: ./build.sh [x86_64|aarch64]
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")" # the real path: the build cache is tied to it
arch=${1:-$(uname -m)}
id=net.shadoworks.Zapper
mkdir -p build dist
nice flatpak run org.flatpak.Builder --user --arch="$arch" --install-deps-from=flathub --force-clean \
    --state-dir="$PWD/.flatpak-builder/$arch" --disable-rofiles-fuse --repo="$PWD/build/repo-$arch" \
    "$PWD/build/$arch" "$id.yaml"
flatpak build-bundle --arch="$arch" --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
    "build/repo-$arch" "dist/zapframe-$arch.flatpak" "$id"
echo "Built dist/zapframe-$arch.flatpak"
