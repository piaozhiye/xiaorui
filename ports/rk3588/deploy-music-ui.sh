#!/bin/bash
# 一键在 RK3588 (Debian 12) 上部署：
#   1. Docker Music Assistant Server (:8095) + 零配置首次引导 (auto_provision_local)
#   2. Snapserver (:1704/:1705/:1780) + Snapclient (xr_spk dmix)
#   3. 小瑞音乐控制中心 (:8765 手机页 + :8766 语音桥)
#   4. 1080x1920 原生 DRM Weston + LVGL 触摸屏 UI (xiaorui-ui)
#
# 用法: bash ports/rk3588/deploy-music-ui.sh [ADB_SERIAL]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PORT="$ROOT/ports/rk3588"
ADB_ARGS=()
if [ "${1:-}" != "" ]; then
    ADB_ARGS=(-s "$1")
fi
adb_cmd() { adb "${ADB_ARGS[@]}" "$@"; }

MA_IMAGE="${XR_MA_IMAGE:-ghcr.io/music-assistant/server:2.10.13}"

echo "[1/6] 安装板端系统依赖 (docker.io / snapclient / ffmpeg / libturbojpeg0 / weston)..."
adb_cmd shell '
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y --no-install-recommends \
    docker.io snapclient ffmpeg libturbojpeg0 weston wayland-scanner \
    fonts-wqy-microhei fonts-wqy-zenhei
'

echo "[2/6] 配置 Docker (/userdata/docker) 并启动 Music Assistant Server..."
adb_cmd shell "
set -e
mkdir -p /etc/docker /userdata/docker /userdata/xiaorui/music-assistant
cat > /etc/docker/daemon.json << 'EOF'
{
  \"data-root\": \"/userdata/docker\",
  \"storage-driver\": \"overlay2\",
  \"bridge\": \"none\",
  \"iptables\": false,
  \"userland-proxy\": false
}
EOF
systemctl enable --now docker
if ! docker image inspect '$MA_IMAGE' >/dev/null 2>&1; then
    docker pull '$MA_IMAGE'
fi
if ! docker ps -a --format '{{.Names}}' | grep -qx music-assistant-server; then
    docker run -d --name music-assistant-server --restart unless-stopped \
        --network host -e TZ=Asia/Shanghai \
        -v /userdata/xiaorui/music-assistant:/data \
        '$MA_IMAGE'
else
    docker start music-assistant-server >/dev/null || true
fi
"

echo "[3/6] 配置 Snapclient (xr_spk dmix，对接 MA 内置 snapserver v0.34.0)..."
adb_cmd shell '
set -e
# Debian 12 自带 snapserver v0.26.0 不支持 Stream.AddStream RPC，停用以让 MA 内置 v0.34.0 接管 :1704/:1705/:1780
systemctl disable --now snapserver 2>/dev/null || true
cat > /etc/default/snapclient << "EOF"
START_SNAPCLIENT=true
SNAPCLIENT_OPTS="-h 127.0.0.1 -p 1704 --hostID xiaorui-rk3588 -s xr_spk"
EOF
systemctl enable --now snapclient
'

echo "[4/6] 部署小瑞音乐控制中心 (:8765/:8766) 并自动引导 Music Assistant..."
adb_cmd shell 'mkdir -p /data/xiaorui/snapcast/center /data/xiaorui/snapcast/state /data/xiaorui/snapcast/music-state/private /data/xiaorui-gateway/data'
tar -C "$ROOT/tools/snapcast_center" --exclude='__pycache__' -cf - . \
    | adb_cmd shell 'tar -C /data/xiaorui/snapcast/center -xf -'
adb_cmd push "$PORT/xiaorui-snapcast-center.service" /etc/systemd/system/xiaorui-snapcast-center.service
adb_cmd push "$PORT/xiaorui-ncm-api.service" /etc/systemd/system/xiaorui-ncm-api.service
adb_cmd push "$PORT/start-frontend.sh" /data/xiaorui/start-frontend.sh
if [ -n "${XR_NCM_API_TAR:-}" ] && [ -f "$XR_NCM_API_TAR" ]; then
    adb_cmd push "$XR_NCM_API_TAR" /data/xiaorui/ncm-api.tar.gz
    adb_cmd shell 'tar -xzf /data/xiaorui/ncm-api.tar.gz -C /data/xiaorui/ && rm -f /data/xiaorui/ncm-api.tar.gz && systemctl daemon-reload && systemctl enable --now xiaorui-ncm-api'
fi
adb_cmd shell '
set -e
chmod +x /data/xiaorui/start-frontend.sh
mkdir -p -m 700 /run/xiaorui && chmod 700 /run/xiaorui
systemctl daemon-reload
systemctl enable --now xiaorui-snapcast-center
PYTHONPATH=/data/xiaorui-gateway/server /data/gwvenv/bin/python -c \
    "import json; from core.utils.music_assistant import auto_provision_local; print(json.dumps(auto_provision_local(), ensure_ascii=False))"
# 切换 MA 使用内置 snapserver v0.34.0（支持 Stream.AddStream，免 Debian 12 v0.26.0 兼容问题）
PYTHONPATH=/data/xiaorui-gateway/server /data/gwvenv/bin/python - << "PY"
from core.utils import music_assistant as ma
cfg = ma._get_config(None)
def switch_builtin(c):
    providers = c.command("config/providers") or []
    sc = next((p for p in providers if isinstance(p, dict) and p.get("domain") == "snapcast"), None)
    params = {"provider_domain": "snapcast", "values": {"snapcast_use_external_server": False}}
    if sc:
        params["instance_id"] = sc["instance_id"]
    c.command("config/providers/save", params, timeout=15.0)
ma._run_with_ma(cfg, "switch-builtin-snapserver", switch_builtin)
PY
systemctl restart snapclient
'

echo "[5/6] 在板端编译并部署 1080x1920 LVGL 触摸屏 UI (原生 DRM Weston)..."
adb_cmd shell 'mkdir -p /data/xiaorui-ui/lib'
adb_cmd push "$ROOT/ui/third_party/lvgl/lib/aarch64/liblvgl.so" /data/xiaorui-ui/lib/liblvgl.so
adb_cmd push "$ROOT/ui/assets/music-cover.bmp" /data/xiaorui-ui/music-cover.bmp
if [ -r /usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc ]; then
    adb_cmd push /usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc /data/xiaorui-ui/NotoSansCJK-Regular.ttc
fi
adb_cmd push "$PORT/weston-drm.ini" /data/xiaorui-ui/weston-drm.ini
adb_cmd push "$PORT/start-ui.sh" /data/xiaorui-ui/start-ui.sh
adb_cmd push "$PORT/rotate-screen.sh" /data/xiaorui-ui/rotate-screen.sh
adb_cmd push "$PORT/xiaorui-ui.service" /etc/systemd/system/xiaorui-ui.service

tar -C "$ROOT" -cf - \
    board/ui_protocol.h \
    ui/main.c ui/wayland_port.c ui/wayland_port.h \
    ui/ui_client.c ui/ui_client.h \
    ui/beat_client.c ui/beat_client.h \
    ui/music_client.c ui/music_client.h \
    ui/protocols ui/third_party/lvgl/include \
    | adb_cmd shell '
set -e
rm -rf /tmp/ui-src && mkdir -p /tmp/ui-src && tar -C /tmp/ui-src -xf -
cd /tmp/ui-src/ui
mkdir -p build/include
wayland-scanner client-header protocols/xdg-shell.xml build/include/xdg-shell-client-protocol.h
wayland-scanner private-code protocols/xdg-shell.xml build/xdg-shell-protocol.c
gcc -std=c11 -O2 -g -Wall -Wextra -Werror \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_DRV_NO_CONF \
    -Ibuild/include -Ithird_party/lvgl/include -Ithird_party/lvgl/include/lvgl -I. \
    main.c wayland_port.c ui_client.c beat_client.c music_client.c build/xdg-shell-protocol.c \
    -L/data/xiaorui-ui/lib -llvgl -lwayland-client -Wl,-rpath,\$ORIGIN/lib -lm -lrt -lpthread \
    -o /data/xiaorui-ui/xiaorui_ui.new
mv /data/xiaorui-ui/xiaorui_ui.new /data/xiaorui-ui/xiaorui_ui
rm -rf /tmp/ui-src
chmod +x /data/xiaorui-ui/start-ui.sh /data/xiaorui-ui/rotate-screen.sh
systemctl disable --now lightdm 2>/dev/null || true
systemctl daemon-reload
systemctl enable --now xiaorui-ui
'

echo "[6/6] 验证全部服务状态..."
adb_cmd shell '
for s in docker snapclient xiaorui-snapcast-center xiaorui-llm xiaorui-gateway xiaorui-live xiaorui-ui; do
    printf "  %-26s %s\n" "$s" "$(systemctl is-active $s 2>/dev/null || echo inactive)"
done
'
