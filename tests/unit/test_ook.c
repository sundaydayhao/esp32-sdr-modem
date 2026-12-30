/* OOK pulse-width measurement. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_ook.h"

static uint32_t s_ook_widths[SDR_OOK_PULSES],s_ook_count,s_ook_frames;
static void ook_frame(const uint32_t *widths,uint32_t count,void *ctx)
{
    (void)ctx;s_ook_count=count;++s_ook_frames;memcpy(s_ook_widths,widths,count*sizeof(*widths));
}
static void check_ook(void)
{
    /* Three 500 us marks with 500 us spaces at 1 MS/s, then silence. */
    static uint8_t iq[2*20000];
    for(unsigned n=0;n<20000;n++){
        const bool mark=n>=1000&&n<4000&&((n-1000)/500)%2==0;
        iq[2*n]=mark?228:128;iq[2*n+1]=128;
    }
    sdr_ook_t ook;sdr_ook_reset(&ook);
    sdr_ook_push(&ook,iq,sizeof(iq),1000000,ook_frame,NULL);
    /* The leading idle time, three marks and the two spaces between them. */
    assert(s_ook_frames==1&&s_ook_count==6);
    for(unsigned n=1;n<6;n++)assert(s_ook_widths[n]==500);
    char text[64];sdr_ook_format(s_ook_widths,s_ook_count,text,sizeof(text));
    assert(!strncmp(text,"Raw OOK pulse widths (us):\n1000 500 ",36)&&strlen(text)<sizeof(text));
    puts("PASS OOK pulse widths");
}

int main(void)
{
    check_ook();
    return 0;
}
