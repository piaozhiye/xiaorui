#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d)
CHILD=
cleanup() {
    if [ -n "$CHILD" ]; then kill "$CHILD" 2>/dev/null || true; wait "$CHILD" 2>/dev/null || true; fi
    rm -rf "$TMP"
}
trap cleanup EXIT HUP INT TERM
mkdir -p "$TMP/bin" "$TMP/run" "$TMP/log"
mkfifo "$TMP/qplay.pcm"
cat >"$TMP/bin/gmediarender" <<'RENDERER'
#!/bin/sh
printf '%s\n' "$*" >> "$XR_TEST_RENDERER_ARGS"
while :; do sleep 1; done
RENDERER
chmod +x "$TMP/bin/gmediarender"
cat >"$TMP/config" <<EOF
XR_QPLAY_ENABLED=1
XR_QPLAY_RENDERER_BIN=$TMP/bin/gmediarender
XR_QPLAY_PCM_FIFO=$TMP/qplay.pcm
XR_QPLAY_PID_FILE=$TMP/run/qplay.pid
XR_QPLAY_LOG_FILE=$TMP/log/qplay.log
XR_QPLAY_UUID=12345678-1234-5234-8234-123456789abc
XR_QPLAY_NAME='Xiaorui QPlay Test'
XR_QPLAY_CONFIG=$TMP/config
XR_QPLAY_ROLE=server-client
EOF
export XR_TEST_RENDERER_ARGS="$TMP/renderer.args"
export XR_QPLAY_CONFIG="$TMP/config"

sh "$ROOT/ports/rk3562/qplay-renderer-service.sh" start
sleep 0.1
sh "$ROOT/ports/rk3562/qplay-renderer-service.sh" status
grep -F -- '--friendly-name Xiaorui QPlay Test' "$XR_TEST_RENDERER_ARGS" >/dev/null
grep -F -- '--uuid 12345678-1234-5234-8234-123456789abc' "$XR_TEST_RENDERER_ARGS" >/dev/null
grep -F -- 'filesink sync=true' "$XR_TEST_RENDERER_ARGS" >/dev/null
grep -F -- "filesink sync=true location=\"$TMP/qplay.pcm\"" \
    "$XR_TEST_RENDERER_ARGS" >/dev/null
sh "$ROOT/ports/rk3562/qplay-renderer-service.sh" stop
if sh "$ROOT/ports/rk3562/qplay-renderer-service.sh" status >/dev/null 2>&1; then
    echo 'renderer still reports running after stop' >&2
    exit 1
fi

sed 's/^XR_QPLAY_ENABLED=1$/XR_QPLAY_ENABLED=0/' "$TMP/config" >"$TMP/config.new"
mv "$TMP/config.new" "$TMP/config"
if sh "$ROOT/ports/rk3562/qplay-renderer-service.sh" start >/dev/null 2>&1; then
    echo 'disabled renderer unexpectedly started' >&2
    exit 1
fi
sed 's/^XR_QPLAY_ENABLED=0$/XR_QPLAY_ENABLED=1/; s/^XR_QPLAY_ROLE=server-client$/XR_QPLAY_ROLE=client/' "$TMP/config" >"$TMP/config.new"
mv "$TMP/config.new" "$TMP/config"
if sh "$ROOT/ports/rk3562/qplay-renderer-service.sh" start >/dev/null 2>&1; then
    echo 'renderer started in client-only role' >&2
    exit 1
fi
sed 's/^XR_QPLAY_ROLE=client$/XR_QPLAY_ROLE=server-client/; s#^XR_QPLAY_PCM_FIFO=.*#XR_QPLAY_PCM_FIFO=/missing/fifo#' "$TMP/config" >"$TMP/config.new"
mv "$TMP/config.new" "$TMP/config"
if sh "$ROOT/ports/rk3562/qplay-renderer-service.sh" start >/dev/null 2>&1; then
    echo 'renderer started without the Snapserver FIFO' >&2
    exit 1
fi

printf '%s\n' 'QPlay renderer service tests: PASS (role/enable/FIFO guards, renderer args, lifecycle)'
