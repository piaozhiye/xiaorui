#!/bin/bash
# 在 RK3588 Debian 12 上以原生 DRM Weston (1080x1920 + libinput wl_touch) 托管 LVGL xiaorui_ui
set -eu

UI_DIR="${XR_UI_DIR:-/data/xiaorui-ui}"

# 释放 DRM master（如 LightDM/Xorg 正在占用）
if systemctl is-active --quiet lightdm 2>/dev/null; then
    systemctl stop lightdm || true
    sleep 1
fi

export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/xiaorui-ui}"
mkdir -p -m 700 "$XDG_RUNTIME_DIR"
export WAYLAND_DISPLAY="xiaorui-wayland"
rm -f "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY.lock"

WESTON_PID=""
cleanup() {
    if [ -n "$WESTON_PID" ] && kill -0 "$WESTON_PID" 2>/dev/null; then
        kill "$WESTON_PID" 2>/dev/null || true
        wait "$WESTON_PID" 2>/dev/null || true
    fi
}
trap cleanup EXIT INT TERM

# 原生 DRM + libinput（直读 hyn_ts 触摸屏，发原生 wl_touch 精准绝对坐标）
weston \
    --backend=drm-backend.so \
    --use-pixman \
    --tty=1 \
    --socket="$WAYLAND_DISPLAY" \
    --config="$UI_DIR/weston-drm.ini" \
    --log="$XDG_RUNTIME_DIR/weston.log" &
WESTON_PID=$!

# 等待 Wayland socket 就绪（最多 10s）
i=0
while [ "$i" -lt 50 ]; do
    if [ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]; then
        break
    fi
    if ! kill -0 "$WESTON_PID" 2>/dev/null; then
        echo "[ui] weston exited early, see $XDG_RUNTIME_DIR/weston.log" >&2
        exit 1
    fi
    sleep 0.2
    i=$((i + 1))
done

# 选择中文字体（优先 NotoSansCJK，其次文泉驿）
if [ -z "${XR_UI_FONT:-}" ]; then
    for f in \
        "$UI_DIR/NotoSansCJK-Regular.ttc" \
        /usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc \
        /usr/share/fonts/truetype/wqy/wqy-zenhei.ttc \
        /usr/share/fonts/truetype/wqy/wqy-microhei.ttc; do
        if [ -r "$f" ]; then
            export XR_UI_FONT="$f"
            break
        fi
    done
fi

export XR_UI_SOCKET="${XR_UI_SOCKET:-/run/xiaorui/frontend.sock}"
export XR_UI_PAIRING_INFO_FILE="${XR_UI_PAIRING_INFO_FILE:-/data/xiaorui/snapcast/state/pairing-display.txt}"
export XR_UI_PAIRING_ROTATE_REQUEST_FILE="${XR_UI_PAIRING_ROTATE_REQUEST_FILE:-/data/xiaorui/snapcast/state/pairing-rotate.request}"
export XR_UI_MUSIC_COVER="${XR_UI_MUSIC_COVER:-$UI_DIR/music-cover.bmp}"
export XR_MUSIC_CONTROL_PORT="${XR_MUSIC_CONTROL_PORT:-8766}"
export LD_LIBRARY_PATH="$UI_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

"$UI_DIR/xiaorui_ui" "$@"
