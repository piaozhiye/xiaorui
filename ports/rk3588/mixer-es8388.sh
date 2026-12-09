#!/bin/sh
# RK3588 + ES8388 板载麦/喇叭 mixer 设置（systemd 启动前调用）。
#
# 在线实测控件（rockchip,rk3588-evb10-v10, Debian 12, Linux 6.1.162）：
#   card 1: rockchipes8388 [rockchip-es8388]
#   Left/Right Channel Capture Volume: 0..8 (+3dB/档，8=+24dB)
#   Main Mic Switch: on/off
#   Speaker Switch: on/off
#   PCM Volume: 0..192 (192=0dB)
#   Output 1/2 Playback Volume: 0..33 (-45dB..+4.5dB, 1.5dB/档)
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

set_control() {
    amixer -c "$CARD" cset name="$1" "$2" >/dev/null 2>&1 \
        || { echo "mixer 设置失败: $1 = $2" >&2; exit 1; }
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

# 禁止 ES8388 DAPM 空闲自动下电，防止功放开关产生爆音
if [ -w /sys/devices/platform/es8388-sound/dailink-multicodecs/pmdown_time ]; then
    echo -1 > /sys/devices/platform/es8388-sound/dailink-multicodecs/pmdown_time 2>/dev/null || true
fi

echo "RK3588 ES8388 mixer 就绪 (card$CARD): 麦 PGA=$MIC_GAIN, 喇叭开, Output=${SPK_VOL}/33, PCM=192"
