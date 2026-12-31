# ESP32 SDR Modem

运行在 **ESP32-P4 Function EV Board** 上的独立 SDR 接收与 PSK 数字通信终端。RTL2832U 接收棒插到板载 USB High-Speed Host，屏幕、扬声器和手机 App 直接操作，不需要电脑。

| 功能 | 内容 |
| --- | --- |
| 接收 | WFM / NFM / AM / USB / LSB，频谱与瀑布图，频段扫描 |
| 应用 | ADS-B 飞机列表与联网地图，Sub-GHz OOK 脉冲，IQ 录制到 SD 与重放 |
| 数字通信 | 29 个 PSK 模式，文本 / 图像 / Codec2 700C 语音，RsID |
| 手机 | Android 原生 App：蓝牙配网、控制、地图、WFM 实时收听、IQ 导出 |
| 维护 | 每台设备独立凭据，签名 OTA 与回退 |

RTL-SDR 只能接收。发射走板载音频接口，需接外部电台。

![主页](docs/screenshots/lcd-home.png)

![FM 广播应用](docs/screenshots/lcd-native-fm.png)

## 快速开始

```powershell
powershell -ExecutionPolicy Bypass -File tools/run_idf_build.ps1   # 固件
python tests/run.py                                               # 主机测试
powershell -ExecutionPolicy Bypass -File tools/build_android.ps1 -Test
```

首次构建前需要生成 OTA 签名私钥，见 [构建与烧录](docs/BUILD.md)。

## 文档

| 文档 | 内容 |
| --- | --- |
| [使用说明](docs/USER_GUIDE.md) | 接线、屏幕操作、短波前端、SD 录制、串口命令 |
| [构建与烧录](docs/BUILD.md) | 工具链、签名私钥、分区、OTA |
| [架构](docs/ARCHITECTURE.md) | 分层、数据流、任务、性能与内存 |
| [设备接口](docs/API.md) | HTTP API 与 UDP 音频协议 |
| [数字模式](docs/DIGITAL_MODES.md) | PSK 模式表、图像与语音协议 |
| [测试](docs/TESTING.md) | 主机测试、已知限制、实机脚本 |
| [实机验证记录](docs/VERIFICATION.md) | 已验证与未验证的范围 |
| [安全与升级](docs/SECURITY_OTA.md) | 凭据、认证、签名固件 |
| [联网](docs/NETWORKING.md) | 蓝牙辅助配网、手机热点与路由器 |
| [Android App](docs/ANDROID.md) | 安装、WFM 播放、地图 |
| [产品评审](docs/PRODUCT_REVIEW.md) | 目标用户、缺口与下一步 |
| [模组还是独立芯片](docs/HARDWARE_MODULE_VS_DISCRETE.md) | 自研 PCB 各部分用模组还是芯片、风险与样机验证 |
