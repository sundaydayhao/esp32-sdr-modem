# 测试

主机测试直接编译固件源码，一个入口：

```
python tests/run.py                  # 全部
python tests/run.py unit             # 指定套件：unit / integration / ui
python tests/run.py -k psk_rate      # 按名称正则
python tests/run.py --list
python tests/run.py --clean          # 重新构建
```

需要 C 编译器和 CMake（Windows 自动使用 Cygwin gcc 和 ESP-IDF 自带的 cmake/ninja）。构建目录 `build/tests`。

## 目录

```text
tests/
  run.py          入口
  unit/           单模块：ADS-B、OOK、RsID、历史缓存、SDR 配置/地图/录制/扫描、蓝牙配网报文、频谱、解调、音频流、Viterbi、语音包
  integration/    跨模块链路：PSK 回环与速率、SDR→PSK、图像、语音
  ui/             无头运行生产 LVGL 界面，做交互断言并导出截图到 build/tests/lcd
  support/        合成信号、测试夹具、ESP-IDF 桩
  hil/            连接实机的脚本
```

`ui` 套件依赖 `managed_components/lvgl__lvgl`，需要先构建过一次固件；缺失时跳过（CI 即如此）。

## 新增测试

在 `tests/unit/` 或 `tests/integration/` 写 `test_<名称>.c`（失败用 `assert` 或非零退出），再在 `tests/CMakeLists.txt` 对应循环里加名称。被测模块需在 `PORTABLE` 列表中。

## 已知限制

`psk_loopback` 在以下组合解不出完整文本，登记在测试的 `KNOWN_LIMITS` 表中，打印 `KNOWN-LIMIT` 而不判失败。这是解调器现状，修复后应从表中删除。

| 条件 | 模式 |
| --- | --- |
| 加噪声（增益 0.35，噪声峰值 600） | PSK125R |
| 频偏 −3 Hz | 8PSK125、8PSK250、8PSK500、8PSK1000、PSK125R |

## 主机测试不能证明的

USB 收流、真实射频性能、实时预算、内存余量、Wi-Fi 和扬声器效果。合成信号下的通过只说明算法和界面逻辑正确，见 [实机验证记录](VERIFICATION.md)。

## 实机脚本 (tests/hil)

需要连接开发板和带 `pyserial` 的 ESP-IDF Python；`--label` 每次唯一，日志写入 `build/`。

| 脚本 | 用途 |
| --- | --- |
| `probe_board_sdr.py` | 定时发送命令并记录状态 |
| `observe_board_stability.py` | 长时间观察 panic、重启、内存 |
| `capture_board_iq.py` | 录制到 SD 并导出 SigMF，校验 CRC |
| `capture_sdr_audio.py` | 导出解调后的 PCM |
| `check_board_tx.py` | 收发切换 |
| `check_board_content.py` | 内容类型切换 |
| `hpm_esp_link_ber.py` | 与 HPM6750 板对测误码 |

这些脚本在测试目录整理后尚未在实机上重新运行。

Android 测试：`tools/build_android.ps1 -Test`。
