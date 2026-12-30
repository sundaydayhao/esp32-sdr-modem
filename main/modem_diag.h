#pragma once
#include <stdint.h>
#include "rx_modem.h"

/* 'diag' console command: decoder, codec, performance and heap counters. */
void modem_diag_log(modem_t *modem, int32_t input_abs_avg);
