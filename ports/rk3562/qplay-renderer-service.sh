#!/bin/sh
# Optional QQ Music QPlay-compatible UPnP/DLNA renderer.
# Audio is normalized to PCM and sent to Snapserver's default stream FIFO;
# this service never opens the speaker ALSA device directly.
set -eu

CONFIG=${XR_QPLAY_CONFIG:-/data/xiaorui/qplay/service.env}
[ ! -r "$CONFIG" ] || . "$CONFIG"

ENABLED=${XR_QPLAY_ENABLED:-0}
ROLE=${XR_QPLAY_ROLE:-client}
RENDERER=${XR_QPLAY_RENDERER_BIN:-/data/xiaorui/qplay/gmediarender}
PCM_FIFO=${XR_QPLAY_PCM_FIFO:-/data/xiaorui/snapcast/default.raw}
NAME=${XR_QPLAY_NAME:-Xiaorui}
UUID=${XR_QPLAY_UUID:-}
PID_FILE=${XR_QPLAY_PID_FILE:-/data/xiaorui/qplay/run/renderer.pid}
LOG_FILE=${XR_QPLAY_LOG_FILE:-/data/xiaorui/qplay/log/renderer.log}
LIBRARY_PATH=${XR_QPLAY_LIBRARY_PATH:-/usr/lib:/lib}

log() { echo "[qplay-renderer] $*"; }
fail() { log "$*" >&2; exit 1; }

usage() {
    echo "usage: $0 {start|stop|restart|status}" >&2
    exit 2
}

pid_matches() {
    pid=$1
    [ -r "/proc/$pid/cmdline" ] || return 1
    cmd=$(tr '\000' ' ' <"/proc/$pid/cmdline" 2>/dev/null || true)
    case "$cmd" in *"$RENDERER"*) return 0 ;; *) return 1 ;; esac
}

renderer_pid() {
    [ -r "$PID_FILE" ] || return 1
    pid=$(cat "$PID_FILE" 2>/dev/null || true)
    case "$pid" in ''|*[!0-9]*) rm -f "$PID_FILE"; return 1 ;; esac
    if pid_matches "$pid"; then
        echo "$pid"
        return 0
    fi
    rm -f "$PID_FILE"
    return 1
}

stop_renderer() {
    pid=$(renderer_pid) || return 0
    kill -TERM "$pid" 2>/dev/null || true
    n=0
    while [ "$n" -lt 30 ] && kill -0 "$pid" 2>/dev/null; do
        sleep 0.1
        n=$((n + 1))
    done
    if kill -0 "$pid" 2>/dev/null && pid_matches "$pid"; then
        log "renderer PID $pid did not stop; sending KILL"
        kill -KILL "$pid" 2>/dev/null || true
    fi
    rm -f "$PID_FILE"
    log "stopped"
}

start_renderer() {
    [ "$ENABLED" = 1 ] || fail "disabled; set XR_QPLAY_ENABLED=1 in $CONFIG"
    [ "$ROLE" = server-client ] || fail "QPlay input requires Snapcast role=server-client (got $ROLE)"
    [ -x "$RENDERER" ] || fail "renderer binary missing or not executable: $RENDERER"
    [ -p "$PCM_FIFO" ] || fail "Snapserver PCM FIFO is missing: $PCM_FIFO"
    case "$PCM_FIFO" in *[!A-Za-z0-9_./-]*) fail "unsupported characters in PCM FIFO path" ;; esac
    if [ -z "$UUID" ]; then
        for address_file in /sys/class/net/*/address; do
            [ -r "$address_file" ] || continue
            address=$(cat "$address_file" 2>/dev/null || true)
            case "$address" in
                *[!0-9a-fA-F:]*|''|00:00:00:00:00:00) continue ;;
            esac
            hash=$(printf '%s' "$address" | md5sum | awk '{print $1}')
            UUID=$(printf '%s\n' "$hash" | awk '{printf "%s-%s-5%s-8%s-%s\n", substr($0,1,8), substr($0,9,4), substr($0,14,3), substr($0,18,3), substr($0,21,12)}')
            break
        done
    fi
    [ -n "$UUID" ] || fail "cannot derive a stable UUID; set XR_QPLAY_UUID in $CONFIG"
    case "$UUID" in ????????-????-????-????-????????????) ;; *) fail "invalid XR_QPLAY_UUID format" ;; esac
    case "$NAME" in *[!A-Za-z0-9_.\ -]*) fail "unsupported characters in XR_QPLAY_NAME" ;; esac

    if pid=$(renderer_pid); then
        log "already running PID $pid"
        return 0
    fi
    mkdir -p "$(dirname "$PID_FILE")" "$(dirname "$LOG_FILE")"
    # GStreamer converts every accepted source to the Snapserver wire format.
    # filesink writes into Snapserver's mode=create FIFO; no local ALSA handle.
    # filesink is a GstBaseSink and defaults sync=false. Without clock sync,
    # MP3 decode can burst PCM into Snapserver's FIFO many times faster than
    # real time. Pace each buffer using the decoded stream timestamps.
    audio_pipe="audioconvert ! audioresample ! audio/x-raw,format=S16LE,layout=interleaved,rate=48000,channels=2 ! filesink sync=true location=\"$PCM_FIFO\""
    setsid env "LD_LIBRARY_PATH=$LIBRARY_PATH" "$RENDERER" \
        --friendly-name "$NAME" \
        --uuid "$UUID" \
        --gstout-audiopipe "$audio_pipe" \
        --logfile /dev/stdout >>"$LOG_FILE" 2>&1 </dev/null &
    pid=$!
    echo "$pid" >"$PID_FILE"
    n=0
    while [ "$n" -lt 10 ]; do
        if pid_matches "$pid"; then
            log "started PID $pid as '$NAME'; PCM -> Snapserver default stream"
            return 0
        fi
        kill -0 "$pid" 2>/dev/null || break
        sleep 0.1
        n=$((n + 1))
    done
    rm -f "$PID_FILE"
    fail "renderer exited during startup; inspect $LOG_FILE"
}

command_name=${1:-}
[ "$#" -le 1 ] || usage
case "$command_name" in
    start) start_renderer ;;
    stop) stop_renderer ;;
    restart) stop_renderer; start_renderer ;;
    status)
        if pid=$(renderer_pid); then log "running PID $pid"; else log "stopped"; exit 1; fi
        ;;
    *) usage ;;
esac
