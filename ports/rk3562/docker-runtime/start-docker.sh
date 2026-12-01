#!/bin/sh
set -eu
ROOT=${XR_DOCKER_RUNTIME_ROOT:-/userdata/xiaorui/docker-runtime}
BIN=${XR_DOCKER_BIN_DIR:-$ROOT/docker}
DATA_ROOT=${XR_DOCKER_DATA_ROOT:-/userdata/docker}
MOUNTS_FILE=${XR_DOCKER_MOUNTS_FILE:-/proc/mounts}
export PATH="$BIN:/usr/sbin:/usr/bin:/sbin:/bin"
if ! awk '$2 == "/userdata" { found=1 } END { exit !found }' "$MOUNTS_FILE"; then
    echo "[docker] /userdata is not mounted; refusing to create Docker data on rootfs" >&2
    exit 1
fi
mkdir -p /sys/fs/cgroup /run/docker /var/run "$DATA_ROOT"
if ! awk '$2 == "/sys/fs/cgroup" && $3 == "cgroup2" { found=1 } END { exit !found }' /proc/mounts; then
    mount -t cgroup2 none /sys/fs/cgroup
fi
if "$BIN/docker" info >/dev/null 2>&1; then
    echo "[docker] daemon already ready"
    exit 0
fi
setsid "$BIN/dockerd" --pidfile=/run/docker.pid --config-file="$ROOT/daemon.json" \
    --host=unix:///var/run/docker.sock --exec-root=/run/docker \
    >>"$ROOT/dockerd.log" 2>&1 </dev/null &
i=0
while [ "$i" -lt 90 ]; do
    if "$BIN/docker" info >/dev/null 2>&1; then
        echo "[docker] daemon ready"
        exit 0
    fi
    if ! pgrep -x dockerd >/dev/null 2>&1; then
        echo "[docker] dockerd exited during startup" >&2
        tail -80 "$ROOT/dockerd.log" >&2 || true
        exit 1
    fi
    sleep 1
    i=$((i + 1))
done
echo "[docker] startup timed out" >&2
tail -80 "$ROOT/dockerd.log" >&2 || true
exit 1
