#!/bin/bash
# PC 侧: 按节奏通过本机扬声器依次播放 6 条 RockTTS 演示指令，
# 每条自动监听 RK3588 板端 xiaorui-live 播报完毕后再停 2 秒放下一条。
#
# 用法: bash ports/rk3588/play-demo.sh [ADB_SERIAL]
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
WAV_DIR="$DIR/demo-wavs"
SERIAL="${1:-}"
if [ -z "$SERIAL" ]; then
    SERIAL=$(adb devices | awk '/device$/{print $1}' | head -1)
fi
[ -n "$SERIAL" ] || { echo "没有在线 adb 设备" >&2; exit 2; }
ADB="adb -s $SERIAL"

PLAYER=$(command -v pw-play || command -v paplay || command -v aplay || true)
[ -n "$PLAYER" ] || { echo "未找到 pw-play/paplay/aplay" >&2; exit 2; }

WAVS=(
    "01_time.wav"
    "02_intro.wav"
    "03_science.wav"
    "04_poem.wav"
    "05_timer_set.wav"
    "06_timer_cancel.wav"
)

for wav in "${WAVS[@]}"; do
    T0=$($ADB shell 'date "+%Y-%m-%d %H:%M:%S"' | tr -d '\r')
    echo ">>> Playing $wav (T0=$T0) ..."
    "$PLAYER" "$WAV_DIR/$wav"
    for i in $(seq 1 25); do
        if $ADB shell "journalctl -u xiaorui-live --since '$T0' --no-pager" | grep -q "回答完毕"; then
            echo "    [OK] Board finished speaking (${i}s)"
            break
        fi
        sleep 1
    done
    sleep 2
done
echo "=== ALL 6 DEMO TURNS COMPLETE ==="
