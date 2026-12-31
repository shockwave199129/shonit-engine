#!/bin/sh
# Builds Shonit's SDL for Linux and puts it in /usr/local. Run it once, and again when sdl-*.patch changes:
#   sh render/vendor/sdl-rays/linux.sh
# It asks for your password when it installs. Set PREFIX to install somewhere else.
# "linux.sh packages" only says what has to be installed first, on Ubuntu, Debian, Fedora, Arch and systems made from them.
set -eu
VERSION=3.4.22
SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
PREFIX=${PREFIX:-/usr/local}
here=$(cd "$(dirname "$0")" && pwd)
work=${WORK:-$(mktemp -d)}

debian() {
    echo "sudo apt install build-essential cmake pkg-config curl patch libx11-dev libxext-dev libxrandr-dev libxcursor-dev \\"
    echo "  libxi-dev libxfixes-dev libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols libegl-dev \\"
    echo "  libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev libdecor-0-dev"
}
fedora() {
    echo "sudo dnf install gcc make cmake pkgconf-pkg-config curl patch tar gzip libX11-devel libXext-devel libXrandr-devel \\"
    echo "  libXcursor-devel libXi-devel libXfixes-devel libXScrnSaver-devel libXtst-devel libxkbcommon-devel wayland-devel \\"
    echo "  wayland-protocols-devel libglvnd-devel alsa-lib-devel pulseaudio-libs-devel pipewire-devel systemd-devel \\"
    echo "  dbus-devel libdecor-devel"
}
arch() {
    echo "sudo pacman -Syu --needed base-devel cmake curl libx11 libxext libxrandr libxcursor libxi libxfixes libxss libxtst \\"
    echo "  libxkbcommon wayland wayland-protocols libglvnd alsa-lib libpulse libpipewire systemd-libs dbus libdecor"
}
# What to type on this system, or nothing when it is an unknown one.
packages() {
    for name in $(. "${OS_RELEASE:-/etc/os-release}" 2>/dev/null; echo "${ID:-} ${ID_LIKE:-}"); do
        case $name in
            debian | ubuntu) debian; return ;;
            fedora) fedora; return ;;
            arch) arch; return ;;
        esac
    done
}
if [ "${1:-}" = packages ]; then packages; exit; fi

# Without these SDL builds all the same, but then games have no sound, no gamepad or no window on some computers.
missing=
for lib in x11 xext xrandr xcursor xi xfixes xscrnsaver xkbcommon wayland-client wayland-egl wayland-cursor egl alsa libpulse libpipewire-0.3 libudev dbus-1 libdecor-0; do
    pkg-config --exists "$lib" 2>/dev/null || missing="$missing $lib"
done
for tool in cmake cc patch curl wayland-scanner; do command -v $tool >/dev/null 2>&1 || missing="$missing $tool"; done
if [ -n "$missing" ]; then
    echo "Not installed:$missing"
    if [ -n "$(packages)" ]; then echo "This brings everything:"; packages; else
        echo "This script does not know your system. On Fedora it would be this:"
        fedora
    fi
    exit 1
fi

cd "$work"
tar=SDL3-$VERSION.tar.gz
[ -f $tar ] || curl -fsSLo $tar "https://github.com/libsdl-org/SDL/releases/download/release-$VERSION/$tar"
echo "$SHA256  $tar" | sha256sum -c - >/dev/null || { echo "The download is damaged or has changed"; exit 1; }
rm -rf SDL3-$VERSION build
tar xzf $tar
(cd SDL3-$VERSION && patch -s -p1 < "$here/sdl-$VERSION-rays.patch")
# The last lines keep it running on older systems than this one.
cmake -S SDL3-$VERSION -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
    -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_X11=ON -DSDL_WAYLAND=ON -DSDL_PULSEAUDIO=ON -DSDL_PIPEWIRE=ON -DSDL_ALSA=ON \
    -DCMAKE_C_FLAGS="-include $here/../../old_glibc.h" \
    -DLIBC_HAS_STRLCPY=0 -DLIBC_HAS_STRLCAT=0 -DLIBC_HAS_WCSLCPY=0 -DLIBC_HAS_WCSLCAT=0 > configure.txt 2>&1 || { tail -20 configure.txt; exit 1; }
for part in SDL_VIDEO_DRIVER_X11 SDL_VIDEO_DRIVER_WAYLAND SDL_AUDIO_DRIVER_ALSA SDL_AUDIO_DRIVER_PULSEAUDIO SDL_AUDIO_DRIVER_PIPEWIRE HAVE_LIBUDEV_H HAVE_DBUS_DBUS_H; do
    grep -rqh "define $part 1" build/include* || { echo "SDL would be built without $part. See $work/configure.txt"; exit 1; }
done
cmake --build build -j"$(nproc)" > build.txt 2>&1 || { tail -30 build.txt; exit 1; }
strip --strip-unneeded build/libSDL3.so.0
if [ -w "$PREFIX/lib" ] 2>/dev/null; then cmake --install build >/dev/null; else sudo cmake --install build >/dev/null; fi
[ "$PREFIX" != /usr/local ] || sudo ldconfig 2>/dev/null || ldconfig 2>/dev/null || true
[ -f "$PREFIX/lib/libSDL3.so.0" ] || { echo "SDL was built, but it is not in $PREFIX/lib"; exit 1; }
echo "Ready: $PREFIX/lib/libSDL3.so.0"
