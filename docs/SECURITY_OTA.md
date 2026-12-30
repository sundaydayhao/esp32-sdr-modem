# 无线接入安全与固件升级

## 每台设备独立的凭据

首次启动时设备用硬件随机数生成并存入 NVS：

| 项目 | 说明 |
| --- | --- |
| 设备名称 | `ESP32-SDR-xxxx`（蓝牙与 DHCP 名称） |
| 安全码 | 8 位，调用接口与收听音频时使用 |

查看方式：点按 LCD 接收机页面底部的提示行打开网络面板，或在 USB 串口发送 `SDR PAIR`。
`SDR PAIR RESET` 清除凭据、蓝牙配对和已保存的网络并重启（手机需要重新配对）。
蓝牙配网见 [联网](NETWORKING.md)。

## 接口认证

- 除 `GET /api/info`（设备发现）外，所有 HTTP 接口要求请求头 `Authorization: Bearer <安全码>`。
- UDP 音频订阅报文为 `WFM-LISTEN 2 <安全码>\n`。
- `/api/info` 的 `api_version` 升为 2，旧版手机应用需要更新。
- 传输为明文 HTTP/UDP，机密性依赖所连网络；同一热点或路由器上的其他设备能看到安全码，不要在开放或不可信网络上使用。

## 固件升级 (OTA)

- 升级镜像必须用产品私钥签名（RSA-3072），设备在切换分区前校验。
- 新固件启动后要连续正常运行 30 秒才会被确认；期间崩溃、重启、断电或 Wi-Fi 启动失败都会回退到旧版本。
- 不校验版本号，持有安全码的人可以刷回旧的已签名版本。

上传方式：手机应用“连接设备 → 固件升级”，选择 `esp32_sdr_modem.bin`；或

```
python tools/ota_upload.py <设备IP> build-sdr/esp32_sdr_modem.bin
```

首次启用需要用 USB 完整烧录一次（bootloader 要带回退功能）。

## 签名私钥

构建时从仓库外的 `../esp32-sdr-keys/ota_signing_key.pem` 读取。新机器上生成：

```
espsecure.py generate_signing_key --version 2 --scheme rsa3072 ../esp32-sdr-keys/ota_signing_key.pem
```

- **请离线备份。** 丢失后无法再给已出货设备做 OTA，只能 USB 重刷。
- 不要提交到仓库；泄露后任何拿到安全码的人都能刷入任意固件。

## 本方案不防什么

没有烧录 eFuse（未启用 Secure Boot 与 Flash 加密），能接触到设备 USB 口的人可以读出或改写固件与凭据。
量产前如需防拷贝/防篡改，应在专用样机上验证 Secure Boot v2 + Flash 加密流程；该操作不可逆。
