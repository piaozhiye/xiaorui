# RK3588 + ES8388 (Debian 12)：小瑞板内全离线移植

适用板：`rockchip,rk3588-evb10-v10`（RK3588，8GB RAM，40GB+ `/userdata`，6 TOPS 3 核 NPU `rknpu v0.9.8`）

系统：Debian GNU/Linux 12 (bookworm)，aarch64，glibc 2.36，`systemd`，`rockchipes8388`（ES8323 HiFi-0）

## 架构概览

共享核心（`board/` C 前端、`board-server/` Python 网关、`ui/` LVGL 触摸界面）不按 SoC 分叉，RK3588 全部平台差异收敛在本目录：

* **采集与回声消除（2mic+2ref DLP + VQE）**：
  * 内核为 `&i2s0_8ch` 启用 `rockchip,digital-loopback;`、放开 `es8323.c` 采集通道上限至 `8`，并合入 Rockchip `dlp mmap` 补丁链（wire-aligned 参考对齐，兼容 `dmix` + `extplug` 双端 mmap）。
  * 采集链：`hw:CARD=rockchipes8388,DEV=0`（4ch 48kHz，`Software Digital Loopback Mode = '4CH: 2 Mics + 2 Loopbacks'`）→ `rkaudio_vqe_48k`（`bf=enable` + `en_chan_select=1` 适配板载单麦 + `aec` + `fastaec`，关闭 `anr/agc/aes/doa`）→ `samplerate_best` 抗混叠降采样 → `xr_vqe_16k`（16kHz/mono）→ CPU KWS（sherpa-onnx 3.3M）+ 双门限 VAD。
* **识别 / 合成**：板内网关 `:8001`（SileroVAD + **RockASR2** `LLMASR` NPU Domain 0 + **RockTTS** NPU Domain 0，与 RKLLM 无锁并发）。
* **本地大脑**：板内 RKLLM 服务 `:8112`，在 RK3588 3 核 NPU **IOMMU Domain 1** (`XR_RKLLM_DOMAIN_ID=1`) 上运行 `Qwen3.5-2B (w8a8)`（同时兼容 `Qwen2.5-1.5B` / `Qwen3.5-4B`）。
* **播放与自动音乐 Duck**：
  * 播放走 `xr_spk`（ALSA `dmix` `period_size=5760, buffer_size=115200` → `hw:rockchipes8388,0` 48kHz/2ch，`pmdown_time=-1` 消爆音），Snapcast 48kHz 立体声音乐与 Xiaorui TTS 并发混音并全部进入 DLP 参考通道；`/etc/asound.conf` 不覆盖 `pcm.!default`。
  * `xiaorui-music-duck.service`（`music-duck.py`）通过 Snapserver JSON-RPC (`:1780`) 在 `KWS 命中` / `TTS 播报` 时自动将音乐音量压低至 `15%`，轮次结束后恢复原音量；若轮次期间通过语音指令调整了音量，自动将变化量叠加回 duck 前的原音量。
* **多房间音乐与曲源**：Docker `ghcr.io/music-assistant/server:2.10.13` (`:8095`，启用内置 `snapserver v0.34.0` 监听 `:1704/:1705/:1780`) + `snapclient` (`xiaorui-rk3588` → `xr_spk`) + `xiaorui-snapcast-center`（手机控制页 `:8765` + 本机语音桥 `:8766`）+ `xiaorui-ncm-api`（网易云音乐 API `127.0.0.1:3000`）。
* **原生 DRM 触摸屏 UI**：`xiaorui-ui.service` 直接以 `weston --backend=drm-backend.so --use-pixman` 驱动 `1080×1920` MIPI DSI 屏与 `hyn_ts` 触摸屏（停用 `lightdm` 释放 ~400 MB 内存），支持横竖屏切换（`rotate-screen.sh`）以及语音/手机/屏幕三端音量实时双向同步。
* **存储与自启**：Debian 12 默认无 `/data`，部署脚本自动将 `/data` 软链到 `/userdata/xiaorui-data`；开机自启由 `systemd` 严格按序管理（`xiaorui-audio-init` 在 `snapclient` 与 `xiaorui-live` 之前设置 DLP 模式，其余包括 `xiaorui-llm` / `xiaorui-gateway` / `docker` / `xiaorui-snapcast-center` / `xiaorui-ncm-api` / `xiaorui-music-duck` / `xiaorui-ui`）。

## 1. 转换 RK3588 本地大模型（PC 侧）

使用仓内 `.venv-rkllm`（RKLLM-Toolkit 1.3.1）导出 3 核 NPU 模型：

```bash
cd /path/to/xiaorui-edge-client
HF_ENDPOINT=https://hf-mirror.com .venv-rkllm/bin/python \
  ports/rk3588/convert_rk3588.py \
  Qwen/Qwen2.5-1.5B-Instruct \
  models/qwen2.5-1.5b-instruct-rk3588-w8a8.rkllm
```

## 2. 一键离线部署到 RK3588

```bash
bash ports/rk3588/deploy.sh [ADB_SERIAL]
```

如本机 `sherpa-onnx` aarch64 构建目录不同，可显式指定 `XR_SHERPA_BUILD` 或 `XR_SHERPA_LIB_DIR`。

## 3. Docker Music Assistant + Snapcast + 触摸屏 UI 一键部署

在完成基础语音部署后，执行一键脚本即可安装 Docker MA (`:8095`)、Snapserver/Snapclient、`libturbojpeg0`（用于二维码与专辑封面 JPEG 解码）、运行 `auto_provision_local()` 完成首次引导与本机 Snapcast 绑定，并编译启动 1080×1920 原生 DRM Weston LVGL 触摸界面：

```bash
bash ports/rk3588/deploy-music-ui.sh [ADB_SERIAL]
```

访问入口：`http://<板端IP>:8095`（MA 后台）、`http://<板端IP>:8765`（小瑞手机控制页，配对码见 `/data/xiaorui/snapcast/state/pairing.code`）、`http://<板端IP>:1780`（Snapweb）。

> 如需临时切回 XFCE 桌面：`systemctl stop xiaorui-ui && systemctl start lightdm`。

## 4. 2mic+2ref DLP (mmap) + `rkaudio_vqe` 与自动音乐 Duck

* **内核前提**：
  1. `rk3588-evb10-v10-linux.dts` 中为 `&i2s0_8ch` 添加 `rockchip,digital-loopback;`
  2. `sound/soc/codecs/es8323.c` 中 `.capture.channels_max = 8`
  3. 合入 Rockchip `dlp mmap` 补丁（支持 `dmix` 播放与 `rkaudio_vqe` 采集双端 mmap 精确回环）及 `rockchip_linux_docker.config`
* **开机顺序**：`xiaorui-audio-init.service` 在 `snapclient.service` 和 `xiaorui-live.service` 之前调用 `mixer-es8388.sh`，将 `Software Digital Loopback Mode` 幂等设为 `'4CH: 2 Mics + 2 Loopbacks'`（必须在任何 PCM 流打开前设置）。
* **关键配置**：
  * ALSA：`ports/rk3588/asound-es8388.conf`（需安装 `libasound2-plugins` 提供 `samplerate_best`）
  * VQE：`ports/rk3588/config_aivqe_2mic2ref.json`（`bf=enable` + `en_chan_select=1` + `aec=enable` + `fastaec=enable`）
  * 网关：`ports/rk3588/gateway-board.yaml` 中 `music_assistant.player_id: "ma_xiaoruirk3588"`
  * 自动 Duck：`ports/rk3588/music-duck.py` + `xiaorui-music-duck.service`
* **板端实测数据**：
  * `dmix` 播放 + `rkaudio_vqe` 4ch 采集双端 mmap：参考对齐延迟 **`+1.08 ms`**，宽带回声抑制 **ERLE `+14.1 dB`**
  * 真实音乐播放期间全套 6 条纯语音指令（`demo-wavs/`：报时、把音量调大一点、把音量调小一点、自我介绍、五言绝句、科普问答）**6/6 全部通过**，语音调音量后 UI 音乐页与设置页滑块实时同步。

## 5. 日常运维与排查（板端）

```bash
# 服务状态与控制
systemctl status xiaorui-audio-init xiaorui-llm xiaorui-gateway xiaorui-live \
  docker snapclient xiaorui-snapcast-center xiaorui-ncm-api xiaorui-music-duck xiaorui-ui
systemctl restart xiaorui-live

# 检查 DLP 模式（应为 values=5: 4CH: 2 Mics + 2 Loopbacks）
amixer -c rockchipes8388 cget name='Software Digital Loopback Mode'

# 实时日志
journalctl -u xiaorui-live -u xiaorui-music-duck -f
journalctl -u xiaorui-gateway -f

# 本地 LLM 冒烟测试（SSE 流式接口）
curl -sN http://127.0.0.1:8112/v1/chat/completions \
  -H 'Content-Type: application/json' \
  -d '{"model":"qwen3.5-2b","messages":[{"role":"user","content":"你是谁"}],"stream":true}'
```

## 后续可扩展项

* **云 + 端双模**：参照 RK3576 将 `XR_BACKEND=hybrid` 并起第二套云端网关实例。
* **多房间协同**：与 RK3562 等多台设备组成 Snapcast 同步播放组。
