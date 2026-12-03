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
PRELOAD_IMAGE_TAR=${XR_MA_PRELOAD_IMAGE_TAR:-$USERDATA_ROOT/xiaorui/ma-server-image.tar.gz}
MA_CREDENTIALS_FILE=${XR_MA_CREDENTIALS_FILE:-/data/xiaorui/snapcast/music-state/private/ma-credentials.json}
AUTO_PROVISION=${XR_MA_AUTO_PROVISION:-1}
AUTO_PROVISION_PID=${XR_MA_AUTO_PROVISION_PID:-/run/xiaorui-ma-auto-provision.pid}
AUTO_PROVISION_LOG=${XR_MA_AUTO_PROVISION_LOG:-/data/xiaorui/ma-auto-provision.log}
PYTHON_BIN=${XR_MA_PYTHON_BIN:-/data/gwvenv/bin/python}
GATEWAY_SERVER=${XR_MA_GATEWAY_SERVER:-/data/xiaorui-gateway/server}
MOUNTS_FILE=${XR_MA_MOUNTS_FILE:-/proc/mounts}
RESOLV_CONF=${XR_MA_RESOLV_CONF:-/etc/resolv.conf}
DNS_WAIT_SECONDS=${XR_MA_DNS_WAIT_SECONDS:-120}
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

host_dns_ready() {
    [ -r "$RESOLV_CONF" ] || return 1
    awk '
        function valid_ipv4(address, parts, count, i) {
            count = split(address, parts, ".")
            if (count != 4) return 0
            for (i = 1; i <= count; i++) {
                if (parts[i] !~ /^[0-9]+$/ || parts[i] + 0 > 255) return 0
            }
            return 1
        }
        $1 == "nameserver" && NF >= 2 {
            address = $2
            if (valid_ipv4(address) && address !~ /^127\./ && address != "0.0.0.0") {
                found = 1
            } else if (address ~ /^[0-9A-Fa-f:]+$/ && address ~ /:/ &&
                       address != "::" && address != "::1" &&
                       address != "0:0:0:0:0:0:0:0" &&
                       address != "0:0:0:0:0:0:0:1") {
                found = 1
            }
        }
        END { exit !found }
    ' "$RESOLV_CONF"
}

wait_for_host_dns() {
    case "$DNS_WAIT_SECONDS" in
        ''|*[!0-9]*) fail "XR_MA_DNS_WAIT_SECONDS must be a non-negative integer" ;;
    esac
    waited=0
    while ! host_dns_ready; do
        [ "$waited" -lt "$DNS_WAIT_SECONDS" ] \
            || fail "host DNS is not ready in $RESOLV_CONF; MA was not started"
        sleep 1
        waited=$((waited + 1))
    done
}

sync_container_dns() {
    resolv_path=$("$DOCKER" inspect --type container --format '{{.ResolvConfPath}}' "$NAME" 2>/dev/null) \
        || fail "cannot read MA container resolver path"
    case "$resolv_path" in
        "$DOCKER_ROOT"/containers/*/resolv.conf) ;;
        *) fail "unexpected MA resolver path: $resolv_path" ;;
    esac
    [ -f "$resolv_path" ] && [ -w "$resolv_path" ] \
        || fail "MA resolver file is unavailable: $resolv_path"

    dns_tmp="$resolv_path.tmp.$$"
    awk '
        function valid_ipv4(address, parts, count, i) {
            count = split(address, parts, ".")
            if (count != 4) return 0
            for (i = 1; i <= count; i++) {
                if (parts[i] !~ /^[0-9]+$/ || parts[i] + 0 > 255) return 0
            }
            return 1
        }
        $1 == "nameserver" && NF >= 2 {
            address = $2
            if (valid_ipv4(address) && address !~ /^127\./ && address != "0.0.0.0") {
                print "nameserver " address
            } else if (address ~ /^[0-9A-Fa-f:]+$/ && address ~ /:/ &&
                       address != "::" && address != "::1" &&
                       address != "0:0:0:0:0:0:0:0" &&
                       address != "0:0:0:0:0:0:0:1") {
                print "nameserver " address
            }
        }
    ' "$RESOLV_CONF" >"$dns_tmp" || fail "cannot read host DNS configuration"
    [ -s "$dns_tmp" ] || { rm -f "$dns_tmp"; fail "host DNS has no usable nameserver"; }

    # Docker bind-mounts this file into the container. Truncate/write in place
    # so the container sees DHCP changes without requiring a container restart.
    if ! cmp -s "$dns_tmp" "$resolv_path"; then
        cat "$dns_tmp" >"$resolv_path" || { rm -f "$dns_tmp"; fail "cannot update MA resolver"; }
        chmod 644 "$resolv_path" || { rm -f "$dns_tmp"; fail "cannot set MA resolver permissions"; }
    fi
    rm -f "$dns_tmp"
    log "MA DNS synchronized from $RESOLV_CONF"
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
    if ! "$DOCKER" image inspect "$IMAGE" >/dev/null 2>&1 && [ -f "$PRELOAD_IMAGE_TAR" ]; then
        log "loading preinstalled MA image from $PRELOAD_IMAGE_TAR..."
        "$DOCKER" load -i "$PRELOAD_IMAGE_TAR" \
            || fail "failed to load preinstalled MA image: $PRELOAD_IMAGE_TAR"
        rm -f "$PRELOAD_IMAGE_TAR"
    fi
    "$DOCKER" image inspect "$IMAGE" >/dev/null 2>&1 \
        || fail "MA image is not present; run '$0 pull' after Docker and network are ready"
    mkdir -p "$DATA_DIR" || fail "cannot create MA data directory: $DATA_DIR"
    chmod 700 "$DATA_DIR" || fail "cannot secure MA data directory: $DATA_DIR"
    if [ ! -s "$DATA_DIR/settings.json" ]; then
        cat >"$DATA_DIR/settings.json" <<'EOF'
{
  "providers": {
    "snapcast": {
      "values": {
        "snapcast_use_external_server": true,
        "snapcast_server_host": "127.0.0.1"
      },
      "type": "player",
      "domain": "snapcast",
      "instance_id": "snapcast",
      "enabled": true,
      "name": "Snapcast",
      "default_name": "Snapcast",
      "last_error": null,
      "setup_data": {}
    }
  }
}
EOF
        chmod 600 "$DATA_DIR/settings.json"
    fi
    "$DOCKER" create \
        --name "$NAME" \
        --network host \
        --restart unless-stopped \
        --volume "$DATA_DIR:/data" \
        "$IMAGE" >/dev/null || fail "failed to create MA container"
}

spawn_auto_provision() {
    [ "$AUTO_PROVISION" = "1" ] || return 0
    [ ! -s "$MA_CREDENTIALS_FILE" ] || return 0
    [ -x "$PYTHON_BIN" ] || return 0
    [ -d "$GATEWAY_SERVER" ] || return 0
    if [ -r "$AUTO_PROVISION_PID" ]; then
        ap_pid=$(cat "$AUTO_PROVISION_PID" 2>/dev/null || true)
        case "$ap_pid" in
            ''|*[!0-9]*) ;;
            *)
                if kill -0 "$ap_pid" 2>/dev/null; then
                    return 0
                fi
                ;;
        esac
    fi
    (
        trap 'rm -f "$AUTO_PROVISION_PID"' EXIT
        PYTHONPATH="$GATEWAY_SERVER" "$PYTHON_BIN" -c \
            'import json; from core.utils.music_assistant import auto_provision_local; print(json.dumps(auto_provision_local(), ensure_ascii=False))' \
            >>"$AUTO_PROVISION_LOG" 2>&1 || true
    ) </dev/null >/dev/null 2>&1 &
    echo "$!" >"$AUTO_PROVISION_PID"
    log "auto-provision scheduled in background"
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
        # dockerd may start an auto-restart container before DHCP has populated
        # the host resolver. On first creation, ResolvConfPath is only allocated
        # after the initial docker start, so ensure the container is running
        # before syncing resolv.conf.
        wait_for_host_dns
        if container_running; then
            sync_container_dns
            spawn_auto_provision
            log "container already running: $NAME"
            exit 0
        fi
        "$DOCKER" start "$NAME" >/dev/null || fail "failed to start MA container"
        container_running || fail "MA container exited during startup; inspect logs with '$0 logs'"
        sync_container_dns
        spawn_auto_provision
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
