/* USB/LSB/AM/NFM/WFM demodulation, AGC and selectivity. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_signal.h"

static void check_demod(void)
{
    for(int side=SDR_USB;side<=SDR_LSB;side++){
        feed_tone(side,side==SDR_USB?1:-1);double wanted=energy();
        assert(tone_power(1000)>tone_power(3000)*100);
        feed_tone(side,side==SDR_USB?-1:1);double rejected=energy();
        double rejection=10*log10(wanted/fmax(1,rejected));
        printf("%s opposite sideband rejection %.1f dB\n",sdr_mode_name(side),rejection);assert(rejection>35);
    }
    for(int mode=SDR_AM;mode<=SDR_NFM;mode++){
        feed_tone(mode,1);double fundamental=tone_power(1000),off=tone_power(3000);
        printf("%s PCM=%zu tone/off %.1f dB\n",sdr_mode_name(mode),audio_count,10*log10(fundamental/fmax(off,1)));
        assert(fundamental>10000&&fundamental>off*100);
    }
}
static void check_weak_signal(void)
{
    const int modes[]={SDR_USB,SDR_LSB,SDR_AM};
    for(unsigned k=0;k<3;k++){
        int sign=modes[k]==SDR_LSB?-1:1;
        feed(modes[k],sign,.03,0,false);int fixed=peak();
        feed(modes[k],sign,.03,0,true);int weak=peak();
        assert(tone_power(1000)>tone_power(3000)*30);
        feed(modes[k],sign,1,0,true);int strong=peak();
        printf("%s AGC peak: weak %d (fixed gain %d), strong %d\n",sdr_mode_name(modes[k]),weak,fixed,strong);
        assert(fixed<1000&&weak>5000&&strong>8000&&strong<13000);
    }
    feed(SDR_NFM,1,.4,1.2,false);
    double share=tone_power(1000)*2/energy();
    printf("NFM with stronger +16 kHz carrier: tone share %.2f\n",share);
    assert(share>.97);
    feed(SDR_WFM,1,.08,0,false);assert(tone_power(1000)>tone_power(3000)*10);
    puts("PASS weak signal AGC and NFM adjacent-carrier rejection");
}

static void check_cw_and_coherent(void)
{
    /* CW: the dial carrier becomes a 700 Hz tone; DC and a neighbour 1 kHz
     * away are filtered out. */
    feed_tone(SDR_CW,1);double wanted=energy();
    assert(tone_power(SDR_CW_PITCH_HZ)*2>wanted*.95);
    feed_tone(SDR_CW,0);double dc=energy();
    feed_tone(SDR_CW,-1);double image=energy();
    printf("CW rejection: DC %.1f dB, image %.1f dB\n",10*log10(wanted/fmax(1,dc)),
           10*log10(wanted/fmax(1,image)));
    assert(wanted>dc*1000&&wanted>image*1000);
    for(int mode=SDR_DSB;mode<=SDR_SAM;mode++){
        feed_tone(mode,1);
        double fundamental=tone_power(1000),total=energy();
        printf("%s tone share %.2f\n",sdr_mode_name(mode),fundamental*2/total);
        /* Locked: the audio is the 1 kHz tone, not a beat with the 150 Hz error. */
        assert(fundamental*2>total*.95);
    }
    feed_tone(SDR_DRM,1);
    double if_tone=tone_power(SDR_DRM_IF_HZ+1000),total=energy();
    printf("DRM IF tone share %.2f\n",if_tone*2/total);
    assert(if_tone*2>total*.95);
    puts("PASS CW pitch and selectivity, DSB/SAM carrier recovery, DRM IF output");
}
/* Offset-tuned voice modes: a large DC error must not reach the audio. */
static void check_offset_tuning(void)
{
    feed_live=true;
    const int modes[]={SDR_USB,SDR_LSB,SDR_AM,SDR_NFM,SDR_DSB,SDR_SAM};
    for(unsigned k=0;k<6;k++){
        assert(sdr_tune_offset_hz(modes[k])==SDR_IF_OFFSET_HZ);
        feed_tone(modes[k],modes[k]==SDR_LSB?-1:1);
        double share=tone_power(1000)*2/energy();
        printf("%s offset tuned with DC error: tone share %.2f\n",sdr_mode_name(modes[k]),share);
        assert(share>.95);
    }
    feed_live=false;
    puts("PASS offset tuning keeps the ADC DC term out of the channel");
}
int main(void)
{
    check_offset_tuning();
    check_cw_and_coherent();
    check_demod();
    check_weak_signal();
    return 0;
}
