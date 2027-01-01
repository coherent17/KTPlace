#!/usr/bin/env bash
# Builds ktplace with its window and packs it into one AppImage. Started with no
# arguments it opens the window; with arguments it is the ktplace command line.
#
# Usage: scripts/appimage/build.sh [output.AppImage]
# Needs the X11 headers (as make GUI=1 does), wget and file.
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
version=$(sed -n 's/.*version = "\(.*\)";/\1/p' src/kt_option.h)
output=$(realpath -m "${1:-ktplace-v${version}-x86_64.AppImage}")

make -j"$(nproc)" GUI=1

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
strip --strip-debug build/bin/ktplace -o "$work/ktplace"
cd "$work"
wget -q https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
chmod +x linuxdeploy-x86_64.AppImage

APPIMAGE_EXTRACT_AND_RUN=1 LDAI_OUTPUT="$output" ./linuxdeploy-x86_64.AppImage --appdir AppDir \
    --executable ktplace \
    --desktop-file "$root/scripts/appimage/ktplace.desktop" \
    --icon-file "$root/scripts/appimage/ktplace.png" \
    --custom-apprun "$root/scripts/appimage/AppRun" \
    --output appimage
echo "appimage: wrote $output ($(du -h "$output" | cut -f1))"
