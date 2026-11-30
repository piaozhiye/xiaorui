#!/bin/sh
# Manage the official Music Assistant Server container on RK3562.
# Keep the image and persistent state separate from the read-only system image.
set -eu

CONFIG=${XR_MA_SERVER_CONFIG:-/data/xiaorui/ma-server.env}
if [ -r "$CONFIG" ]; then
    # The root-owned service configuration is shell syntax, matching other
    # RK3562 service scripts in this tree.
    # shellcheck disable=SC1090
    . "$CONFIG"
fi

DOCKER=${XR_MA_DOCKER_BIN:-/userdata/xiaorui/docker-runtime/docker/docker}
IMAGE=${XR_MA_IMAGE:-ghcr.io/music-assistant/server:2.10.13}
NAME=${XR_MA_CONTAINER_NAME:-music-assistant-server}
USERDATA_ROOT=${XR_MA_USERDATA_ROOT:-/userdata}
DOCKER_ROOT=${XR_MA_DOCKER_ROOT:-$USERDATA_ROOT/docker}
DATA_DIR=${XR_MA_DATA_DIR:-$USERDATA_ROOT/xiaorui/music-assistant}
MOUNTS_FILE=${XR_MA_MOUNTS_FILE:-/proc/mounts}
LOG_LINES=${XR_MA_LOG_LINES:-100}

log() { echo "[ma-server] $*"; }
fail() { log "$*" >&2; exit 1; }

usage() {
    echo "usage: $0 {pull|start|stop|restart|status|logs}" >&2
    exit 2
}

docker_ready() {
    command -v "$DOCKER" >/dev/null 2>&1 || fail "Docker CLI not found: $DOCKER"
    "$DOCKER" info >/dev/null 2>&1 || fail "Docker daemon is unavailable"
    case "$DOCKER_ROOT" in
        "$USERDATA_ROOT"/*) ;;
        *) fail "Docker data root must be below $USERDATA_ROOT: $DOCKER_ROOT" ;;
    esac
    actual_root=$("$DOCKER" info --format '{{.DockerRootDir}}' 2>/dev/null) \
        || fail "cannot read Docker data root"
    [ "$actual_root" = "$DOCKER_ROOT" ] \
        || fail "Docker data root is $actual_root, expected $DOCKER_ROOT"
}

userdata_ready() {
    [ -r "$MOUNTS_FILE" ] || fail "mount table is unavailable: $MOUNTS_FILE"
    awk -v mount="$USERDATA_ROOT" '$2 == mount { found=1 } END { exit !found }' "$MOUNTS_FILE" \
        || fail "$USERDATA_ROOT is not mounted; refusing to store MA data on rootfs"
    case "$DATA_DIR" in
        "$USERDATA_ROOT"/*) ;;
        *) fail "MA data directory must be below $USERDATA_ROOT: $DATA_DIR" ;;
    esac
}

container_exists() {
    "$DOCKER" inspect --type container "$NAME" >/dev/null 2>&1
}

container_running() {
    running=$("$DOCKER" inspect --type container --format '{{.State.Running}}' "$NAME" 2>/dev/null || true)
    [ "$running" = true ]
}

ensure_container() {
    if container_exists; then
        return 0
    fi
    "$DOCKER" image inspect "$IMAGE" >/dev/null 2>&1 \
        || fail "MA image is not present; run '$0 pull' after Docker and network are ready"
    mkdir -p "$DATA_DIR" || fail "cannot create MA data directory: $DATA_DIR"
    chmod 700 "$DATA_DIR" || fail "cannot secure MA data directory: $DATA_DIR"
    "$DOCKER" create \
        --name "$NAME" \
        --network host \
        --restart unless-stopped \
        --volume "$DATA_DIR:/data" \
        "$IMAGE" >/dev/null || fail "failed to create MA container"
}

command_name=${1:-}
[ "$#" -le 1 ] || usage
case "$command_name" in
    pull)
        userdata_ready
        docker_ready
        "$DOCKER" pull "$IMAGE"
        ;;
    start)
        userdata_ready
        docker_ready
        ensure_container
        if container_running; then
            log "container already running: $NAME"
            exit 0
        fi
        "$DOCKER" start "$NAME" >/dev/null || fail "failed to start MA container"
        container_running || fail "MA container exited during startup; inspect logs with '$0 logs'"
        log "container started: $NAME (MA may still be initializing on TCP 8095)"
        ;;
    stop)
        docker_ready
        if ! container_exists; then
            log "container is not installed: $NAME"
            exit 0
        fi
        if container_running; then
            "$DOCKER" stop -t 20 "$NAME" >/dev/null || fail "failed to stop MA container"
        fi
        log "container stopped: $NAME"
        ;;
    restart)
        "$0" stop
        "$0" start
        ;;
    status)
        docker_ready
        if ! container_exists; then
            log "container is not installed: $NAME"
            exit 1
        fi
        if container_running; then
            log "container running: $NAME"
        else
            log "container stopped: $NAME"
            exit 1
        fi
        ;;
    logs)
        docker_ready
        case "$LOG_LINES" in ''|*[!0-9]*) fail "XR_MA_LOG_LINES must be a non-negative integer" ;; esac
        "$DOCKER" logs --tail "$LOG_LINES" "$NAME"
        ;;
    *) usage ;;
esac
