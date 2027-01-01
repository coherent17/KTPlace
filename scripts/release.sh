#!/usr/bin/env bash
# Builds what a release holds for the system it runs on and packs it into release/.
# `make release` and the release workflow run it.
#
# Linux:   ktplace-v<version>-linux-x86_64.tar.gz         the program with its window
#          ktplace-v<version>-linux-x86_64-static.tar.gz  without the window, for any Linux
#          ktplace-v<version>-x86_64.AppImage             the program with its window in one file
# Windows: ktplace-v<version>-windows-x86_64.zip          the program with its window
#
# Needs wget and file on Linux, and zip in MSYS2's UCRT64 shell on Windows.
set -euo pipefail

cd "$(dirname "$0")/.."
root=$PWD
version=$(sed -n 's/.*version = "\(.*\)";/\1/p' src/kt_option.h)
output=$root/release
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
rm -rf "$output"
mkdir -p "$output"

# newPackage <folder>: what every package holds besides the program.
newPackage() {
    mkdir -p "$1/licenses"
    cp README.md LICENSE "$1/"
    cp -r benchmark/bookshelf/ICCAD04/ibm01 "$1/"
    cp src/gui/fonts/LICENSE-* "$1/licenses/"
    for library in oneTBB/LICENSE.txt zlib/LICENSE CImg/Licence_CeCILL-C_V1-en.txt \
        glfw/LICENSE.md imgui/LICENSE.txt; do
        cp "third_party/$library" "$1/licenses/LICENSE-${library%%/*}.txt"
    done
}

# packForLinux <name> <program>
packForLinux() {
    newPackage "$work/$1"
    mkdir "$work/$1/bin"
    cp scripts/ktplace.sh scripts/ktplace.csh "$work/$1/"
    strip --strip-debug "$2" -o "$work/$1/bin/ktplace"
    tar -czf "$output/$1.tar.gz" -C "$work" "$1"
}

packAppImage() {
    local tool=linuxdeploy-x86_64.AppImage
    wget -q -P "$work" "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/$tool"
    chmod +x "$work/$tool"
    strip --strip-debug build/bin/ktplace -o "$work/ktplace"
    (cd "$work" && APPIMAGE_EXTRACT_AND_RUN=1 LDAI_OUTPUT="$output/ktplace-v$version-x86_64.AppImage" \
        "./$tool" --appdir AppDir --executable ktplace \
        --desktop-file "$root/scripts/appimage/ktplace.desktop" \
        --icon-file "$root/scripts/appimage/ktplace.png" \
        --custom-apprun "$root/scripts/appimage/AppRun" --output appimage)
}

packForWindows() {
    newPackage "$work/$1"
    strip "$2" -o "$work/$1/ktplace.exe"
    (cd "$work" && zip -qr "$output/$1.zip" "$1")
}

if [ "$(uname -s)" = Linux ]; then
    make -j"$(nproc)" GUI=1
    make -j"$(nproc)" STATIC=1
    packForLinux "ktplace-v$version-linux-x86_64" build/bin/ktplace
    packForLinux "ktplace-v$version-linux-x86_64-static" build-static/bin/ktplace
    packAppImage
else
    make -j"$(nproc)" GUI=1 STATIC=1
    packForWindows "ktplace-v$version-windows-x86_64" build-static/bin/ktplace.exe
fi
(cd "$output" && sha256sum ktplace-* > checksums.txt)
ls -lh "$output"
