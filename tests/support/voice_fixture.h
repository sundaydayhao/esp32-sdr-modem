/* 90 deterministic voice records and their wire packets. */
#pragma once
#include <assert.h>
#include <string.h>
#include "voice_protocol.h"

static voice_record_t records[90], received[96];
static voice_packet_t packets[90];
static unsigned n_received;

static void receive(const voice_record_t *r, void *user)
{
    (void)user; assert(n_received < 96); received[n_received++] = *r;
}
static void build_records(void)
{
    for (unsigned n = 0; n < 90; ++n) {
        records[n] = (voice_record_t){.sequence = (uint8_t)n, .count = 2};
        if (!n) records[n].flags = VOICE_FLAG_START;
        if (n == 89) { records[n].flags = VOICE_FLAG_END; records[n].count = 1; }
        for (unsigned f = 0; f < records[n].count; ++f)
            for (unsigned b = 0; b < 4; ++b) records[n].frames[f][b] = (uint8_t)(n * 73 + f * 51 + b * 47);
        for (unsigned f = 0; f < 2; ++f) records[n].frames[f][3] &= 0xf0;
        assert(voice_encode(&records[n], &packets[n]) == 15);
    }
}
