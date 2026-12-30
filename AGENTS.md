# ESP32 SDR Modem

Target: ESP32-P4 Function EV Board, ESP-IDF 5.5.5. Work directly on `master`.

Build: `powershell -ExecutionPolicy Bypass -File tools/run_idf_build.ps1`.
Output: `build-sdr/esp32_sdr_modem.bin`. Resolve paths from this project.
Ignore generated output and managed components.

Test: `python tests/run.py` (`unit`, `integration`, `ui`). Tests compile the
production C/LVGL sources. See `docs/TESTING.md`. Keep host simulation and
physical USB/RF reception apart; never show synthetic IQ as a live signal.

`main/rtlsdr.c` owns USB clients, transfer lifetime and hardware tuning.
`main/sdr_service.c` owns IQ queues, DSP and recording. Tag IQ and PCM with
configuration generations; drain USB transfers before changing hardware.
`audio_task` owns the digital modem; `tx_task` is the sole ES8311 DAC writer.
RTL-SDR is receive-only. Preserve its interlock with line-audio modem TX.
Use P4 USB high-speed controller 0 and the P4 BSP for LCD/audio.

Documentation lives in `docs/` (Chinese); describe current behaviour, not
change history. Preserve Codec2's vendored source/license and the RTL-SDR
driver attribution in `third_party/`.
