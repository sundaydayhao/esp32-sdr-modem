/* AIS and LBJ decoders against synthesized FSK and a published AIS report. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_digital.h"

#define PI 3.14159265358979323846

static sdr_digital_t digital;
static char lines[8][SDR_LINE_MAX];
static unsigned line_count;

static void collect(const char *line, void *context)
{
    (void)context;
    puts(line);
    if (line_count < 8) strcpy(lines[line_count], line);
    ++line_count;
}
/* !AIVDM payload armouring -> message bytes. */
static size_t unarmor(const char *payload, uint8_t *out)
{
    unsigned bits = 0;
    memset(out, 0, SDR_AIS_FRAME_MAX);
    for (; *payload; ++payload) {
        unsigned value = *payload - 48;
        if (value > 40) value -= 8;
        for (int k = 5; k >= 0; --k, ++bits) out[bits / 8] |= (value >> k & 1) << (7 - bits % 8);
    }
    return bits / 8;
}
static double noise(void)
{
    static uint32_t state = 7;
    state = state * 1664525u + 1013904223u;
    return ((state >> 16) / 65536.0 - .5) * .05;
}
/* Frequency-shift keys the levels (+1/-1) onto a carrier at offset_hz. */
static void transmit(const int8_t *levels, unsigned count, int baud, double deviation, double offset_hz)
{
    double phase = 0, smooth = 0;
    const unsigned total = (unsigned)((uint64_t)(count + 20) * SDR_IQ_RATE / baud);
    for (unsigned n = 0; n < total; ++n) {
        unsigned symbol = (unsigned)((uint64_t)n * baud / SDR_IQ_RATE);
        double target = symbol < count ? levels[symbol] : 0;
        smooth += (target - smooth) * fmin(1.0, 4.0 * baud / SDR_IQ_RATE);
        phase += 2 * PI * (offset_hz + deviation * smooth) / SDR_IQ_RATE;
        uint8_t iq[2] = {(uint8_t)lround(127.5 + 80 * (cos(phase) + noise())),
                         (uint8_t)lround(127.5 + 80 * (sin(phase) + noise()))};
        sdr_digital_push(&digital, iq, 2);
    }
}
static uint16_t fcs(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFF;
    for (size_t n = 0; n < length; ++n) {
        crc ^= data[n];
        for (unsigned k = 0; k < 8; ++k) crc = crc & 1 ? crc >> 1 ^ 0x8408 : crc >> 1;
    }
    return (uint16_t)~crc;
}
static void check_ais(void)
{
    static const char expected[] = "477553000 47.58283 -122.34583 0.0kn 51deg";
    uint8_t frame[SDR_AIS_FRAME_MAX];
    size_t length = unarmor("177KQJ5000G?tO`K>RA1wUbN0TKH", frame);
    char text[SDR_LINE_MAX];
    assert(sdr_ais_format(frame, length, 'B', text, sizeof(text)));
    assert(strstr(text, expected));
    assert(!sdr_ais_format(frame, 12, 'B', text, sizeof(text)));

    uint16_t check = fcs(frame, length);
    frame[length++] = check & 255;
    frame[length++] = check >> 8;
    static int8_t levels[600];
    unsigned count = 0, ones = 0;
    int level = 1;
#define SEND(bit) do { if (!(bit)) level = -level; levels[count++] = (int8_t)level; } while (0)
    for (unsigned n = 0; n < 24; ++n) SEND(n & 1); /* training sequence */
    for (unsigned k = 0; k < 8; ++k) SEND(0x7E >> k & 1);
    for (unsigned n = 0; n < length * 8; ++n) {
        int bit = frame[n / 8] >> (n % 8) & 1;
        SEND(bit);
        ones = bit ? ones + 1 : 0;
        if (ones == 5) { SEND(0); ones = 0; }
    }
    for (unsigned k = 0; k < 8; ++k) SEND(0x7E >> k & 1);
#undef SEND
    for (int channel = 0; channel < 2; ++channel) {
        line_count = 0;
        assert(sdr_digital_init(&digital, SDR_AIS, collect, NULL));
        /* 1 kHz of tuning error on top of the channel offset. */
        transmit(levels, count, 9600, 2400, (channel ? 1 : -1) * SDR_AIS_CHANNEL_HZ + 1000);
        assert(line_count == 1 && strstr(lines[0], expected));
        assert(lines[0][4] == (channel ? 'B' : 'A'));
    }
    puts("PASS AIS: published position report, both channels over GMSK");
}
static uint32_t encode(uint32_t data21)
{
    uint32_t word = data21 << 11, remainder = data21 << 10;
    for (int n = 30; n >= 10; --n)
        if (remainder >> n & 1) remainder ^= 0x769u << (n - 10);
    word |= remainder << 1;
    return word | (uint32_t)__builtin_parity(word);
}
static void check_lbj(void)
{
    assert(encode(0x7A89C197u >> 11) == 0x7A89C197u); /* the standard idle word */
    uint32_t damaged = 0x7A89C197u ^ 1u << 3 ^ 1u << 22;
    assert(sdr_pocsag_correct(&damaged) && damaged == 0x7A89C197u);

    static const char numeric[] = "0123456789*U -)(", digits[] = " 1234  85 01234";
    uint32_t batch[16];
    for (unsigned n = 0; n < 16; ++n) batch[n] = 0x7A89C197u;
    unsigned at = (1234000 & 7) * 2;
    batch[at++] = encode((1234000u >> 3) << 2 | 3);
    for (unsigned d = 0; d < 15; d += 5) {
        uint32_t data = 0;
        for (unsigned k = 0; k < 5; ++k) {
            unsigned value = (unsigned)(strchr(numeric, digits[d + k]) - numeric);
            for (unsigned bit = 0; bit < 4; ++bit) data = data << 1 | (value >> bit & 1);
        }
        batch[at++] = encode(1u << 20 | data);
    }
    batch[1] ^= 1u << 9; /* one correctable error in an idle slot */
    static int8_t levels[1200];
    for (int inverted = 0; inverted < 2; ++inverted) {
        unsigned count = 0;
        const int one = inverted ? 1 : -1; /* normally a 1 is the lower tone */
        for (unsigned n = 0; n < 576; ++n) levels[count++] = (int8_t)(n & 1 ? -one : one);
        for (int w = -1; w < 16; ++w) {
            uint32_t word = w < 0 ? 0x7CD215D8u : batch[w];
            for (int bit = 31; bit >= 0; --bit) levels[count++] = (int8_t)(word >> bit & 1 ? one : -one);
        }
        line_count = 0;
        assert(sdr_digital_init(&digital, SDR_LBJ, collect, NULL));
        transmit(levels, count, 1200, 4500, SDR_LBJ_OFFSET_HZ + 800);
        assert(line_count == 1);
        assert(!strcmp(lines[0], "LBJ train 1234 up 85km/h K123.4"));
    }
    puts("PASS LBJ: BCH correction and POCSAG 1200 in both polarities");
}
int main(void)
{
    assert(!sdr_digital_init(&digital, SDR_AM, collect, NULL));
    check_ais();
    check_lbj();
    return 0;
}
