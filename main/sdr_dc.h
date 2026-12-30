#pragma once

/* Running estimate of the DC term the ADC/tuner leaves on I and Q. The time
 * constant is 4096 samples: about 11 Hz of notch width at 288 kS/s. The
 * RTL2832U cancels DC in hardware for zero-IF tuners; this removes what is
 * left over. */
typedef struct { float i, q; } sdr_dc_t;

static inline void sdr_dc_remove(sdr_dc_t *dc, float *i, float *q)
{
    dc->i += (*i - dc->i) * (1.0f / 4096.0f);
    dc->q += (*q - dc->q) * (1.0f / 4096.0f);
    *i -= dc->i;
    *q -= dc->q;
}
