/* Tuner arithmetic factored out of rtlsdr.c. The R82xx tables, the IF filter
 * selection and the Fitipower divider tables follow librtlsdr (GPL-2.0-or-
 * later; tuner authors include Mauro Carvalho Chehab and Steve Markgraf).
 * See third_party/rtl-sdr-blog for sources and licensing. */
#include "rtlsdr_tuner.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

void tuner_opts_default(tuner_opts_t *o)
{
    /* Measured on an R820T with FM station search (88-108 MHz):
     * - librtlsdr's 16.3 dB manual-gain VGA left the IQ at 0.7..5 LSB rms,
     *   so the 8-bit ADC's quantisation noise set the floor. 26.5 dB (the
     *   auto-gain code) raised it to ~15 LSB and found the most stations
     *   with the best SNR at 49.6 dB.
     * - The RTL2832 digital AGC doubled the level but clipped 0.1..0.6 %.
     * - The narrow IF filter raised SNR on strong stations but found fewer.
     * Offset tuning moves a zero-IF Fitipower LO off the channel's DC and
     * 1/f noise; the low-IF R82xx ignores it. */
    *o = (tuner_opts_t){.if_bw_hz = TUNER_BW_TV, .vga_code = TUNER_VGA_AUTO, .offset_tuning = true};
}

bool tuner_opts_equal(const tuner_opts_t *a, const tuner_opts_t *b)
{
    return a->if_bw_hz == b->if_bw_hz && a->vga_code == b->vga_code &&
        a->rtl_agc == b->rtl_agc && a->offset_tuning == b->offset_tuning;
}

/* Copies one space-separated word; false if it does not fit. */
static bool word(const char **p, char *out, size_t size)
{
    const char *s = *p;
    size_t n = 0;
    while (*s == ' ') ++s;
    while (*s && *s != ' ') {
        if (n + 1 >= size) return false;
        out[n++] = *s++;
    }
    out[n] = 0; *p = s;
    return true;
}

static bool decimal(const char *s, uint32_t *out)
{
    uint64_t v = 0;
    if (!*s) return false;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') return false;
        v = v * 10u + (uint64_t)(*s - '0');
        if (v > UINT32_MAX) return false;
    }
    *out = (uint32_t)v;
    return true;
}

static int on_off(const char *s)
{
    if (!strcasecmp(s, "ON") || !strcmp(s, "1")) return 1;
    if (!strcasecmp(s, "OFF") || !strcmp(s, "0")) return 0;
    return -1;
}

static bool fail(char *error, size_t size, const char *what, const char *arg)
{
    if (error && size) snprintf(error, size, "%s%s", what, arg);
    return false;
}

bool tuner_opts_parse(tuner_opts_t *o, const char *args, char *error, size_t size)
{
    tuner_opts_t next = *o;
    char key[12], value[16];
    const char *p = args ? args : "";
    bool any = false;
    for (;;) {
        if (!word(&p, key, sizeof(key))) return fail(error, size, "Unknown TUNER option", "");
        if (!key[0]) break;
        any = true;
        if (!strcasecmp(key, "DEFAULT")) { tuner_opts_default(&next); continue; }
        if (!word(&p, value, sizeof(value)) || !value[0]) return fail(error, size, "Missing value for ", key);
        uint32_t v;
        int flag = on_off(value);
        if (!strcasecmp(key, "BW")) {
            if (!strcasecmp(value, "TV")) next.if_bw_hz = TUNER_BW_TV;
            else if (!strcasecmp(value, "RATE") || !strcasecmp(value, "AUTO")) next.if_bw_hz = TUNER_BW_RATE;
            else if (decimal(value, &v) && v >= TUNER_BW_MIN_HZ && v <= TUNER_BW_MAX_HZ) next.if_bw_hz = v;
            else return fail(error, size, "BW is TV, RATE or 200000..8000000 Hz", "");
        } else if (!strcasecmp(key, "VGA")) {
            if (!strcasecmp(value, "LEGACY")) next.vga_code = TUNER_VGA_LEGACY;
            else if (!strcasecmp(value, "AUTO")) next.vga_code = TUNER_VGA_AUTO;
            else if (decimal(value, &v) && v <= 15) next.vga_code = (uint8_t)v;
            else return fail(error, size, "VGA is LEGACY, AUTO or 0..15", "");
        } else if (!strcasecmp(key, "RTLAGC") && flag >= 0) next.rtl_agc = flag;
        else if (!strcasecmp(key, "OFFSET") && flag >= 0) next.offset_tuning = flag;
        else return fail(error, size, "TUNER options: BW, VGA, RTLAGC ON|OFF, OFFSET ON|OFF, DEFAULT; bad ", key);
    }
    if (!any) return fail(error, size, "Nothing to set", "");
    *o = next;
    return true;
}

int tuner_opts_json(const tuner_opts_t *o, char *out, size_t size)
{
    char bw[16];
    if (o->if_bw_hz == TUNER_BW_TV) snprintf(bw, sizeof(bw), "\"TV\"");
    else if (o->if_bw_hz == TUNER_BW_RATE) snprintf(bw, sizeof(bw), "\"RATE\"");
    else snprintf(bw, sizeof(bw), "%lu", (unsigned long)o->if_bw_hz);
    return snprintf(out, size, "\"bw\":%s,\"vga\":%u,\"vga_db\":%.1f,\"rtl_agc\":%d,\"offset\":%d",
                    bw, o->vga_code, tuner_r82xx_vga_tenths_db(o->vga_code) / 10.0, o->rtl_agc, o->offset_tuning);
}

uint32_t tuner_if_bandwidth(const tuner_opts_t *o, uint32_t sample_rate_hz)
{
    if (o->if_bw_hz == TUNER_BW_TV) return 6000000u;
    if (o->if_bw_hz == TUNER_BW_RATE) return sample_rate_hz;
    return o->if_bw_hz;
}

uint32_t tuner_offset_hz(const tuner_opts_t *o, uint32_t sample_rate_hz)
{
    /* librtlsdr: "based on keenerds 1/f noise measurements". */
    return o->offset_tuning ? sample_rate_hz / 2u * 170u / 100u : 0u;
}

/* ---- R82xx -------------------------------------------------------------- */
/* librtlsdr's measured steps, tenths of a dB per code increment. */
static const int8_t lna_steps[16] = {0, 9, 13, 40, 38, 13, 31, 22, 26, 31, 26, 14, 19, 5, 35, 13};
static const int8_t mixer_steps[16] = {0, 5, 10, 10, 19, 9, 10, 25, 17, 10, 8, 16, 13, 6, 3, -8};
static const int8_t vga_steps[16] = {0, 26, 26, 30, 42, 35, 24, 13, 14, 32, 36, 34, 35, 37, 35, 36};
#define VGA_BASE_TENTHS_DB (-47)

int tuner_r82xx_vga_tenths_db(uint8_t code)
{
    int db = VGA_BASE_TENTHS_DB;
    for (unsigned n = 1; n <= (code & 0x0fu); ++n) db += vga_steps[n];
    return db;
}

void tuner_r82xx_gain_plan(int gain_tenths_db, uint8_t vga_code, tuner_r82xx_gain_t *out)
{
    /* Alternate LNA and mixer steps until the request is met (librtlsdr). */
    uint8_t lna = 0, mixer = 0;
    int total = 0;
    for (int i = 0; i < 15; i++) {
        if (total >= gain_tenths_db) break;
        total += lna_steps[++lna];
        if (total >= gain_tenths_db) break;
        total += mixer_steps[++mixer];
    }
    out->lna = lna; out->mixer = mixer; out->vga = vga_code & 0x0fu;
    out->rf_tenths_db = total;
    out->vga_tenths_db = tuner_r82xx_vga_tenths_db(out->vga);
}

/* Low-pass corners for codes 15 down to 6, and the two high-pass notches. */
static const uint32_t lpf_hz[] = {1700000, 1600000, 1550000, 1450000, 1200000, 900000, 700000, 550000, 450000, 350000};
#define FILT_HP_BW1 350000u
#define FILT_HP_BW2 380000u

void tuner_r82xx_if_filter(uint32_t bw, tuner_r82xx_filter_t *f)
{
    /* librtlsdr r82xx_set_bandwidth(). The wide modes are the DVB-T ones;
     * below 2.43 MHz the IF moves down to sit in the narrowed passband. */
    if (bw > 7000000u) { *f = (tuner_r82xx_filter_t){0x10, 0x0b, 4570000u, 8000000u}; return; }
    if (bw > 6000000u) { *f = (tuner_r82xx_filter_t){0x10, 0x2a, 4570000u, 7000000u}; return; }
    if (bw > lpf_hz[0] + FILT_HP_BW1 + FILT_HP_BW2) { *f = (tuner_r82xx_filter_t){0x10, 0x6b, 3570000u, 6000000u}; return; }
    uint8_t reg_0b = 0x80;
    uint32_t if_hz = 2300000u, real = 0;
    if (bw > lpf_hz[0] + FILT_HP_BW1) { bw -= FILT_HP_BW2; if_hz += FILT_HP_BW2; real += FILT_HP_BW2; }
    else reg_0b |= 0x20;
    if (bw > lpf_hz[0]) { bw -= FILT_HP_BW1; if_hz += FILT_HP_BW1; real += FILT_HP_BW1; }
    else reg_0b |= 0x40;
    unsigned i = 0;
    while (i < sizeof(lpf_hz) / sizeof(lpf_hz[0]) && bw <= lpf_hz[i]) ++i;
    if (i) --i;  /* the narrowest corner that still passes bw; bw <= lpf_hz[0] here */
    reg_0b |= (uint8_t)(15u - i);
    real += lpf_hz[i];
    *f = (tuner_r82xx_filter_t){0x00, reg_0b, if_hz - real / 2u, real};
}

bool tuner_r82xx_pll_divider(uint32_t lo_hz, tuner_r82xx_pll_t *p)
{
    /* The VCO runs at 1.77..3.54 GHz; pick the first power-of-two divider. */
    uint64_t khz = (lo_hz + 500u) / 1000u;
    uint8_t num = 0;
    for (uint32_t mix = 2; mix <= 64; mix <<= 1, ++num) {
        uint64_t vco_khz = khz * mix;
        if (vco_khz >= 1770000u && vco_khz < 3540000u) {
            p->mix_div = (uint8_t)mix; p->div_num = num;
            return true;
        }
    }
    return false;
}

bool tuner_r82xx_pll_ratio(uint32_t lo_hz, uint32_t xtal_hz, uint8_t vco_power_ref, tuner_r82xx_pll_t *p)
{
    /* vco / (2 xtal) = nint + sdm / 65536, rounded to nearest. */
    uint64_t vco = (uint64_t)lo_hz * p->mix_div;
    uint64_t vco_div = (xtal_hz + 65536ull * vco) / (2ull * xtal_hz);
    p->nint = (uint32_t)(vco_div / 65536u);
    p->sdm = (uint16_t)(vco_div % 65536u);
    if (!vco_power_ref || p->nint < 13 || p->nint > 128u / vco_power_ref - 1u) return false;
    uint8_t ni = (uint8_t)((p->nint - 13u) / 4u);
    uint8_t si = (uint8_t)(p->nint - 4u * ni - 13u);
    p->reg_14 = (uint8_t)(ni + (si << 6));
    return true;
}

/* ---- Fitipower ---------------------------------------------------------- */
typedef struct { uint32_t below_hz; uint8_t multi, reg5_fc0012, reg5_fc0013, reg6; } fiti_band_t;
/* VCO = freq x multi. The two chips encode the same divider differently. */
static const fiti_band_t fiti_bands[] = {
    {37084000u, 96, 0x82, 0x82, 0x00},
    {55625000u, 64, 0x82, 0x02, 0x02},
    {74167000u, 48, 0x42, 0x42, 0x00},
    {111250000u, 32, 0x42, 0x82, 0x02},
    {148334000u, 24, 0x22, 0x22, 0x00},
    {222500000u, 16, 0x22, 0x42, 0x02},
    {296667000u, 12, 0x12, 0x12, 0x00},
    {445000000u, 8, 0x12, 0x22, 0x02},
    {593334000u, 6, 0x0a, 0x0a, 0x00},
    {950000000u, 4, 0x0a, 0x12, 0x02},
    /* FC0013 only (librtlsdr): divide by 2 above 950 MHz. Multi 4 there
     * puts xdiv out of the PM/AM range, so 950..1100 MHz never tuned. */
    {UINT32_MAX, 2, 0x0a, 0x0a, 0x02},
};

bool tuner_fiti_pll(uint32_t freq_hz, bool fc0013, uint32_t bandwidth_hz, tuner_fiti_pll_t *p)
{
    memset(p, 0, sizeof(*p));
    if (freq_hz < 22000000u || freq_hz > (fc0013 ? 1100000000u : 950000000u)) return false;
    unsigned n = 0;
    while (freq_hz >= fiti_bands[n].below_hz) ++n;
    if (!fc0013 && fiti_bands[n].multi == 2) --n;  /* FC0012 keeps multi 4 up to its 950 MHz limit */
    const fiti_band_t *b = &fiti_bands[n];
    p->multi = b->multi;
    p->reg[5] = fc0013 ? b->reg5_fc0013 : b->reg5_fc0012;
    p->reg[6] = b->reg6;

    const uint32_t half_xtal = 28800000u / 2u;
    uint64_t f_vco = (uint64_t)freq_hz * p->multi;
    if (f_vco >= 3060000000ull) { p->reg[6] |= 0x08; p->vco_high = true; }

    uint16_t xdiv = (uint16_t)(f_vco / half_xtal);
    if (f_vco - (uint64_t)xdiv * half_xtal >= half_xtal / 2u) xdiv++;
    uint8_t pm = (uint8_t)(xdiv / 8u), am = (uint8_t)(xdiv - 8u * pm);
    if (am < 2) { am += 8; pm--; }
    if (pm > 31) { p->reg[1] = (uint8_t)(am + 8u * (pm - 31u)); p->reg[2] = 31; }
    else { p->reg[1] = am; p->reg[2] = pm; }
    if (p->reg[1] > 15 || p->reg[2] < 0x0b) return false;

    p->reg[6] |= 0x20;
    uint16_t xin = (uint16_t)((f_vco - (f_vco / half_xtal) * half_xtal) / 1000u);
    xin = (uint16_t)(((uint32_t)xin << 15) / (half_xtal / 1000u));
    if (xin >= 16384) xin = (uint16_t)(xin + 32768u);
    p->reg[3] = (uint8_t)(xin >> 8);
    p->reg[4] = (uint8_t)(xin & 0xff);

    p->reg[6] &= 0x3f;
    if (bandwidth_hz == 6000000u) p->reg[6] |= 0x80;
    else if (bandwidth_hz == 7000000u) p->reg[6] |= 0x40;
    p->reg[5] |= 0x07;  /* "modified for Realtek demod" */
    return true;
}

uint8_t tuner_fc0013_band(uint32_t freq_hz)
{
    uint32_t khz = freq_hz / 1000u;
    return khz < 300000u ? 0x00 : khz <= 862000u ? 0x40 : 0x20;
}

uint8_t tuner_fc0013_vhf_track(uint32_t freq_hz)
{
    if (freq_hz <= 177500000u) return 0x1c;
    if (freq_hz <= 184500000u) return 0x18;
    if (freq_hz <= 191500000u) return 0x14;
    if (freq_hz <= 198500000u) return 0x10;
    if (freq_hz <= 205500000u) return 0x0c;
    if (freq_hz <= 219500000u) return 0x08;
    if (freq_hz < 300000000u) return 0x04;
    return 0x1c;
}

uint8_t tuner_fc0013_lna_code(int gain_tenths_db)
{
    static const int16_t gains[] = {
        -99, 0x02, -73, 0x03, -65, 0x05, -63, 0x04,
        -63, 0x00, -60, 0x07, -58, 0x01, -54, 0x06,
        58, 0x0f, 61, 0x0e, 63, 0x0d, 65, 0x0c,
        67, 0x0b, 68, 0x0a, 70, 0x09, 71, 0x08,
        179, 0x17, 181, 0x16, 182, 0x15, 184, 0x14,
        186, 0x13, 188, 0x12, 191, 0x11, 197, 0x10,
    };
    const size_t count = sizeof(gains) / sizeof(gains[0]) / 2;
    for (size_t i = 0; i + 1 < count; i++)
        if (gains[i * 2] >= gain_tenths_db) return (uint8_t)gains[i * 2 + 1];
    return (uint8_t)gains[count * 2 - 1];
}

/* ---- IQ level ----------------------------------------------------------- */
void tuner_iq_acc_push(tuner_iq_acc_t *a, const uint8_t *iq, size_t bytes)
{
    size_t pairs = bytes / 2;
    while (pairs) {
        /* 32-bit partial sums stay exact for 16384 pairs of 255^2. */
        size_t chunk = pairs > 16384u ? 16384u : pairs;
        uint32_t si = 0, sq = 0, sii = 0, sqq = 0, clip = 0;
        for (size_t n = 0; n < chunk; ++n, iq += 2) {
            uint32_t i = iq[0], q = iq[1];
            si += i; sq += q; sii += i * i; sqq += q * q;
            clip += (i == 0u || i == 255u) + (q == 0u || q == 255u);
        }
        a->sum_i += si; a->sum_q += sq; a->sum_ii += sii; a->sum_qq += sqq;
        a->pairs += (uint32_t)chunk; a->clipped += clip;
        pairs -= chunk;
    }
}

bool tuner_iq_acc_finish(tuner_iq_acc_t *a, tuner_iq_level_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!a->pairs) return false;
    double n = a->pairs, mi = a->sum_i / n, mq = a->sum_q / n;
    double vi = a->sum_ii / n - mi * mi, vq = a->sum_qq / n - mq * mq;
    if (vi < 0) vi = 0;
    if (vq < 0) vq = 0;
    out->dc_i = (float)(mi - 127.5); out->dc_q = (float)(mq - 127.5);
    out->rms_i = (float)sqrt(vi); out->rms_q = (float)sqrt(vq);
    out->rms = (float)sqrt((vi + vq) / 2.0);
    out->clip_pct = (float)(100.0 * a->clipped / (2.0 * n));
    out->pairs = a->pairs;
    memset(a, 0, sizeof(*a));
    return true;
}

uint8_t tuner_r82xx_agc_vga(uint8_t code, const tuner_iq_level_t *l, uint8_t max_code)
{
    if (max_code > 15u) max_code = 15u;
    if (code > max_code) return max_code;
    if (!l || !l->pairs) return code;
    const bool clipping = l->clip_pct > TUNER_AGC_CLIP_PCT;
    const bool loud = clipping || l->rms > TUNER_AGC_RMS_HIGH;
    const bool quiet = !loud && l->rms < TUNER_AGC_RMS_LOW && l->clip_pct < 0.05f;
    if (!loud && !quiet) return code;
    /* Wanted change in tenths of a dB. Clipping hides the true level, so
     * step at least 3 dB then, and 6 dB more when it is heavy. */
    double change = 200.0 * log10(TUNER_AGC_RMS_TARGET / (l->rms > 1.0f ? l->rms : 1.0f));
    if (clipping && change > -30.0) change = -30.0;
    if (l->clip_pct > 5.0f) change -= 60.0;
    const int want = tuner_r82xx_vga_tenths_db(code) + (int)lround(change);
    uint8_t best = code;
    int best_err = 1 << 30;
    for (uint8_t c = 0; c <= max_code; ++c) {
        const int err = abs(tuner_r82xx_vga_tenths_db(c) - want);
        if (err < best_err) { best = c; best_err = err; }
    }
    if (loud && best >= code) best = code ? (uint8_t)(code - 1u) : 0u;
    if (quiet && best < code) best = code;
    return best;
}
