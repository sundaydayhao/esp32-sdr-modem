/* Scanner coverage of arbitrary frequency ranges. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_scan.h"

static void check_scan(void)
{
    /* Complete measured coverage, including narrow/unaligned final windows. */
    const uint32_t spans[]={1,1000,72000,144000,144001,1000000,20000000};
    for(unsigned k=0;k<sizeof(spans)/sizeof(spans[0]);++k){
        sdr_config_t c={.mode=SDR_SCANNER,.scan_start_hz=88000000,.scan_stop_hz=88000000+spans[k]};
        uint8_t fft[512],peaks[512]={0},seen[512]={0},level=0;uint32_t hz=0;
        memset(fft,100,sizeof(fft));fft[256]=220;
        for(unsigned n=0;n<sdr_scan_steps(&c);++n){
            uint32_t center=sdr_scan_center(&c,n);assert(center>=c.scan_start_hz&&center<c.scan_stop_hz);
            sdr_scan_accumulate(&c,center,fft,peaks,seen,&hz,&level);
        }
        for(unsigned n=0;n<512;++n){assert(seen[n]);assert(peaks[n]>=100);}
        assert(hz>=c.scan_start_hz&&hz<c.scan_stop_hz);
        sdr_config_t paused=c;paused.enabled=!c.enabled;assert(sdr_scan_same_range(&c,&paused));
        ++paused.scan_stop_hz;assert(!sdr_scan_same_range(&c,&paused));
    }
    puts("PASS scanner: complete coverage, cropped edge bins, narrow/unaligned ranges and pause compatibility");
}

int main(void)
{
    check_scan();
    return 0;
}
