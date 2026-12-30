# 固件架构

## 分层

依赖只能向下。

| 层 | 模块 | 规则 |
| --- | --- | --- |
| 组装 | `app_main` | 初始化顺序与任务启动，不含逻辑 |
| 前端 | `modem_ui` `ui` `display` `sdr_display` `ui_home` `sdr_serial` `web_server` `modem_web` `sdr_web` `sdr_audio_wifi` `ota_update` | 把用户输入变成命令，渲染状态快照 |
| 服务 | `modem_session` `modem_tx` `content_service` `sdr_service` `transport` | 持有状态与实时任务 |
| 契约 | `control.h` `modem_status` `waterfall_feed` | 前端与调制解调之间仅有的通道 |
| DSP 与协议 | `dsp` `sdr_demod` `sdr_digital` `sdr_ook` `sdr_scan` `adsb` `psk_*` `rsid` `voice_*` `modem_image` | 不持有 RTOS 资源，多数可在主机上构建和测试 |
| 驱动 | `rtlsdr` `usb_host_service` `sdr_storage` `audio_input` `net_uplink` `ble_provision` `map_tiles` `device_auth` | 硬件与持久化状态 |

## 任务

| 任务 | 核 | 优先级 | 归属 |
| --- | --- | --- | --- |
| `psk_audio` | 0 | 8 | `modem_session` |
| `psk_tx` | 0 | 7 | `modem_tx`（唯一的 DAC 写入者） |
| `sdr_dsp` | 1 | 7 | `sdr_service` |
| `psk_ui` | 1 | 2 | `modem_ui` |
| HTTP 服务 | 1 | 3 | `web_server` |

USB daemon/client 固定在 core 0，优先级 7/6，保证 IDF 完成在途控制传输记账后客户端才关闭设备。SD 存储任务在 core 1、优先级 3。

## 接收数据流

```text
RTL2832U USB bulk CU8 IQ
  -> 带配置代数 / 序号的有界 IQ 队列
  -> 512 点 FFT -> 频谱 / 瀑布图 / 扫描峰值
  -> USB/LSB/AM/WFM/NFM 解调 -> 48 kHz PCM
       -> 解码队列 -> PSK / RsID / 图像 / Codec2
       -> 监听队列 -> psk_tx -> ES8311
       -> WFM 独立队列 -> UDP -> 手机
  -> 2 MS/s ADS-B -> CRC / airborne CPR / 飞机表
  -> OOK 脉冲分析
  -> PSRAM 队列 -> SD 卡 /IQ
SD 文件 -> 长度与 CRC 校验 -> 带来源和代数的 IQ 队列 -> 同一 DSP
```

- USB 回调只复制到预分配缓冲，DSP 在独立任务执行。队列满时计数丢弃。
- 配置变化时驱动任务暂停、取消并排空 bulk 传输后统一应用；旧代数的 IQ/PCM 不进入新会话。
- 控制传输使用长期存活的 transfer 与完成上下文；超时或拔插后，只有确认回调完成才释放。
- 首次启动 6 秒内没有枚举事件时自动重试一次根端口（接收棒在 P4 复位期间保持供电时，首个描述符会失败）。
- 解调：FM 相位差检波后 FIR 抽取；WFM 鉴频前约 100 kHz 信道滤波；AM 包络检波；SSB 用 193 抽头复数带通。AM/SSB 带峰值 AGC（瞬时起控、0.5 s 释放、最大 200 倍）。
- 普通接收 288 kS/s，ADS-B 固定 2 MS/s。ADS-B 时每个 4096 字节块约 1 ms 到达，DSP 队列空时才阻塞，忙时每 20 ms 让出一个 tick。

## 调制解调数据流

- 命令：屏幕、串口、HTTP 构造 `control_cmd_t` 并调用 `modem_session_post()`。只有会话任务改设置，队列满时 HTTP 返回 503。
- 状态：会话发布 `modem_status_t`，前端读副本。
- 发射：会话把 `tx_cmd_t` 交给 `modem_tx`。长度为 1 的覆盖队列传完整期望状态，停止和模式变更不会被拆散覆盖。
- 解码：`rx_modem` → `psk_rx` → `components/psk_rtty`。模式参数只在 `psk_modes.c` 定义。
- 历史：`transport` 在短临界区复制到 16 KiB 环形缓存（`rx_history`），消费者各持游标，慢读不阻塞音频任务，丢失数可见。
- 内容或模式切换推进会话编号，旧会话的数据不能被读到。

## PSK 解调的性能与内存

- K≤7 的 Viterbi：内部 SRAM 512 B 度量工作区 + 3 KiB 幸存路径环。
- K13/K16：两个分支共用一个目标向量，三组 64 KiB 度量全部在内部 SRAM，大的幸存路径在 PSRAM。工作区是共享的，不支持多个接收实例并发。
- ESP32-P4 PIE 向量指令完成 ACS，判决与逐状态实现一致。
- K16 使用分数符号定时；分支锁定后用卷积校验关系监测相位失锁并重新捕获。
- 瀑布图与频谱的 FFT、窗函数、解调 FIR、48/8 kHz 重采样经 `dsp_kernels.h` 调用 esp-dsp，主机构建走同一头文件的 C 实现。`CONFIG_DSP_MAX_FFT_SIZE` 不得小于 8192。
- 大缓冲放 PSRAM；L2 缓存 128 KiB。USB DMA、任务栈和热路径对象显式使用内部内存。评估资源时看内部 SRAM 的最大连续块，而不是 PSRAM 余量。

## 启动约束

改动内存分配时注意：

- Codec2 实例在其 24 KiB 任务内创建（放在 8 KiB 主任务会栈溢出）；码本留在 Flash，工作区在 PSRAM。
- 访问 Flash/NVS 的任务栈必须在 DRAM；P4 的 SPM 虽算内部内存，但 IDF 不接受它做这类任务栈。
- microSD（SDMMC slot 0）在 C6（SDIO slot 1）启动前挂载。

## 已知技术债

- `main/` 是单个扁平 ESP-IDF 组件，分层靠约定。拆成多个组件后可由构建系统强制。
- SDR 前端直接调用 `sdr_service`，共享按值传递的大结构 `sdr_status_t`。增加字段前应按使用方拆分。
- `sdr_service.c` 仍混合 IQ 流水线、扫描、飞机表、录放和音频路由。
- `rtlsdr.c`、`sdr_display.c` 各超过 1000 行。

## 来源

由 `esp32p4-psk-modem-codec2`（提交 `97743de`）与 `esp32-rtlsdr-display`（提交 `f854514`）合并移植。RTL-SDR 驱动归属见 [third_party/rtl-sdr-blog](../third_party/rtl-sdr-blog/README.md)，Codec2 见 [components/codec2](../components/codec2/README.md)。
