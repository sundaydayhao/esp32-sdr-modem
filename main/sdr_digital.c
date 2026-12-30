/* AIS per ITU-R M.1371, POCSAG per ITU-R M.584. LBJ is POCSAG numeric paging
 * with train data on capcode 1234000. */
#include "sdr_digital.h"
#include "dsp_kernels.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846f
#define CHANNEL_RATE (SDR_IQ_RATE / 6)
#define CHANNEL_CUTOFF_HZ 8000.0f
#define AIS_BAUD 9600
#define POCSAG_BAUD 1200
#define POCSAG_SYNC 0x7CD215D8U
#define POCSAG_IDLE 0x7A89C197U

/* ---- channel --------------------------------------------------------------- */
static void channel_init(sdr_channel_t *c, int offset_hz)
{
    memset(c, 0, sizeof(*c));
    c->nco_i = 1;
    c->step_i = cosf(2 * PI * offset_hz / SDR_IQ_RATE);
    c->step_q = -sinf(2 * PI * offset_hz / SDR_IQ_RATE);
}
/* true when a new 48 kS/s discriminator sample (radians/sample) is ready. */
static bool channel_push(const sdr_digital_t *d, sdr_channel_t *c, float i, float q, float *out)
{
    float mixed_i = i * c->nco_i - q * c->nco_q, mixed_q = i * c->nco_q + q * c->nco_i;
    float next_i = c->nco_i * c->step_i - c->nco_q * c->step_q;
    c->nco_q = c->nco_i * c->step_q + c->nco_q * c->step_i;
    c->nco_i = next_i;
    if (++c->renorm == 1024) {
        float scale = 1.0f / sqrtf(c->nco_i * c->nco_i + c->nco_q * c->nco_q);
        c->nco_i *= scale; c->nco_q *= scale; c->renorm = 0;
    }
    c->pos = c->pos ? c->pos - 1 : SDR_CHANNEL_TAPS - 1;
    c->line_i[c->pos] = c->line_i[c->pos + SDR_CHANNEL_TAPS] = mixed_i;
    c->line_q[c->pos] = c->line_q[c->pos + SDR_CHANNEL_TAPS] = mixed_q;
    if (++c->phase < 6) return false;
    c->phase = 0;
    i = dsp_dotprod(c->line_i + c->pos, d->taps, SDR_CHANNEL_TAPS);
    q = dsp_dotprod(c->line_q + c->pos, d->taps, SDR_CHANNEL_TAPS);
    *out = atan2f(q * c->previous_i - i * c->previous_q, i * c->previous_i + q * c->previous_q);
    c->previous_i = i; c->previous_q = q;
    return true;
}
/* Moving average over a ring buffer. The sum is rebuilt on every wrap so float
 * rounding cannot accumulate over hours of reception. */
static float average(float *ring, float *sum, unsigned *pos, unsigned length, float sample)
{
    *sum += sample - ring[*pos];
    ring[*pos] = sample;
    if (++*pos == length) {
        *pos = 0;
        *sum = 0;
        for (unsigned n = 0; n < length; ++n) *sum += ring[n];
    }
    return *sum / length;
}
/* AIS bursts leave no time to settle a loop, so the tuning error is the average
 * of a window centred on the sample being sliced. */
static float centred(sdr_channel_t *c, float value)
{
    float mean = average(c->window, &c->window_sum, &c->window_pos, SDR_AIS_WINDOW, value);
    float middle = c->window[(c->window_pos + SDR_AIS_WINDOW / 2) % SDR_AIS_WINDOW];
    return middle - mean;
}
/* Recovers the symbol clock. true when *level holds a new symbol (true = above
 * the carrier). */
static bool clock_symbol(sdr_channel_t *c, bool now, int baud, bool *level)
{
    /* Transitions belong half a symbol away from the sampling instant. */
    if (now != c->level) c->clock += (0.5f - c->clock) * 0.25f;
    c->level = now;
    c->clock += (float)baud / CHANNEL_RATE;
    if (c->clock < 1) return false;
    c->clock -= 1;
    *level = now;
    return true;
}

/* ---- AIS ------------------------------------------------------------------- */
static uint32_t field(const uint8_t *message, unsigned start, unsigned length)
{
    uint32_t value = 0;
    for (unsigned n = start; n < start + length; ++n)
        value = value << 1 | (message[n / 8] >> (7 - n % 8) & 1);
    return value;
}
static int32_t signed_field(const uint8_t *message, unsigned start, unsigned length)
{
    uint32_t value = field(message, start, length);
    return value >> (length - 1) ? (int32_t)value - (int32_t)(1U << length) : (int32_t)value;
}
static void text_field(const uint8_t *message, unsigned start, unsigned chars, char *out)
{
    unsigned used = 0;
    for (unsigned n = 0; n < chars; ++n) {
        unsigned six = field(message, start + 6 * n, 6);
        if (!six) break; /* '@' pads the unused tail. */
        out[n] = (char)(six < 32 ? six + 64 : six);
        if (out[n] != ' ') used = n + 1;
    }
    out[used] = 0;
}
static void position(const uint8_t *message, unsigned lon_bit, char *out, size_t size)
{
    double lon = signed_field(message, lon_bit, 28) / 600000.0;
    double lat = signed_field(message, lon_bit + 28, 27) / 600000.0;
    if (fabs(lon) > 180 || fabs(lat) > 90) snprintf(out, size, "no position");
    else snprintf(out, size, "%.5f %.5f", lat, lon);
}
bool sdr_ais_format(const uint8_t *message, size_t bytes, char letter, char *out, size_t size)
{
    if (!message || !out || !size || bytes < 5) return false;
    const size_t bits = bytes * 8;
    unsigned type = field(message, 0, 6);
    unsigned long mmsi = field(message, 8, 30);
    char where[32], name[21];
    if (type >= 1 && type <= 3 && bits >= 168) {
        position(message, 61, where, sizeof(where));
        snprintf(out, size, "AIS %c %09lu %s %.1fkn %.0fdeg", letter, mmsi, where,
                 field(message, 50, 10) / 10.0, field(message, 116, 12) / 10.0);
    } else if (type == 4 && bits >= 168) {
        position(message, 79, where, sizeof(where));
        snprintf(out, size, "AIS %c %09lu base %s", letter, mmsi, where);
    } else if (type == 5 && bits >= 424) {
        char destination[21];
        text_field(message, 112, 20, name);
        text_field(message, 302, 20, destination);
        snprintf(out, size, "AIS %c %09lu %s > %s", letter, mmsi, name, destination);
    } else if (type == 18 && bits >= 168) {
        position(message, 57, where, sizeof(where));
        snprintf(out, size, "AIS %c %09lu B %s %.1fkn %.0fdeg", letter, mmsi, where,
                 field(message, 46, 10) / 10.0, field(message, 112, 12) / 10.0);
    } else if (type == 21 && bits >= 272) {
        position(message, 164, where, sizeof(where));
        text_field(message, 43, 20, name);
        snprintf(out, size, "AIS %c %09lu aid %s %s", letter, mmsi, name, where);
    } else if (type == 24 && bits >= 160 && !field(message, 38, 2)) {
        text_field(message, 40, 20, name);
        snprintf(out, size, "AIS %c %09lu B %s", letter, mmsi, name);
    } else
        return false;
    return true;
}
static uint16_t crc_x25(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFF;
    for (size_t n = 0; n < length; ++n) {
        crc ^= data[n];
        for (unsigned k = 0; k < 8; ++k) crc = crc & 1 ? (uint16_t)(crc >> 1 ^ 0x8408) : crc >> 1;
    }
    return crc;
}
static void hdlc_append(sdr_hdlc_t *h, bool bit)
{
    if (!h->in_frame) return;
    if (h->bits >= 8 * SDR_AIS_FRAME_MAX) { h->in_frame = false; return; }
    if (!(h->bits % 8)) h->frame[h->bits / 8] = 0;
    h->frame[h->bits / 8] |= (uint8_t)bit << (h->bits % 8); /* LSB first on air */
    ++h->bits;
}
static void ais_frame(sdr_digital_t *d, unsigned channel)
{
    const sdr_hdlc_t *h = &d->hdlc[channel];
    /* The closing flag's leading 0 and five 1s were appended as data. */
    if (h->bits < 6 + 56 || (h->bits - 6) % 8) return;
    size_t length = (h->bits - 6) / 8;
    if (crc_x25(h->frame, length) != 0xF0B8) return;
    char line[SDR_LINE_MAX];
    if (sdr_ais_format(h->frame, length - 2, channel ? 'B' : 'A', line, sizeof(line)))
        d->callback(line, d->context);
}
static void ais_symbol(sdr_digital_t *d, unsigned channel, bool level)
{
    sdr_hdlc_t *h = &d->hdlc[channel];
    bool bit = level == h->previous_level; /* NRZI: a change is a 0 */
    h->previous_level = level;
    if (bit) {
        if (++h->ones <= 5) hdlc_append(h, true);
        else if (h->ones >= 7) h->in_frame = false;
        return;
    }
    if (h->ones == 6) { /* flag */
        if (h->in_frame) ais_frame(d, channel);
        h->in_frame = true;
        h->bits = 0;
    } else if (h->ones != 5) /* a 0 after five 1s is bit stuffing */
        hdlc_append(h, false);
    h->ones = 0;
}

/* ---- POCSAG / LBJ ---------------------------------------------------------- */
static bool codeword_ok(uint32_t codeword)
{
    uint32_t remainder = codeword >> 1;
    for (int n = 30; n >= 10; --n)
        if (remainder >> n & 1) remainder ^= 0x769U << (n - 10);
    return !remainder && !__builtin_parity(codeword);
}
bool sdr_pocsag_correct(uint32_t *codeword)
{
    const uint32_t received = *codeword;
    if (codeword_ok(received)) return true;
    for (unsigned a = 0; a < 32; ++a)
        if (codeword_ok(received ^ 1U << a)) { *codeword = received ^ 1U << a; return true; }
    for (unsigned a = 0; a < 32; ++a)
        for (unsigned b = a + 1; b < 32; ++b)
            if (codeword_ok(received ^ 1U << a ^ 1U << b)) {
                *codeword = received ^ 1U << a ^ 1U << b;
                return true;
            }
    return false;
}
void sdr_lbj_format(uint32_t address, unsigned function, const char *digits, char *out, size_t size)
{
    char train[8], speed[8], post[8], extra;
    if (address == 1234000 && sscanf(digits, "%7s %7s %7s %c", train, speed, post, &extra) == 3) {
        char *end;
        unsigned long hundred_metres = strtoul(post, &end, 10);
        char kilometre[16];
        if (*end) snprintf(kilometre, sizeof(kilometre), "%s", post);
        else snprintf(kilometre, sizeof(kilometre), "%lu.%lu", hundred_metres / 10, hundred_metres % 10);
        snprintf(out, size, "LBJ train %s %s %skm/h K%s", train,
                 function == 1 ? "down" : function == 3 ? "up" : "-", speed, kilometre);
    } else
        snprintf(out, size, "POCSAG %lu/%u %s", (unsigned long)address, function, digits);
}
static void pocsag_flush(sdr_digital_t *d)
{
    sdr_pocsag_t *p = &d->pocsag;
    if (p->has_message && p->length) {
        p->digits[p->length] = 0;
        char line[SDR_LINE_MAX];
        sdr_lbj_format(p->address, p->function, p->digits, line, sizeof(line));
        d->callback(line, d->context);
    }
    p->has_message = false;
    p->length = 0;
}
static void pocsag_codeword(sdr_digital_t *d, uint32_t codeword)
{
    sdr_pocsag_t *p = &d->pocsag;
    if (!sdr_pocsag_correct(&codeword) || codeword == POCSAG_IDLE) {
        pocsag_flush(d);
        return;
    }
    if (!(codeword >> 31)) {
        pocsag_flush(d);
        /* The three lowest address bits are the frame the codeword sits in. */
        p->address = (codeword >> 13 & 0x3FFFF) << 3 | p->index / 2;
        p->function = codeword >> 11 & 3;
        p->has_message = true;
        return;
    }
    static const char numeric[] = "0123456789*U -)(";
    for (unsigned n = 0; n < 5 && p->has_message && p->length < sizeof(p->digits) - 1; ++n) {
        unsigned nibble = codeword >> (27 - 4 * n) & 15;
        /* Each digit is sent least significant bit first. */
        nibble = (nibble & 1) << 3 | (nibble & 2) << 1 | (nibble & 4) >> 1 | (nibble & 8) >> 3;
        p->digits[p->length++] = numeric[nibble];
    }
}
static void pocsag_bit(sdr_digital_t *d, bool bit)
{
    sdr_pocsag_t *p = &d->pocsag;
    p->shift = p->shift << 1 | bit;
    if (!p->locked) {
        bool normal = __builtin_popcount(p->shift ^ POCSAG_SYNC) <= 2;
        bool inverted = __builtin_popcount(~p->shift ^ POCSAG_SYNC) <= 2;
        if (normal || inverted) {
            p->locked = true; p->inverted = inverted; p->expect_sync = false;
            p->bits = p->index = 0;
        }
        return;
    }
    if (++p->bits < 32) return;
    p->bits = 0;
    uint32_t word = p->inverted ? ~p->shift : p->shift;
    if (p->expect_sync) { /* a batch is followed by the next sync word */
        if (__builtin_popcount(word ^ POCSAG_SYNC) > 2) { pocsag_flush(d); p->locked = false; }
        p->expect_sync = false;
        p->index = 0;
        return;
    }
    pocsag_codeword(d, word);
    if (++p->index == 16) p->expect_sync = true;
}

/* ---- front end ------------------------------------------------------------- */
bool sdr_digital_init(sdr_digital_t *d, sdr_mode_t mode, sdr_line_cb_t callback, void *context)
{
    if (!d || !callback || (mode != SDR_AIS && mode != SDR_LBJ)) return false;
    memset(d, 0, sizeof(*d));
    d->mode = mode; d->callback = callback; d->context = context;
    float sum = 0;
    for (unsigned k = 0; k < SDR_CHANNEL_TAPS; ++k) {
        float x = (float)k - (SDR_CHANNEL_TAPS - 1) * 0.5f;
        float h = fabsf(x) < 0.01f ? 2 * CHANNEL_CUTOFF_HZ / SDR_IQ_RATE
                                   : sinf(2 * PI * CHANNEL_CUTOFF_HZ * x / SDR_IQ_RATE) / (PI * x);
        d->taps[k] = h * (0.54f - 0.46f * cosf(2 * PI * k / (SDR_CHANNEL_TAPS - 1)));
        sum += d->taps[k];
    }
    for (unsigned k = 0; k < SDR_CHANNEL_TAPS; ++k) d->taps[k] /= sum;
    if (mode == SDR_AIS) {
        channel_init(&d->channel[0], -SDR_AIS_CHANNEL_HZ);
        channel_init(&d->channel[1], SDR_AIS_CHANNEL_HZ);
    } else
        channel_init(&d->channel[0], SDR_LBJ_OFFSET_HZ);
    return true;
}
void sdr_digital_push(sdr_digital_t *d, const uint8_t *iq, size_t bytes)
{
    if (!d || !iq || !d->callback) return;
    for (size_t n = 0; n < bytes; ++n) {
        if (!d->have_i) { d->saved_i = iq[n]; d->have_i = true; continue; }
        d->have_i = false;
        float i = ((float)d->saved_i - 127.5f) / 128.0f, q = ((float)iq[n] - 127.5f) / 128.0f;
        float sample;
        bool level;
        if (d->mode == SDR_AIS) {
            for (unsigned c = 0; c < 2; ++c)
                if (channel_push(d, &d->channel[c], i, q, &sample)) {
                    sdr_channel_t *ch = &d->channel[c];
                    float value = average(ch->smooth, &ch->sum, &ch->smooth_pos, 3, sample);
                    if (clock_symbol(ch, centred(ch, value) > 0, AIS_BAUD, &level))
                        ais_symbol(d, c, level);
                }
        } else if (channel_push(d, &d->channel[0], i, q, &sample)) {
            /* POCSAG has a long preamble and long runs: a slow average. */
            sdr_channel_t *ch = &d->channel[0];
            float value = average(ch->smooth, &ch->sum, &ch->smooth_pos, 16, sample);
            ch->mean += (value - ch->mean) / 4000;
            if (clock_symbol(ch, value > ch->mean, POCSAG_BAUD, &level))
                pocsag_bit(d, !level); /* the higher frequency is a 0 */
        }
    }
}
