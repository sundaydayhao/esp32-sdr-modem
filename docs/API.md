# 设备接口

设备作为 Wi-Fi 终端加入手机热点或路由器（见 [联网](NETWORKING.md)），地址由该网络分配。没有网页界面，接口供 App 和脚本使用。

## 认证

除 `GET /api/info` 外，所有请求需带 `Authorization: Bearer <8 位安全码>`。传输为明文 HTTP/UDP，见 [安全与升级](SECURITY_OTA.md)。

## HTTP

| 方法与路径 | 内容 |
| --- | --- |
| `GET /api/info` | 设备发现：`product`=`sdr-studio`、`api_version`=2、boot id |
| `GET /api/sdr` | 接收配置、实际频率、USB、丢块、FFT、波形、扫描、SD 状态 |
| `GET /api/sdr?lite=1` | 同上，省略 `waveform`、`fft`、`scan`、`sd_files` |
| `POST /api/sdr` | 完整接收配置；`gain_tenths_db`（0 自动，≤496）与 `ppm`（±200）可选，不传保持原值 |
| `GET /api/aircraft` | 最多 24 架飞机，含报文/位置年龄、坐标、呼号、高度、速度、航向 |
| `GET /api/presets` | 频段预设 |
| `POST /api/sdr/record` | `{"action":"start"}` 或 `{"action":"stop"}` |
| `GET /api/sdr/record?file=IQ000001.IQ` | 下载 CU8 数据 |
| `GET /api/sdr/record-meta?file=IQ000001.IQ` | SigMF 元信息，含 `sdr:crc32`、`sdr:sample_gaps` |
| `POST /api/sdr/sd` | `{"action":"refresh\|play\|stop","file":…,"mode":…}` |
| `GET /api/status` | 数字通信状态 |
| `GET /api/modes` | 模式 ID、名称、是否允许图像 |
| `POST /api/config` | `{"mode":27,"tone_hz":2000,"content_type":1}`；内容 0 文本、1 图像、2 语音 |
| `GET /api/rx?cursor=N` | 解码内容，最多 1024 字节，带游标、丢失数、boot id 和内容会话号 |
| `GET /api/image` | 当前接收图像，96×96 BMP |
| `POST /api/ota` | 上传签名固件 |

约定：

- 接收模式枚举 0～9 是线路值；10（SD 重放）只是界面选项，不能作为射频模式发送。
- 配置请求返回 202 表示已入队，实际生效值以状态接口为准。
- 录制中、重放中、发射中与冲突的请求会被拒绝。
- 下载与 SD 录制/重放互斥。

## WFM 音频 (UDP 8081)

客户端发送：

```text
WFM-LISTEN 2 <安全码>\n     订阅；约每 900 ms 续期，3 s 不续期即停止
WFM-STOP 1\n                提前停止
```

设备只向请求来源发流，同时只有一个订阅者。每帧为 32 字节小端头加样本：

| 偏移 | 类型 | 内容 |
| --- | --- | --- |
| 0 | char[4] | `WFM1` |
| 4 | u32 | 配置代数 |
| 8 | u32 | 音频序号 |
| 12 | u32 | 射频频率 Hz |
| 16 | u32 | 设备时间 ms |
| 20 | u16 | 样本数 |
| 22 | u16 | 标志（1 实时音频，0 等待） |
| 24 | u32 | 设备端丢弃计数 |
| 28 | u32 | 本次服务启动标识 |

实时帧 512 个 48 kHz 单声道 S16LE 样本（负载 1056 字节，约 96 kB/s）；等待帧无样本。设备端队列 8 帧，超过 120 ms 的数据丢弃。

## 蓝牙配网服务

服务 `7d1a0001-5d52-4c5e-9a2b-53647250726f`，广播名为设备名称。两个特征值都要求经过认证的配对（屏幕配对码）。

| 特征值 | 操作 | UTF-8 内容 |
| --- | --- | --- |
| `7d1a0002-…` | 写 | `名称\n密码`；密码为空或 8～63 字节；整个内容为空表示忘记网络 |
| `7d1a0003-…` | 读 | `已连接(0/1)\nIP\n安全码\n名称` |
