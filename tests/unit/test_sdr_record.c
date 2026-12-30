/* Saved IQ and SD recording metadata integrity. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdr_record.h"

static void check_sd_record(void)
{
    sdr_record_info_t original={.config={.frontend=SDR_TUNER,.frequency_hz=106200000},
        .bytes=17280000,.gaps=2,.crc32=0x12345678},decoded;
    uint8_t header[SDR_SD_HEADER_BYTES];sdr_record_sd_encode(header,&original);
    assert(sdr_record_sd_decode(header,&decoded));
    assert(decoded.bytes==original.bytes&&decoded.gaps==2&&decoded.crc32==original.crc32);
    assert(decoded.config.frequency_hz==106200000&&decoded.config.frontend==SDR_TUNER);
    for(unsigned b=0;b<sizeof(header)*8;++b){header[b/8]^=1U<<(b%8);
        assert(!sdr_record_sd_decode(header,&decoded));header[b/8]^=1U<<(b%8);}
    const uint32_t invalid[]={0,1,17280001,SDR_SD_MAX_BYTES+2};
    for(unsigned n=0;n<sizeof(invalid)/sizeof(invalid[0]);++n){original.bytes=invalid[n];
        sdr_record_sd_encode(header,&original);assert(!sdr_record_sd_decode(header,&decoded));}
    original.bytes=SDR_SD_MAX_BYTES;sdr_record_sd_encode(header,&original);assert(sdr_record_sd_decode(header,&decoded));
    original.config.frequency_hz=1000;sdr_record_sd_encode(header,&original);assert(!sdr_record_sd_decode(header,&decoded));
    assert(sdr_record_sd_name("IQ000001.IQ")&&sdr_record_sd_name("IQ999999.IQ"));
    const char *bad[]={"../IQ000001.IQ","IQ000001.MET","IQ000001.TMP","IQ000001.IQ/","IQ00001.IQ","IQ00000x.IQ","iq000001.iq","",NULL};
    for(unsigned n=0;n<sizeof(bad)/sizeof(bad[0]);++n)assert(!sdr_record_sd_name(bad[n]));
    puts("PASS SD metadata: long files, every-bit corruption, bounds, RF validation, safe filenames");
}
static void check_record(void)
{
    sdr_config_t c={.mode=SDR_RECORD,.frontend=SDR_DIRECT_Q,.frequency_hz=7074000,.converter_hz=125000000,.volume=35},out;
    uint8_t header[32],iq[2048];for(unsigned n=0;n<sizeof(iq);++n)iq[n]=(uint8_t)(n*67);
    sdr_record_encode(header,&c,iq,sizeof(iq),3);uint32_t gaps;
    assert(sdr_record_decode(header,iq,sizeof(iq),&out,&gaps)&&out.frequency_hz==7074000&&gaps==3);
    for(unsigned b=0;b<32*8;++b){header[b/8]^=1U<<(b%8);assert(!sdr_record_decode(header,iq,sizeof(iq),&out,&gaps));header[b/8]^=1U<<(b%8);}
    iq[100]^=1;assert(!sdr_record_decode(header,iq,sizeof(iq),&out,&gaps));iq[100]^=1;
    assert(!sdr_record_decode(header,iq,sizeof(iq)-2,&out,&gaps));
    puts("PASS saved IQ: header + payload CRC, every header bit error, corruption and truncation");
}

int main(void)
{
    check_sd_record();
    check_record();
    return 0;
}
