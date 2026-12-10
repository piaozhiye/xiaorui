#!/bin/sh
# RK3588 + ES8388 板载麦/喇叭 + 2mic+2ref DLP mixer 初始化（在 snapclient 与 xiaorui-live 之前调用）。
set -eu

CARD="${XR_AUDIO_CARD:-}"
if [ -z "$CARD" ]; then
    CARD=$(awk '/\[rockchipes8388[[:space:]]*\]/ {print $1; exit}' /proc/asound/cards)
fi
if [ -z "$CARD" ]; then
    CARD=$(awk '/es8388|ES8388/ {print $1; exit}' /proc/asound/cards)
fi
[ -n "$CARD" ] || { echo "找不到 ES8388 声卡" >&2; exit 1; }

MIC_GAIN="${XR_MIC_GAIN:-8}"
SPK_VOL="${XR_SPK_VOL:-20}"
DLP_MODE="${XR_DLP_MODE:-4CH: 2 Mics + 2 Loopbacks}"

set_control() {
    amixer -c "$CARD" cset name="$1" "$2" >/dev/null 2>&1         || { echo "mixer 设置失败: $1 = $2" >&2; exit 1; }
}

# 采集：板载麦 PGA (+24dB) + 主麦开关
set_control "Left Channel Capture Volume" "$MIC_GAIN"
set_control "Right Channel Capture Volume" "$MIC_GAIN"
set_control "Main Mic Switch" on

# 播放：板载喇叭开 + DAC 音量 + 输出增益
set_control "Speaker Switch" on
set_control "PCM Volume" "192,192"
set_control "Output 1 Playback Volume" "${SPK_VOL},${SPK_VOL}"
set_control "Output 2 Playback Volume" "${SPK_VOL},${SPK_VOL}"

# DLP 软件数字回环（仅在目标模式与当前值不同时写入，避免已开流时 -EPERM）
if amixer -c "$CARD" cget name="Software Digital Loopback Mode" >/dev/null 2>&1; then
    CUR_VAL=$(amixer -c "$CARD" cget name="Software Digital Loopback Mode" | awk -F= '/: values=/{print $2; exit}')
    if [ "$DLP_MODE" = "4CH: 2 Mics + 2 Loopbacks" ] && [ "$CUR_VAL" = "5" ]; then
        : # already 4CH: 2 Mics + 2 Loopbacks
    else
        amixer -c "$CARD" cset name="Software Digital Loopback Mode" "$DLP_MODE" >/dev/null
    fi
fi

# 禁止 ES8388 DAPM 空闲自动下电，防止功放开关产生爆音
if [ -w /sys/devices/platform/es8388-sound/dailink-multicodecs/pmdown_time ]; then
    echo -1 > /sys/devices/platform/es8388-sound/dailink-multicodecs/pmdown_time 2>/dev/null || true
fi

echo "RK3588 ES8388 mixer 就绪 (card$CARD): 麦 PGA=$MIC_GAIN, Output=${SPK_VOL}/33, DLP=$DLP_MODE"
