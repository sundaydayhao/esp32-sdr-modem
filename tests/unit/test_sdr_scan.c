/* Scanner coverage of arbitrary frequency ranges, and the zoomable detail view. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_scan.h"

static uint8_t detail[SDR_SCAN_DETAIL_BINS];

static void check_scan(void)
{
    /* Complete measured coverage, including narrow/unaligned final windows. */
    const uint32_t spans[]={1,1000,72000,144000,144001,1000000,20000000};
    for(unsigned k=0;k<sizeof(spans)/sizeof(spans[0]);++k){
        sdr_config_t c={.mode=SDR_SCANNER,.scan_start_hz=88000000,.scan_stop_hz=88000000+spans[k]};
        uint8_t fft[512],peaks[512]={0},seen[512]={0},level=0;uint32_t hz=0;
        memset(fft,100,sizeof(fft));fft[256]=220;memset(detail,0,sizeof(detail));
        for(unsigned n=0;n<sdr_scan_steps(&c);++n){
            uint32_t center=sdr_scan_center(&c,n);assert(center>=c.scan_start_hz&&center<c.scan_stop_hz);
            sdr_scan_accumulate(&c,center,fft,peaks,seen,&hz,&level,detail);
        }
        for(unsigned n=0;n<512;++n){assert(seen[n]);assert(peaks[n]>=100);}
        /* Every detail entry in use is measured as well; none past the count is written. */
        const unsigned fine=sdr_scan_detail_bins(c.scan_start_hz,c.scan_stop_hz);
        assert(fine>=1&&fine<=SDR_SCAN_DETAIL_BINS);
        for(unsigned n=0;n<SDR_SCAN_DETAIL_BINS;++n)assert(n<fine?detail[n]>=100:!detail[n]);
        assert(hz>=c.scan_start_hz&&hz<c.scan_stop_hz);
        sdr_config_t paused=c;paused.enabled=!c.enabled;assert(sdr_scan_same_range(&c,&paused));
        ++paused.scan_stop_hz;assert(!sdr_scan_same_range(&c,&paused));
    }
    /* Without a detail buffer the 512-bin results are unchanged. */
    sdr_config_t c={.mode=SDR_SCANNER,.scan_start_hz=88000000,.scan_stop_hz=89000000};
    uint8_t fft[512],peaks[512]={0},seen[512]={0},level=0;uint32_t hz=0;memset(fft,90,sizeof(fft));
    sdr_scan_accumulate(&c,sdr_scan_center(&c,0),fft,peaks,seen,&hz,&level,NULL);
    assert(seen[0]&&peaks[0]==90);
    puts("PASS scanner: complete coverage, cropped edge bins, narrow/unaligned ranges and pause compatibility");
}

/* Sweep 87.5-108 MHz as the firmware does, with carriers one FFT bin wide. */
static void sweep(uint8_t *peaks, uint8_t *seen, const double *carriers, unsigned count)
{
    sdr_config_t c={.mode=SDR_SCANNER,.scan_start_hz=87500000,.scan_stop_hz=108000000};
    uint8_t level=0;uint32_t hz=0;memset(detail,0,sizeof(detail));
    for(unsigned step=0;step<sdr_scan_steps(&c);++step){
        uint32_t center=sdr_scan_center(&c,step);uint8_t fft[512];
        for(unsigned n=0;n<512;++n){
            const double f=center-SDR_IQ_RATE/2.0+(n+0.5)*SDR_IQ_RATE/SDR_FFT_BINS;
            fft[n]=60;
            for(unsigned k=0;k<count;++k)if(fabs(f-carriers[k])<SDR_IQ_RATE/(2.0*SDR_FFT_BINS))fft[n]=230;
        }
        sdr_scan_accumulate(&c,center,fft,peaks,seen,&hz,&level,detail);
    }
}

static void check_detail_view(void)
{
    const uint32_t start=87500000,stop=108000000;
    const unsigned fine=sdr_scan_detail_bins(start,stop);
    assert(fine==SDR_SCAN_DETAIL_BINS); /* capped: 1.25 kHz per entry over 20.5 MHz */
    assert(sdr_scan_detail_bins(start,start+144000)==256&&sdr_scan_detail_bins(start,start)==1);
    /* Two carriers 50 kHz apart land in adjacent 40 kHz bins of the 512-entry
     * array and merge; the detail view at 32x keeps a gap between them. */
    const double carriers[]={98100000,98150000};
    uint8_t peaks[512]={0},seen[512]={0};
    sweep(peaks,seen,carriers,2);
    uint32_t lo,hi;sdr_scan_window(start,stop,32,98125000,&lo,&hi);
    assert(hi-lo==(stop-start)/32&&lo<98100000&&hi>98150000);
    enum{COLUMNS=556};uint8_t fine_view[COLUMNS],coarse_view[COLUMNS];
    sdr_scan_view(detail,fine,start,stop,lo,hi,fine_view,COLUMNS);
    sdr_scan_view(peaks,512,start,stop,lo,hi,coarse_view,COLUMNS);
    const int a=(int)((carriers[0]-lo)*COLUMNS/(hi-lo)),b=(int)((carriers[1]-lo)*COLUMNS/(hi-lo));
    unsigned coarse_hot=0,fine_hot=0;
    for(int col=0;col<COLUMNS;++col){
        if(abs(col-a)>3&&abs(col-b)>3)assert(fine_view[col]==60);
        coarse_hot+=coarse_view[col]==230;fine_hot+=fine_view[col]==230;
    }
    assert(fine_view[a]==230||fine_view[a+1]==230||fine_view[a-1]==230);
    assert(fine_view[b]==230||fine_view[b+1]==230||fine_view[b-1]==230);
    assert(fine_view[(a+b)/2]==60&&coarse_view[(a+b)/2]==230);
    assert(fine_hot<=8&&coarse_hot>=COLUMNS/10);
    /* Peaks survive at full width: one hot entry of 16384 reaches one of 556 columns. */
    memset(detail,10,sizeof(detail));detail[12345]=250;
    sdr_scan_view(detail,fine,start,stop,start,stop,fine_view,COLUMNS);
    unsigned hot=0;for(int col=0;col<COLUMNS;++col)hot+=fine_view[col]==250;
    assert(hot==1&&fine_view[(int)(12345.0*COLUMNS/fine)]==250);
    /* Past the bin size, bins repeat; outside the range is unmeasured. */
    const uint8_t four[4]={1,2,3,4};uint8_t out[10];
    sdr_scan_view(four,4,0,4000,1000,2000,out,10);
    for(unsigned n=0;n<10;++n)assert(out[n]==2);
    sdr_scan_view(four,4,1000,5000,0,2000,out,10);
    for(unsigned n=0;n<10;++n)assert(out[n]==(n<5?0:1));
    sdr_scan_view(four,4,0,4000,0,0,out,10);assert(out[0]==1&&out[9]==1);
    puts("PASS scan detail: 1.25 kHz peak hold over 87.5-108 MHz, 50 kHz carriers resolved at 32x, peaks kept at full width");
}

static void check_zoom(void)
{
    assert(sdr_scan_max_zoom(87500000,108000000)==128); /* 160 kHz visible */
    assert(sdr_scan_max_zoom(88000000,89000000)==4);
    assert(sdr_scan_max_zoom(88000000,88144000)==1&&sdr_scan_max_zoom(88000000,88000000)==1);
    assert(sdr_scan_max_zoom(500000,1766000000)==SDR_SCAN_MAX_ZOOM); /* 64 entries of 108 kHz */
    for(uint64_t span=1000;span<1800000000u;span*=3){
        const uint32_t stop=(uint32_t)(1000000+span);
        const unsigned zoom=sdr_scan_max_zoom(1000000,stop);
        assert(zoom==1||((stop-1000000)/zoom>=SDR_SCAN_MIN_VIEW_HZ&&
            sdr_scan_detail_bins(1000000,stop)/zoom>=SDR_SCAN_MIN_VIEW_BINS));
        assert(!(zoom&(zoom-1)));
    }
    uint32_t lo,hi;
    sdr_scan_window(88000000,108000000,1,0,&lo,&hi);assert(lo==88000000&&hi==108000000);
    sdr_scan_window(88000000,108000000,4,98000000,&lo,&hi);assert(lo==95500000&&hi==100500000);
    sdr_scan_window(88000000,108000000,4,80000000,&lo,&hi);assert(lo==88000000&&hi==93000000);
    sdr_scan_window(88000000,108000000,4,200000000,&lo,&hi);assert(lo==103000000&&hi==108000000);
    sdr_scan_window(88000000,108000000,4,NAN,&lo,&hi);assert(lo==88000000&&hi==93000000);
    sdr_scan_window(88000000,88000001,4,88000000,&lo,&hi);assert(lo==88000000&&hi==88000001);
    puts("PASS scan zoom: power-of-two limits for 144 kHz to 1766 MHz ranges, window kept inside the sweep");
}

int main(void)
{
    check_scan();
    check_detail_view();
    check_zoom();
    return 0;
}
