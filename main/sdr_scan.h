#pragma once
#include "sdr_types.h"

/* Peak hold for zoomed views: about one entry per 562.5 Hz FFT bin, capped at
 * 16 KiB of PSRAM so a 0.5-1766 MHz sweep still resolves ~108 kHz. */
#define SDR_SCAN_DETAIL_BINS 16384U
/* Narrowest zoomed view: one 144 kHz hop, with enough entries to show a shape. */
#define SDR_SCAN_MIN_VIEW_HZ (SDR_IQ_RATE/2)
#define SDR_SCAN_MIN_VIEW_BINS 64U
#define SDR_SCAN_MAX_ZOOM 256U

/* Use the central half of each 288 kS/s window; adjacent windows overlap. */
uint32_t sdr_scan_steps(const sdr_config_t *config);
uint32_t sdr_scan_center(const sdr_config_t *config, uint32_t step);
bool sdr_scan_same_range(const sdr_config_t *a, const sdr_config_t *b);
/* detail[] entries used by a scan range, at least 1. */
unsigned sdr_scan_detail_bins(uint32_t start_hz, uint32_t stop_hz);
/* detail may be NULL; otherwise it holds sdr_scan_detail_bins() entries. */
void sdr_scan_accumulate(const sdr_config_t *config, uint32_t center, const uint8_t *fft,
                         uint8_t *peaks, uint8_t *seen, uint32_t *peak_hz, uint8_t *peak_level,
                         uint8_t *detail);
/* Peak-preserving resample of bins[count] over [start,stop) into columns over
 * [lo,hi). Zooming past the bin size repeats bins; outside the range is 0. */
void sdr_scan_view(const uint8_t *bins, unsigned count, uint32_t start_hz, uint32_t stop_hz,
                   uint32_t lo_hz, uint32_t hi_hz, uint8_t *out, unsigned columns);
/* Largest power-of-two zoom that keeps SDR_SCAN_MIN_VIEW_HZ and _BINS visible. */
unsigned sdr_scan_max_zoom(uint32_t start_hz, uint32_t stop_hz);
/* Visible [lo,hi) of a zoomed range around center, shifted to stay inside it. */
void sdr_scan_window(uint32_t start_hz, uint32_t stop_hz, unsigned zoom, double center_hz,
                     uint32_t *lo_hz, uint32_t *hi_hz);
