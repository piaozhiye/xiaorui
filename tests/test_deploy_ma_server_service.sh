#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
mkdir -p "$TMP/bin" "$TMP/remote/data/xiaorui" "$TMP/remote/userdata/xiaorui/docker-runtime" "$TMP/remote/etc/init.d"
cat >"$TMP/bin/adb" <<'ADB'
#!/bin/sh
set -eu
[ "$1" = -s ] || exit 90
SERIAL=$2
shift 2
printf '%s\n' "$*" >>"$ADB_LOG"
case "$1" in
    get-state) echo device ;;
    shell)
        CMD=$2
        case "$CMD" in
            "grep -q ' /userdata ' /proc/mounts")
                [ "${USERDATA_MOUNTED:-1}" = 1 ] ;;
            "mkdir -p '/data/xiaorui/.install' /etc/init.d")
                mkdir -p "$ADB_ROOT/data/xiaorui/.install" "$ADB_ROOT/etc/init.d" ;;
            "test -e '/data/xiaorui/ma-server.env'") [ -e "$ADB_ROOT/data/xiaorui/ma-server.env" ] ;;
            "test -e '/etc/init.d/S99xiaorui-ma-server'") [ -e "$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" ] ;;
            "grep -q 'Start MA after Docker and the local Snapserver' '/etc/init.d/S99xiaorui-ma-server'")
                grep -q 'Start MA after Docker and the local Snapserver' "$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" ;;
            "test -e '/etc/init.d/S58dockerd'") [ -e "$ADB_ROOT/etc/init.d/S58dockerd" ] ;;
            "grep -Eq 'Start Docker before MA|Start Docker from persistent userdata before MA' '/etc/init.d/S58dockerd'")
                grep -Eq 'Start Docker before MA|Start Docker from persistent userdata before MA' "$ADB_ROOT/etc/init.d/S58dockerd" ;;
            "mkdir -p '/userdata/xiaorui/docker-runtime/.install' /etc/init.d")
                mkdir -p "$ADB_ROOT/userdata/xiaorui/docker-runtime/.install" "$ADB_ROOT/etc/init.d" ;;
            "chmod 755 '/userdata/xiaorui/docker-runtime/.install/start-docker.sh.new' && mv '/userdata/xiaorui/docker-runtime/.install/start-docker.sh.new' '/userdata/xiaorui/docker-runtime/start-docker.sh'")
                chmod 755 "$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/start-docker.sh.new"
                mv "$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/start-docker.sh.new" "$ADB_ROOT/userdata/xiaorui/docker-runtime/start-docker.sh" ;;
            "chmod 755 '/userdata/xiaorui/docker-runtime/.install/stop-docker.sh.new' && mv '/userdata/xiaorui/docker-runtime/.install/stop-docker.sh.new' '/userdata/xiaorui/docker-runtime/stop-docker.sh'")
                chmod 755 "$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/stop-docker.sh.new"
                mv "$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/stop-docker.sh.new" "$ADB_ROOT/userdata/xiaorui/docker-runtime/stop-docker.sh" ;;
            "chmod 644 '/userdata/xiaorui/docker-runtime/.install/daemon.json.new' && mv '/userdata/xiaorui/docker-runtime/.install/daemon.json.new' '/userdata/xiaorui/docker-runtime/daemon.json'")
                chmod 644 "$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/daemon.json.new"
                mv "$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/daemon.json.new" "$ADB_ROOT/userdata/xiaorui/docker-runtime/daemon.json" ;;
            "chmod 755 '/etc/init.d/.S58dockerd.new' && mv '/etc/init.d/.S58dockerd.new' '/etc/init.d/S58dockerd'")
                chmod 755 "$ADB_ROOT/etc/init.d/.S58dockerd.new"
                mv "$ADB_ROOT/etc/init.d/.S58dockerd.new" "$ADB_ROOT/etc/init.d/S58dockerd" ;;
            "chmod 755 '/data/xiaorui/.install/ma-server-service.sh.new' && mv '/data/xiaorui/.install/ma-server-service.sh.new' '/data/xiaorui/ma-server-service.sh'")
                chmod 755 "$ADB_ROOT/data/xiaorui/.install/ma-server-service.sh.new"
                mv "$ADB_ROOT/data/xiaorui/.install/ma-server-service.sh.new" "$ADB_ROOT/data/xiaorui/ma-server-service.sh" ;;
            "chmod 755 '/etc/init.d/.S99xiaorui-ma-server.new' && mv '/etc/init.d/.S99xiaorui-ma-server.new' '/etc/init.d/S99xiaorui-ma-server'")
                chmod 755 "$ADB_ROOT/etc/init.d/.S99xiaorui-ma-server.new"
                mv "$ADB_ROOT/etc/init.d/.S99xiaorui-ma-server.new" "$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" ;;
            "chmod 600 '/data/xiaorui/.install/ma-server.env.example.new' && mv '/data/xiaorui/.install/ma-server.env.example.new' '/data/xiaorui/ma-server.env'")
                chmod 600 "$ADB_ROOT/data/xiaorui/.install/ma-server.env.example.new"
                mv "$ADB_ROOT/data/xiaorui/.install/ma-server.env.example.new" "$ADB_ROOT/data/xiaorui/ma-server.env" ;;
            "test -x '/data/xiaorui/ma-server-service.sh'") [ -x "$ADB_ROOT/data/xiaorui/ma-server-service.sh" ] ;;
            "test -x '/etc/init.d/S99xiaorui-ma-server'") [ -x "$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" ] ;;
            "test -x '/userdata/xiaorui/docker-runtime/start-docker.sh'") [ -x "$ADB_ROOT/userdata/xiaorui/docker-runtime/start-docker.sh" ] ;;
            "test -x '/userdata/xiaorui/docker-runtime/stop-docker.sh'") [ -x "$ADB_ROOT/userdata/xiaorui/docker-runtime/stop-docker.sh" ] ;;
            "test -x '/etc/init.d/S58dockerd'") [ -x "$ADB_ROOT/etc/init.d/S58dockerd" ] ;;
            "test -r '/data/xiaorui/ma-server.env'") [ -r "$ADB_ROOT/data/xiaorui/ma-server.env" ] ;;
            *) echo "unexpected adb shell: $CMD" >&2; exit 91 ;;
        esac
        ;;
    push)
        SRC=$2 DST=$3
        case "$DST" in
            /data/xiaorui/.install/ma-server-service.sh.new) TARGET="$ADB_ROOT/data/xiaorui/.install/ma-server-service.sh.new" ;;
            /etc/init.d/.S99xiaorui-ma-server.new) TARGET="$ADB_ROOT/etc/init.d/.S99xiaorui-ma-server.new" ;;
            /data/xiaorui/.install/ma-server.env.example.new) TARGET="$ADB_ROOT/data/xiaorui/.install/ma-server.env.example.new" ;;
            /userdata/xiaorui/docker-runtime/.install/start-docker.sh.new) TARGET="$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/start-docker.sh.new" ;;
            /userdata/xiaorui/docker-runtime/.install/stop-docker.sh.new) TARGET="$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/stop-docker.sh.new" ;;
            /userdata/xiaorui/docker-runtime/.install/daemon.json.new) TARGET="$ADB_ROOT/userdata/xiaorui/docker-runtime/.install/daemon.json.new" ;;
            /etc/init.d/.S58dockerd.new) TARGET="$ADB_ROOT/etc/init.d/.S58dockerd.new" ;;
            *) echo "unexpected push target: $DST" >&2; exit 92 ;;
        esac
        cp "$SRC" "$TARGET" ;;
    *) echo "unexpected adb operation: $1" >&2; exit 93 ;;
esac
ADB
chmod +x "$TMP/bin/adb"
export PATH="$TMP/bin:$PATH" ADB_LOG="$TMP/adb.log" ADB_ROOT="$TMP/remote"

set +e
USERDATA_MOUNTED=0 "$ROOT/tools/deploy-ma-server-service.sh" test-board >"$TMP/missing-mount.log" 2>&1
STATUS=$?
set -e
[ "$STATUS" -ne 0 ] || { echo 'installer accepted missing /userdata mount' >&2; exit 1; }
if grep -q '^push ' "$ADB_LOG"; then echo 'installer pushed files before checking /userdata' >&2; exit 1; fi

echo 'operator config' >"$ADB_ROOT/data/xiaorui/ma-server.env"
OUTPUT=$("$ROOT/tools/deploy-ma-server-service.sh" test-board 2>&1)
printf '%s\n' "$OUTPUT" | grep -q 'staged without starting MA'
[ -x "$ADB_ROOT/data/xiaorui/ma-server-service.sh" ] || { echo 'service script missing or not executable' >&2; exit 1; }
[ -x "$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" ] || { echo 'init hook missing or not executable' >&2; exit 1; }
grep -q 'startup retry scheduled' "$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" || {
    echo 'latest MA boot retry hook was not installed' >&2
    exit 1
}
[ -x "$ADB_ROOT/etc/init.d/S58dockerd" ] || { echo 'Docker init hook missing or not executable' >&2; exit 1; }
[ -x "$ADB_ROOT/userdata/xiaorui/docker-runtime/start-docker.sh" ] || { echo 'Docker startup script missing' >&2; exit 1; }
[ -x "$ADB_ROOT/userdata/xiaorui/docker-runtime/stop-docker.sh" ] || { echo 'Docker shutdown script missing' >&2; exit 1; }
[ -f "$ADB_ROOT/userdata/xiaorui/docker-runtime/daemon.json" ] || { echo 'Docker daemon config missing' >&2; exit 1; }
[ "$(cat "$ADB_ROOT/data/xiaorui/ma-server.env")" = 'operator config' ] || { echo 'installer overwrote MA config' >&2; exit 1; }
if grep -E 'docker (pull|start)|ma-server-service.sh (start|restart)' "$ADB_LOG"; then
    echo 'installer tried to start or pull MA' >&2
    exit 1
fi
cat >"$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" <<'OLD_MANAGED_HOOK'
#!/bin/sh
# Start MA after Docker and the local Snapserver have been started.
SERVICE=${XR_MA_SERVER_SERVICE:-/data/xiaorui/ma-server-service.sh}
case "${1:-start}" in
    start) [ ! -x "$SERVICE" ] || "$SERVICE" start ;;
    stop) [ ! -x "$SERVICE" ] || "$SERVICE" stop ;;
    *) exit 2 ;;
esac
OLD_MANAGED_HOOK
rm "$ADB_ROOT/data/xiaorui/ma-server.env"
"$ROOT/tools/deploy-ma-server-service.sh" test-board >/dev/null
[ -f "$ADB_ROOT/data/xiaorui/ma-server.env" ] || { echo 'example config was not installed when absent' >&2; exit 1; }
[ -x "$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" ] || { echo 'updated MA init hook is not executable' >&2; exit 1; }
grep -q 'startup retry scheduled' "$ADB_ROOT/etc/init.d/S99xiaorui-ma-server" || {
    echo 'installer did not refresh an older managed MA init hook' >&2
    exit 1
}
[ "$(stat -c %a "$ADB_ROOT/data/xiaorui/ma-server.env")" = 600 ] || { echo 'example config permissions are not 0600' >&2; exit 1; }
sed 's/Start Docker before MA/Start Docker from persistent userdata before MA/' \
    "$ADB_ROOT/etc/init.d/S58dockerd" >"$TMP/legacy-docker-hook"
cp "$TMP/legacy-docker-hook" "$ADB_ROOT/etc/init.d/S58dockerd"
"$ROOT/tools/deploy-ma-server-service.sh" test-board >"$TMP/legacy-hook.log" 2>&1 || {
    cat "$TMP/legacy-hook.log" >&2
    echo 'installer rejected a compatible older managed Docker hook' >&2
    exit 1
}
printf 'unexpected hook\n' >"$ADB_ROOT/etc/init.d/S99xiaorui-ma-server"
PUSHES_BEFORE=$(grep -c '^push ' "$ADB_LOG")
set +e
"$ROOT/tools/deploy-ma-server-service.sh" test-board >"$TMP/conflict.log" 2>&1
STATUS=$?
set -e
[ "$STATUS" -eq 4 ] || { echo "expected hook conflict exit 4, got $STATUS" >&2; exit 1; }
PUSHES_AFTER=$(grep -c '^push ' "$ADB_LOG")
[ "$PUSHES_BEFORE" -eq "$PUSHES_AFTER" ] || { echo 'installer pushed despite hook conflict' >&2; exit 1; }
printf '%s\n' 'deploy MA service installer tests: PASS (mount guard, atomic install, config preservation, no service start)'
