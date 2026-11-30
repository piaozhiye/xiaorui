#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
INIT=$ROOT/ports/rk3562/init-S58dockerd
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

cat >"$TMP/start" <<'EOF_START'
#!/bin/sh
echo start >> "$CALLS"
[ "${FAIL_START:-0}" = 0 ]
EOF_START
chmod +x "$TMP/start"
export XR_DOCKER_START="$TMP/start"
export CALLS="$TMP/calls"

sh -n "$INIT"
"$INIT" start >"$TMP/out" 2>&1
grep -Fx start "$CALLS" >/dev/null

: >"$CALLS"
FAIL_START=1 "$INIT" start >"$TMP/out" 2>&1
grep -Fx start "$CALLS" >/dev/null
grep -q 'continuing boot without Docker' "$TMP/out"

: >"$CALLS"
"$INIT" stop >"$TMP/out" 2>&1
[ ! -s "$CALLS" ]

if "$INIT" invalid >"$TMP/out" 2>&1; then
    echo "Docker init hook accepted an invalid action" >&2
    exit 1
fi
grep -q 'usage:' "$TMP/out"

START=$ROOT/ports/rk3562/docker-runtime/start-docker.sh
mkdir -p "$TMP/fakebin"
cat >"$TMP/fakebin/mkdir" <<'EOF_MKDIR'
#!/bin/sh
echo "$*" >> "$XR_DOCKER_TEST_MKDIRS"
EOF_MKDIR
cat >"$TMP/fakebin/mount" <<'EOF_MOUNT'
#!/bin/sh
exit 1
EOF_MOUNT
cat >"$TMP/fakebin/setsid" <<'EOF_SETSID'
#!/bin/sh
exit 1
EOF_SETSID
cat >"$TMP/fakebin/pgrep" <<'EOF_PGREP'
#!/bin/sh
exit 1
EOF_PGREP
cat >"$TMP/fakebin/sleep" <<'EOF_SLEEP'
#!/bin/sh
exit 0
EOF_SLEEP
chmod +x "$TMP/fakebin/"*
export XR_DOCKER_TEST_MKDIRS="$TMP/mkdir.calls"
export XR_DOCKER_RUNTIME_ROOT="$TMP/runtime"
export PATH="$TMP/fakebin:$PATH"
set +e
XR_DOCKER_MOUNTS_FILE="$TMP/no-mounts" "$START" >"$TMP/out" 2>&1
STATUS=$?
set -e
[ "$STATUS" -ne 0 ] || { echo 'Docker startup accepted missing /userdata mount' >&2; exit 1; }
grep -q '/userdata is not mounted' "$TMP/out" || {
    echo 'Docker startup did not explain the missing /userdata mount' >&2
    exit 1
}
if [ -f "$TMP/mkdir.calls" ] && grep -q '/userdata/docker' "$TMP/mkdir.calls"; then
    echo 'Docker startup touched its data root before checking the mount' >&2
    exit 1
fi

echo 'Docker runtime init tests passed'
