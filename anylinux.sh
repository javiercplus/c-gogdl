#!/bin/sh
# c-gogdl - AnyLinux AppImage build (quick-sharun/sharun, glibc bundled).
# Must run on Arch Linux; the CI workflow does it inside
# ghcr.io/pkgforge-dev/archlinux:latest as recommended by AnyLinux-AppImages.
set -eux

ARCH=${ARCH:-$(uname -m)}
ROOT=$PWD
OUTPATH=${OUTPATH:-$ROOT/dist}
CHANNEL=${CHANNEL:-latest}
OUTNAME=${OUTNAME:-c-gogdl-$ARCH.AppImage}
if [ -z "${UPINFO:-}" ]; then
	REPO=${GITHUB_REPOSITORY:-javiercplus/c-gogdl}
	UPINFO="gh-releases-zsync|${REPO%/*}|${REPO#*/}|$CHANNEL|$OUTNAME.zsync"
fi
SHARUN_URL="https://raw.githubusercontent.com/pkgforge-dev/Anylinux-AppImages/refs/heads/main/useful-tools/quick-sharun.sh"
if [ "$(id -u)" -eq 0 ]; then SUDO=""; else SUDO="sudo"; fi

echo "=== 1/3 Build c-gogdl ==="
rm -rf build
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build --parallel "$(nproc)"

echo "=== 2/3 Install to /usr (quick-sharun requirement) ==="
$SUDO install -Dm755 build/c-gogdl /usr/bin/c-gogdl
$SUDO install -Dm644 assets/c-gogdl.desktop /usr/share/applications/c-gogdl.desktop
$SUDO install -Dm644 assets/c-gogdl.svg /usr/share/icons/hicolor/scalable/apps/c-gogdl.svg

echo "=== 3/3 Deploy with quick-sharun + make AppImage ==="
[ -x ./quick-sharun ] || curl -LsSf "$SHARUN_URL" -o ./quick-sharun
chmod +x ./quick-sharun

export ICON=/usr/share/icons/hicolor/scalable/apps/c-gogdl.svg
export DESKTOP=/usr/share/applications/c-gogdl.desktop
export MAIN_BIN=c-gogdl
export OUTPATH OUTNAME UPINFO
export DEPLOY_QT=1
export DEPLOY_OPENGL=0
export DEPLOY_VULKAN=0
export SCAN_COMMON_DLOPEN_LIBS=0
export STRACE_MODE=1
# c-gogdl launches external games/processes; avoid preloading anylinux.so into them.
export ANYLINUX_LIB=0
export APPIMAGE_EXTRACT_AND_RUN=1

# Also publish the plain ELF binary (not an AppImage).
mkdir -p "$OUTPATH"
install -Dm755 build/c-gogdl "$OUTPATH/c-gogdl-$ARCH"
"$OUTPATH/c-gogdl-$ARCH" --help >/dev/null

BINS="/usr/bin/c-gogdl"
# Deploy OpenSSL explicitly so HTTPS works on distros with a different OpenSSL.
for lib in /usr/lib/libssl.so.3 /usr/lib/libcrypto.so.3; do
	if [ -f "$lib" ]; then BINS="$BINS $lib"; fi
done
# shellcheck disable=SC2086
./quick-sharun $BINS

rm -f "$OUTPATH"/*.AppImage "$OUTPATH"/*.zsync
./quick-sharun --make-appimage
./quick-sharun --simple-test "$OUTPATH"/*.AppImage

# Normalise filename if appimagetool picked another one.
APP=$(find "$OUTPATH" -maxdepth 1 -name '*.AppImage' -type f | head -n 1)
[ -n "$APP" ] || { echo "No AppImage generated" >&2; exit 1; }
if [ "$(basename "$APP")" != "$OUTNAME" ]; then
	OLD=${APP##*/}
	ZS="$OUTPATH/$OLD.zsync"
	mv "$APP" "$OUTPATH/$OUTNAME"
	[ -e "$ZS" ] && mv "$ZS" "$OUTPATH/$OUTNAME.zsync"
fi
ls -lh "$OUTPATH"
