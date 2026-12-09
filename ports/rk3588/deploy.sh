#!/bin/bash
# PC 侧: 把小瑞全离线语音栈一键部署到 RK3588 Debian 12 + ES8388 开发板
#
# 部署内容（Debian 12 下自动将 /data 软链到 /userdata/xiaorui-data）:
#   /data/miniforge/                    aarch64 Python 3.14
#   /data/gwvenv/                       网关与 RKLLM 离线依赖 venv
#   /data/xiaorui-gateway/              网关代码 + .config.yaml + SileroVAD
#   /data/xiaorui-server/               RKLLM runtime/model + SenseVoice ASR + Matcha TTS
#   /data/xiaorui/                      xiaorui_live 前端 + sherpa-onnx C API + KWS 模型 + env/mixer
#   /etc/asound.conf                    xr_spk / xr_mic_16k（不覆盖 PipeWire default）
#   /etc/systemd/system/xiaorui-*.service   开机自启服务
#
# 用法:
#   bash ports/rk3588/deploy.sh [ADB_SERIAL]
#
# 可选环境变量:
#   XR_SHERPA_BUILD   aarch64 sherpa-onnx C API 构建目录
#   XR_SHERPA_LIB_DIR 包含 libsherpa-onnx-c-api.so 与 libonnxruntime.so 的目录
#   XR_RKLLM_MODEL    RK3588 .rkllm 模型路径（默认 models/qwen2.5-1.5b-instruct-rk3588-w8a8.rkllm）
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$DIR/../.." && pwd)"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

die() { echo "ERROR: $*" >&2; exit 2; }

# --- 定位本机依赖资产 ---
if [ -n "${XR_SHERPA_LIB_DIR:-}" ]; then
    SHERPA_CAPI="$XR_SHERPA_LIB_DIR/libsherpa-onnx-c-api.so"
    SHERPA_ORT="$XR_SHERPA_LIB_DIR/libonnxruntime.so"
else
    [ -n "${XR_SHERPA_BUILD:-}" ] || die "请设置 XR_SHERPA_BUILD 或 XR_SHERPA_LIB_DIR"
    SHERPA_CAPI="$XR_SHERPA_BUILD/lib/libsherpa-onnx-c-api.so"
    SHERPA_ORT="$XR_SHERPA_BUILD/_deps/onnxruntime-src/lib/libonnxruntime.so"
fi

MINIFORGE="${XR_MINIFORGE:-$REPO/board-server/miniforge.sh}"
WHEELS="${XR_GATEWAY_WHEELS:-$REPO/board-server/wheels314}"
VAD_MODEL="${XR_SILERO_VAD_MODEL:-$REPO/models/snakers4_silero-vad/src/silero_vad/data/silero_vad.onnx}"
RKLLM="${XR_RKLLM_MODEL:-$REPO/models/qwen3.5-2b-rk3588-w8a8.rkllm}"
FRONTEND_BIN="${XR_FRONTEND_BIN:-$REPO/board/xiaorui_live}"
KWS_MODEL_DIR="${XR_KWS_MODEL_DIR:-$REPO/models/model-kws}"
KWS_KEYWORDS="${XR_KWS_KEYWORDS:-$REPO/ports/rk3562-es8388/keywords.txt}"
SENSEVOICE_DIR="${XR_SENSEVOICE_DIR:-$REPO/models/sherpa-onnx-sense-voice-zh}"
MATCHA_DIR="${XR_MATCHA_DIR:-$REPO/tts-matcha/matcha-icefall-zh-baker}"
PORT_PROBE="$REPO/board-server/probe-port.py"

for f in "$FRONTEND_BIN" "$SHERPA_CAPI" "$SHERPA_ORT" "$MINIFORGE" "$VAD_MODEL" "$RKLLM" \
         "$KWS_KEYWORDS" "$REPO/board-server/librkllmrt.so" "$REPO/board-server/llm_rkllm.py" "$PORT_PROBE"; do
    [ -f "$f" ] || die "缺少部署文件: $f"
done
for d in "$WHEELS" "$KWS_MODEL_DIR" "$SENSEVOICE_DIR" "$MATCHA_DIR"; do
    [ -d "$d" ] || die "缺少部署目录: $d"
done

# --- 生成板内网关打包目录 ---
python3 "$DIR/render-config.py" --output-dir "$TMP_DIR/gateway"

# --- 检查目标板 ---
SERIAL="${1:-}"
if [ -z "$SERIAL" ]; then
    SERIAL=$(adb devices | awk '/device$/{print $1}' | head -1)
fi
[ -n "$SERIAL" ] || die "没有在线 adb 设备"
ADB="adb -s $SERIAL"

COMPAT=$($ADB shell 'cat /proc/device-tree/compatible 2>/dev/null | tr "\0" " "')
case "$COMPAT" in
    *rk3588*) : ;;
    *) die "目标设备不是 RK3588 ($COMPAT)" ;;
esac
if ! $ADB shell 'cat /proc/asound/cards' | grep -q "rockchipes8388"; then
    die "未检测到 rockchipes8388 声卡"
fi
echo "== 目标板: $SERIAL ($COMPAT) =="

# --- 1) 准备 /data（指向 40GB+ /userdata/xiaorui-data） ---
echo "== 1) 准备 /data 目录 =="
$ADB shell '
mkdir -p /userdata/xiaorui-data
if [ ! -e /data ]; then
    ln -s /userdata/xiaorui-data /data
elif [ ! -d /data ]; then
    echo "ERROR: /data 存在但不是目录/软链" >&2
    exit 1
fi
mkdir -p /data/xiaorui/{bin,lib,assets/kws} \
         /data/xiaorui-gateway/{server,work/tmp,data,models/snakers4_silero-vad/src/silero_vad/data} \
         /data/xiaorui-server/{asr-sense-voice,tts-matcha/matcha-icefall-zh-baker} \
         /data/wheels
'

# --- 2) Python (miniforge aarch64) + 离线 wheels ---
echo "== 2) 安装 Python 3.14 (miniforge) 与离线依赖 =="
if ! $ADB shell '/data/miniforge/bin/python3 -V' 2>/dev/null | grep -q Python; then
    $ADB push "$MINIFORGE" /data/miniforge.sh >/dev/null
    $ADB shell 'cd /data && sh ./miniforge.sh -b -p /data/miniforge && rm -f /data/miniforge.sh' >/dev/null
fi
$ADB shell '/data/miniforge/bin/python3 -V'

# Debian 12 的 libopus.so.0 在 /usr/lib/aarch64-linux-gnu/，确保 ctypes.util.find_library 命中
$ADB shell '
mkdir -p /usr/local/lib
if [ ! -e /usr/local/lib/libopus.so.0 ] && [ -e /usr/lib/aarch64-linux-gnu/libopus.so.0 ]; then
    ln -s /usr/lib/aarch64-linux-gnu/libopus.so.0 /usr/local/lib/libopus.so.0
fi
ldconfig 2>/dev/null || true
'

if ! $ADB shell '/data/gwvenv/bin/python -c "import numpy,sherpa_onnx,onnxruntime,openai,opuslib_next"' 2>/dev/null; then
    $ADB push "$WHEELS/." /data/wheels/ >/dev/null
    if ! $ADB shell '[ -x /data/gwvenv/bin/python ]' 2>/dev/null; then
        $ADB shell '/data/miniforge/bin/python3 -m venv /data/gwvenv'
    fi
    $ADB shell '/data/gwvenv/bin/pip install -q --no-index --no-deps --require-hashes --find-links=/data/wheels -r /data/wheels/requirements-board.lock'
    $ADB shell '/data/gwvenv/bin/python -c "import numpy,sherpa_onnx,onnxruntime,openai,opuslib_next; print(\"deps ok\")"'
else
    echo "gwvenv 依赖已就绪，跳过安装"
fi

# --- 3) 停旧服务后推送网关/模型/前端 ---
echo "== 3) 停止旧服务（如有） =="
$ADB shell 'systemctl stop xiaorui-live xiaorui-gateway xiaorui-llm 2>/dev/null || true'

echo "== 4) 推送网关代码与配置 =="
$ADB push "$TMP_DIR/gateway/server/." /data/xiaorui-gateway/server/ >/dev/null
$ADB push "$TMP_DIR/gateway/data/.config.yaml" /data/xiaorui-gateway/data/.config.yaml >/dev/null
$ADB push "$PORT_PROBE" /data/xiaorui-gateway/probe-port.py >/dev/null
$ADB shell 'chmod +x /data/xiaorui-gateway/probe-port.py'
$ADB shell 'grep -c "^wakeup_words:" /data/xiaorui-gateway/data/.config.yaml' | grep -qx 1 \
    || die "板上 .config.yaml 缺 wakeup_words"

echo "== 5) 推送 RKLLM 运行时、ASR/TTS/VAD 模型与 RK3588 大模型 =="
$ADB push "$REPO/board-server/librkllmrt.so" /data/xiaorui-server/ >/dev/null
$ADB push "$REPO/board-server/llm_rkllm.py" /data/xiaorui-server/ >/dev/null
$ADB push "$SENSEVOICE_DIR/." /data/xiaorui-server/asr-sense-voice/ >/dev/null
$ADB push "$MATCHA_DIR/." /data/xiaorui-server/tts-matcha/matcha-icefall-zh-baker/ >/dev/null
$ADB push "$VAD_MODEL" /data/xiaorui-gateway/models/snakers4_silero-vad/src/silero_vad/data/ >/dev/null
$ADB push "$RKLLM" /data/xiaorui-server/qwen3.5-2b-rk3588-w8a8.rkllm >/dev/null

echo "== 6) 推送前端二进制、sherpa-onnx C API、KWS 模型、提示音与音频配置 =="
$ADB shell 'mkdir -p /data/xiaorui-server/board-scripts'
$ADB push "$REPO/board-server/cues/." /data/xiaorui-server/board-scripts/ >/dev/null
$ADB shell '[ -f /data/xiaorui-server/xiaorui_volume ] || echo 70 > /data/xiaorui-server/xiaorui_volume'
$ADB push "$FRONTEND_BIN" /data/xiaorui/bin/xiaorui_live >/dev/null
$ADB push "$SHERPA_CAPI" /data/xiaorui/lib/libsherpa-onnx-c-api.so >/dev/null
$ADB push "$SHERPA_ORT" /data/xiaorui/lib/libonnxruntime.so >/dev/null
$ADB push "$KWS_MODEL_DIR/." /data/xiaorui/assets/kws/ >/dev/null
$ADB push "$KWS_KEYWORDS" /data/xiaorui/assets/kws/keywords.txt >/dev/null
$ADB push "$DIR/frontend.env.example" /data/xiaorui/frontend.env >/dev/null
$ADB push "$DIR/mixer-es8388.sh" /data/xiaorui/mixer-es8388.sh >/dev/null
$ADB push "$DIR/start-frontend.sh" /data/xiaorui/start-frontend.sh >/dev/null
$ADB push "$DIR/asound-es8388.conf" /etc/asound.conf >/dev/null
$ADB shell 'chmod +x /data/xiaorui/bin/xiaorui_live /data/xiaorui/mixer-es8388.sh /data/xiaorui/start-frontend.sh'

echo "== 7) 安装并启动 systemd 服务 =="
$ADB push "$DIR/xiaorui-llm.service" /etc/systemd/system/xiaorui-llm.service >/dev/null
$ADB push "$DIR/xiaorui-gateway.service" /etc/systemd/system/xiaorui-gateway.service >/dev/null
$ADB push "$DIR/xiaorui-live.service" /etc/systemd/system/xiaorui-live.service >/dev/null
$ADB shell 'systemctl daemon-reload && systemctl enable xiaorui-llm xiaorui-gateway xiaorui-live && systemctl start xiaorui-llm xiaorui-gateway xiaorui-live'

echo "== 8) 等待端口就绪 (:8112 RKLLM, :8001/:8004 网关) =="
for port in 8112 8001 8004; do
    elapsed=0
    until $ADB shell "/data/gwvenv/bin/python /data/xiaorui-gateway/probe-port.py $port" >/dev/null 2>&1; do
        [ "$elapsed" -lt 180 ] || die "端口 $port 超时未就绪，请检查 journalctl -u xiaorui-llm -u xiaorui-gateway"
        sleep 3
        elapsed=$((elapsed + 3))
    done
    echo "  :$port OK"
done

$ADB shell 'systemctl is-active xiaorui-llm xiaorui-gateway xiaorui-live'
echo "== RK3588 部署完成！ =="
