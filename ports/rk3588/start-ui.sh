#!/bin/bash
# 在 RK3588 Debian 12 Xorg 桌面上以全屏 1080x1920 Weston 托管 LVGL xiaorui_ui
set -eu

UI_DIR="${XR_UI_DIR:-/data/xiaorui-ui}"
export DISPLAY="${DISPLAY:-:0}"

# 自动发现 Xorg 授权文件（LightDM 或桌面用户）
if [ -z "${XAUTHORITY:-}" ]; then
    for candidate in /var/run/lightdm/root/:0 /home/rockchip/.Xauthority /root/.Xauthority; do
        if [ -r "$candidate" ]; then
            export XAUTHORITY="$candidate"
            break
        fi
    done
fi

# 等待 Xorg :0 就绪（最多 30s）
i=0
while [ "$i" -lt 30 ]; do
    if [ -S /tmp/.X11-unix/X0 ]; then
        break
    fi
    sleep 1
    i=$((i + 1))
done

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

# 启动全屏 1080x1920 竖屏 Weston（不接管 DRM，退出即回到 XFCE 桌面）
# Mali X11-backend 的 EGL surface 易冲突，LVGL 走 wl_shm，--use-pixman 最稳
weston \
    --backend=x11-backend.so \
    --use-pixman \
    --fullscreen \
    --width=1080 \
    --height=1920 \
    --socket="$WAYLAND_DISPLAY" \
    --config="$UI_DIR/weston-x11.ini" \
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
