#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SDR_IQ_RATE 288000U
/* CW: the tuner sits this far below the dial, so a carrier on the dial
 * frequency is heard as this pitch and the ADC DC offset is filtered out. */
#define SDR_CW_PITCH_HZ 700
/* DRM is not decoded here: the 10 kHz channel is put out on this IF for an
 * external DRM decoder. */
#define SDR_DRM_IF_HZ 12000
/* AIS tunes between its two channels (162 MHz +/- 25 kHz). LBJ tunes below the
 * carrier so the ADC DC offset stays outside the channel. */
#define SDR_AIS_FREQUENCY_HZ 162000000U
#define SDR_AIS_CHANNEL_HZ 25000
#define SDR_LBJ_FREQUENCY_HZ 821237500U
#define SDR_LBJ_OFFSET_HZ 25000
/* Voice modes tune a quarter of the IQ rate below the dial, so the ADC DC term
 * falls outside the channel. Must stay SDR_IQ_RATE / 4: the demodulator shifts
 * by rotating through 1, -j, -1, j. */
#define SDR_IF_OFFSET_HZ (SDR_IQ_RATE / 4)
#define SDR_AUDIO_RATE 48000U
#define SDR_FFT_BINS 512U
#define SDR_RECORD_LIMIT (512U * 1024U)
#define SDR_MAX_GAIN_TENTHS_DB 496
#define SDR_MAX_PPM 200

typedef enum {
    SDR_USB, SDR_LSB, SDR_AM, SDR_WFM, SDR_NFM, SDR_WATERFALL,
    SDR_ADSB, SDR_SCANNER, SDR_OOK, SDR_RECORD,
    /* Appended so stored and remote mode numbers stay valid. */
    SDR_CW, SDR_DSB, SDR_SAM, SDR_DRM, SDR_AIS, SDR_LBJ, SDR_MODE_COUNT
} sdr_mode_t;
typedef enum { SDR_TUNER, SDR_DIRECT_Q, SDR_BLOG_V4, SDR_UPCONVERTER, SDR_FRONTEND_COUNT } sdr_frontend_t;
typedef struct {
    bool enabled, decode, monitor;
    sdr_mode_t mode;
    sdr_frontend_t frontend;
    uint32_t frequency_hz, converter_hz;
    uint32_t scan_start_hz, scan_stop_hz;
    unsigned volume;
    int gain_tenths_db; /* tuner gain in 0.1 dB; 0 = automatic */
    int ppm;            /* crystal error correction, parts per million */
} sdr_config_t;

const char *sdr_mode_name(sdr_mode_t mode);
bool sdr_config_validate(const sdr_config_t *config, char *error, size_t size);
bool sdr_hardware_frequency(const sdr_config_t *config, uint32_t rf_hz, uint32_t *hardware_hz);
bool sdr_mode_has_audio(sdr_mode_t mode);
uint32_t sdr_sample_rate(sdr_mode_t mode);
/* How far below the dial frequency the tuner is placed. */
uint32_t sdr_tune_offset_hz(sdr_mode_t mode);
/* Frequency to program so that a crystal off by `ppm` lands on `hz`. */
uint32_t sdr_ppm_corrected(uint32_t hz, int ppm);
