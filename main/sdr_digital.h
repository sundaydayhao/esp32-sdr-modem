/* Narrowband data decoders fed from the 288 kS/s receiver IQ:
 * AIS (both marine channels, GMSK 9600) and LBJ train approach warnings
 * (POCSAG 1200). Portable C; the host tests exercise it directly. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdr_types.h"

#define SDR_CHANNEL_TAPS 101
#define SDR_LINE_MAX 128
#define SDR_AIS_WINDOW 100 /* samples (20 symbols) for the AIS carrier estimate */
#define SDR_AIS_FRAME_MAX 64 /* bytes; the longest message used here is 56 */

typedef void (*sdr_line_cb_t)(const char *line, void *context);

/* One channel: shift by the offset, filter, decimate to 48 kS/s, discriminate. */
typedef struct {
    float line_i[2 * SDR_CHANNEL_TAPS], line_q[2 * SDR_CHANNEL_TAPS];
    float nco_i, nco_q, step_i, step_q, previous_i, previous_q;
    unsigned pos, phase, renorm;
    /* Slicer and symbol clock. */
    float smooth[16], sum, mean, clock;
    unsigned smooth_pos;
    float window[SDR_AIS_WINDOW], window_sum;
    unsigned window_pos;
    bool level;
} sdr_channel_t;

typedef struct {
    bool previous_level, in_frame;
    unsigned ones, bits;
    uint8_t frame[SDR_AIS_FRAME_MAX];
} sdr_hdlc_t;

typedef struct {
    uint32_t shift, codeword, address;
    unsigned bits, index, function, length;
    bool locked, inverted, expect_sync, has_message;
    char digits[41];
} sdr_pocsag_t;

typedef struct {
    sdr_mode_t mode;
    float taps[SDR_CHANNEL_TAPS];
    sdr_channel_t channel[2];
    sdr_hdlc_t hdlc[2];
    sdr_pocsag_t pocsag;
    bool have_i;
    uint8_t saved_i;
    sdr_line_cb_t callback;
    void *context;
} sdr_digital_t;

/* false for modes without a data decoder. */
bool sdr_digital_init(sdr_digital_t *d, sdr_mode_t mode, sdr_line_cb_t callback, void *context);
void sdr_digital_push(sdr_digital_t *d, const uint8_t *iq, size_t bytes);
/* One AIS message without its CRC. false for truncated or unsupported types. */
bool sdr_ais_format(const uint8_t *message, size_t bytes, char letter, char *out, size_t size);
void sdr_lbj_format(uint32_t address, unsigned function, const char *digits, char *out, size_t size);
/* BCH(31,21) plus parity; corrects up to two bit errors. */
bool sdr_pocsag_correct(uint32_t *codeword);
