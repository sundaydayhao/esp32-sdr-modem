# Android App

原生 Java / Android Views 客户端（`mobile/android`），无 WebView。Android 8.0（API 26）及以上。

![手机收听 WFM](screenshots/android-wfm-live.png)

## 安装和连接

构建产物 `build/android/sdr-studio-0.1.0-debug.apk`。

1. 手机连接设备热点 `ESP32-SDR-xxxx`。名称、密码和安全码在开发板屏幕底部点按查看。提示 WLAN 无互联网时选择继续使用。
2. 打开“SDR 工作台”，设备地址默认 `192.168.4.1`，在“连接设备”对话框填安全码。
3. “接收模式”选中后直接应用；单独改频率后点“应用频率”。“声音监听”和音量控制板上扬声器。
4. IQ 录制、保存、重放都在板上 SD 卡执行。
5. “导出 IQ”把 SD 文件保存为 ZIP（SigMF 的 `.sigmf-data` 与 `.sigmf-meta`），校验长度与 CRC，卡上源文件保留。
6. 数字通信页可设置解码并查看文本、图像、语音状态。发射只能在开发板屏幕上操作。
7. 固件升级：“连接设备 → 固件升级”，选 `esp32_sdr_modem.bin`。

## 手机播放 WFM

WFM 下勾选“手机播放 WFM”，通过 UDP 实时收听解调音频（协议见 [设备接口](API.md#wfm-音频-udp-8081)）。同时只支持一台手机，用系统媒体音量键调节。

播放只在 App 前台进行；退出前台停止，返回后按勾选状态恢复。失去音频焦点或耳机断开时自动取消勾选。启动预缓冲约 64 ms，实际端到端延迟未测量。网络卡顿时丢弃旧数据，界面显示丢包和缓冲丢弃数。

## 地图

离线区域与开发板相同（深圳核心及周边，22.40–22.85°N、113.75–114.45°E）。联网时按可见范围加载 OpenStreetMap 瓦片（可能走移动数据），不可达时用缓存和离线底图。瓦片遵守 [OSM 使用规范](https://operations.osmfoundation.org/policies/tiles/)：明确的 User-Agent、缓存至少 7 天、不预取，内存上限 12 MiB、磁盘 100 MiB。在线瓦片尚未在实机验证。坐标为 WGS84，不做 GCJ-02 偏移。

© [OpenStreetMap contributors](https://www.openstreetmap.org/copyright)，数据库许可 [ODbL 1.0](https://opendatacommons.org/licenses/odbl/1-0/)。

## 构建

Gradle 8.7、Android Gradle Plugin 8.5.2、SDK 34、Java 17。仓库不含 Gradle wrapper，需本机安装。

```powershell
powershell -ExecutionPolicy Bypass -File tools/build_android.ps1 -Test
```

脚本使用 Android Studio 的 JBR。也可用 Android Studio 打开 `mobile/android`，执行 `assembleDebug testDebugUnitTest`。`preBuild` 会把离线地图和 `ui_zh.json` 从固件目录复制过来，避免两份数据。

| 类 | 职责 |
| --- | --- |
| `MainActivity` | 两页界面、状态同步、命令与轮询、文件导出 |
| `ReceiverConfig` | 接收模式与默认设置 |
| `DeviceApi` | 串行 HTTP、网络选路、限长读取、SD 数据流与 CRC |
| `WfmAudioPlayer` / `WfmAudioBuffer` | UDP 接收、抖动缓冲、AudioTrack、音频焦点 |
| `SpectrumView` / `AircraftMapView` | 原生绘图 |
| `UiText` | 用开发板的中文词表翻译设备状态 |

测试用生产代码连接标有 HOST TEST 的本机协议夹具，不代表射频性能。当前只有调试版 APK，未配置发布签名。
