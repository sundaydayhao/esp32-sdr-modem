/* Station search: the candidate checks on synthetic IQ, complete searches of
 * simulated bands through the real waterfall FFT, and station list handling.
 * Everything here is simulated; the thresholds' real-RF calibration is the
 * on-board pilot measurement quoted in sdr_seek.c. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dsp.h"
#include "sdr_seek.h"

#define PI 3.14159265358979323846
#define FS ((double)SDR_IQ_RATE)
#define BLOCK 4096U

/* ---- simulated antenna ------------------------------------------------- */
typedef enum { TX_STEREO, TX_MONO, TX_CARRIER, TX_AM, TX_AM_TONE, TX_NFM, TX_CTCSS, TX_USB, TX_LSB } tx_kind_t;
typedef struct { double hz; tx_kind_t kind; double amplitude; } tx_t;

static uint64_t s_rng = 0x9E3779B97F4A7C15ULL;
static double s_clock;            /* samples since start */
static double s_phase[16];        /* integrated FM phase per transmitter */
static double s_pitch[1920];      /* voiced speech: 150 Hz harmonics, 300..2700 Hz */
static double s_analytic_re[1920], s_analytic_im[1920];
static double s_noise = 4.0;      /* LSB RMS per component */

static double uniform(void)
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17;
    return ((s_rng >> 11) + 0.5) / 9007199254740992.0;
}
static double gauss(void) { return sqrt(-2 * log(uniform())) * cos(2 * PI * uniform()); }
static void speech_tables(void)
{
    for (unsigned n = 0; n < 1920; ++n) {
        double v = 0, re = 0, im = 0;
        for (unsigned h = 2; h <= 18; ++h) {
            const double a = 2 * PI * h * 150.0 * n / FS;
            v += cos(a + h) / h; re += cos(a + h) / h; im += sin(a + h) / h;
        }
        s_pitch[n] = v / 2.6; s_analytic_re[n] = re / 2.6; s_analytic_im[n] = im / 2.6;
    }
}
/* Syllables: about four a second, with pauses between them. */
static double syllable(double t) { double e = sin(2 * PI * 4 * t); return e > 0 ? e : 0.05; }

static void render(const tx_t *tx, unsigned count, double center, uint8_t *iq, size_t samples)
{
    for (size_t n = 0; n < samples; ++n, ++s_clock) {
        const double t = s_clock / FS;
        const double voice = s_pitch[(uint64_t)s_clock % 1920] * syllable(t);
        double i = s_noise * gauss() + 1.5, q = s_noise * gauss() - 1.0; /* tuner DC residual */
        for (unsigned k = 0; k < count; ++k) {
            const double d = tx[k].hz - center, a = tx[k].amplitude;
            if (fabs(d) > 130000) continue;
            double phase = 2 * PI * fmod(d * t, 1.0), gain = a;
            switch (tx[k].kind) {
            case TX_STEREO: case TX_MONO: {
                double m = 0.7 * voice + (tx[k].kind == TX_STEREO ? 0.1 * cos(2 * PI * 19000 * t) : 0);
                s_phase[k] = fmod(s_phase[k] + 2 * PI * 75000 * m / FS, 2 * PI);
                phase += s_phase[k];
                break;
            }
            case TX_NFM: case TX_CTCSS: {
                double m = tx[k].kind == TX_NFM ? 2500 * voice / 0.6 : 600 * sin(2 * PI * 88.5 * t);
                s_phase[k] = fmod(s_phase[k] + 2 * PI * m / FS, 2 * PI);
                phase += s_phase[k];
                break;
            }
            case TX_AM: gain = a * (1 + 0.8 * voice / 0.6); break;
            case TX_AM_TONE: gain = a * (1 + 0.3 * cos(2 * PI * 1000 * t)); break;
            case TX_USB: case TX_LSB: {
                const unsigned p = (uint64_t)s_clock % 1920;
                const double e = a * syllable(t) * 2, re = s_analytic_re[p] * e;
                const double im = (tx[k].kind == TX_USB ? 1 : -1) * s_analytic_im[p] * e;
                i += re * cos(phase) - im * sin(phase); q += re * sin(phase) + im * cos(phase);
                continue;
            }
            default: break;
            }
            i += gain * cos(phase); q += gain * sin(phase);
        }
        double vi = floor(127.5 + i + 0.5), vq = floor(127.5 + q + 0.5);
        iq[2 * n] = (uint8_t)(vi < 0 ? 0 : vi > 255 ? 255 : vi);
        iq[2 * n + 1] = (uint8_t)(vq < 0 ? 0 : vq > 255 ? 255 : vq);
    }
}

/* ---- candidate checks ---------------------------------------------------- */
static float probe(sdr_seek_kind_t kind, tx_kind_t what, double amplitude, int *found)
{
    const uint32_t dial = 100000000;
    const tx_t tx = {dial, what, amplitude};
    sdr_seek_probe_t p;
    sdr_seek_probe_reset(&p, kind);
    static uint8_t iq[2 * BLOCK];
    float score = 0;
    *found = -1;
    for (unsigned blocks = 0; *found < 0; ++blocks) {
        assert(blocks < 64);
        render(&tx, amplitude > 0, dial - sdr_seek_tune_offset(kind), iq, BLOCK);
        *found = sdr_seek_probe_push(&p, iq, sizeof(iq), &score);
    }
    return score;
}
static void check_probe(const char *name, sdr_seek_kind_t kind, tx_kind_t what, double amplitude, int expect)
{
    int found;
    const float score = probe(kind, what, amplitude, &found);
    printf("  %-28s amplitude %5.1f LSB  score %8.3f  %s\n", name, amplitude, score, found ? "station" : "none");
    assert(found == expect);
}
static void check_checks(void)
{
    puts("candidate checks (noise 4 LSB RMS per component):");
    /* FM: only the 19 kHz pilot counts; a dongle spur is the strongest thing on the band. */
    check_probe("FM stereo, strong", SDR_SEEK_FM, TX_STEREO, 40, 1);
    check_probe("FM stereo, weak", SDR_SEEK_FM, TX_STEREO, 3, 1);
    check_probe("FM spur (steady carrier)", SDR_SEEK_FM, TX_CARRIER, 60, 0);
    check_probe("FM mono (no pilot)", SDR_SEEK_FM, TX_MONO, 20, 0);
    for (unsigned n = 0; n < 8; ++n) check_probe("FM noise only", SDR_SEEK_FM, TX_CARRIER, 0, 0);
    check_probe("AM speech", SDR_SEEK_AM, TX_AM, 6, 1);
    /* Weak: about 8 dB carrier-to-noise in the 12 kHz channel (noise 1.15 LSB
     * RMS there), where speech is still readable. */
    check_probe("AM speech, weak", SDR_SEEK_AM, TX_AM, 3, 1);
    check_probe("AM 1 kHz tone, m=0.3", SDR_SEEK_AM, TX_AM_TONE, 8, 1);
    check_probe("AM steady carrier", SDR_SEEK_AM, TX_CARRIER, 40, 0);
    check_probe("AM noise only", SDR_SEEK_AM, TX_CARRIER, 0, 0);
    check_probe("NFM speech", SDR_SEEK_NFM, TX_NFM, 6, 1);
    check_probe("NFM speech, weak", SDR_SEEK_NFM, TX_NFM, 3, 1);
    check_probe("NFM carrier with CTCSS", SDR_SEEK_NFM, TX_CTCSS, 10, 1);
    check_probe("NFM steady carrier", SDR_SEEK_NFM, TX_CARRIER, 40, 0);
    check_probe("NFM noise only", SDR_SEEK_NFM, TX_CARRIER, 0, 0);
    check_probe("USB speech", SDR_SEEK_USB, TX_USB, 6, 1);
    check_probe("USB speech, weak", SDR_SEEK_USB, TX_USB, 1.5, 1);
    check_probe("USB steady carrier", SDR_SEEK_USB, TX_CARRIER, 40, 0);
    check_probe("USB noise only", SDR_SEEK_USB, TX_CARRIER, 0, 0);
    check_probe("LSB speech", SDR_SEEK_LSB, TX_LSB, 6, 1);
    check_probe("LSB steady carrier", SDR_SEEK_LSB, TX_CARRIER, 40, 0);
    check_probe("LSB noise only", SDR_SEEK_LSB, TX_CARRIER, 0, 0);
    puts("PASS checks: pilot for FM, correlated modulation for AM/NFM/SSB; carriers and noise rejected");
}

/* ---- complete searches --------------------------------------------------- */
static sdr_seek_t s_seek;
static bool s_hop;
static unsigned s_tunes;
static void on_line(const uint8_t *bins, size_t count, void *context)
{
    (void)context; assert(count == SDR_FFT_BINS);
    if (sdr_seek_line(&s_seek, bins)) s_hop = true;
}
/* The service's loop: tune, settle, measure until the module asks to move. */
static void search(sdr_seek_kind_t kind, uint32_t dial, const tx_t *tx, unsigned count)
{
    const dsp_waterfall_config_t cfg = {.fft_size = SDR_FFT_BINS, .fft_line_decimation = 1,
        .average_shift = 1, .db_min = -85, .db_max = -15};
    dsp_waterfall_t *w = NULL;
    assert(dsp_waterfall_create(&cfg, on_line, NULL, &w) == ESP_OK);
    assert(sdr_seek_start(&s_seek, kind, dial, cfg.db_min, cfg.db_max));
    static uint8_t iq[2 * BLOCK];
    s_tunes = 0;
    unsigned last_progress = 0;
    while (sdr_seek_running(&s_seek)) {
        const uint32_t tuned = sdr_seek_tune(&s_seek);
        const double center = (double)tuned - sdr_seek_tune_offset(kind);
        assert(sdr_seek_progress(&s_seek) >= last_progress);
        last_progress = sdr_seek_progress(&s_seek);
        ++s_tunes; s_hop = false;
        dsp_waterfall_reset(w);
        for (unsigned blocks = 0; !s_hop && sdr_seek_running(&s_seek); ++blocks) {
            assert(blocks < 64);
            render(tx, count, center, iq, BLOCK);
            if (s_seek.state == SDR_SEEK_SWEEP) assert(dsp_waterfall_push_iq(w, iq, sizeof(iq)) == ESP_OK);
            else s_hop = sdr_seek_iq(&s_seek, iq, sizeof(iq));
        }
    }
    dsp_waterfall_destroy(w);
    assert(s_seek.state == SDR_SEEK_DONE && sdr_seek_progress(&s_seek) == 100);
}
static void expect_stations(const char *name, const tx_t *tx, unsigned count, uint32_t tolerance)
{
    unsigned wanted = 0;
    printf("%s: %u windows, %u candidates, %u tunes, stations:", name, s_seek.plan.windows, s_seek.candidates, s_tunes);
    for (unsigned n = 0; n < s_seek.stations; ++n)
        printf(" %.4f(%.1f dB/%u)", s_seek.station[n].hz / 1e6, s_seek.station[n].snr_db10 / 10.0, s_seek.station[n].score);
    puts("");
    for (unsigned k = 0; k < count; ++k) {
        const bool real = tx[k].kind != TX_CARRIER && tx[k].kind != TX_MONO;
        const int at = sdr_seek_find(s_seek.station, s_seek.stations, (uint32_t)tx[k].hz, tolerance);
        if (real) { ++wanted; if (at < 0) printf("  missed %.4f MHz\n", tx[k].hz / 1e6); assert(at >= 0); }
        else if (at >= 0) { printf("  false %.4f MHz\n", tx[k].hz / 1e6); assert(at < 0); }
    }
    assert(s_seek.stations == wanted);
    for (unsigned n = 1; n < s_seek.stations; ++n) assert(s_seek.station[n].hz > s_seek.station[n - 1].hz);
}
static void check_fm_band(void)
{
    /* The receiver's measured picture: strong unmodulated spurs (two of them
     * off the 100 kHz raster), weaker real stations. */
    const tx_t band[] = {
        {96800000, TX_CARRIER, 50}, {98000000, TX_CARRIER, 40}, {99100000, TX_CARRIER, 45},
        {100850000, TX_CARRIER, 35}, {102000000, TX_CARRIER, 50}, {103140000, TX_CARRIER, 30},
        {105700000, TX_STEREO, 8}, {89800000, TX_STEREO, 6}, {101200000, TX_STEREO, 6},
        {104600000, TX_STEREO, 3}, {102400000, TX_STEREO, 4}, {100100000, TX_STEREO, 3},
        {90600000, TX_STEREO, 3}, {106800000, TX_STEREO, 4}, {93000000, TX_MONO, 10}};
    search(SDR_SEEK_FM, 106200000, band, sizeof(band) / sizeof(band[0]));
    assert(s_seek.plan.channels == 206 && s_seek.plan.windows == 103);
    expect_stations("FM 87.5-108", band, sizeof(band) / sizeof(band[0]), 0);
    assert(s_seek.station[sdr_seek_best(&s_seek)].hz == 105700000);
    puts("PASS FM band: pilot stations found on the raster, spurs and mono rejected");
}
static void check_airband(void)
{
    const tx_t band[] = {{118100000, TX_AM, 8}, {121500000, TX_AM, 4}, {127850000, TX_AM, 12},
        {125000000, TX_CARRIER, 40}, {132000000, TX_CARRIER, 20}};
    search(SDR_SEEK_AM, 121500000, band, sizeof(band) / sizeof(band[0]));
    assert(s_seek.plan.channels == 760);
    expect_stations("Airband 118-137", band, sizeof(band) / sizeof(band[0]), 0);
    puts("PASS airband: speaking AM channels found, carriers rejected");
}
static void check_nfm_band(void)
{
    const tx_t band[] = {{438500000, TX_NFM, 6}, {435012500, TX_NFM, 3}, {431100000, TX_CTCSS, 8},
        {433000000, TX_CARRIER, 40}, {439975000, TX_CARRIER, 20}};
    search(SDR_SEEK_NFM, 439500000, band, sizeof(band) / sizeof(band[0]));
    assert(s_seek.plan.start_hz == 430000000 && s_seek.plan.channels == 801);
    expect_stations("NFM 430-440", band, sizeof(band) / sizeof(band[0]), 0);
    puts("PASS NFM band: speech and CTCSS carriers found, plain carriers rejected");
}
static void check_ssb_band(void)
{
    const tx_t band[] = {{28450000, TX_USB, 6}, {28395000, TX_USB, 3}, {29100000, TX_USB, 8},
        {28200000, TX_CARRIER, 40}, {28600000, TX_CARRIER, 15}};
    search(SDR_SEEK_USB, 28400000, band, sizeof(band) / sizeof(band[0]));
    assert(s_seek.plan.start_hz == 28000000 && s_seek.plan.channels == 1701 && s_seek.plan.windows == 18);
    expect_stations("USB 28.0-29.7", band, sizeof(band) / sizeof(band[0]), 1000);
    const tx_t lower[] = {{7080000, TX_LSB, 6}, {7150000, TX_LSB, 4}, {7030000, TX_CARRIER, 40}};
    search(SDR_SEEK_LSB, 7100000, lower, sizeof(lower) / sizeof(lower[0]));
    expect_stations("LSB 7.0-7.2", lower, sizeof(lower) / sizeof(lower[0]), 1000);
    puts("PASS SSB bands: voice found within 1 kHz of the carrier, steady carriers rejected");
}

/* ---- sweep arithmetic ---------------------------------------------------- */
static void check_plans(void)
{
    sdr_seek_plan_t p;
    assert(sdr_seek_kind(SDR_WFM) == SDR_SEEK_FM && sdr_seek_kind(SDR_SAM) == SDR_SEEK_AM &&
           sdr_seek_kind(SDR_NFM) == SDR_SEEK_NFM && sdr_seek_kind(SDR_LSB) == SDR_SEEK_LSB &&
           sdr_seek_kind(SDR_CW) == SDR_SEEK_NONE && sdr_seek_kind(SDR_DRM) == SDR_SEEK_NONE &&
           sdr_seek_kind(SDR_ADSB) == SDR_SEEK_NONE);
    assert(!sdr_seek_plan(SDR_SEEK_NONE, 100000000, &p));
    assert(sdr_seek_plan(SDR_SEEK_FM, 0, &p) && p.start_hz == 87500000 && p.step_hz == 100000 && p.channels == 206);
    /* Two channels per window at -/+50 kHz: DC falls between them. */
    assert(p.per_window == 2 && p.first_offset_hz == -50000 && sdr_seek_window_center(&p, 0) == 87550000);
    assert(sdr_seek_plan(SDR_SEEK_AM, 121500000, &p) && p.start_hz == 118000000 && p.per_window == 8 &&
           p.first_offset_hz == -87500 && p.channels == 760 && p.windows == 95);
    assert(sdr_seek_plan(SDR_SEEK_AM, 1000000, &p) && p.start_hz == 531000 && p.step_hz == 9000);
    assert(sdr_seek_plan(SDR_SEEK_AM, 9650000, &p) && p.start_hz == 9150000 && p.step_hz == 5000 && p.channels == 201);
    assert(sdr_seek_plan(SDR_SEEK_NFM, 145500000, &p) && p.start_hz == 144000000 && p.step_hz == 12500);
    assert(sdr_seek_plan(SDR_SEEK_NFM, 156800000, &p) && p.step_hz == 25000 && p.channels == 242);
    assert(sdr_seek_plan(SDR_SEEK_NFM, 446100000, &p) && p.channels == 16 && p.windows == 1);
    /* Off-band: the dial stays on the raster. */
    assert(sdr_seek_plan(SDR_SEEK_NFM, 462562500, &p) && p.channels == 161 &&
           (462562500 - p.start_hz) % p.step_hz == 0);
    assert(sdr_seek_plan(SDR_SEEK_USB, 14200000, &p) && p.start_hz == 14000000 && p.per_window == 100 &&
           p.first_offset_hz == 5000 && sdr_seek_window_center(&p, 1) == 14095000);
    assert(sdr_seek_plan(SDR_SEEK_USB, 600000, &p) && p.start_hz >= 500000 && (600000 - p.start_hz) % 1000 == 0);
    /* Every channel's analysis band stays inside the flat middle of the IQ band. */
    for (sdr_seek_kind_t k = SDR_SEEK_FM; k < SDR_SEEK_KINDS; ++k) {
        assert(sdr_seek_plan(k, k == SDR_SEEK_NFM ? 439500000 : k == SDR_SEEK_AM ? 121500000 : 28400000, &p));
        const int32_t last = p.first_offset_hz + (int32_t)((p.per_window - 1) * p.step_hz);
        assert(p.first_offset_hz >= -100000 && last <= 105000 && p.windows * p.per_window >= p.channels);
    }
    puts("PASS plans: bands, rasters, window centres and offsets");
}
static void check_pick(void)
{
    sdr_seek_t *s = &s_seek;
    assert(sdr_seek_start(s, SDR_SEEK_AM, 121500000, -85, -15));
    const unsigned n = s->plan.channels, per = s->plan.per_window;
    /* Passband shape: +6 dB at one window position, falling 4 dB at the
     * edges, plus stations of 2, 4 and 8 dB; one window not measured. */
    for (unsigned k = 0; k < n; ++k) {
        const unsigned j = k % per;
        s->level[k] = -60 + (j == 3 ? 6 : 0) - (j == 0 || j == per - 1 ? 4 : 0) + 0.2f * (float)((k * 7) % 5) / 4;
    }
    for (unsigned k = 40; k < 48; ++k) s->level[k] = NAN;
    s->level[100] += 8; s->level[101] += 5; s->level[300] += 4; s->level[500] += 2; s->level[603] += 8;
    s->level[n - 1] += 10;
    sdr_seek_pick(s);
    assert(s->candidates == 4);
    /* Strongest first; a neighbour's spill (101) is not a second candidate. */
    assert(s->candidate_list[0].hz == s->plan.start_hz + (n - 1) * s->plan.step_hz);
    assert(s->candidate_list[1].hz == s->plan.start_hz + 100 * s->plan.step_hz ||
           s->candidate_list[1].hz == s->plan.start_hz + 603 * s->plan.step_hz);
    assert(s->candidate_list[3].hz == s->plan.start_hz + 300 * s->plan.step_hz);
    for (unsigned c = 1; c < s->candidates; ++c) assert(s->candidate_list[c].snr_db <= s->candidate_list[c - 1].snr_db);
    /* The cap keeps the strongest. Every 5th channel: a spacing that shares a
     * factor with per_window would put every station at the same window
     * positions, where the passband correction rightly removes it. */
    assert(sdr_seek_start(s, SDR_SEEK_AM, 121500000, -85, -15) && per % 5);
    for (unsigned k = 0; k < n; ++k) s->level[k] = -60 + (k % 5 == 0 ? 3.5f + (float)k / n : 0);
    sdr_seek_pick(s);
    assert(s->candidates == s->plan.max_candidates);
    assert(s->candidate_list[0].hz == s->plan.start_hz + (n - 1) / 5 * 5 * s->plan.step_hz);
    puts("PASS pick: passband shape removed, local maxima above the floor, strongest first, capped");
}
static void check_lists(void)
{
    sdr_seek_station_t list[] = {{101200000, 50, 0}, {89800000, 40, 0}, {101300000, 70, 0}, {105700000, 90, 0},
        {89800000, 30, 0}, {95000000, 20, 0}};
    unsigned count = sdr_seek_dedupe(list, 6, 150000);
    assert(count == 4);
    assert(list[0].hz == 89800000 && list[0].snr_db10 == 40);
    assert(list[1].hz == 95000000 && list[2].hz == 101300000 && list[3].hz == 105700000);
    assert(sdr_seek_find(list, count, 101310000, 50000) == 2 && sdr_seek_find(list, count, 100000000, 50000) < 0);
    /* Next/previous from on, between and outside the stations, wrapping. */
    assert(sdr_seek_neighbor(list, count, 95000000, 50000, 1) == 2);
    assert(sdr_seek_neighbor(list, count, 95010000, 50000, -1) == 0);
    assert(sdr_seek_neighbor(list, count, 105700000, 50000, 1) == 0);
    assert(sdr_seek_neighbor(list, count, 89800000, 50000, -1) == 3);
    assert(sdr_seek_neighbor(list, count, 100000000, 50000, 1) == 2);
    assert(sdr_seek_neighbor(list, count, 100000000, 50000, -1) == 1);
    assert(sdr_seek_neighbor(list, count, 80000000, 50000, -1) == 3);
    assert(sdr_seek_neighbor(list, count, 120000000, 50000, 1) == 0);
    assert(sdr_seek_neighbor(list, 1, 89800000, 50000, 1) == 0 && sdr_seek_neighbor(list, 1, 89800000, 50000, -1) == 0);
    assert(sdr_seek_neighbor(list, 0, 89800000, 50000, 1) < 0);
    /* Stop keeps what was confirmed; skipped windows stay unmeasured. */
    sdr_seek_t *s = &s_seek;
    assert(sdr_seek_start(s, SDR_SEEK_FM, 100000000, -85, -15) && sdr_seek_running(s) && s->retune);
    assert(sdr_seek_tune(s) == 87550000 && !s->retune && sdr_seek_scan_hz(s) == 87550000);
    sdr_seek_skip(s);
    assert(s->retune && s->window == 1 && sdr_seek_tune(s) == 87750000);
    uint8_t line[SDR_FFT_BINS]; memset(line, 90, sizeof(line));
    for (unsigned k = 1; k < s->plan.lines; ++k) assert(!sdr_seek_line(s, line));
    assert(sdr_seek_line(s, line) && s->retune && !sdr_seek_line(s, line) && s->window == 2);
    assert(isnan(s->level[0]) && !isnan(s->level[2]) && !isnan(s->level[3]));
    sdr_seek_stop(s, SDR_SEEK_STOPPED);
    assert(!sdr_seek_running(s) && s->state == SDR_SEEK_STOPPED && sdr_seek_tune(s) == 0);
    puts("PASS lists: sorted, deduplicated, find, previous/next with wraparound, skip and stop");
}

int main(void)
{
    speech_tables();
    check_plans();
    check_lists();
    check_pick();
    check_checks();
    check_fm_band();
    check_airband();
    check_nfm_band();
    check_ssb_band();
    return 0;
}
