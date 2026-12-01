#!/bin/sh
# Stage a QPlay-compatible renderer on the existing Snapcast server board.
# The install is inert: it neither starts the renderer nor enables boot startup.
set -eu

usage() {
    echo "usage: XR_QPLAY_RENDERER_BINARY=<aarch64-gmediarender> $0 <adb-serial>" >&2
    exit 2
}
[ "$#" -eq 1 ] || usage
SERIAL=$1
RENDERER=${XR_QPLAY_RENDERER_BINARY:-}
[ -n "$RENDERER" ] && [ -x "$RENDERER" ] || {
    echo "set XR_QPLAY_RENDERER_BINARY to an executable AArch64 gmediarender" >&2
    exit 2
}
MACHINE=$(readelf -h "$RENDERER" 2>/dev/null | sed -n 's/.*Machine:[[:space:]]*//p')
case "$MACHINE" in *AArch64*) ;; *) echo "QPlay renderer is not AArch64: $MACHINE" >&2; exit 2 ;; esac
command -v adb >/dev/null 2>&1 || { echo "adb is required" >&2; exit 2; }
adb -s "$SERIAL" get-state 2>/dev/null | grep -qx device || {
    echo "device unavailable: $SERIAL" >&2
    exit 2
}

# QPlay is a single ingress on the board that owns the local Snapserver.
SNAP_CONFIG=/data/xiaorui/snapcast/service.env
if ! adb -s "$SERIAL" shell "grep -qx 'XR_SNAPCAST_ROLE=server-client' '$SNAP_CONFIG'"; then
    echo "target is not configured as the local Snapcast server-client; refusing install" >&2
    exit 3
fi

DIR=$(CDPATH= cd -- "$(dirname -- "$0")/../ports/rk3562" && pwd)
REMOTE=/data/xiaorui/qplay
HOOK=/etc/init.d/S99zzxiaorui-qplay
if adb -s "$SERIAL" shell "test -e '$HOOK'" \
    && ! adb -s "$SERIAL" shell "grep -q 'Optional QPlay-compatible renderer' '$HOOK'"; then
    echo "unexpected existing init hook: $HOOK; refusing to overwrite" >&2
    exit 4
fi

echo "== staging QPlay renderer on $SERIAL (disabled; no playback or service start) =="
adb -s "$SERIAL" shell "mkdir -p '$REMOTE/.install' /etc/init.d"
adb -s "$SERIAL" push "$RENDERER" "$REMOTE/.install/gmediarender.new" >/dev/null
adb -s "$SERIAL" shell "chmod 755 '$REMOTE/.install/gmediarender.new' && mv '$REMOTE/.install/gmediarender.new' '$REMOTE/gmediarender'"
adb -s "$SERIAL" push "$DIR/qplay-renderer-service.sh" "$REMOTE/.install/service.new" >/dev/null
adb -s "$SERIAL" shell "chmod 755 '$REMOTE/.install/service.new' && mv '$REMOTE/.install/service.new' '$REMOTE/qplay-renderer-service.sh'"

if adb -s "$SERIAL" shell "test -e '$HOOK'"; then
    echo "managed init hook already installed: $HOOK"
else
    adb -s "$SERIAL" push "$DIR/init-S99zzxiaorui-qplay" "/etc/init.d/.S99zzxiaorui-qplay.new" >/dev/null
    adb -s "$SERIAL" shell "chmod 755 '/etc/init.d/.S99zzxiaorui-qplay.new' && mv '/etc/init.d/.S99zzxiaorui-qplay.new' '$HOOK'"
fi

if adb -s "$SERIAL" shell "test -e '$REMOTE/service.env'"; then
    echo "preserving existing QPlay config: $REMOTE/service.env"
else
    adb -s "$SERIAL" push "$DIR/qplay-service.env.example" "$REMOTE/.install/service.env.new" >/dev/null
    adb -s "$SERIAL" shell "chmod 600 '$REMOTE/.install/service.env.new' && mv '$REMOTE/.install/service.env.new' '$REMOTE/service.env'"
fi
adb -s "$SERIAL" shell "test -x '$REMOTE/gmediarender' && test -x '$REMOTE/qplay-renderer-service.sh' && test -x '$HOOK' && test -r '$REMOTE/service.env'" || {
    echo "QPlay files failed remote verification" >&2
    exit 5
}
echo "staged disabled. After the target GStreamer runtime is verified, set XR_QPLAY_ENABLED=1 in $REMOTE/service.env."
