#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
mkdir -p "$TMP/bin" "$TMP/remote/data/xiaorui/snapcast" "$TMP/remote/data/xiaorui/qplay/.install" "$TMP/remote/etc/init.d"
touch "$TMP/gmediarender"
chmod +x "$TMP/gmediarender"
cat >"$TMP/bin/readelf" <<'READELF'
#!/bin/sh
echo '  Machine: AArch64'
READELF
cat >"$TMP/bin/adb" <<'ADB'
#!/bin/sh
set -eu
[ "$1" = -s ] || exit 90
shift 2
printf '%s\n' "$*" >>"$ADB_LOG"
case "$1" in
    get-state) echo device ;;
    shell)
        CMD=$2
        case "$CMD" in
            "grep -qx 'XR_SNAPCAST_ROLE=server-client' '/data/xiaorui/snapcast/service.env'")
                grep -qx 'XR_SNAPCAST_ROLE=server-client' "$ADB_ROOT/data/xiaorui/snapcast/service.env" ;;
            "test -e '/etc/init.d/S99zzxiaorui-qplay'") [ -e "$ADB_ROOT/etc/init.d/S99zzxiaorui-qplay" ] ;;
            "grep -q 'Optional QPlay-compatible renderer' '/etc/init.d/S99zzxiaorui-qplay'")
                grep -q 'Optional QPlay-compatible renderer' "$ADB_ROOT/etc/init.d/S99zzxiaorui-qplay" ;;
            "mkdir -p '/data/xiaorui/qplay/.install' /etc/init.d")
                mkdir -p "$ADB_ROOT/data/xiaorui/qplay/.install" "$ADB_ROOT/etc/init.d" ;;
            "test -e '/data/xiaorui/qplay/service.env'") [ -e "$ADB_ROOT/data/xiaorui/qplay/service.env" ] ;;
            "chmod 755 '/data/xiaorui/qplay/.install/gmediarender.new' && mv '/data/xiaorui/qplay/.install/gmediarender.new' '/data/xiaorui/qplay/gmediarender'")
                chmod 755 "$ADB_ROOT/data/xiaorui/qplay/.install/gmediarender.new"
                mv "$ADB_ROOT/data/xiaorui/qplay/.install/gmediarender.new" "$ADB_ROOT/data/xiaorui/qplay/gmediarender" ;;
            "chmod 755 '/data/xiaorui/qplay/.install/service.new' && mv '/data/xiaorui/qplay/.install/service.new' '/data/xiaorui/qplay/qplay-renderer-service.sh'")
                chmod 755 "$ADB_ROOT/data/xiaorui/qplay/.install/service.new"
                mv "$ADB_ROOT/data/xiaorui/qplay/.install/service.new" "$ADB_ROOT/data/xiaorui/qplay/qplay-renderer-service.sh" ;;
            "chmod 755 '/etc/init.d/.S99zzxiaorui-qplay.new' && mv '/etc/init.d/.S99zzxiaorui-qplay.new' '/etc/init.d/S99zzxiaorui-qplay'")
                chmod 755 "$ADB_ROOT/etc/init.d/.S99zzxiaorui-qplay.new"
                mv "$ADB_ROOT/etc/init.d/.S99zzxiaorui-qplay.new" "$ADB_ROOT/etc/init.d/S99zzxiaorui-qplay" ;;
            "chmod 600 '/data/xiaorui/qplay/.install/service.env.new' && mv '/data/xiaorui/qplay/.install/service.env.new' '/data/xiaorui/qplay/service.env'")
                chmod 600 "$ADB_ROOT/data/xiaorui/qplay/.install/service.env.new"
                mv "$ADB_ROOT/data/xiaorui/qplay/.install/service.env.new" "$ADB_ROOT/data/xiaorui/qplay/service.env" ;;
            "test -x '/data/xiaorui/qplay/gmediarender' && test -x '/data/xiaorui/qplay/qplay-renderer-service.sh' && test -x '/etc/init.d/S99zzxiaorui-qplay' && test -r '/data/xiaorui/qplay/service.env'")
                test -x "$ADB_ROOT/data/xiaorui/qplay/gmediarender"
                test -x "$ADB_ROOT/data/xiaorui/qplay/qplay-renderer-service.sh"
                test -x "$ADB_ROOT/etc/init.d/S99zzxiaorui-qplay"
                test -r "$ADB_ROOT/data/xiaorui/qplay/service.env" ;;
            *) echo "unexpected adb shell: $CMD" >&2; exit 91 ;;
        esac
        ;;
    push)
        SRC=$2 DST=$3
        case "$DST" in
            /data/xiaorui/qplay/.install/gmediarender.new) TARGET="$ADB_ROOT/data/xiaorui/qplay/.install/gmediarender.new" ;;
            /data/xiaorui/qplay/.install/service.new) TARGET="$ADB_ROOT/data/xiaorui/qplay/.install/service.new" ;;
            /etc/init.d/.S99zzxiaorui-qplay.new) TARGET="$ADB_ROOT/etc/init.d/.S99zzxiaorui-qplay.new" ;;
            /data/xiaorui/qplay/.install/service.env.new) TARGET="$ADB_ROOT/data/xiaorui/qplay/.install/service.env.new" ;;
            *) echo "unexpected push target: $DST" >&2; exit 92 ;;
        esac
        cp "$SRC" "$TARGET" ;;
    *) echo "unexpected adb operation: $1" >&2; exit 93 ;;
esac
ADB
chmod +x "$TMP/bin/readelf" "$TMP/bin/adb"
export PATH="$TMP/bin:$PATH" ADB_LOG="$TMP/adb.log" ADB_ROOT="$TMP/remote"

echo 'XR_SNAPCAST_ROLE=client' >"$ADB_ROOT/data/xiaorui/snapcast/service.env"
set +e
XR_QPLAY_RENDERER_BINARY="$TMP/gmediarender" "$ROOT/tools/deploy-qplay-renderer.sh" test-board >"$TMP/not-server.log" 2>&1
STATUS=$?
set -e
[ "$STATUS" -eq 3 ] || { echo "expected non-server exit 3, got $STATUS" >&2; exit 1; }
if grep -q '^push ' "$ADB_LOG"; then echo 'installer pushed files to a client board' >&2; exit 1; fi

echo 'XR_SNAPCAST_ROLE=server-client' >"$ADB_ROOT/data/xiaorui/snapcast/service.env"
echo 'operator qplay config' >"$ADB_ROOT/data/xiaorui/qplay/service.env"
OUTPUT=$(XR_QPLAY_RENDERER_BINARY="$TMP/gmediarender" "$ROOT/tools/deploy-qplay-renderer.sh" test-board 2>&1)
printf '%s\n' "$OUTPUT" | grep -q 'staged disabled'
[ -x "$ADB_ROOT/data/xiaorui/qplay/gmediarender" ]
[ -x "$ADB_ROOT/data/xiaorui/qplay/qplay-renderer-service.sh" ]
[ -x "$ADB_ROOT/etc/init.d/S99zzxiaorui-qplay" ]
[ "$(cat "$ADB_ROOT/data/xiaorui/qplay/service.env")" = 'operator qplay config' ]
if grep -E '^shell .*qplay-renderer-service\.sh.*(start|restart)' "$ADB_LOG"; then
    echo 'installer tried to start the renderer' >&2
    exit 1
fi
printf '%s\n' 'QPlay deploy tests: PASS (AArch64 guard, server-only install, config preservation, inert deploy)'
