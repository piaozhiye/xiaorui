#!/bin/bash
# 启动 RK3588 前端进程（由 xiaorui-live.service 或手动调用）
set -eu

mkdir -p -m 700 /run/xiaorui
chmod 700 /run/xiaorui
rm -f /run/xiaorui/frontend.sock
if [ -x /data/xiaorui/mixer-es8388.sh ]; then
    /data/xiaorui/mixer-es8388.sh
fi

# 等待板内网关 :8001 就绪（最多 60s）
PROBE=/data/xiaorui-gateway/probe-port.py
PY=/data/gwvenv/bin/python
if [ -x "$PY" ] && [ -f "$PROBE" ]; then
    i=0
    while [ "$i" -lt 30 ]; do
        "$PY" "$PROBE" 8001 >/dev/null 2>&1 && break
        sleep 2
        i=$((i + 1))
    done
fi

set -a
. /data/xiaorui/frontend.env
set +a

exec /data/xiaorui/bin/xiaorui_live
