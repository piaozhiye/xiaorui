#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SERVICE=$ROOT/ports/rk3562/ma-server-service.sh
TMP=$(mktemp -d)
cleanup() { rm -rf "$TMP"; }
trap cleanup EXIT HUP INT TERM

mkdir -p "$TMP/bin" "$TMP/userdata/xiaorui/music-assistant"
mkdir -p "$TMP/userdata/docker/containers/fake-container"
touch "$TMP/userdata-mounted"
cat >"$TMP/resolv.conf" <<'EOF_RESOLV'
nameserver 203.0.113.1
nameserver 0.0.0.0
search lan
EOF_RESOLV
RESOLV_PATH=$TMP/userdata/docker/containers/fake-container/resolv.conf
printf '# initially captured before DHCP\n' >"$RESOLV_PATH"
cat >"$TMP/mounts" <<EOF_MOUNTS
/dev/test $TMP/userdata ext4 rw,relatime 0 0
EOF_MOUNTS
cat >"$TMP/config" <<EOF_CONFIG
XR_MA_IMAGE=ghcr.io/music-assistant/server:2.10.13
XR_MA_CONTAINER_NAME=music-assistant-server
XR_MA_DATA_DIR=$TMP/userdata/xiaorui/music-assistant
EOF_CONFIG
cat >"$TMP/bin/docker" <<'EOF_DOCKER'
#!/bin/sh
set -eu
printf '%s\n' "$*" >> "$XR_TEST_DOCKER_CALLS"
case "$1" in
    info)
        [ "${XR_TEST_DOCKER_DOWN:-0}" = 0 ] || exit 1
        if [ "${2:-}" = --format ]; then echo "$XR_TEST_DOCKER_ROOT"; fi
        ;;
    image)
        [ "$2" = inspect ] || exit 2
        [ -e "$XR_TEST_IMAGE" ]
        ;;
    inspect)
        [ -e "$XR_TEST_CONTAINER" ] || exit 1
        case "$*" in
            *"--format"*)
                case "$*" in
                    *ResolvConfPath*) echo "$XR_TEST_RESOLV_PATH" ;;
                    *) if [ -e "$XR_TEST_RUNNING" ]; then echo true; else echo false; fi ;;
                esac
                ;;
        esac
        ;;
    create)
        : > "$XR_TEST_CONTAINER"
        : > "$XR_TEST_IMAGE"
        : > "$XR_TEST_RESOLV_PATH"
        echo fake-container-id
        ;;
    start) : > "$XR_TEST_RUNNING" ;;
    stop) rm -f "$XR_TEST_RUNNING" ;;
    pull) : > "$XR_TEST_IMAGE" ;;
    logs) echo fake-ma-log ;;
    *) echo "unexpected fake docker command: $*" >&2; exit 2 ;;
esac
EOF_DOCKER
chmod +x "$TMP/bin/docker"

export PATH="$TMP/bin:/usr/bin:/bin"
export XR_MA_SERVER_CONFIG="$TMP/config"
export XR_MA_DOCKER_BIN="$TMP/bin/docker"
export XR_MA_USERDATA_ROOT="$TMP/userdata"
export XR_MA_DOCKER_ROOT="$TMP/userdata/docker"
export XR_MA_MOUNTS_FILE="$TMP/mounts"
export XR_TEST_DOCKER_CALLS="$TMP/docker.calls"
export XR_TEST_CONTAINER="$TMP/container"
export XR_TEST_RUNNING="$TMP/running"
export XR_TEST_IMAGE="$TMP/image"
export XR_TEST_DOCKER_ROOT="$TMP/userdata/docker"
export XR_MA_RESOLV_CONF="$TMP/resolv.conf"
export XR_MA_DNS_WAIT_SECONDS=0
export XR_TEST_RESOLV_PATH="$RESOLV_PATH"

sh -n "$SERVICE"

# Installation is an explicit step; boot must not download a multi-GB image.
if "$SERVICE" start >"$TMP/out" 2>&1; then
    echo "start unexpectedly pulled/created an image before pull" >&2
    exit 1
fi
grep -q 'run.*pull' "$TMP/out"
[ ! -e "$XR_TEST_CONTAINER" ]

# Pull uses the configured, versioned arm64 server image.
"$SERVICE" pull >"$TMP/out"
grep -Fx 'pull ghcr.io/music-assistant/server:2.10.13' "$XR_TEST_DOCKER_CALLS" >/dev/null

# Start creates one host-network container with persistent userdata storage.
: > "$XR_TEST_DOCKER_CALLS"
"$SERVICE" start >"$TMP/out"
grep -F -- '--network host' "$XR_TEST_DOCKER_CALLS" >/dev/null
grep -F -- '--restart unless-stopped' "$XR_TEST_DOCKER_CALLS" >/dev/null
grep -F -- "$TMP/userdata/xiaorui/music-assistant:/data" "$XR_TEST_DOCKER_CALLS" >/dev/null
grep -F -- 'ghcr.io/music-assistant/server:2.10.13' "$XR_TEST_DOCKER_CALLS" >/dev/null
grep -q 'container started: music-assistant-server' "$TMP/out"
grep -Fx 'nameserver 203.0.113.1' "$RESOLV_PATH" >/dev/null
if grep -q '0.0.0.0' "$RESOLV_PATH"; then
    echo "invalid DHCP resolver leaked into MA container" >&2
    exit 1
fi

# Every boot/start repairs Docker's stale resolver snapshot using current DHCP DNS.
printf '# stale empty resolver captured by dockerd\n' >"$RESOLV_PATH"
cat >"$TMP/resolv.conf" <<'EOF_RESOLV'
nameserver 198.51.100.1
EOF_RESOLV
: > "$XR_TEST_DOCKER_CALLS"
"$SERVICE" start >"$TMP/out"
grep -Fx 'nameserver 198.51.100.1' "$RESOLV_PATH" >/dev/null
if grep -q '203.0.113.1' "$RESOLV_PATH"; then
    echo "stale resolver survived DHCP change" >&2
    exit 1
fi

# Do not silently preserve stale DNS when DHCP has not supplied a usable server.
printf 'nameserver 0.0.0.0\nnameserver 127.0.0.1\nnameserver 0:0:0:0:0:0:0:1\n' >"$TMP/resolv.conf"
cp "$RESOLV_PATH" "$TMP/resolver.before-no-dns"
if "$SERVICE" start >"$TMP/out" 2>&1; then
    echo "start unexpectedly accepted an empty/loopback-only host resolver" >&2
    exit 1
fi
grep -q 'host DNS is not ready' "$TMP/out"
cmp "$TMP/resolver.before-no-dns" "$RESOLV_PATH"
printf 'nameserver 198.51.100.1\n' >"$TMP/resolv.conf"

# Start is idempotent and does not create a second container.
: > "$XR_TEST_DOCKER_CALLS"
"$SERVICE" start >"$TMP/out"
if grep -q '^create ' "$XR_TEST_DOCKER_CALLS"; then
    echo "idempotent start recreated the container" >&2
    exit 1
fi

# Status, logs and stop are scoped to the configured MA container.
"$SERVICE" status >"$TMP/out"
grep -q 'running' "$TMP/out"
"$SERVICE" logs >"$TMP/out"
grep -q 'fake-ma-log' "$TMP/out"
"$SERVICE" stop >"$TMP/out"
grep -q '^stop -t 20 music-assistant-server$' "$XR_TEST_DOCKER_CALLS"

# A missing userdata mount must fail closed before invoking Docker.
sed "\\| $TMP/userdata |d" "$TMP/mounts" > "$TMP/no-userdata-mounts"
cp "$TMP/docker.calls" "$TMP/calls.before"
if XR_MA_MOUNTS_FILE="$TMP/no-userdata-mounts" "$SERVICE" start >"$TMP/out" 2>&1; then
    echo "start unexpectedly used rootfs for MA state" >&2
    exit 1
fi
grep -F "$TMP/userdata is not mounted" "$TMP/out" >/dev/null
cmp "$TMP/calls.before" "$TMP/docker.calls"

# Pull must not populate the default rootfs-backed Docker directory.
if XR_TEST_DOCKER_ROOT=/var/lib/docker "$SERVICE" pull >"$TMP/out" 2>&1; then
    echo "pull unexpectedly accepted a Docker data root outside userdata" >&2
    exit 1
fi
grep -q 'expected' "$TMP/out"

# A configured state directory outside the persistent userdata mount is rejected.
cat >"$TMP/invalid-data-config" <<EOF_BAD_CONFIG
XR_MA_IMAGE=ghcr.io/music-assistant/server:2.10.13
XR_MA_CONTAINER_NAME=music-assistant-server
XR_MA_DATA_DIR=$TMP/rootfs/ma-data
EOF_BAD_CONFIG
if XR_MA_SERVER_CONFIG="$TMP/invalid-data-config" "$SERVICE" start >"$TMP/out" 2>&1; then
    echo "start unexpectedly accepted MA data outside userdata" >&2
    exit 1
fi
grep -q 'must be below' "$TMP/out"

# A missing daemon is reported without touching a container.
cp "$XR_TEST_CONTAINER" "$TMP/container.before"
if XR_TEST_DOCKER_DOWN=1 "$SERVICE" start >"$TMP/out" 2>&1; then
    echo "start unexpectedly succeeded without a Docker daemon" >&2
    exit 1
fi
grep -q 'Docker daemon is unavailable' "$TMP/out"
cmp "$TMP/container.before" "$XR_TEST_CONTAINER"

echo 'MA server service tests passed'
