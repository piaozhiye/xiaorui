# RK3588 + ES8388 (Debian 12)：小瑞板内全离线移植

适用板：`rockchip,rk3588-evb10-v10`（RK3588，8GB RAM，40GB+ `/userdata`，6 TOPS 3 核 NPU `rknpu v0.9.8`）

系统：Debian GNU/Linux 12 (bookworm)，aarch64，glibc 2.36，`systemd`，`rockchipes8388`（ES8323 HiFi-0）

## 架构概览

共享核心（`board/` C 前端、`board-server/` Python 网关）不按 SoC 分叉，RK3588 全部平台差异收敛在本目录：

* **采集**：`hw:rockchipes8388,0`（48kHz/2ch）→ 前端 `XR_MIC_MODE=es8388` 内置 72-tap FIR 抗混叠 ÷3 → 16kHz/mono → CPU KWS（sherpa-onnx 3.3M）+ 双门限 VAD。
* **识别 / 合成**：板内网关 `:8001`（SileroVAD + **RockASR2** `LLMASR` NPU Domain 0 + **RockTTS** NPU Domain 0，与 RKLLM 无锁并发）。
* **本地大脑**：板内 RKLLM 服务 `:8112`，在 RK3588 3 核 NPU **IOMMU Domain 1** (`XR_RKLLM_DOMAIN_ID=1`) 上运行 `Qwen3.5-2B (w8a8)`（同时兼容 `Qwen2.5-1.5B` / `Qwen3.5-4B`）。
* **播放**：24kHz/mono → `xr_spk`（ALSA `dmix` `period_size=5760, buffer_size=115200` → `hw:rockchipes8388,0` 48kHz/2ch，`pmdown_time=-1` 消爆音）→ 板载喇叭；语音与 `snapclient` 并发混音，且 `/etc/asound.conf` 不覆盖 `pcm.!default`，不破坏桌面音频。
* **多房间音乐**：Docker `ghcr.io/music-assistant/server:2.10.13` (`:8095`) + `snapserver` (`:1704/:1705/:1780`) + `snapclient` (`xiaorui-rk3588` → `xr_spk`) + `xiaorui-snapcast-center`（手机控制页 `:8765` + 本机语音桥 `:8766`）。
* **存储与自启**：Debian 12 默认无 `/data`，部署脚本自动将 `/data` 软链到 `/userdata/xiaorui-data`；开机自启由 `systemd` 管理（`xiaorui-llm` / `xiaorui-gateway` / `xiaorui-live` / `docker` / `snapserver` / `snapclient` / `xiaorui-snapcast-center`）。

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

## 3. Docker Music Assistant + Snapcast 多房间音乐

```bash
# 1) 安装依赖
apt-get install -y docker.io snapserver snapclient ffmpeg

# 2) 启动 Music Assistant Server（数据落在 /userdata，host 网络）
docker run -d --name music-assistant-server --restart unless-stopped \
  --network host -e TZ=Asia/Shanghai \
  -v /userdata/xiaorui/music-assistant:/data \
  ghcr.io/music-assistant/server:2.10.13

# 3) 配置 snapclient 走 xr_spk dmix
echo 'SNAPCLIENT_OPTS="-h 127.0.0.1 -p 1704 --hostID xiaorui-rk3588 -s xr_spk"' > /etc/default/snapclient
systemctl enable --now snapserver snapclient

# 4) 启用小瑞音乐控制中心（:8765 手机页 + :8766 语音桥）
cp ports/rk3588/xiaorui-snapcast-center.service /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now xiaorui-snapcast-center
```

访问入口：`http://<板端IP>:8095`（MA 后台）、`http://<板端IP>:8765`（小瑞手机控制页，配对码见 `/data/xiaorui/snapcast/state/pairing.code`）、`http://<板端IP>:1780`（Snapweb）。

## 4. 板载 1080×1920 LVGL 触摸屏 UI

RK3588 Debian 12 保留现有 Xorg + XFCE 桌面，通过全屏嵌套 `weston --backend=x11-backend.so --use-pixman` 托管 `ui/`（LVGL 8.4 竖屏触摸界面），退出界面即返回桌面：

```bash
# 将 ui 产物与配置部署到 /data/xiaorui-ui/，然后启用服务
cp ports/rk3588/weston-x11.ini ports/rk3588/start-ui.sh /data/xiaorui-ui/
cp ports/rk3588/xiaorui-ui.service /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now xiaorui-ui
```

## 5. 日常运维与排查（板端）

```bash
# 服务状态与控制
systemctl status xiaorui-llm xiaorui-gateway xiaorui-live
systemctl restart xiaorui-live

# 实时日志
journalctl -u xiaorui-llm -f
journalctl -u xiaorui-gateway -f
journalctl -u xiaorui-live -f

# 本地 LLM 冒烟测试（SSE 流式接口）
curl -sN http://127.0.0.1:8112/v1/chat/completions \
  -H 'Content-Type: application/json' \
  -d '{"model":"qwen2.5-1.5b-instruct","messages":[{"role":"user","content":"你是谁"}],"stream":true}'
```

## 后续可扩展项

* **云 + 端双模**：参照 RK3576 将 `XR_BACKEND=hybrid` 并起第二套云端网关实例。
* **硬件 AEC / VQE 打断**：确认内核 ES8323 4ch 采集补丁与 `I2STDM Digital Loopback Mode` 后部署 `vendor/rkaudio-vqe`。
* **纯 DRM 产品态（可选）**：如需省出 ~350 MB 桌面内存，可停用 `lightdm` 并改用 `weston --backend=drm-backend.so`。
