/* Synthetic IQ source and PCM analysis shared by the SDR receive-path tests. */
#pragma once
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_demod.h"

#define PI 3.14159265358979323846

extern sdr_demod_t demod;
extern int16_t audio[96000];
extern size_t audio_count;
/* Live tuner: the signal sits SDR_IF_OFFSET_HZ up, with a DC error on I/Q. */
extern bool feed_live;

/* PCM sink for sdr_demod_init(): appends to audio[]. */
void pcm(const int16_t *samples, size_t n, void *context);
uint8_t u8(double f);
double energy(void);
double tone_power(double hz);
/* One second of 1 kHz modulation at 288 kS/s. level scales the RF amplitude;
 * interferer adds a carrier (relative to the wanted one) at +16 kHz. */
void feed(sdr_mode_t mode, int sign, double level, double interferer, bool agc);
/* AGC off: level-dependent measurements need the fixed audio gain. */
void feed_tone(sdr_mode_t mode, int sign);
int peak(void);
