# Firmware architecture

## Layers

Dependencies point downwards only.

| Layer | Modules | Rule |
|---|---|---|
| Composition | `app_main` | Init order and task start, no logic |
| Front ends | `modem_ui` `ui` `display` `sdr_display` `sdr_serial` `web_server` `modem_web` `sdr_web` `sdr_audio_wifi` `ota_update` | Turn user input into commands, render snapshots |
| Services | `modem_session` `modem_tx` `content_service` `sdr_service` `transport` | Own state and real-time tasks |
| Contracts | `control.h` `modem_status` `waterfall_feed` | The only paths between front ends and the modem |
| DSP and protocol | `dsp` `sdr_demod` `sdr_ook` `sdr_scan` `adsb` `psk_*` `rsid` `voice_*` `modem_image` | No RTOS ownership; most build and test on the host |
| Drivers | `rtlsdr` `usb_host_service` `sdr_storage` `audio_input` `wifi_ap` `device_auth` | Hardware and persistent state |

## Modem data flow

- Commands: LCD, serial and HTTP build a `control_cmd_t` and call
  `modem_session_post()`. Only the session task changes settings.
- State: the session publishes `modem_status_t`; front ends read copies.
- TX: the session hands `tx_cmd_t` to `modem_tx`, the sole owner of the DAC.
- Waterfall: RX and TX tasks feed `waterfall_feed`; the UI task drains it.

## Tasks

| Task | Core | Priority | Owner |
|---|---|---|---|
| `psk_audio` | 0 | 8 | `modem_session` |
| `psk_tx` | 0 | 7 | `modem_tx` |
| `sdr_dsp` | 1 | 7 | `sdr_service` |
| `psk_ui` | 1 | 2 | `modem_ui` |
| HTTP server | 1 | 3 | `web_server` |

## Known debt

- `main/` is one flat ESP-IDF component, so the layering above is a convention.
  Splitting it into components would let the build enforce it.
- The SDR front ends call `sdr_service` directly and share `sdr_status_t`, a
  large by-value snapshot that includes text, FFT and SD card state. Split it
  per consumer before adding more fields.
- `sdr_service.c` still combines the IQ pipeline, scanner, aircraft table,
  record/replay and audio routing.
- `rtlsdr.c` and `sdr_display.c` are each over 1000 lines.
- `rx.html`, `sdr.html`, `dashboard.js` and `theme.css` are no longer embedded
  in the firmware; only the preview tools use them.
