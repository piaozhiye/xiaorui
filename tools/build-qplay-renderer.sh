#!/bin/sh
# Cross-build a self-contained-UPnP, GStreamer-backed renderer for RK3562.
# Required: Buildroot toolchain, gmrender-resurrect source, and pupnp source.
set -eu

usage() {
    cat >&2 <<'USAGE'
usage: XR_TOOLCHAIN_ROOT=<Buildroot toolchain> \
       XR_QPLAY_SRC=<gmrender-resurrect source> \
       XR_QPLAY_PUPNP_SRC=<pupnp source> \
       tools/build-qplay-renderer.sh [output-directory]

The Buildroot sysroot must provide glib-2.0, gthread-2.0, and GStreamer 1.0
development files. This script builds pupnp statically, so the target does not
need separate libupnp/libixml runtime packages.
USAGE
    exit 2
}

TC=${XR_TOOLCHAIN_ROOT:-}
SRC=${XR_QPLAY_SRC:-}
PUPNP_SRC=${XR_QPLAY_PUPNP_SRC:-}
OUT=${1:-/tmp/xr-qplay-build}
[ -n "$TC" ] && [ -n "$SRC" ] && [ -n "$PUPNP_SRC" ] || usage
[ -f "$SRC/src/main.c" ] || { echo "invalid gmrender-resurrect source: $SRC" >&2; exit 2; }
[ -f "$PUPNP_SRC/CMakeLists.txt" ] || { echo "invalid pupnp source: $PUPNP_SRC" >&2; exit 2; }

PREFIX=$TC/bin/aarch64-buildroot-linux-gnu-
SYSROOT=${XR_QPLAY_SYSROOT:-$TC/aarch64-buildroot-linux-gnu/sysroot}
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
for tool in gcc ar ranlib strip readelf; do
    [ -x "$PREFIX$tool" ] || { echo "missing Buildroot tool: $PREFIX$tool" >&2; exit 2; }
done
[ -d "$SYSROOT/usr/include" ] || { echo "Buildroot sysroot is missing: $SYSROOT" >&2; exit 2; }
command -v cmake >/dev/null 2>&1 || { echo "cmake is required to build pupnp" >&2; exit 2; }
command -v pkg-config >/dev/null 2>&1 || { echo "pkg-config is required" >&2; exit 2; }
command -v patch >/dev/null 2>&1 || { echo "patch is required to apply QPlay controls" >&2; exit 2; }

# GCC 9 shipped with this Buildroot toolchain uses host-side libmpfr.so.4.
export LD_LIBRARY_PATH="$TC/lib:$TC/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
export PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig"
export PKG_CONFIG_PATH=

BUILD=$OUT/.build
DEPS=$BUILD/deps
PUPNP_BUILD=$BUILD/pupnp
mkdir -p "$OUT" "$DEPS/usr/include/upnp" "$DEPS/usr/lib"

# Apply the queue-control extension to a disposable copy. Pin the upstream
# source because the patch targets specific AVTransport internals.
GMRENDER_REV=8a99c64f5e7f29ca4107f4cf283251c1cfcec0d1
if ! git -C "$SRC" rev-parse --verify HEAD >/dev/null 2>&1 ||
   [ "$(git -C "$SRC" rev-parse HEAD)" != "$GMRENDER_REV" ]; then
    echo "gmrender-resurrect must be checked out at $GMRENDER_REV" >&2
    exit 2
fi
GMRENDER_BUILD=$(mktemp -d "$BUILD/gmrender-src.XXXXXX")
trap 'python3 -c "import shutil,sys; shutil.rmtree(sys.argv[1], ignore_errors=True)" "$GMRENDER_BUILD"' EXIT HUP INT TERM
cp -a "$SRC/." "$GMRENDER_BUILD/"
patch -d "$GMRENDER_BUILD" -p1 --forward < \
    "$ROOT/ports/rk3562/qplay/gmrender-next-previous.patch"

TOOLCHAIN_FILE=$BUILD/toolchain.cmake
mkdir -p "$BUILD"
cat >"$TOOLCHAIN_FILE" <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER "${PREFIX}gcc")
set(CMAKE_AR "${PREFIX}ar")
set(CMAKE_RANLIB "${PREFIX}ranlib")
set(CMAKE_SYSROOT "$SYSROOT")
set(CMAKE_FIND_ROOT_PATH "$SYSROOT")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
EOF
cmake -S "$PUPNP_SRC" -B "$PUPNP_BUILD" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DUPNP_BUILD_SHARED=OFF \
    -DUPNP_BUILD_STATIC=ON \
    -DUPNP_BUILD_SAMPLES=OFF \
    -DUPNP_ENABLE_TESTING=OFF \
    -DUPNP_ENABLE_TESTING_INTEGRATION=OFF \
    -DUPNP_ENABLE_OPEN_SSL=OFF \
    -DUPNP_ENABLE_IPV6=OFF
cmake --build "$PUPNP_BUILD" --target upnp_static ixml_static \
    --parallel "${XR_BUILD_JOBS:-2}"

cp "$PUPNP_BUILD/upnp/libupnp.a" "$PUPNP_BUILD/ixml/libixml.a" "$DEPS/usr/lib/"
cp -a "$PUPNP_SRC/upnp/inc/." "$DEPS/usr/include/upnp/"
cp "$PUPNP_BUILD/upnp/inc/upnpconfig.h" "$DEPS/usr/include/upnp/upnpconfig.h"
cp -a "$PUPNP_SRC/ixml/inc/." "$DEPS/usr/include/upnp/"

mkdir -p "$BUILD/include"
cat >"$BUILD/include/config.h" <<'CONFIG'
#define PACKAGE_NAME "gmediarender"
#define PACKAGE_STRING "gmediarender 0.3.1"
#define PACKAGE_VERSION "0.3.1"
#define PACKAGE_BUGREPORT "https://github.com/hzeller/gmrender-resurrect"
#define PACKAGE_URL "https://github.com/hzeller/gmrender-resurrect"
CONFIG
cat >"$BUILD/include/git-version.h" <<'VERSION'
#define GM_COMPILE_VERSION "0.3.1"
VERSION

GST_GLIB_CFLAGS=$(pkg-config --cflags glib-2.0 gthread-2.0 gstreamer-1.0)
GST_GLIB_LIBS=$(pkg-config --libs glib-2.0 gthread-2.0 gstreamer-1.0)
set --
for source in "$GMRENDER_BUILD"/src/*.c; do set -- "$@" "$source"; done

"${PREFIX}gcc" --sysroot="$SYSROOT" -O2 -march=armv8-a \
    -DHAVE_CONFIG_H -DHAVE_LIBUPNP -DHAVE_GST \
    -DPKG_DATADIR='"/usr/share/gmediarender"' \
    -I"$BUILD/include" -I"$GMRENDER_BUILD/src" -I"$DEPS/usr/include/upnp" \
    -pthread $GST_GLIB_CFLAGS "$@" $GST_GLIB_LIBS -pthread \
    -L"$DEPS/usr/lib" -Wl,-Bstatic -lupnp -lixml -Wl,-Bdynamic -lm \
    -o "$OUT/gmediarender"
"${PREFIX}strip" "$OUT/gmediarender"

MACHINE=$("$PREFIX"readelf -h "$OUT/gmediarender" | sed -n 's/.*Machine:[[:space:]]*//p')
case "$MACHINE" in *AArch64*) ;; *) echo "unexpected output architecture: $MACHINE" >&2; exit 1 ;; esac
NEEDED=$("$PREFIX"readelf -d "$OUT/gmediarender" | sed -n 's/.*Shared library: \[\(.*\)\].*/\1/p')
if printf '%s\n' "$NEEDED" | grep -Eq '^lib(upnp|ixml)\.so'; then
    echo "renderer has an unexpected dynamic UPnP dependency: $NEEDED" >&2
    exit 1
fi

echo "AArch64 renderer: $OUT/gmediarender"
PUPNP_VERSION=$(awk '/^project\(PUPNP/{project=1} project && /VERSION/{print $2; exit}' "$PUPNP_SRC/CMakeLists.txt")
echo "UPnP dependency: statically linked (pupnp ${PUPNP_VERSION:-unknown})"
echo "Dynamic dependencies:"
printf '%s\n' "$NEEDED" | sed 's/^/  /'
