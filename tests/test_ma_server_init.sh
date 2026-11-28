#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
INIT=$ROOT/ports/rk3562/init-S99xiaorui-ma-server
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

cat >"$TMP/service" <<'EOF_SERVICE'
#!/bin/sh
printf '%s\n' "$*" >> "$XR_TEST_CALLS"
[ "${XR_TEST_SERVICE_FAIL:-0}" = 0 ]
EOF_SERVICE
chmod +x "$TMP/service"
export XR_MA_SERVER_SERVICE="$TMP/service"
export XR_TEST_CALLS="$TMP/calls"

sh -n "$INIT"
"$INIT" start >"$TMP/out" 2>&1
grep -Fx start "$TMP/calls" >/dev/null

: >"$TMP/calls"
XR_TEST_SERVICE_FAIL=1 "$INIT" start >"$TMP/out" 2>&1
grep -Fx start "$TMP/calls" >/dev/null
grep -q 'continuing boot without MA' "$TMP/out"

: >"$TMP/calls"
"$INIT" stop >"$TMP/out" 2>&1
grep -Fx stop "$TMP/calls" >/dev/null

: >"$TMP/calls"
if "$INIT" invalid >"$TMP/out" 2>&1; then
    echo "init hook accepted an invalid action" >&2
    exit 1
fi
grep -q 'usage:' "$TMP/out"

echo 'MA server init tests passed'
