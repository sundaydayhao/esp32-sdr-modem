# 构建与烧录

## 工具链

- ESP-IDF **5.5.5**，目标 ESP32-P4
- 主机测试：C 编译器与 CMake 3.16+（Windows 用 `C:\cygwin64` 的 gcc）
- Android：见 [Android App](ANDROID.md)

组件依赖（LVGL、BSP、esp-dsp、ESP-Hosted 等）由 IDF 组件管理器在首次构建时下载到 `managed_components/`。

## 签名私钥

固件带签名校验，构建时从仓库外的 `../esp32-sdr-keys/ota_signing_key.pem` 读取私钥。新机器上执行一次：

```
espsecure.py generate_signing_key --version 2 --scheme rsa3072 ../esp32-sdr-keys/ota_signing_key.pem
```

已经出过固件的项目必须沿用原私钥，并离线备份，见 [安全与升级](SECURITY_OTA.md)。

## 固件

Windows：

```powershell
powershell -ExecutionPolicy Bypass -File tools/run_idf_build.ps1
```

其他环境激活 ESP-IDF 后：

```
idf.py -B build-sdr build
```

产物 `build-sdr/esp32_sdr_modem.bin`。

注意：在 Git Bash 启动的 PowerShell 里，需先 `Remove-Item Env:MSYSTEM`，否则 ESP-IDF 拒绝运行。

## 烧录

```powershell
powershell -ExecutionPolicy Bypass -File tools/flash_board.ps1 -Port COM21 -Chip P4
```

无线协处理器 ESP32-C6 的固件单独构建和烧录：`tools/build_c6_firmware.ps1`、`flash_board.ps1 -Chip C6`。

首次使用或分区表变化时必须用 USB 完整烧录（bootloader、分区表、应用）。之后可用 OTA：

```
python tools/ota_upload.py <设备IP> build-sdr/esp32_sdr_modem.bin
```

安全码从环境变量 `SDR_ACCESS_CODE` 读取，未设置时提示输入。

## 分区（16 MB Flash）

| 分区 | 起始 | 大小 | 用途 |
| --- | --- | --- | --- |
| nvs | 0x11000 | 24 KiB | 配置与凭据 |
| phy_init | 0x17000 | 4 KiB | |
| otadata | 0x18000 | 8 KiB | 当前启动分区 |
| factory | 0x20000 | 4 MiB | USB 烧录写入 |
| sdr_store | 0x420000 | 1.5 MiB | 保留，当前未挂载 |
| ota_0 | 0x600000 | 4 MiB | OTA |
| ota_1 | 0xA00000 | 4 MiB | OTA |

## 生成文件

以下生成结果已提交在仓库中，只有改输入时才需要重新生成：

| 脚本 | 生成 |
| --- | --- |
| `tools/build_ui_fonts.py` | `main/ui_font_*.c`（新增中文后必须重新生成；字体许可 `main/NotoSansSC-OFL.txt`） |
| `tools/build_map_data.py` | 世界海岸线（Natural Earth，公有领域） |
| `tools/build_regional_map.py` | 离线街道与地名（OpenStreetMap，ODbL） |
| `tools/prepare_codec2.py` | Codec2 码本 |

`components/codec2/vendor` 是只保留构建所需文件的上游子集，未修改源码。
