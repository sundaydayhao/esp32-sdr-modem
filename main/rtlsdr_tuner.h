#pragma once
/* Pure tuner arithmetic for rtlsdr.c (no USB, no ESP-IDF): R82xx gain, IF
 * filter and PLL plans, Fitipower PLL and band selection, the A/B tuning
 * options and an IQ level meter. Host tests drive these directly. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TUNER_BW_TV 0u          /* R82xx 6 MHz DVB-T filter, IF 3.57 MHz (historic behaviour) */
#define TUNER_BW_RATE 1u        /* follow the sample rate, as librtlsdr >= 0.6 does */
#define TUNER_BW_MIN_HZ 200000u
#define TUNER_BW_MAX_HZ 8000000u
#define TUNER_VGA_LEGACY 8u     /* librtlsdr's fixed manual-gain VGA code: 16.3 dB */
#define TUNER_VGA_AUTO 11u      /* the code the auto-gain path uses: 26.5 dB */

/* Runtime knobs for on-board A/B comparison; defaults keep the old behaviour. */
typedef struct {
    uint32_t if_bw_hz;     /* TUNER_BW_TV, TUNER_BW_RATE or a fixed bandwidth in Hz (R82xx) */
    uint8_t vga_code;      /* R82xx VGA code 0..15 used with manual gain */
    bool rtl_agc;          /* RTL2832 digital AGC after decimation (demod page 0 reg 0x19 bit 5) */
    bool offset_tuning;    /* zero-IF tuners: park the LO 0.85 x rate below and shift digitally */
} tuner_opts_t;

void tuner_opts_default(tuner_opts_t *o);
bool tuner_opts_equal(const tuner_opts_t *a, const tuner_opts_t *b);
/* Applies "KEY VALUE ..." pairs (BW TV|RATE|<Hz>, VGA LEGACY|AUTO|<0..15>,
 * RTLAGC ON|OFF, OFFSET ON|OFF) or DEFAULT. Leaves *o untouched on error. */
bool tuner_opts_parse(tuner_opts_t *o, const char *args, char *error, size_t size);
/* JSON object members without braces, e.g. "bw":"TV","vga":8,... */
int tuner_opts_json(const tuner_opts_t *o, char *out, size_t size);
/* Bandwidth to program for this sample rate. */
uint32_t tuner_if_bandwidth(const tuner_opts_t *o, uint32_t sample_rate_hz);
/* librtlsdr's offset-tuning distance (170 % of Nyquist), 0 when off. */
uint32_t tuner_offset_hz(const tuner_opts_t *o, uint32_t sample_rate_hz);

/* ---- R82xx ---- */
typedef struct {
    uint8_t lna, mixer, vga;     /* register codes for 0x05[3:0], 0x07[3:0], 0x0c[3:0] */
    int rf_tenths_db;            /* LNA + mixer, per librtlsdr's step tables */
    int vga_tenths_db;
} tuner_r82xx_gain_t;
void tuner_r82xx_gain_plan(int gain_tenths_db, uint8_t vga_code, tuner_r82xx_gain_t *out);
int tuner_r82xx_vga_tenths_db(uint8_t code);

typedef struct {
    uint8_t reg_0a, reg_0b;      /* written with masks 0x10 and 0xef */
    uint32_t if_hz;              /* IF the RTL2832 must mix down from */
    uint32_t bw_hz;              /* nominal passband the codes select */
} tuner_r82xx_filter_t;
void tuner_r82xx_if_filter(uint32_t bw_hz, tuner_r82xx_filter_t *out);

typedef struct {
    uint8_t mix_div, div_num;    /* LO = VCO / mix_div; div_num before the VCO fine-tune nudge */
    uint32_t nint;
    uint16_t sdm;
    uint8_t reg_14;              /* ni + (si << 6) */
} tuner_r82xx_pll_t;
bool tuner_r82xx_pll_divider(uint32_t lo_hz, tuner_r82xx_pll_t *p);
bool tuner_r82xx_pll_ratio(uint32_t lo_hz, uint32_t xtal_hz, uint8_t vco_power_ref, tuner_r82xx_pll_t *p);

/* ---- Fitipower FC0012/FC0013 ---- */
typedef struct {
    uint8_t reg[7];              /* registers 1..6 in reg[1]..reg[6] */
    uint8_t multi;
    bool vco_high;
} tuner_fiti_pll_t;
bool tuner_fiti_pll(uint32_t freq_hz, bool fc0013, uint32_t bandwidth_hz, tuner_fiti_pll_t *p);
/* FC0013 register 0x14 band bits [7:5]: VHF 0x00, UHF 0x40, GPS/L-band 0x20. */
uint8_t tuner_fc0013_band(uint32_t freq_hz);
uint8_t tuner_fc0013_vhf_track(uint32_t freq_hz);
uint8_t tuner_fc0013_lna_code(int gain_tenths_db);

/* ---- IQ level meter for unsigned 8-bit interleaved IQ ---- */
typedef struct { uint64_t sum_i, sum_q, sum_ii, sum_qq; uint32_t pairs, clipped; } tuner_iq_acc_t;
typedef struct {
    float dc_i, dc_q;            /* mean - 127.5, LSB */
    float rms_i, rms_q, rms;     /* AC rms per axis and their quadratic mean, LSB */
    float clip_pct;              /* bytes at 0 or 255 */
    uint32_t pairs;
} tuner_iq_level_t;
void tuner_iq_acc_push(tuner_iq_acc_t *a, const uint8_t *iq, size_t bytes);
/* Computes the level, then clears the accumulator; false when empty. */
bool tuner_iq_acc_finish(tuner_iq_acc_t *a, tuner_iq_level_t *out);

/* IF AGC for R82xx auto gain. The tuner's own AGC sets only the LNA and the
 * mixer; at the fixed VGA a strong FM station clipped 38 % of the samples.
 * Given the VGA code a level was measured with, returns the code for the next
 * window (0..max_code): down while clipping or above TUNER_AGC_RMS_HIGH, up
 * while below TUNER_AGC_RMS_LOW, aiming at TUNER_AGC_RMS_TARGET LSB rms. */
#define TUNER_AGC_RMS_LOW 16.0f
#define TUNER_AGC_RMS_TARGET 32.0f
#define TUNER_AGC_RMS_HIGH 64.0f
#define TUNER_AGC_CLIP_PCT 0.5f
uint8_t tuner_r82xx_agc_vga(uint8_t code, const tuner_iq_level_t *level, uint8_t max_code);

#ifdef __cplusplus
}
#endif
