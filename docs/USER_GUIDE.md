# 使用说明

## 接线与上电

1. RTL-SDR 接收棒插入板载 USB High-Speed Host（实测为 J18），给开发板和屏幕供电。调试口是独立的 USB Serial/JTAG。
2. 上电默认 WFM、100 MHz。
3. 扬声器口 SPK+/SPK− 是 D 类功放的桥接输出，接无源扬声器；**SPK− 不是地**，不能当耳机或线路输出接。

## 屏幕

顶部两页：**RTL-SDR**（接收机）和 **PSK Modem**（数字通信）。

![数字通信页面](screenshots/lcd-native-modem.png)

### 接收机

“接收模式”下拉框选择功能，右侧视图随之切换，设置立即生效；单独改频率后点“应用频率”。瀑布图上点击或横向拖动、松手即调谐。音量和监听开关只影响板上扬声器。

| 模式 | 说明 |
| --- | --- |
| WFM / NFM / AM | 监听；WFM 为单声道、50 µs 去加重，无立体声和 RDS |
| USB / LSB | 监听，或送入数字通信页解码（音频通带约 300～3300 Hz） |
| 频谱 | 512 点 FFT 与瀑布图；色阶是相对强弱，不是校准后的 dBm |
| 扫描 | 设起止频率，可暂停、继续、转到最强频点。分段测量的峰值保持，不是全频段同时采样；88～108 MHz 首轮约 58 秒 |
| ADS-B | 1090 MHz、2 MS/s，DF17/18。最多 24 个目标；15 秒无新位置不画点，60 秒无报文移出列表 |
| Sub-GHz | OOK 原始脉冲宽度与计数，不解码具体遥控器或传感器协议 |
| IQ 采集 / SD 重放 | 见下文 |

![频段扫描](screenshots/lcd-sdr-scan.png)

一只接收棒同时只有一个中心频率和采样率，ADS-B、FM、扫描是切换使用。

### 短波前端

普通接收棒收短波需要相应硬件，不能只改频率数字。在“接收设置”里选择：

| RF 输入 | 适用 |
| --- | --- |
| Tuner | 普通调谐器，界面范围 24～1766 MHz，实际取决于调谐器芯片 |
| Direct Q | 有直接采样接线的棒（V3 类）；0.5～28.8 MHz 走 Q ADC。有 Nyquist 镜像，需滤波 |
| Blog V4 | RTL-SDR Blog V4（R828D）的 HF 上变频与滤波控制；V4L 未支持 |
| Upconverter | 外接上变频器，填实际本振（24～250 MHz），界面显示原始射频频率 |

### ADS-B 地图

拖动、缩放、点选飞机定位。地图瓦片联网加载，设备需先[联网](NETWORKING.md)；未联网时只显示网格和飞机位置。地图数据 © OpenStreetMap contributors（[ODbL](https://opendatacommons.org/licenses/odbl/1-0/)）。没有收到数据时不显示任何飞机。

### Sub-GHz 频段预设

433.92、315、431、490、868.30 MHz。依据[工信部 2019 年第 52 号公告](https://www.miit.gov.cn/zwgk/zcwj/wjfb/gg/art/2020/art_4f2c890530cc4837b2113cf977e249c4.html)，这些频段仅限特定用途和技术条件（遥控、计量等），预设是接收参考，不代表可以发射。

![Sub-GHz](screenshots/lcd-sdr-subghz.png)

### IQ 录制与重放

- 需要 microSD 卡，FAT32。**用大簇格式化（32 KiB）**：512 字节簇实测只能写约 0.32 MB/s，低于所需的 0.576 MB/s。固件不会自动格式化。
- “IQ 采集至 SD”在卡的 `IQ` 目录新建 `IQnnnnnn.IQ`（无头 CU8，288 kS/s）和同名 `.MET`，约 0.55 MiB/s。停止后等待保存完成。两个文件要放在一起。
- 单文件上限约 2 GiB（约 62 分钟）；列表显示最新 32 个。写不过来或接收棒中断时保存带丢样标记的部分文件。
- “SD IQ 重放”先校验 CRC，再按原采样率送入频谱或解调。重放在设备内完成。
- 录制、保存、重放期间不能改频或切换接收来源。

## 数字通信

“接收来源”在 **音频线** 和 **RTL-SDR** 之间切换：前者解码麦克风/线路输入，后者解码接收机的 USB/LSB 音频。选择 Tx 或按 PTT 会自动关闭 SDR 输入、切到线路音频（IQ 录制中拒绝）；回到 Rx 后重新选 RTL-SDR。

文本/图像的音调可设 100～3500 Hz，Codec2 语音固定 2000 Hz。模式与协议见 [数字模式](DIGITAL_MODES.md)。

当前屏幕不能自由输入发送文字，自定义内容用串口 `TX <text>`。

## 手机

按 [联网](NETWORKING.md) 让设备加入手机热点后用 [Android App](ANDROID.md)。屏幕底部提示行点按打开网络面板，显示 IP、蓝牙名称和安全码。

## 串口命令

USB Serial/JTAG，一行一条，可带 `@` 前缀。

### 接收机

| 命令 | 作用 |
| --- | --- |
| `SDR STATUS` | 配置、USB/IQ 计数、丢块、内存 |
| `SDR ON` / `SDR OFF` | 开关接收 |
| `SDR FM <Hz>` / `NFM <Hz>` / `IQ <Hz>` | 调谐到指定模式 |
| `SDR SCAN <起Hz> <止Hz>` | 扫描 |
| `SDR ADSB` / `SDR AIRCRAFT` | 接收 ADS-B / 打印飞机表 |
| `SDR PRESET <0..4>` | Sub-GHz 预设 |
| `SDR INPUT LINE` / `SDR INPUT RTL` | 数字通信接收来源 |
| `SDR VOL <0..100>` | 监听音量 |
| `SDR GAIN <0..496>` | 调谐增益，单位 0.1 dB，0 为自动；重启复位 |
| `SDR PPM <-200..200>` | 频偏校正；重启复位 |
| `SDR CAPTURE` / `STOPCAP` | 开始 / 停止录制 |
| `SDR SDREFRESH` / `FILES` | 重新扫描 SD / 列出文件 |
| `SDR PLAY <序号> <模式号>` / `STOPPLAY` | 重放。模式号：0 USB、1 LSB、2 AM、3 WFM、4 NFM、5 频谱、8 OOK |
| `SDR IQDUMP` | 二进制导出当前录制文件（供脚本使用） |
| `SDR USBRESET` | 重新枚举接收棒 |
| `SDR PAIR` / `SDR PAIR RESET` | 查看 / 重置配对凭据 |
| `SDR WIFI` / `SDR WIFI <名称> <密码>` / `SDR WIFI OFF` | 查看 / 设置 / 忘记网络 |

### 数字通信

| 命令 | 作用 |
| --- | --- |
| `STATUS` / `RXDIAG` | 状态 / 接收诊断 |
| `MODE <名称>`、`TXMODE <名称>` | 接收 / 发送模式 |
| `ROLE TX` / `ROLE RX` | 收发角色 |
| `TONE <Hz>` / `TXTONE <Hz>` | 音调 100～3500 |
| `CONTENT TEXT\|IMAGE\|AUDIO` | 内容类型 |
| `TX <文字>` / `TXSTOP` | 发送 / 停止 |
| `TXSEL <n\|CQ\|BER\|ASCII\|LOOP>` | 选择内置测试文字 |
| `VOICE` | 发送语音测试内容 |
| `RSID ON\|OFF` | RsID |
| `OUTVOL <dac> <hp>`、`INGAIN <0..42>` | 输出与输入增益 |
| `FECBRANCH AUTO\|0\|1` | 卷积解码分支 |
| `CAP` / `DUMP` | 采集并导出输入音频 |
