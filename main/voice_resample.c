#include "voice_resample.h"
#include "dsp_kernels.h"
/* Six zero floats of padding: the P4 dot product loads one stride past the end. */
static const float coefficients[VOICE_RESAMPLE_TAPS + 6] = {
#include "voice_resample_coeffs.inc"
};
static int16_t quantise(float x)
{
    if (x > 32767) return 32767;
    if (x < -32768) return -32768;
    return (int16_t)x;
}
size_t voice_downsample(voice_downsample_t *s, const int16_t *in, size_t n, int16_t *out)
{
    size_t used = 0;
    for (size_t i = 0; i < n; ++i) {
        s->pos = s->pos ? s->pos - 1 : VOICE_RESAMPLE_TAPS - 1;
        s->hist[s->pos] = s->hist[s->pos + VOICE_RESAMPLE_TAPS] = in[i];
        if (++s->phase != 6) continue;
        s->phase = 0;
        out[used++] = quantise(dsp_dotprod(s->hist + s->pos, coefficients, VOICE_RESAMPLE_TAPS));
    }
    return used;
}
size_t voice_upsample(voice_upsample_t *s, const int16_t *in, size_t n, int16_t *out)
{
    const unsigned taps = VOICE_RESAMPLE_TAPS / 6;
    for (size_t i = 0; i < n; ++i) {
        s->pos = s->pos ? s->pos - 1 : taps - 1;
        s->hist[s->pos] = s->hist[s->pos + taps] = in[i];
        for (unsigned phase = 0; phase < 6; ++phase) {
            const float sum = dsp_dotprod_step(s->hist + s->pos, coefficients + phase,
                                               taps, 1, 6);
            out[6 * i + phase] = quantise(sum * 6);
        }
    }
    return n * 6;
}
