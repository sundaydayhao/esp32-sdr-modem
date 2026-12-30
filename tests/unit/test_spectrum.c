/* Waterfall and audio spectrum FFT. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dsp.h"
#include "spectrum.h"

static uint8_t s_line[512];
static unsigned s_lines;
static void on_line(const uint8_t *bins,size_t count,void *context)
{
    (void)context;assert(count==sizeof(s_line));memcpy(s_line,bins,count);++s_lines;
}
/* Both FFT displays: a single tone must land in the expected bin, which also
 * fixes the interleaved layout, bin order and level scaling. */
static void check_spectra(void)
{
    const dsp_waterfall_config_t cfg={.fft_size=512,.fft_line_decimation=1,.db_min=-85,.db_max=-15};
    dsp_waterfall_t *w=NULL;
    assert(dsp_waterfall_create(&cfg,on_line,NULL,&w)==ESP_OK);
    for(int offset=-100;offset<=100;offset+=200){
        uint8_t iq[1024];
        for(unsigned n=0;n<512;n++){
            const float a=6.2831853f*offset*n/512;
            iq[2*n]=(uint8_t)lrintf(127.5f+64*cosf(a));iq[2*n+1]=(uint8_t)lrintf(127.5f+64*sinf(a));
        }
        assert(dsp_waterfall_push_iq(w,iq,sizeof(iq))==ESP_OK);
        unsigned peak=0;for(unsigned n=1;n<512;n++)if(s_line[n]>s_line[peak])peak=n;
        /* Amplitude 0.5 with a Hann window is about -12 dB: above db_max. */
        assert(peak>=(unsigned)(255+offset)&&peak<=(unsigned)(257+offset));
        assert(s_line[256+offset]==255&&s_line[256-offset]==0);
    }
    assert(s_lines==2);dsp_waterfall_destroy(w);

    static int16_t audio[SPECTRUM_BLOCK_SAMPLES];
    static spectrum_t spectrum;
    unsigned sample=0;spectrum_reset();
    for(unsigned block=0;block<SPECTRUM_FFT_SIZE/SPECTRUM_BLOCK_SAMPLES;block++){
        for(unsigned n=0;n<SPECTRUM_BLOCK_SAMPLES;n++,sample++)
            audio[n]=(int16_t)(16384*sinf(6.2831853f*1500*sample/8000));
        spectrum_analyze(audio,SPECTRUM_BLOCK_SAMPLES,8000,&spectrum);
    }
    printf("Audio spectrum: peak %d Hz %.2f dBFS\n",spectrum.peak_hz,spectrum.peak_dbfs);
    assert(spectrum.peak_hz>=1499&&spectrum.peak_hz<=1501);
    assert(fabsf(spectrum.peak_dbfs+6.02f)<0.2f);
    puts("PASS waterfall and audio spectrum FFT");
}

int main(void)
{
    check_spectra();
    return 0;
}
