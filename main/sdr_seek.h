#pragma once
/* Automatic station search for the voice receivers (broadcast FM, airband
 * AM, NFM and SSB). Pure C: the service tunes the radio and feeds this
 * module waterfall lines while it sweeps the band window by window, then raw
 * IQ while it checks each candidate channel; this module decides where to
 * tune next and which channels hold a station.
 *
 * Sweep: every window is a fixed tuner frequency covering several channels.
 * A channel's level is taken from the middle of the IQ band only, away from
 * the DC bin and the anti-alias roll-off. Levels are corrected for the
 * passband shape (median per in-window position), compared with a local
 * noise floor (low percentile of the neighbouring channels) and the local
 * maxima above a threshold become candidates.
 *
 * Check: each candidate is tuned on its own and must show modulation, because
 * the RTL-SDR's own spurs are steady carriers and are often stronger than real
 * stations: FM needs the 19 kHz stereo pilot; AM, NFM and SSB need an
 * envelope (or for NFM, an instantaneous frequency) that is correlated from
 * sample to sample, which noise is not, with enough of that slow variation
 * that a steady carrier does not pass either. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdr_types.h"

#define SDR_SEEK_MAX_STATIONS 32
#define SDR_SEEK_MAX_CHANNELS 2048
#define SDR_SEEK_MAX_CANDIDATES 40
#define SDR_SEEK_PILOT_REFS 8

typedef enum { SDR_SEEK_NONE, SDR_SEEK_FM, SDR_SEEK_AM, SDR_SEEK_NFM, SDR_SEEK_USB, SDR_SEEK_LSB, SDR_SEEK_KINDS } sdr_seek_kind_t;
typedef enum { SDR_SEEK_IDLE, SDR_SEEK_SWEEP, SDR_SEEK_VERIFY, SDR_SEEK_DONE, SDR_SEEK_STOPPED, SDR_SEEK_FAILED } sdr_seek_state_t;

/* snr_db10: channel level over the local floor during the sweep, 0.1 dB.
 * score: FM pilot ratio; otherwise the lag-1 correlation x1000. */
typedef struct { uint32_t hz; int16_t snr_db10; uint16_t score; } sdr_seek_station_t;

/* Channel k is start_hz + k * step_hz. Window w holds channels
 * [w * per_window, (w + 1) * per_window); its first channel sits
 * first_offset_hz from the tuner centre. */
typedef struct {
    uint32_t start_hz, step_hz, dedupe_hz;
    unsigned channels, per_window, windows;
    int32_t first_offset_hz;
    unsigned lines;          /* waterfall lines measured per window */
    unsigned floor_channels; /* half-width of the local floor estimate */
    unsigned local_channels; /* a candidate is the largest within this many channels */
    unsigned max_candidates;
    float threshold_db;
} sdr_seek_plan_t;

/* Candidate check: one channel's demodulated statistics. */
typedef struct {
    sdr_seek_kind_t kind;
    uint32_t raw;                  /* IQ samples consumed */
    float dc_i, dc_q, prev_i, prev_q;
    bool primed;
    /* FM: Goertzel state for 19 kHz and the reference frequencies, folded
     * into a coherent sum every chunk so float precision holds over 65536
     * samples. */
    float s1[1 + SDR_SEEK_PILOT_REFS], s2[1 + SDR_SEEK_PILOT_REFS];
    float re[1 + SDR_SEEK_PILOT_REFS], im[1 + SDR_SEEK_PILOT_REFS];
    uint32_t chunk, chunk_start;
    /* AM/NFM/SSB: integrate-and-dump channel, then sums for the lag-1
     * correlation of its envelope or frequency. */
    float acc_i, acc_q, nco_re, nco_im;
    unsigned dump;
    double sum, square, delta, last, prior; /* prior: the output before last */
    uint32_t outputs;
} sdr_seek_probe_t;

typedef struct { uint32_t hz; float snr_db; } sdr_seek_candidate_t;

typedef struct {
    sdr_seek_kind_t kind;
    sdr_seek_state_t state;
    sdr_seek_plan_t plan;
    uint32_t origin_hz;
    unsigned window, lines, candidate, candidates, stations;
    bool retune; /* the current window/candidate is finished: tune before more input */
    float lut[256];
    float sum[SDR_FFT_BINS], peak[SDR_FFT_BINS];
    float level[SDR_SEEK_MAX_CHANNELS]; /* dB; NAN = not measured */
    float snr[SDR_SEEK_MAX_CHANNELS];
    sdr_seek_candidate_t candidate_list[SDR_SEEK_MAX_CANDIDATES];
    sdr_seek_probe_t probe;
    sdr_seek_station_t station[SDR_SEEK_MAX_STATIONS];
} sdr_seek_t;

/* SDR_SEEK_NONE for modes without a search (CW, DSB, DRM and the data apps). */
sdr_seek_kind_t sdr_seek_kind(sdr_mode_t mode);
const char *sdr_seek_kind_name(sdr_seek_kind_t kind);
const char *sdr_seek_state_name(sdr_seek_state_t state);
/* The band searched from dial_hz: FM 87.5-108 MHz; AM the airband, medium
 * wave or 1 MHz of shortwave; NFM the 2 m, marine, 409 MHz, 70 cm or PMR446
 * band holding the dial; SSB the amateur band holding the dial. Elsewhere a
 * span around the dial on the mode's raster. */
bool sdr_seek_plan(sdr_seek_kind_t kind, uint32_t dial_hz, sdr_seek_plan_t *plan);
/* Tuner centre of a sweep window. */
uint32_t sdr_seek_window_center(const sdr_seek_plan_t *plan, unsigned window);
/* Where the demodulator expects a channel relative to the tuner centre. */
uint32_t sdr_seek_tune_offset(sdr_seek_kind_t kind);

/* db_min/db_max: the waterfall's u8 scale. */
bool sdr_seek_start(sdr_seek_t *s, sdr_seek_kind_t kind, uint32_t dial_hz, float db_min, float db_max);
bool sdr_seek_running(const sdr_seek_t *s);
/* Dial frequency to tune next: window centre plus the tuner offset while
 * sweeping (so the service's usual dial - offset arithmetic lands on the
 * centre), the candidate while checking. Clears the retune flag. */
uint32_t sdr_seek_tune(sdr_seek_t *s);
/* Feed one waterfall line from the current window; true when the window is
 * complete and the radio must be retuned. Ignored outside the sweep. */
bool sdr_seek_line(sdr_seek_t *s, const uint8_t *bins);
/* Feed CU8 IQ from the current candidate; true when it is decided. */
bool sdr_seek_iq(sdr_seek_t *s, const uint8_t *iq, size_t bytes);
/* The current window or candidate cannot be tuned (or timed out): move on. */
void sdr_seek_skip(sdr_seek_t *s);
/* Abandon the search; stations confirmed so far are kept. */
void sdr_seek_stop(sdr_seek_t *s, sdr_seek_state_t state);
unsigned sdr_seek_progress(const sdr_seek_t *s);
/* Frequency being measured: window centre or candidate; 0 when idle. */
uint32_t sdr_seek_scan_hz(const sdr_seek_t *s);
/* Index of the strongest station, -1 if none. */
int sdr_seek_best(const sdr_seek_t *s);

/* Turn the measured channel levels into candidates (end of the sweep). */
void sdr_seek_pick(sdr_seek_t *s);
void sdr_seek_probe_reset(sdr_seek_probe_t *p, sdr_seek_kind_t kind);
/* -1 while more IQ is needed; then 1 for a station, 0 for none. *score is
 * the FM pilot ratio or the lag-1 correlation. */
int sdr_seek_probe_push(sdr_seek_probe_t *p, const uint8_t *iq, size_t bytes, float *score);

/* Station lists are sorted by frequency. Stations within tolerance_hz of hz
 * count as "on" it. */
int sdr_seek_find(const sdr_seek_station_t *list, unsigned count, uint32_t hz, uint32_t tolerance_hz);
/* Next (direction > 0) or previous station from hz, wrapping around; -1 if
 * the list is empty. */
int sdr_seek_neighbor(const sdr_seek_station_t *list, unsigned count, uint32_t hz, uint32_t tolerance_hz,
                      int direction);
/* Sort by frequency and keep the stronger of stations closer than
 * dedupe_hz. Returns the new count. */
unsigned sdr_seek_dedupe(sdr_seek_station_t *list, unsigned count, uint32_t dedupe_hz);
