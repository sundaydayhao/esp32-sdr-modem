/* Receiver configuration and RF range validation. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_types.h"

static void check_config(void)
{
    sdr_config_t c={.enabled=true,.mode=SDR_USB,.frontend=SDR_TUNER,.frequency_hz=7074000,.volume=35};char error[128];uint32_t hz;
    assert(!sdr_config_validate(&c,error,sizeof(error)));c.frontend=SDR_DIRECT_Q;assert(sdr_config_validate(&c,error,sizeof(error)));
    c.frontend=SDR_UPCONVERTER;c.converter_hz=125000000;assert(sdr_config_validate(&c,error,sizeof(error)));
    assert(sdr_hardware_frequency(&c,c.frequency_hz,&hz)&&hz==132074000);
    c.mode=SDR_ADSB;assert(!sdr_config_validate(&c,error,sizeof(error)));c.frontend=SDR_TUNER;c.frequency_hz=1090000000;assert(sdr_config_validate(&c,error,sizeof(error)));
    c.decode=true;assert(!sdr_config_validate(&c,error,sizeof(error)));
    c=(sdr_config_t){.mode=SDR_WFM,.frontend=SDR_TUNER,.frequency_hz=100000000,.gain_tenths_db=496,.ppm=-200};
    assert(sdr_config_validate(&c,error,sizeof(error)));
    c.gain_tenths_db=497;assert(!sdr_config_validate(&c,error,sizeof(error)));c.gain_tenths_db=-1;assert(!sdr_config_validate(&c,error,sizeof(error)));
    c.gain_tenths_db=0;c.ppm=201;assert(!sdr_config_validate(&c,error,sizeof(error)));
    assert(sdr_ppm_corrected(100000000,0)==100000000&&sdr_ppm_corrected(100000000,50)==99995000);
    assert(sdr_ppm_corrected(1090000000,-50)==1090054502);
    puts("PASS RF input/range and ADS-B/decode validation");
}

int main(void)
{
    check_config();
    return 0;
}
