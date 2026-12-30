#include "sdr_signal.h"

sdr_demod_t demod;
int16_t audio[96000];
size_t audio_count;
bool feed_live;

void pcm(const int16_t *samples, size_t n, void *context)
{
    (void)context;
    if (audio_count + n <= sizeof(audio) / sizeof(audio[0])) {
        memcpy(audio + audio_count, samples, n * 2);
        audio_count += n;
    }
}
uint8_t u8(double f) { int n=(int)lround(127.5+f*100); return n<0?0:n>255?255:(uint8_t)n; }
double energy(void)
{
    double sum=0; for(size_t i=4000;i<audio_count;i++)sum+=(double)audio[i]*audio[i];
    return sum/(audio_count-4000);
}
double tone_power(double hz)
{
    double r=0,q=0; for(size_t i=4000;i<audio_count;i++){double a=2*PI*hz*i/48000;r+=audio[i]*cos(a);q+=audio[i]*sin(a);}
    return (r*r+q*q)/((audio_count-4000.0)*(audio_count-4000.0));
}
static double dither(void)
{
    static uint32_t state=1;state=state*1664525u+1013904223u;
    return ((state>>16)/65536.0-.5)*.01;
}
void feed(sdr_mode_t mode,int sign,double level,double interferer,bool agc)
{
    audio_count=0; assert(sdr_demod_init(&demod,mode,pcm,NULL));demod.agc=demod.agc&&agc;
    sdr_demod_set_live(&demod,feed_live);
    uint8_t bytes[202]; double phase=0;
    for(unsigned n=0;n<288000;){
        unsigned pairs=101;if(n+pairs>288000)pairs=288000-n;
        for(unsigned k=0;k<pairs;k++,n++){
            double a=2*PI*1000*n/288000,amp=.65;
            if(mode==SDR_WFM||mode==SDR_NFM) phase+=2*PI*(mode==SDR_WFM?35000:2500)*sin(a)/288000;
            else phase=sign*a;
            if(mode==SDR_AM){phase=0;amp=.45*(1+.5*sin(a));}
            /* SAM: carrier 150 Hz off the dial. DSB: suppressed carrier.
             * CW: a keyed-down carrier where the offset tuning puts it. */
            double carrier=2*PI*150*n/288000;
            if(mode==SDR_SAM){phase=carrier;amp=.45*(1+.5*sin(a));}
            if(mode==SDR_DSB){phase=carrier;amp=.6*sin(a);}
            if(mode==SDR_CW){phase=sign*2*PI*SDR_CW_PITCH_HZ*n/288000;amp=.5;}
            double other=2*PI*16000*n/288000;amp*=level;
            /* A weak input only spans a couple of ADC codes: dither it like
             * receiver noise would, or quantization harmonics dominate. */
            double noise_i=level<1?dither():0,noise_q=level<1?dither():0;
            double re=amp*(cos(phase)+interferer*cos(other)),im=amp*(sin(phase)+interferer*sin(other));
            if(feed_live){
                double shift=2*PI*SDR_IF_OFFSET_HZ*n/288000,x=re;
                re=x*cos(shift)-im*sin(shift)+.2;im=x*sin(shift)+im*cos(shift)-.15;
            }
            bytes[k*2]=u8(re+noise_i);
            bytes[k*2+1]=u8(im+noise_q);
        }
        /* Deliberately split between I and Q to exercise byte-fragment state. */
        sdr_demod_push(&demod,bytes,1);sdr_demod_push(&demod,bytes+1,pairs*2-1);
    }
    assert(audio_count==48000);
}
void feed_tone(sdr_mode_t mode,int sign){feed(mode,sign,1,0,false);}
int peak(void)
{
    int top=0;for(size_t i=4000;i<audio_count;i++)if(abs(audio[i])>top)top=abs(audio[i]);
    return top;
}
