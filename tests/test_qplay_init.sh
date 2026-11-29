#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
cat >"$TMP/service" <<'SERVICE'
#!/bin/sh
printf '%s\n' "$1" >>"$XR_QPLAY_TEST_CALLS"
SERVICE
chmod +x "$TMP/service"
export XR_QPLAY_CONFIG="$TMP/config" XR_QPLAY_SERVICE="$TMP/service"
export XR_QPLAY_TEST_CALLS="$TMP/calls"

OUTPUT=$(sh "$ROOT/ports/rk3562/init-S99zzxiaorui-qplay" start)
printf '%s\n' "$OUTPUT" | grep -q 'not configured; skipping'
[ ! -e "$TMP/calls" ]

printf 'XR_QPLAY_ENABLED=0\n' >"$TMP/config"
OUTPUT=$(sh "$ROOT/ports/rk3562/init-S99zzxiaorui-qplay" start)
printf '%s\n' "$OUTPUT" | grep -q 'disabled; skipping'
[ ! -e "$TMP/calls" ]

printf 'XR_QPLAY_ENABLED=1\n' >"$TMP/config"
sh "$ROOT/ports/rk3562/init-S99zzxiaorui-qplay" start
[ "$(cat "$TMP/calls")" = start ]
sh "$ROOT/ports/rk3562/init-S99zzxiaorui-qplay" stop
[ "$(tail -n 1 "$TMP/calls")" = stop ]
printf '%s\n' 'QPlay init hook tests: PASS (disabled-safe, opt-in start, stop)'
