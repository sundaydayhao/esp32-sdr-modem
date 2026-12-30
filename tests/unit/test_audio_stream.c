/* Phone audio framing fed with real demodulator output. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_signal.h"
#include "sdr_audio_stream.h"

static void check_phone_audio(void)
{
    sdr_audio_stream_t s={0};sdr_audio_frame_t f;uint8_t wire[SDR_AUDIO_PACKET];
    feed_tone(SDR_WFM,1);sdr_audio_sync(&s,17,106200000,true);size_t consumed=0;
    for(size_t n=0;n+128<=audio_count;n+=128){
        sdr_audio_push(&s,audio+n,128,(uint32_t)(n/48));
        if(!sdr_audio_take(&s,&f,(uint32_t)(n/48)))continue;
        assert(f.count==512&&f.generation==17&&f.frequency_hz==106200000);
        assert(!memcmp(f.samples,audio+consumed,1024));consumed+=512;
        assert(sdr_audio_encode(&f,s.drops,0x12345678,wire,sizeof(wire))==1056);
        assert(!memcmp(wire,"WFM1",4)&&wire[4]==17&&wire[20]==0&&wire[21]==2&&wire[22]==1);
        assert(wire[28]==0x78&&wire[31]==0x12);
        for(unsigned k=0;k<512;k++)assert((uint16_t)f.samples[k]==(uint16_t)(wire[32+k*2]|wire[33+k*2]<<8));
    }
    assert(consumed==47616&&s.drops==0);
    sdr_audio_sync(&s,18,89800000,true);assert(!sdr_audio_take(&s,&f,1000));
    assert(f.count==0&&f.generation==18&&f.frequency_hz==89800000);
    assert(sdr_audio_encode(&f,0,1,wire,sizeof(wire))==32&&wire[22]==0);
    sdr_audio_push(&s,audio,512*10,1000);assert(s.used==8&&s.drops==2);
    assert(sdr_audio_take(&s,&f,1000));assert(!memcmp(f.samples,audio+1024,1024));
    assert(!sdr_audio_take(&s,&f,1121)&&s.drops==9);
    sdr_audio_push(&s,audio,512,2000);sdr_audio_sync(&s,19,89800000,false);
    sdr_audio_push(&s,audio,512,2000);assert(!sdr_audio_take(&s,&f,2000));
    f.count=513;assert(!sdr_audio_encode(&f,0,1,wire,sizeof(wire)));
    puts("PASS WFM phone audio: production demod PCM exact wire round trip, generation/mute reset, bounded oldest-drop and stale expiry");
}

int main(void)
{
    check_phone_audio();
    return 0;
}
