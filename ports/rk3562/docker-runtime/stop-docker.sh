#!/bin/sh
set -eu
ROOT=/userdata/xiaorui/docker-runtime
BIN=$ROOT/docker
PID_FILE=${XR_DOCKER_PID_FILE:-/run/docker.pid}
export PATH="$BIN:/usr/sbin:/usr/bin:/sbin:/bin"
if "$BIN/docker" info >/dev/null 2>&1; then
    "$BIN/docker" stop -t 20 music-assistant-server >/dev/null 2>&1 || true
fi
if [ -r "$PID_FILE" ]; then
    pid=$(cat "$PID_FILE")
else
    pid=
fi
case "$pid" in ''|*[!0-9]*) exit 0 ;; esac
[ -r "/proc/$pid/comm" ] || exit 0
[ "$(cat "/proc/$pid/comm")" = dockerd ] || exit 0
kill "$pid" 2>/dev/null || true
i=0
while [ "$i" -lt 20 ]; do
    kill -0 "$pid" 2>/dev/null || exit 0
    sleep 1
    i=$((i + 1))
done
echo "[docker] dockerd did not stop in time" >&2
exit 1
