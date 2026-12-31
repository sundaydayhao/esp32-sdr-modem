#include "sdr_seek.h"
#include "sdr_dc.h"
#include <math.h>
#include <string.h>

#define PI 3.14159265358979323846f
#define BIN_HZ ((float)SDR_IQ_RATE / SDR_FFT_BINS)
/* FM check: 65536 discriminator samples (228 ms) resolve the pilot to 4.4 Hz.
 * Measured on this receiver with four reference bins: stations 13..125,
 * dongle spurs 0..2. Eight references in the 15..23 kHz guard band halve the
 * spread of the noise estimate; noise alone passes 8 with p = 2^-8. */
#define FM_SAMPLES 65536U
#define FM_CHUNK 4096U
#define PILOT_RATIO 8.0f
static const float pilot_hz[1 + SDR_SEEK_PILOT_REFS] = {
    19000, 17500, 17800, 18200, 18500, 19500, 19800, 20200, 20500};
/* AM/NFM/SSB check: the channel sits SDR_IF_OFFSET_HZ above the tuner, as
 * the demodulator expects it. Integrate-and-dump to 12 kS/s (AM, NFM) or
 * 3 kS/s (SSB, around the 300..2700 Hz voice band) is a crude filter, but its
 * nulls at multiples of the output rate land on the DC term and it costs
 * two additions per sample. Over 256 ms (AM/NFM) or 512 ms (SSB) of output,
 * independent noise samples give a lag-1 correlation of 0 +/- 0.02..0.03
 * (worst of 30 runs: 0.065, with or without a steady carrier); speech and
 * tones give 0.3..0.95, falling to about 0.16 at 8 dB carrier-to-noise in
 * the 12 kHz channel. NFM uses lag 2: its discriminator noise is
 * differentiated phase noise, -0.5 correlated at lag 1, which cancels weak
 * voice, but uncorrelated at lag 2. The excess of the variance over the
 * sample-to-sample difference also has to show real modulation: depth for
 * AM and SSB, deviation for NFM, so a slowly drifting carrier fails too. */
#define AM_DUMP 24U
#define AM_OUTPUTS 3072U
#define SSB_DUMP 96U
#define SSB_OUTPUTS 1536U
#define SSB_CENTER_HZ 1500.0f
#define MIN_CORRELATION 0.12f
#define AM_MIN_DEPTH 0.003f   /* excess / mean^2: modulation index about 0.08 */
#define SSB_MIN_DEPTH 0.01f
#define NFM_MIN_DEVIATION 300.0f /* Hz RMS of the slow part; CTCSS alone passes */

sdr_seek_kind_t sdr_seek_kind(sdr_mode_t mode)
{
    switch (mode) {
    case SDR_WFM: return SDR_SEEK_FM;
    case SDR_AM: case SDR_SAM: return SDR_SEEK_AM;
    case SDR_NFM: return SDR_SEEK_NFM;
    case SDR_USB: return SDR_SEEK_USB;
    case SDR_LSB: return SDR_SEEK_LSB;
    default: return SDR_SEEK_NONE;
    }
}
const char *sdr_seek_kind_name(sdr_seek_kind_t kind)
{
    static const char *const names[] = {"none", "fm", "am", "nfm", "usb", "lsb"};
    return kind < SDR_SEEK_KINDS ? names[kind] : "none";
}
const char *sdr_seek_state_name(sdr_seek_state_t state)
{
    static const char *const names[] = {"idle", "sweep", "verify", "done", "stopped", "failed"};
    return state <= SDR_SEEK_FAILED ? names[state] : "idle";
}
uint32_t sdr_seek_tune_offset(sdr_seek_kind_t kind) { return kind == SDR_SEEK_FM ? 0 : SDR_IF_OFFSET_HZ; }

typedef struct { uint32_t start, stop, step; } band_t;
static const band_t nfm_bands[] = {
    {144000000, 148000000, 12500}, {156000000, 162025000, 25000}, {409750000, 409987500, 12500},
    {430000000, 440000000, 12500}, {446006250, 446193750, 12500}};
static const band_t ssb_bands[] = {
    {1800000, 2000000, 1000}, {3500000, 3900000, 1000}, {7000000, 7200000, 1000},
    {14000000, 14350000, 1000}, {18068000, 18168000, 1000}, {21000000, 21450000, 1000},
    {24890000, 24990000, 1000}, {28000000, 29700000, 1000}, {50000000, 51000000, 1000},
    {144000000, 144500000, 1000}};
static bool find_band(const band_t *bands, unsigned count, uint32_t dial, band_t *out)
{
    for (unsigned n = 0; n < count; ++n)
        if (dial >= bands[n].start && dial <= bands[n].stop) { *out = bands[n]; return true; }
    return false;
}
/* Outside a known band: a span on the mode's raster, through the dial. */
static band_t around(uint32_t dial, uint32_t half, uint32_t step)
{
    uint32_t below = half / step * step;
    while (below && (dial < below || dial - below < 500000U)) below -= step;
    return (band_t){dial - below, dial + half / step * step, step};
}
bool sdr_seek_plan(sdr_seek_kind_t kind, uint32_t dial, sdr_seek_plan_t *p)
{
    if (!p) return false;
    memset(p, 0, sizeof(*p));
    band_t b;
    switch (kind) {
    case SDR_SEEK_FM: b = (band_t){87500000, 108000000, 100000}; break;
    case SDR_SEEK_AM:
        if (dial >= 108000000U && dial <= 137000000U) b = (band_t){118000000, 136975000, 25000};
        else if (dial < 1710000U) b = (band_t){531000, 1602000, 9000};
        else b = around(dial, 500000, 5000);
        break;
    case SDR_SEEK_NFM:
        if (!find_band(nfm_bands, sizeof(nfm_bands) / sizeof(nfm_bands[0]), dial, &b)) b = around(dial, 1000000, 12500);
        break;
    case SDR_SEEK_USB: case SDR_SEEK_LSB:
        if (!find_band(ssb_bands, sizeof(ssb_bands) / sizeof(ssb_bands[0]), dial, &b)) b = around(dial, 100000, 1000);
        break;
    default: return false;
    }
    p->start_hz = b.start; p->step_hz = b.step;
    p->channels = (b.stop - b.start) / b.step + 1;
    if (p->channels > SDR_SEEK_MAX_CHANNELS) p->channels = SDR_SEEK_MAX_CHANNELS;
    const bool ssb = kind == SDR_SEEK_USB || kind == SDR_SEEK_LSB;
    if (ssb) {
        /* 1 kHz channels on one side only: +5..+104 kHz keeps the voice band
         * clear of DC and away from the IQ image of the other side. */
        p->per_window = 100; p->first_offset_hz = 5000;
        p->lines = 128; p->floor_channels = 50; p->local_channels = 2; p->max_candidates = 24;
        p->threshold_db = 3.0f; p->dedupe_hz = 3000;
    } else {
        /* Up to +/-100 kHz, symmetric about DC, which falls between channels. */
        p->per_window = 200000U / b.step;
        p->first_offset_hz = -(int32_t)((p->per_window - 1) * b.step / 2);
        p->lines = 48; p->floor_channels = kind == SDR_SEEK_FM ? 10 : 40; p->local_channels = 1;
        p->max_candidates = SDR_SEEK_MAX_CANDIDATES;
        /* FM's level is a 64-bin average and steady; weak stations matter. */
        p->threshold_db = kind == SDR_SEEK_FM ? 1.0f : 3.0f;
        p->dedupe_hz = b.step * 3 / 2;
    }
    p->windows = (p->channels + p->per_window - 1) / p->per_window;
    return true;
}
uint32_t sdr_seek_window_center(const sdr_seek_plan_t *p, unsigned window)
{
    return (uint32_t)((int64_t)p->start_hz + (int64_t)window * p->per_window * p->step_hz - p->first_offset_hz);
}

bool sdr_seek_start(sdr_seek_t *s, sdr_seek_kind_t kind, uint32_t dial_hz, float db_min, float db_max)
{
    sdr_seek_plan_t plan;
    if (!s || !sdr_seek_plan(kind, dial_hz, &plan)) return false;
    memset(s, 0, sizeof(*s));
    s->kind = kind; s->plan = plan; s->origin_hz = dial_hz;
    s->state = SDR_SEEK_SWEEP; s->retune = true;
    for (unsigned v = 0; v < 256; ++v) s->lut[v] = powf(10.0f, (db_min + v * (db_max - db_min) / 255.0f) / 10.0f);
    for (unsigned k = 0; k < SDR_SEEK_MAX_CHANNELS; ++k) s->level[k] = s->snr[k] = NAN;
    return true;
}
bool sdr_seek_running(const sdr_seek_t *s) { return s && (s->state == SDR_SEEK_SWEEP || s->state == SDR_SEEK_VERIFY); }
uint32_t sdr_seek_tune(sdr_seek_t *s)
{
    s->retune = false; s->lines = 0;
    if (s->state == SDR_SEEK_SWEEP) {
        memset(s->sum, 0, sizeof(s->sum)); memset(s->peak, 0, sizeof(s->peak));
        return sdr_seek_window_center(&s->plan, s->window) + sdr_seek_tune_offset(s->kind);
    }
    if (s->state == SDR_SEEK_VERIFY) {
        sdr_seek_probe_reset(&s->probe, s->kind);
        return s->candidate_list[s->candidate].hz;
    }
    return 0;
}
uint32_t sdr_seek_scan_hz(const sdr_seek_t *s)
{
    if (!s) return 0;
    if (s->state == SDR_SEEK_SWEEP) return sdr_seek_window_center(&s->plan, s->window);
    if (s->state == SDR_SEEK_VERIFY) return s->candidate_list[s->candidate].hz;
    return 0;
}
unsigned sdr_seek_progress(const sdr_seek_t *s)
{
    if (!s) return 0;
    /* The sweep is most of the time; checks are cut short by the cap. */
    if (s->state == SDR_SEEK_SWEEP) return s->plan.windows ? s->window * 70 / s->plan.windows : 0;
    if (s->state == SDR_SEEK_VERIFY) return 70 + (s->candidates ? s->candidate * 30 / s->candidates : 0);
    return s->state == SDR_SEEK_DONE ? 100 : 0;
}
int sdr_seek_best(const sdr_seek_t *s)
{
    int best = -1;
    for (unsigned n = 0; s && n < s->stations; ++n)
        if (best < 0 || s->station[n].snr_db10 > s->station[best].snr_db10) best = (int)n;
    return best;
}

static void finish(sdr_seek_t *s, sdr_seek_state_t state)
{
    s->stations = sdr_seek_dedupe(s->station, s->stations, s->plan.dedupe_hz);
    s->state = state; s->retune = false;
}
void sdr_seek_stop(sdr_seek_t *s, sdr_seek_state_t state)
{
    if (sdr_seek_running(s)) finish(s, state == SDR_SEEK_FAILED ? SDR_SEEK_FAILED : SDR_SEEK_STOPPED);
}
static void next_window(sdr_seek_t *s)
{
    s->retune = true;
    if (++s->window < s->plan.windows) return;
    sdr_seek_pick(s);
    s->candidate = 0;
    if (s->candidates) s->state = SDR_SEEK_VERIFY;
    else finish(s, SDR_SEEK_DONE);
}
static void next_candidate(sdr_seek_t *s)
{
    s->retune = true;
    if (++s->candidate >= s->candidates) finish(s, SDR_SEEK_DONE);
}
void sdr_seek_skip(sdr_seek_t *s)
{
    if (s->state == SDR_SEEK_SWEEP) next_window(s);
    else if (s->state == SDR_SEEK_VERIFY) next_candidate(s);
}

/* A channel's level in dB, from the bins its signal occupies. Each bin
 * counts by how much of it lies inside the channel, so the level moves
 * smoothly with the station's position against the 562.5 Hz bin grid;
 * rounding the edges to whole bins shifted SSB results by a channel. */
static float channel_level(const sdr_seek_t *s, int32_t offset)
{
    int32_t lo = -4000, hi = 4000;
    /* SSB: 300..1500 Hz from the suppressed carrier, where speech has most
     * of its energy; with the whole 2.7 kHz the weak top half favours the
     * channel 1 kHz towards the carrier. */
    if (s->kind == SDR_SEEK_FM) { lo = -40000; hi = 40000; }
    else if (s->kind == SDR_SEEK_USB) { lo = 300; hi = 1500; }
    else if (s->kind == SDR_SEEK_LSB) { lo = -1500; hi = -300; }
    const float from = (offset + lo) / BIN_HZ, to = (offset + hi) / BIN_HZ; /* in bins from DC */
    const bool ssb = s->kind == SDR_SEEK_USB || s->kind == SDR_SEEK_LSB;
    const int half = (int)SDR_FFT_BINS / 2;
    double total = 0, weight = 0;
    for (int k = (int)floorf(from + 0.5f); k <= (int)floorf(to + 0.5f); ++k) {
        if (k + half < 1 || k + half > (int)SDR_FFT_BINS - 2) continue;
        if (k >= -1 && k <= 1) continue; /* DC notch */
        const float w = fminf(to, k + 0.5f) - fmaxf(from, k - 0.5f);
        if (w <= 0) continue;
        /* FM is always on: average it. Speech comes and goes: hold its peaks. */
        const float v = s->kind == SDR_SEEK_FM ? s->sum[k + half] / s->lines : s->peak[k + half];
        /* SSB in dB: voice is strongest just above the suppressed carrier, and
         * in a linear mean that one bin would lift every channel reaching it.
         * Others linear: a quiet FM station is mostly its carrier, a few bins
         * like a spur, so no trimming either; the pilot check drops spurs. */
        total += w * (ssb ? 10.0f * log10f(v + 1e-20f) : v);
        weight += w;
    }
    if (weight <= 0) return NAN;
    return ssb ? (float)(total / weight) : 10.0f * log10f((float)(total / weight) + 1e-20f);
}
bool sdr_seek_line(sdr_seek_t *s, const uint8_t *bins)
{
    if (!s || s->state != SDR_SEEK_SWEEP || s->retune || !bins) return false;
    for (unsigned k = 0; k < SDR_FFT_BINS; ++k) {
        float v = s->lut[bins[k]];
        s->sum[k] += v;
        if (v > s->peak[k]) s->peak[k] = v;
    }
    if (++s->lines < s->plan.lines) return false;
    const sdr_seek_plan_t *p = &s->plan;
    unsigned first = s->window * p->per_window;
    for (unsigned j = 0; j < p->per_window && first + j < p->channels; ++j)
        s->level[first + j] = channel_level(s, p->first_offset_hz + (int32_t)(j * p->step_hz));
    next_window(s);
    return true;
}

/* k-th smallest of a[0..n), reordering a. */
static float select_k(float *a, unsigned n, unsigned k)
{
    int lo = 0, hi = (int)n - 1;
    while (lo < hi) {
        const float pivot = a[(lo + hi) / 2];
        int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < pivot) ++i;
            while (a[j] > pivot) --j;
            if (i <= j) { float t = a[i]; a[i] = a[j]; a[j] = t; ++i; --j; }
        }
        if ((int)k <= j) hi = j;
        else if ((int)k >= i) lo = i;
        else break;
    }
    return a[k];
}
void sdr_seek_pick(sdr_seek_t *s)
{
    const sdr_seek_plan_t *p = &s->plan;
    const unsigned n = p->channels, per = p->per_window;
    /* Passband shape: where a channel sits in the window (roll-off, DC
     * notch) sets part of its level. With enough windows the median per
     * position estimates it; stations are a minority at any one position. */
    if (p->windows >= 5 && per <= 128) {
        float shape[128], *scratch = s->snr;
        unsigned valid = 0;
        for (unsigned j = 0; j < per; ++j) {
            unsigned m = 0;
            for (unsigned k = j; k < n; k += per) if (!isnan(s->level[k])) scratch[m++] = s->level[k];
            shape[j] = m ? select_k(scratch, m, m / 2) : NAN;
        }
        for (unsigned j = 0; j < per; ++j) if (!isnan(shape[j])) scratch[valid++] = shape[j];
        if (valid) {
            float reference = select_k(scratch, valid, valid / 2);
            for (unsigned k = 0; k < n; ++k)
                if (!isnan(s->level[k]) && !isnan(shape[k % per])) s->level[k] -= shape[k % per] - reference;
        }
    }
    /* Local floor: the 20th percentile of the nearby channels, so a band
     * where stations fill most channels still has a floor below them. */
    float nearby[2 * 50 + 1];
    const unsigned half = p->floor_channels > 50 ? 50 : p->floor_channels;
    for (unsigned k = 0; k < n; ++k) {
        s->snr[k] = NAN;
        if (isnan(s->level[k])) continue;
        unsigned m = 0, from = k > half ? k - half : 0, to = k + half < n ? k + half : n - 1;
        for (unsigned i = from; i <= to; ++i) if (!isnan(s->level[i])) nearby[m++] = s->level[i];
        s->snr[k] = s->level[k] - select_k(nearby, m, m / 5);
    }
    s->candidates = 0;
    for (unsigned k = 0; k < n; ++k) {
        if (!(s->snr[k] >= p->threshold_db)) continue;
        bool peak = true;
        for (unsigned r = 1; r <= p->local_channels && peak; ++r) {
            /* Ties go to the lower channel. */
            if (k >= r && !isnan(s->level[k - r]) && s->level[k - r] >= s->level[k]) peak = false;
            if (k + r < n && !isnan(s->level[k + r]) && s->level[k + r] > s->level[k]) peak = false;
        }
        if (!peak) continue;
        /* Keep the strongest, in order of strength: the cap drops the weakest. */
        unsigned at = s->candidates;
        while (at && s->candidate_list[at - 1].snr_db < s->snr[k]) --at;
        if (at >= p->max_candidates) continue;
        unsigned last = s->candidates < p->max_candidates ? s->candidates : p->max_candidates - 1;
        memmove(s->candidate_list + at + 1, s->candidate_list + at, (last - at) * sizeof(s->candidate_list[0]));
        s->candidate_list[at] = (sdr_seek_candidate_t){p->start_hz + k * p->step_hz, s->snr[k]};
        if (s->candidates < p->max_candidates) ++s->candidates;
    }
}

/* Fast atan2, as in sdr_demod.c: about 0.3 degrees worst case. */
static float phase_angle(float y, float x)
{
    if (fabsf(y) + fabsf(x) < 1e-10f) return 0;
    float a = fabsf(y) + 1e-12f;
    float r = x < 0 ? (x + a) / (a - x) : (x - a) / (x + a);
    float angle = (x < 0 ? 0.75f : 0.25f) * PI + (0.1963f * r * r - 0.9817f) * r;
    return y < 0 ? -angle : angle;
}
void sdr_seek_probe_reset(sdr_seek_probe_t *p, sdr_seek_kind_t kind)
{
    memset(p, 0, sizeof(*p));
    p->kind = kind; p->nco_re = 1;
}
static void fold_chunk(sdr_seek_probe_t *p)
{
    /* Goertzel leaves y = s1 - e^-jw s2 = e^jw(L-1) * sum x[n] e^-jwn over the
     * chunk; rotate by the chunk's global start to add chunks coherently. */
    const double end = (double)p->chunk_start + p->chunk - 1;
    for (unsigned f = 0; f <= SDR_SEEK_PILOT_REFS; ++f) {
        const double cycles = pilot_hz[f] / (double)SDR_IQ_RATE;
        const float w = 2 * PI * (float)cycles, turn = 2 * PI * (float)(cycles * end - floor(cycles * end));
        const float yr = p->s1[f] - cosf(w) * p->s2[f], yi = sinf(w) * p->s2[f];
        const float c = cosf(turn), sn = sinf(turn);
        p->re[f] += yr * c + yi * sn; p->im[f] += yi * c - yr * sn;
        p->s1[f] = p->s2[f] = 0;
    }
    p->chunk_start += p->chunk; p->chunk = 0;
}
static int pilot_push(sdr_seek_probe_t *p, const uint8_t *iq, size_t bytes, float *score)
{
    float coef[1 + SDR_SEEK_PILOT_REFS];
    for (unsigned f = 0; f <= SDR_SEEK_PILOT_REFS; ++f) coef[f] = 2 * cosf(2 * PI * pilot_hz[f] / SDR_IQ_RATE);
    sdr_dc_t dc = {p->dc_i, p->dc_q};
    for (size_t n = 0; n + 1 < bytes && p->raw < FM_SAMPLES; n += 2) {
        float i = (iq[n] - 127.5f) / 128.0f, q = (iq[n + 1] - 127.5f) / 128.0f;
        sdr_dc_remove(&dc, &i, &q);
        if (!p->primed) { p->primed = true; p->prev_i = i; p->prev_q = q; continue; }
        const float x = phase_angle(q * p->prev_i - i * p->prev_q, i * p->prev_i + q * p->prev_q);
        p->prev_i = i; p->prev_q = q;
        for (unsigned f = 0; f <= SDR_SEEK_PILOT_REFS; ++f) {
            const float v = x + coef[f] * p->s1[f] - p->s2[f];
            p->s2[f] = p->s1[f]; p->s1[f] = v;
        }
        ++p->raw;
        if (++p->chunk == FM_CHUNK) fold_chunk(p);
    }
    p->dc_i = dc.i; p->dc_q = dc.q;
    if (p->raw < FM_SAMPLES) return -1;
    if (p->chunk) fold_chunk(p);
    float refs = 0;
    for (unsigned f = 1; f <= SDR_SEEK_PILOT_REFS; ++f) refs += p->re[f] * p->re[f] + p->im[f] * p->im[f];
    const float ratio = SDR_SEEK_PILOT_REFS * (p->re[0] * p->re[0] + p->im[0] * p->im[0]) / (refs + 1e-30f);
    if (score) *score = ratio;
    return ratio >= PILOT_RATIO;
}
static void statistic(sdr_seek_probe_t *p, float zi, float zq)
{
    double x;
    if (p->kind == SDR_SEEK_NFM) {
        if (!p->primed) { p->primed = true; p->prev_i = zi; p->prev_q = zq; return; }
        x = phase_angle(zq * p->prev_i - zi * p->prev_q, zi * p->prev_i + zq * p->prev_q) *
            (SDR_IQ_RATE / AM_DUMP / (2 * PI));
        p->prev_i = zi; p->prev_q = zq;
    } else x = sqrtf(zi * zi + zq * zq);
    p->sum += x; p->square += x * x;
    /* NFM: lag 2. The discriminator's noise is differentiated phase noise,
     * correlated -0.5 at lag 1 (cancelling the voice) and 0 at lag 2. */
    const double before = p->kind == SDR_SEEK_NFM ? p->prior : p->last;
    if (p->outputs >= (p->kind == SDR_SEEK_NFM ? 2U : 1U)) p->delta += (x - before) * (x - before);
    p->prior = p->last; p->last = x; ++p->outputs;
}
static int modulation_push(sdr_seek_probe_t *p, const uint8_t *iq, size_t bytes, float *score)
{
    const bool ssb = p->kind == SDR_SEEK_USB || p->kind == SDR_SEEK_LSB;
    const unsigned dump = ssb ? SSB_DUMP : AM_DUMP, outputs = ssb ? SSB_OUTPUTS : AM_OUTPUTS;
    /* SSB: shift the voice band's centre, not the suppressed carrier, to DC. */
    const float turn = ssb ? 2 * PI * SSB_CENTER_HZ / SDR_IQ_RATE * (p->kind == SDR_SEEK_USB ? -1 : 1) : 0;
    const float step_re = cosf(turn), step_im = sinf(turn);
    sdr_dc_t dc = {p->dc_i, p->dc_q};
    for (size_t n = 0; n + 1 < bytes && p->outputs < outputs; n += 2) {
        float i = (iq[n] - 127.5f) / 128.0f, q = (iq[n + 1] - 127.5f) / 128.0f, t;
        sdr_dc_remove(&dc, &i, &q);
        /* Down by fs/4: multiply by (-j)^n. */
        switch (p->raw++ & 3) {
        case 1: t = i; i = q; q = -t; break;
        case 2: i = -i; q = -q; break;
        case 3: t = i; i = -q; q = t; break;
        default: break;
        }
        if (ssb) {
            float r = i * p->nco_re - q * p->nco_im; q = i * p->nco_im + q * p->nco_re; i = r;
            r = p->nco_re * step_re - p->nco_im * step_im;
            p->nco_im = p->nco_re * step_im + p->nco_im * step_re; p->nco_re = r;
        }
        p->acc_i += i; p->acc_q += q;
        if (++p->dump < dump) continue;
        if (ssb) {
            const float norm = 1.0f / sqrtf(p->nco_re * p->nco_re + p->nco_im * p->nco_im);
            p->nco_re *= norm; p->nco_im *= norm;
        }
        statistic(p, p->acc_i / dump, p->acc_q / dump);
        p->acc_i = p->acc_q = 0; p->dump = 0;
    }
    p->dc_i = dc.i; p->dc_q = dc.q;
    if (p->outputs < outputs) return -1;
    const double mean = p->sum / p->outputs, variance = p->square / p->outputs - mean * mean;
    const unsigned lag = p->kind == SDR_SEEK_NFM ? 2 : 1;
    const double difference = p->delta / (2.0 * (p->outputs - lag)), excess = variance - difference;
    const float correlation = variance > 0 ? (float)(excess / variance) : 0;
    if (score) *score = correlation;
    if (correlation < MIN_CORRELATION) return 0;
    if (p->kind == SDR_SEEK_NFM) return excess >= (double)NFM_MIN_DEVIATION * NFM_MIN_DEVIATION;
    return excess >= (ssb ? SSB_MIN_DEPTH : AM_MIN_DEPTH) * (mean * mean);
}
int sdr_seek_probe_push(sdr_seek_probe_t *p, const uint8_t *iq, size_t bytes, float *score)
{
    if (!p || !iq) return -1;
    if (p->kind == SDR_SEEK_FM) return pilot_push(p, iq, bytes, score);
    if (p->kind == SDR_SEEK_NONE || p->kind >= SDR_SEEK_KINDS) return 0;
    return modulation_push(p, iq, bytes, score);
}
bool sdr_seek_iq(sdr_seek_t *s, const uint8_t *iq, size_t bytes)
{
    if (!s || s->state != SDR_SEEK_VERIFY || s->retune) return false;
    float score = 0;
    const int found = sdr_seek_probe_push(&s->probe, iq, bytes, &score);
    if (found < 0) return false;
    if (found && s->stations < SDR_SEEK_MAX_STATIONS) {
        const sdr_seek_candidate_t *c = &s->candidate_list[s->candidate];
        float snr = c->snr_db * 10.0f, value = s->kind == SDR_SEEK_FM ? score : score * 1000.0f;
        s->station[s->stations++] = (sdr_seek_station_t){c->hz, (int16_t)lroundf(fminf(snr, 32767.0f)),
            (uint16_t)lroundf(fminf(fmaxf(value, 0.0f), 65535.0f))};
    }
    next_candidate(s);
    return true;
}

int sdr_seek_find(const sdr_seek_station_t *list, unsigned count, uint32_t hz, uint32_t tolerance)
{
    for (unsigned n = 0; list && n < count; ++n)
        if ((list[n].hz > hz ? list[n].hz - hz : hz - list[n].hz) <= tolerance) return (int)n;
    return -1;
}
int sdr_seek_neighbor(const sdr_seek_station_t *list, unsigned count, uint32_t hz, uint32_t tolerance, int direction)
{
    if (!list || !count) return -1;
    if (direction > 0) {
        for (unsigned n = 0; n < count; ++n) if (list[n].hz > hz + tolerance) return (int)n;
        return 0;
    }
    for (unsigned n = count; n--;) if (list[n].hz + tolerance < hz) return (int)n;
    return (int)count - 1;
}
unsigned sdr_seek_dedupe(sdr_seek_station_t *list, unsigned count, uint32_t dedupe_hz)
{
    if (!list) return 0;
    for (unsigned i = 1; i < count; ++i) {
        sdr_seek_station_t v = list[i]; unsigned j = i;
        for (; j && list[j - 1].hz > v.hz; --j) list[j] = list[j - 1];
        list[j] = v;
    }
    unsigned out = 0;
    for (unsigned n = 0; n < count; ++n) {
        if (out && list[n].hz - list[out - 1].hz < dedupe_hz) {
            if (list[n].snr_db10 > list[out - 1].snr_db10) list[out - 1] = list[n];
            continue;
        }
        list[out++] = list[n];
    }
    return out;
}
