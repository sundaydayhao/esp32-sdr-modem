#include "sdr_scan.h"
#include <math.h>

uint32_t sdr_scan_steps(const sdr_config_t *c)
{
    if (c->scan_stop_hz <= c->scan_start_hz) return 0;
    return (c->scan_stop_hz - c->scan_start_hz + SDR_IQ_RATE/2 - 1) / (SDR_IQ_RATE/2);
}
uint32_t sdr_scan_center(const sdr_config_t *c, uint32_t step)
{
    uint32_t span = c->scan_stop_hz - c->scan_start_hz;
    if (span <= SDR_IQ_RATE/2) return c->scan_start_hz + span/2;
    uint64_t center = (uint64_t)c->scan_start_hz + SDR_IQ_RATE/4 + (uint64_t)step * (SDR_IQ_RATE/2);
    uint32_t last = c->scan_stop_hz - SDR_IQ_RATE/4;
    return center > last ? last : (uint32_t)center;
}
bool sdr_scan_same_range(const sdr_config_t *a, const sdr_config_t *b)
{
    return a->mode == SDR_SCANNER && b->mode == SDR_SCANNER && a->frontend == b->frontend &&
        a->converter_hz == b->converter_hz && a->scan_start_hz == b->scan_start_hz &&
        a->scan_stop_hz == b->scan_stop_hz;
}
unsigned sdr_scan_detail_bins(uint32_t start, uint32_t stop)
{
    if (stop <= start) return 1;
    uint64_t n = ((uint64_t)(stop-start)*SDR_FFT_BINS + SDR_IQ_RATE-1) / SDR_IQ_RATE;
    return n > SDR_SCAN_DETAIL_BINS ? SDR_SCAN_DETAIL_BINS : n ? (unsigned)n : 1;
}
/* Entries of count over [start,start+span) touched by [lo,hi), lo < hi. */
static void cover(uint32_t start, uint32_t span, unsigned count, uint32_t lo, uint32_t hi,
                  unsigned *first, unsigned *last)
{
    *first = (uint64_t)(lo-start)*count/span;
    *last = ((uint64_t)(hi-start)*count+span-1)/span-1;
    if (*last < *first) *last = *first;
    if (*last >= count) *last = count-1;
}
void sdr_scan_accumulate(const sdr_config_t *c, uint32_t center, const uint8_t *fft,
                         uint8_t *peaks, uint8_t *seen, uint32_t *peak_hz, uint8_t *peak_level,
                         uint8_t *detail)
{
    uint32_t span = c->scan_stop_hz - c->scan_start_hz;
    if (!span) return;
    const unsigned fine = sdr_scan_detail_bins(c->scan_start_hz, c->scan_stop_hz);
    for (unsigned n = SDR_FFT_BINS/4; n < SDR_FFT_BINS*3/4; ++n) {
        int64_t hz = (int64_t)center - SDR_IQ_RATE/2 + (int64_t)n * SDR_IQ_RATE/SDR_FFT_BINS;
        int64_t end = (int64_t)center - SDR_IQ_RATE/2 + (int64_t)(n+1)*SDR_IQ_RATE/SDR_FFT_BINS;
        if (end <= c->scan_start_hz || hz >= c->scan_stop_hz) continue;
        uint32_t lo = hz < c->scan_start_hz ? c->scan_start_hz : (uint32_t)hz;
        uint32_t hi = end > c->scan_stop_hz ? c->scan_stop_hz : (uint32_t)end;
        unsigned first, last;
        cover(c->scan_start_hz, span, SDR_FFT_BINS, lo, hi, &first, &last);
        for (unsigned x = first; x <= last; ++x) {
            seen[x] = 1;
            if (fft[n] > peaks[x]) peaks[x] = fft[n];
        }
        if (detail) {
            cover(c->scan_start_hz, span, fine, lo, hi, &first, &last);
            for (unsigned x = first; x <= last; ++x)
                if (fft[n] > detail[x]) detail[x] = fft[n];
        }
        if (!*peak_hz || fft[n] > *peak_level) { *peak_level=fft[n]; *peak_hz=lo; }
    }
}
void sdr_scan_view(const uint8_t *bins, unsigned count, uint32_t start, uint32_t stop,
                   uint32_t lo, uint32_t hi, uint8_t *out, unsigned columns)
{
    const uint32_t span = stop > start ? stop - start : 0;
    const uint64_t view = hi > lo ? hi - lo : 0;
    for (unsigned col = 0; col < columns; ++col) {
        uint64_t a = lo + view*col/columns, b = lo + view*(col+1)/columns;
        if (b <= a) b = a + 1; /* a column narrower than 1 Hz still samples one bin */
        out[col] = 0;
        if (!span || !count || b <= start || a >= stop) continue;
        unsigned first, last;
        cover(start, span, count, a < start ? start : (uint32_t)a, b > stop ? stop : (uint32_t)b, &first, &last);
        uint8_t v = bins[first];
        for (unsigned n = first+1; n <= last; ++n) if (bins[n] > v) v = bins[n];
        out[col] = v;
    }
}
unsigned sdr_scan_max_zoom(uint32_t start, uint32_t stop)
{
    const uint32_t span = stop > start ? stop - start : 0;
    const unsigned bins = sdr_scan_detail_bins(start, stop);
    unsigned zoom = 1;
    while (zoom < SDR_SCAN_MAX_ZOOM && span/(zoom*2) >= SDR_SCAN_MIN_VIEW_HZ &&
           bins/(zoom*2) >= SDR_SCAN_MIN_VIEW_BINS) zoom *= 2;
    return zoom;
}
void sdr_scan_window(uint32_t start, uint32_t stop, unsigned zoom, double center,
                     uint32_t *lo, uint32_t *hi)
{
    const uint32_t span = stop > start ? stop - start : 0;
    if (zoom <= 1 || !span) { *lo = start; *hi = stop; return; }
    const uint32_t view = span / zoom;
    if (!view) { *lo = start; *hi = stop; return; }
    double left = center - view/2.0;
    if (!isfinite(left) || left < start) left = start;
    if (left > (double)(stop - view)) left = stop - view;
    *lo = (uint32_t)llround(left);
    *hi = *lo + view;
}
