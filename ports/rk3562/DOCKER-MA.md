# RK3562 Buildroot 上运行 Docker 与 Music Assistant

这份说明对应 **RK3562 4GB DDR 产品板**上的 Buildroot、Docker Engine、Music Assistant Server（MA）与 Snapcast 组合。仓库中另有 2GB EVB2 的 PDM/VQE 语音移植资料；两种硬件配置的内存和音频拓扑不同，不能把 4GB 板的 MA 资源实测直接套到 2GB 板。

## 软件与数据放置

- Buildroot 固件提供内核、基础用户空间和开机服务。
- Docker Engine 以 aarch64 原生二进制运行，MA 使用官方镜像 `ghcr.io/music-assistant/server`。
- Docker 数据根目录放在 `/userdata/docker`；MA 持久化数据放在 `/userdata/xiaorui/music-assistant`。开机服务会先确认 `/userdata` 已挂载，再启动容器，避免把数据库或镜像写入系统根分区。
- MA 容器使用 `host` 网络，Docker bridge、iptables 和 userland proxy 在 daemon 配置中关闭。MA、Snapserver 和语音服务由各自的 init/service 脚本管理。
- Docker 服务先于 MA 启动。MA 启动脚本等待持久化目录和 DNS 就绪，容器设置 `restart=unless-stopped`；容器自动重启不能替代开机依赖和 DNS 就绪检查。

仓库内可以对照查看：`docker-runtime/daemon.json`、`docker-runtime/start-docker.sh`、`init-S58dockerd`、`ma-server-service.sh`、`init-S99xiaorui-ma-server` 与 `ma-server.env.example`。镜像、MA 数据和授权/账号数据都应保存在持久化目录；镜像升级前应备份 MA 数据并复验音乐源和播放器。

## 内核配置

Docker 需要内核提供命名空间、cgroup、seccomp 和 overlay 文件系统等能力。当前运行板导出的配置片段保存在 [`kernel/docker.config`](kernel/docker.config)。它记录了 2026-12-01 这块 4GB 板的已验证选项，是用于合并的 **config fragment**，不是完整 `.config`，也不是对所有 RK3562 SDK 都适用的补丁。

在 Buildroot 中，将该文件加入 `BR2_LINUX_KERNEL_CONFIG_FRAGMENT_FILES`，与厂商板级 defconfig 合并后再编译。不要用它替代 SDK 原有 defconfig。若 SDK 使用外部内核构建流程，也应通过该 SDK 支持的 config-fragment/merge-config 流程合并，并确认最终 `.config` 保留板级设备树和音频所需配置。

当前配置片段包含：

- namespaces：UTS、IPC、user、PID、network；
- cgroups：memory、CPU、cpuset、devices、PIDs、freezer 与 accounting；
- seccomp、BPF、POSIX message queues；
- ext4、tmpfs、overlayfs；
- 当前板内核还启用了 bridge、veth 和 netfilter/NAT，但 MA 容器使用 host 网络，不依赖 Docker bridge/NAT。

刷入固件后，至少核对：

```sh
zcat /proc/config.gz | grep -E 'CONFIG_(CGROUPS|MEMCG|NAMESPACES|SECCOMP|OVERLAY_FS)='
mount | grep cgroup
docker info | grep -E 'Storage Driver|Cgroup Version|Docker Root Dir'
docker ps --format '{{.Names}} {{.Status}}'
```

期望看到 cgroup v2 已挂载、Docker 使用 `overlay2`，Docker Root Dir 位于 `/userdata/docker`，MA 容器处于运行状态。若 `/proc/config.gz` 不存在，可检查 SDK 产物中的最终 `.config`；不要仅凭配置片段文件存在就认定已编入正在运行的内核。

## 手机使用与扫码入口

触摸屏设置页有两个用途不同的二维码：

1. **Music Assistant** 二维码打开这台设备上的 MA 网页，用于管理员登录、配置 QQ 音乐/网易云音乐等 Provider，以及手机曲库浏览和队列管理。二维码会按设备当前局域网地址生成；手机需要能访问设备所在网络。
2. **手机连接与控制**二维码打开小瑞音乐控制页，用于手机与设备配对、控制小瑞设备。它不是 MA 登录码，也不配置音乐 Provider。

部署到新网络后，先让板子接入局域网并确认 MA 在线，再从触摸屏设置页扫码。页面和二维码不应写死某个实验室 IP。当前开发环境使用局域网服务；面向客户交付时，应提供客户网络中可访问的地址与受支持的浏览器/证书方案。

## 4GB 板资源快照

2026-12-01 在 4GB RK3562 板上，以 MA 容器运行并播放中的板端音频流为背景，从 PC 扬声器播放保存的语音控制测试 WAV；RockASR 识别并执行了“下一首、上一首、声音小一点、声音大一点”。这是约 99 秒的单次声学测试，不是空闲功耗或长时间压力测试。

| 指标 | 实测 |
| --- | ---: |
| DDR 总量 | 3907 MiB（约 3.8 GiB） |
| 测试期间 `MemAvailable` | 最低约 1000 MiB；典型约 1.1–1.3 GiB |
| zram | 约 767 MiB；测试时 swap 使用约 2 MiB |
| 整机 CPU 忙碌度 | 测试窗口平均约 96%，最高约 100%（按全机四核总时间归一化） |
| MA 容器 CPU | 平均约 147%、峰值约 200%（约 1.47 至 2 个 CPU 核） |
| MA 容器内存 | Docker 统计峰值约 924 MiB |
| CPU 频率策略 | 采样时 governor 为 `performance`，频率读数 2016 MHz |
| RockASR 命令识别耗时 | 约 1.37–1.64 秒 |

这组结果说明测试期间仍有约 1 GiB 可用内存，但整机 CPU 忙碌度偏高；它不证明长时间满载、启动峰值或 2GB 板也有相同余量。对资源验收应另做冷启动、持续播放、同时唤醒/ASR/TTS 和断网恢复测试，并记录峰值与是否发生 OOM、音频欠载。
