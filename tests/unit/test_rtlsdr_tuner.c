/* Tuner arithmetic used by rtlsdr.c: R82xx gain/IF filter/PLL, Fitipower PLL
 * and band selection, the A/B options and the IQ level meter. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "rtlsdr_tuner.h"

static void check_r82xx_gain(void)
{
    /* VGA codes the driver writes: manual (librtlsdr, 16.3 dB) and auto (26.5 dB). */
    assert(tuner_r82xx_vga_tenths_db(TUNER_VGA_LEGACY) == 163);
    assert(tuner_r82xx_vga_tenths_db(TUNER_VGA_AUTO) == 265);
    assert(tuner_r82xx_vga_tenths_db(0) == -47 && tuner_r82xx_vga_tenths_db(15) == 408);
    for (uint8_t c = 1; c < 16; ++c) assert(tuner_r82xx_vga_tenths_db(c) > tuner_r82xx_vga_tenths_db(c - 1));

    /* The LNA/mixer split is the old in-driver loop, for every allowed gain. */
    static const int lna[] = {0, 9, 13, 40, 38, 13, 31, 22, 26, 31, 26, 14, 19, 5, 35, 13};
    static const int mix[] = {0, 5, 10, 10, 19, 9, 10, 25, 17, 10, 8, 16, 13, 6, 3, -8};
    for (int gain = 1; gain <= 496; ++gain) {
        uint8_t l = 0, m = 0; int total = 0;
        for (int i = 0; i < 15; i++) {
            if (total >= gain) break;
            total += lna[++l];
            if (total >= gain) break;
            total += mix[++m];
        }
        tuner_r82xx_gain_t g;
        tuner_r82xx_gain_plan(gain, TUNER_VGA_LEGACY, &g);
        assert(g.lna == l && g.mixer == m && g.rf_tenths_db == total && g.vga == 8 && g.vga_tenths_db == 163);
        assert(g.rf_tenths_db >= gain);
    }
    tuner_r82xx_gain_t g;
    tuner_r82xx_gain_plan(496, TUNER_VGA_AUTO, &g);
    assert(g.lna == 15 && g.mixer == 14 && g.rf_tenths_db == 496 && g.vga == 11 && g.vga_tenths_db == 265);
    tuner_r82xx_gain_plan(197, 0x1f, &g);
    assert(g.vga == 15);
    puts("PASS r82xx gain: legacy LNA/mixer split for 0.1..49.6 dB, VGA codes 8=16.3 dB, 11=26.5 dB");
}

static void filter(uint32_t bw, uint8_t a, uint8_t b, uint32_t if_hz, uint32_t real)
{
    tuner_r82xx_filter_t f;
    tuner_r82xx_if_filter(bw, &f);
    if (f.reg_0a != a || f.reg_0b != b || f.if_hz != if_hz || f.bw_hz != real) {
        printf("bw %u: 0a=%02x 0b=%02x if=%u real=%u\n", (unsigned)bw, f.reg_0a, f.reg_0b,
               (unsigned)f.if_hz, (unsigned)f.bw_hz);
        assert(0);
    }
}

static void check_r82xx_filter(void)
{
    /* The DVB-T 6 MHz codes are what r82xx_set_tv_standard already writes. */
    filter(6000000, 0x10, 0x6b, 3570000, 6000000);
    filter(2430001, 0x10, 0x6b, 3570000, 6000000);
    filter(7000000, 0x10, 0x2a, 4570000, 7000000);
    filter(8000000, 0x10, 0x0b, 4570000, 8000000);
    /* Narrow modes, worked by hand from librtlsdr r82xx_set_bandwidth(). */
    filter(288000, 0x00, 0xe6, 2125000, 350000);
    filter(2000000, 0x00, 0xaf, 1625000, 2050000);
    filter(2430000, 0x00, 0x8f, 1815000, 2430000);
    filter(200000, 0x00, 0xe6, 2125000, 350000);
    for (uint32_t bw = TUNER_BW_MIN_HZ; bw <= 2430000; bw += 5000) {
        tuner_r82xx_filter_t f;
        tuner_r82xx_if_filter(bw, &f);
        assert(f.reg_0a == 0x00 && (f.reg_0b & 0x80) && (f.reg_0b & 0x0f) >= 6);
        assert(f.bw_hz >= bw && f.bw_hz < bw + 400000);  /* always passes the request, never far wider */
        assert(f.if_hz > f.bw_hz / 2 && f.if_hz < 3570000);
    }
    tuner_opts_t o;
    tuner_opts_default(&o);
    assert(tuner_if_bandwidth(&o, 288000) == 6000000 && tuner_offset_hz(&o, 288000) == 244800);
    o.offset_tuning = false;
    assert(tuner_offset_hz(&o, 288000) == 0);
    o.if_bw_hz = TUNER_BW_RATE; o.offset_tuning = true;
    assert(tuner_if_bandwidth(&o, 288000) == 288000 && tuner_if_bandwidth(&o, 2000000) == 2000000);
    assert(tuner_offset_hz(&o, 288000) == 244800 && tuner_offset_hz(&o, 2000000) == 1700000);
    o.if_bw_hz = 400000;
    assert(tuner_if_bandwidth(&o, 2000000) == 400000);
    puts("PASS r82xx IF filter: DVB-T 6/7/8 MHz codes, narrow 288k/2M codes and IF, monotone coverage");
}

static void check_r82xx_pll(void)
{
    tuner_r82xx_pll_t p;
    /* 105.7 MHz FM + 3.57 MHz IF, worked by hand. */
    assert(tuner_r82xx_pll_divider(109270000, &p) && p.mix_div == 32 && p.div_num == 4);
    assert(tuner_r82xx_pll_ratio(109270000, 28800000, 2, &p));
    assert(p.nint == 60 && p.sdm == 46239 && p.reg_14 == 0xcb);
    /* Filter calibration LO. */
    assert(tuner_r82xx_pll_divider(56000000, &p) && p.mix_div == 32 && p.div_num == 4);
    assert(tuner_r82xx_pll_ratio(56000000, 28800000, 2, &p) && p.nint == 31 && p.sdm == 7282 && p.reg_14 == 0x84);
    /* ADS-B with the 2 MS/s narrow IF. */
    assert(tuner_r82xx_pll_divider(1091625000, &p) && p.mix_div == 2 && p.div_num == 0);
    assert(tuner_r82xx_pll_ratio(1091625000, 28800000, 2, &p) && p.nint == 37 && p.sdm == 59221 && p.reg_14 == 6);
    /* Below the VCO range at the largest divider. */
    assert(!tuner_r82xx_pll_divider(27570000, &p));
    /* nint limit depends on the VCO power reference (R828D 1, R820T 2). */
    p.mix_div = 2;
    assert(!tuner_r82xx_pll_ratio(1700000000, 16000000, 2, &p) && p.nint == 106);
    assert(tuner_r82xx_pll_ratio(1700000000, 16000000, 1, &p));
    /* Every LO from 28 MHz to 1.77 GHz has a divider and a ratio in range. */
    for (uint32_t lo = 28000000; lo < 1770000000; lo += 250000) {
        assert(tuner_r82xx_pll_divider(lo, &p));
        uint64_t vco = (uint64_t)lo * p.mix_div;
        assert(vco >= 1769500000ull && vco < 3540500000ull);
        assert(tuner_r82xx_pll_ratio(lo, 28800000, 2, &p));
        double ratio = (double)vco / 57600000.0;
        assert(fabs(p.nint + p.sdm / 65536.0 - ratio) <= 0.5 / 65536.0 + 1e-12);
    }
    puts("PASS r82xx PLL: dividers, nint/sdm/reg 0x14 for FM, calibration and ADS-B LOs");
}

/* The pre-change in-driver Fitipower divider table and PLL arithmetic. */
static bool old_fiti(uint32_t f, bool fc13, uint8_t reg[7], uint8_t *multi_out)
{
    uint8_t multi, am, pm; memset(reg, 0, 7);
    if (f < 37084000U) { multi = 96; reg[5] = 0x82; reg[6] = 0x00; }
    else if (f < 55625000U) { multi = 64; reg[5] = !fc13 ? 0x82 : 0x02; reg[6] = 0x02; }
    else if (f < 74167000U) { multi = 48; reg[5] = 0x42; reg[6] = 0x00; }
    else if (f < 111250000U) { multi = 32; reg[5] = !fc13 ? 0x42 : 0x82; reg[6] = 0x02; }
    else if (f < 148334000U) { multi = 24; reg[5] = 0x22; reg[6] = 0x00; }
    else if (f < 222500000U) { multi = 16; reg[5] = !fc13 ? 0x22 : 0x42; reg[6] = 0x02; }
    else if (f < 296667000U) { multi = 12; reg[5] = 0x12; reg[6] = 0x00; }
    else if (f < 445000000U) { multi = 8; reg[5] = !fc13 ? 0x12 : 0x22; reg[6] = 0x02; }
    else if (f < 593334000U) { multi = 6; reg[5] = 0x0a; reg[6] = 0x00; }
    else if (fc13 && f < 950000000U) { multi = 4; reg[5] = 0x12; reg[6] = 0x02; }
    else { multi = 4; reg[5] = 0x0a; reg[6] = 0x02; }
    uint64_t f_vco = (uint64_t)f * multi; uint32_t half = 14400000;
    if (f_vco >= 3060000000ULL) reg[6] |= 0x08;
    uint16_t xdiv = (uint16_t)(f_vco / half);
    if (f_vco - (uint64_t)xdiv * half >= half / 2U) xdiv++;
    pm = (uint8_t)(xdiv / 8U); am = (uint8_t)(xdiv - 8U * pm);
    if (am < 2) { am += 8; pm--; }
    if (pm > 31) { reg[1] = (uint8_t)(am + 8U * (pm - 31U)); reg[2] = 31; } else { reg[1] = am; reg[2] = pm; }
    if (!(reg[1] <= 15 && reg[2] >= 0x0b)) return false;
    reg[6] |= 0x20;
    uint16_t xin = (uint16_t)((f_vco - (f_vco / half) * half) / 1000ULL);
    xin = (uint16_t)(((uint32_t)xin << 15) / (half / 1000U));
    if (xin >= 16384) xin = (uint16_t)(xin + 32768U);
    reg[3] = (uint8_t)(xin >> 8); reg[4] = (uint8_t)(xin & 0xff);
    reg[6] &= 0x3f; reg[6] |= 0x80; reg[5] |= 0x07;
    *multi_out = multi;
    return true;
}

static void fiti(uint32_t f, bool fc13, uint8_t multi, const uint8_t want[6])
{
    tuner_fiti_pll_t p;
    assert(tuner_fiti_pll(f, fc13, 6000000, &p));
    assert(p.multi == multi && !memcmp(&p.reg[1], want, 6));
}

static void check_fitipower(void)
{
    fiti(105700000, true, 32, (const uint8_t[]){0x03, 0x1d, 0xf1, 0xc7, 0x87, 0xaa});
    fiti(100000000, false, 32, (const uint8_t[]){0x06, 0x1b, 0x1c, 0x71, 0x47, 0xaa});
    fiti(433920000, true, 8, (const uint8_t[]){0x09, 0x1d, 0x08, 0x88, 0x27, 0xaa});
    /* FC0013 above 950 MHz: divide by 2 (librtlsdr); multi 4 had no PLL setting. */
    fiti(1090000000, true, 2, (const uint8_t[]){0x07, 0x12, 0x31, 0xc7, 0x0f, 0xa2});
    fiti(1100000000, true, 2, (const uint8_t[]){0x09, 0x12, 0xe3, 0x8e, 0x0f, 0xa2});
    fiti(950000000, true, 2, (const uint8_t[]){0x04, 0x10, 0xf8, 0xe3, 0x0f, 0xa2});
    tuner_fiti_pll_t p;
    assert(!tuner_fiti_pll(21999999, true, 6000000, &p) && !tuner_fiti_pll(1100000001, true, 6000000, &p));
    assert(!tuner_fiti_pll(960000000, false, 6000000, &p));
    /* Known gap shared with librtlsdr: xdiv 264 at multi 4 needs AM 16. */
    assert(tuner_fiti_pll(948500000, true, 6000000, &p) && !tuner_fiti_pll(949000000, true, 6000000, &p));
    assert(tuner_fiti_pll(7000000 * 100, true, 7000000, &p) && (p.reg[6] & 0xc0) == 0x40);
    assert(tuner_fiti_pll(7000000 * 100, true, 8000000, &p) && (p.reg[6] & 0xc0) == 0x00);

    /* Below 950 MHz (and for FC0012 everywhere) nothing changes; above, FC0013 now tunes. */
    unsigned fc13_ok = 0, fc13_total = 0;
    for (uint32_t f = 22000000; f <= 1100000000; f += 100000) {
        for (int chip = 0; chip < 2; ++chip) {
            bool fc13 = chip == 1;
            if (!fc13 && f > 950000000) continue;
            uint8_t old_reg[7], old_multi = 0;
            bool old_ok = old_fiti(f, fc13, old_reg, &old_multi);
            bool ok = tuner_fiti_pll(f, fc13, 6000000, &p);
            if (!fc13 || f < 950000000) {
                assert(ok == old_ok);
                if (ok) assert(p.multi == old_multi && !memcmp(&p.reg[1], &old_reg[1], 6));
            } else {
                assert(!old_ok && ok && p.multi == 2 && p.reg[2] >= 0x0b && p.reg[1] <= 15);
            }
            if (fc13) { fc13_total++; fc13_ok += ok; }
        }
    }
    assert(fc13_total - fc13_ok == 14);  /* 948.6..949.9 MHz */

    assert(tuner_fc0013_band(299999999) == 0x00 && tuner_fc0013_band(300000000) == 0x40);
    assert(tuner_fc0013_band(862000999) == 0x40 && tuner_fc0013_band(862001000) == 0x20);
    assert(tuner_fc0013_band(1090000000) == 0x20);
    assert(tuner_fc0013_vhf_track(100000000) == 0x1c && tuner_fc0013_vhf_track(180000000) == 0x18);
    assert(tuner_fc0013_vhf_track(219500000) == 0x08 && tuner_fc0013_vhf_track(299000000) == 0x04);
    assert(tuner_fc0013_vhf_track(433000000) == 0x1c);
    assert(tuner_fc0013_lna_code(-200) == 0x02 && tuner_fc0013_lna_code(0) == 0x0f);
    assert(tuner_fc0013_lna_code(180) == 0x16 && tuner_fc0013_lna_code(197) == 0x10);
    assert(tuner_fc0013_lna_code(496) == 0x10);  /* FC0013 tops out at 19.7 dB */
    puts("PASS fitipower: unchanged below 950 MHz, FC0013 950..1100 MHz tunes, GPS band, LNA codes");
}

static void check_options(void)
{
    tuner_opts_t o, d;
    char error[128], json[160];
    tuner_opts_default(&d); o = d;
    assert(o.if_bw_hz == TUNER_BW_TV && o.vga_code == TUNER_VGA_AUTO && !o.rtl_agc && o.offset_tuning);
    assert(tuner_opts_parse(&o, "BW RATE VGA LEGACY", error, sizeof(error)));
    assert(o.if_bw_hz == TUNER_BW_RATE && o.vga_code == 8 && !tuner_opts_equal(&o, &d));
    assert(tuner_opts_parse(&o, "  bw 400000  rtlagc on offset 1 VGA 11", error, sizeof(error)));
    assert(o.if_bw_hz == 400000 && o.rtl_agc && o.offset_tuning && o.vga_code == 11);
    tuner_opts_json(&o, json, sizeof(json));
    assert(!strcmp(json, "\"bw\":400000,\"vga\":11,\"vga_db\":26.5,\"rtl_agc\":1,\"offset\":1"));
    tuner_opts_t before = o;
    assert(!tuner_opts_parse(&o, "VGA 11 BW 100", error, sizeof(error)) && tuner_opts_equal(&o, &before));
    assert(!tuner_opts_parse(&o, "VGA 16", error, sizeof(error)) && tuner_opts_equal(&o, &before));
    assert(!tuner_opts_parse(&o, "RTLAGC MAYBE", error, sizeof(error)));
    assert(!tuner_opts_parse(&o, "OFFSET", error, sizeof(error)) && strstr(error, "OFFSET"));
    assert(!tuner_opts_parse(&o, "FOO 1", error, sizeof(error)) && strstr(error, "FOO"));
    assert(!tuner_opts_parse(&o, "BW 123456789012345678", error, sizeof(error)));
    assert(!tuner_opts_parse(&o, "", error, sizeof(error)) && tuner_opts_equal(&o, &before));
    assert(tuner_opts_parse(&o, "VGA AUTO BW TV", error, sizeof(error)) && o.vga_code == 11 && o.if_bw_hz == 0);
    assert(tuner_opts_parse(&o, "default", error, sizeof(error)) && tuner_opts_equal(&o, &d));
    assert(tuner_opts_parse(&o, "DEFAULT VGA 15", error, sizeof(error)) && o.vga_code == 15 && o.if_bw_hz == 0);
    tuner_opts_default(&o);
    tuner_opts_json(&o, json, sizeof(json));
    assert(!strcmp(json, "\"bw\":\"TV\",\"vga\":11,\"vga_db\":26.5,\"rtl_agc\":0,\"offset\":1"));
    puts("PASS tuner options: measured defaults, pairs parse atomically, JSON report");
}

static void check_iq_level(void)
{
    static uint8_t iq[80000];
    tuner_iq_acc_t a = {0};
    tuner_iq_level_t l;
    assert(!tuner_iq_acc_finish(&a, &l));
    memset(iq, 128, sizeof(iq));
    tuner_iq_acc_push(&a, iq, sizeof(iq));
    assert(tuner_iq_acc_finish(&a, &l) && l.pairs == 40000 && l.rms == 0 && l.clip_pct == 0);
    assert(fabsf(l.dc_i - 0.5f) < 1e-4f && fabsf(l.dc_q - 0.5f) < 1e-4f);
    assert(a.pairs == 0);
    /* I alternates 100/155 (27.5 LSB), Q 0/255 (full scale, all clipped); odd tail byte ignored. */
    for (size_t n = 0; n < sizeof(iq); n += 2) { iq[n] = (n / 2) & 1 ? 155 : 100; iq[n + 1] = (n / 2) & 1 ? 255 : 0; }
    tuner_iq_acc_push(&a, iq, 30001);
    tuner_iq_acc_push(&a, iq + 30000, sizeof(iq) - 30000);
    assert(tuner_iq_acc_finish(&a, &l) && l.pairs == 40000);
    assert(fabsf(l.rms_i - 27.5f) < 1e-3f && fabsf(l.rms_q - 127.5f) < 1e-3f);
    assert(fabsf(l.rms - sqrtf((27.5f * 27.5f + 127.5f * 127.5f) / 2)) < 1e-2f);
    assert(fabsf(l.dc_i) < 1e-4f && fabsf(l.clip_pct - 50.0f) < 1e-3f);
    puts("PASS IQ level: DC, per-axis AC rms, clipping, chunked accumulation");
}

static tuner_iq_level_t level(float rms, float clip_pct)
{
    return (tuner_iq_level_t){.rms = rms, .rms_i = rms, .rms_q = rms, .clip_pct = clip_pct, .pairs = 65536};
}

static void check_if_agc(void)
{
    tuner_iq_level_t l = level(100.0f, 38.0f);
    /* The board case: 101.2 MHz at the fixed 26.5 dB VGA clipped 38 %. */
    assert(tuner_r82xx_agc_vga(TUNER_VGA_AUTO, &l, TUNER_VGA_AUTO) == 5);
    l = level(50.0f, 1.0f);
    assert(tuner_r82xx_agc_vga(11, &l, 11) == 10);
    l = level(66.0f, 0.0f);
    assert(tuner_r82xx_agc_vga(11, &l, 11) < 11);
    l = level(100.0f, 30.0f);
    assert(tuner_r82xx_agc_vga(0, &l, 11) == 0);
    /* Inside the window, or quiet but already at the ceiling: hold. */
    for (float rms = 16.5f; rms < 64.0f; rms += 4.0f) {
        l = level(rms, 0.0f);
        for (uint8_t c = 0; c <= 11; ++c) assert(tuner_r82xx_agc_vga(c, &l, 11) == c);
    }
    l = level(5.0f, 0.0f);
    assert(tuner_r82xx_agc_vga(11, &l, 11) == 11);
    l = level(8.0f, 0.0f);
    assert(tuner_r82xx_agc_vga(5, &l, 11) == 10);
    l = level(2.0f, 0.0f);
    assert(tuner_r82xx_agc_vga(9, &l, 11) == 11);
    l = level(8.0f, 0.1f); /* quiet but clipping now and then: hold */
    assert(tuner_r82xx_agc_vga(5, &l, 11) == 5);
    tuner_iq_level_t empty = {0};
    assert(tuner_r82xx_agc_vga(7, &empty, 11) == 7 && tuner_r82xx_agc_vga(7, NULL, 11) == 7);
    assert(tuner_r82xx_agc_vga(14, &l, 11) == 11);

    /* Closed loop on a model of the 8-bit output: the true rms scales with
     * the VGA, the reading saturates and clipping grows near full scale.
     * Every input settles inside the window, or at the ceiling when weak,
     * within four windows and stays there. */
    for (double input = 0.5; input <= 400.0; input *= 1.25) {
        uint8_t code = TUNER_VGA_AUTO;
        int changes = 0;
        for (int window = 0; window < 12; ++window) {
            double rms = input * pow(10.0, tuner_r82xx_vga_tenths_db(code) / 200.0) / 21.1;
            float clip = rms > 90.0 ? 38.0f : rms > 70.0 ? 2.0f : rms > 60.0 ? 0.2f : 0.0f;
            l = level((float)(rms > 100.0 ? 100.0 : rms), clip);
            uint8_t next = tuner_r82xx_agc_vga(code, &l, TUNER_VGA_AUTO);
            if (next != code) { assert(window < 4); ++changes; }
            code = next;
        }
        double rms = input * pow(10.0, tuner_r82xx_vga_tenths_db(code) / 200.0) / 21.1;
        assert(changes <= 3);
        assert((rms >= TUNER_AGC_RMS_LOW && rms <= TUNER_AGC_RMS_HIGH) ||
               (code == TUNER_VGA_AUTO && rms < TUNER_AGC_RMS_LOW) || (code == 0 && rms > TUNER_AGC_RMS_HIGH));
    }
    puts("PASS IF AGC: backs off clipping, holds in the window, never above the ceiling, settles");
}

int main(void)
{
    check_r82xx_gain();
    check_r82xx_filter();
    check_r82xx_pll();
    check_fitipower();
    check_options();
    check_iq_level();
    check_if_agc();
    return 0;
}
