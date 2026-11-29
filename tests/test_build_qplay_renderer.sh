#!/bin/sh
# Integration check for the real Buildroot toolchain and pinned source trees.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${XR_TOOLCHAIN_ROOT:?set XR_TOOLCHAIN_ROOT to the Buildroot toolchain}"
: "${XR_QPLAY_SRC:?set XR_QPLAY_SRC to gmrender-resurrect source}"
: "${XR_QPLAY_PUPNP_SRC:?set XR_QPLAY_PUPNP_SRC to pupnp source}"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT HUP INT TERM

sh "$ROOT/tools/build-qplay-renderer.sh" "$OUT"
READELF="$XR_TOOLCHAIN_ROOT/bin/aarch64-buildroot-linux-gnu-readelf"
MACHINE=$($READELF -h "$OUT/gmediarender" | sed -n 's/.*Machine:[[:space:]]*//p')
case "$MACHINE" in *AArch64*) ;; *) echo "wrong renderer architecture: $MACHINE" >&2; exit 1 ;; esac
NEEDED=$($READELF -d "$OUT/gmediarender" | sed -n 's/.*Shared library: \[\(.*\)\].*/\1/p')
if printf '%s\n' "$NEEDED" | grep -Eq '^lib(upnp|ixml)\.so'; then
    echo 'renderer unexpectedly depends on external libupnp runtime libraries' >&2
    exit 1
fi
echo 'QPlay renderer build test: PASS (AArch64; libupnp statically linked)'
