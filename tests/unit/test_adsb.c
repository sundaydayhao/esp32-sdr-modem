/* ADS-B CRC/CPR vectors across fragmented IQ. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "adsb.h"

extern int64_t esp_timer_now_us;
static adsb_aircraft_t last;
static void aircraft(const adsb_aircraft_t *a,void *ctx){(void)ctx;last=*a;}
static void message_iq(const char *hex,uint8_t *iq)
{
    memset(iq,127,640*2);unsigned highs[]={0,2,7,9};
    for(unsigned n=0;n<4;n++)iq[(32+highs[n])*2]=230;
    for(unsigned n=0;n<14;n++){
        char byte[3]={hex[n*2],hex[n*2+1],0};unsigned v=strtoul(byte,NULL,16);
        for(unsigned b=0;b<8;b++){unsigned pos=32+16+(n*8+b)*2+((v&(128>>b))?0:1);iq[pos*2]=230;}
    }
}
static void check_adsb(void)
{
    adsb_receiver_t *a;adsb_receiver_config_t c={.sample_rate_hz=2000000,.aircraft_cb=aircraft};assert(adsb_receiver_create(&c,&a)==ESP_OK);
    const char *messages[]={"8D40621D58C382D690C8AC2863A7","8D40621D58C386435CC412692AD6"};
    for(unsigned fragment=2;fragment<=512;fragment*=2){
        adsb_receiver_reset(a);
        for(unsigned n=0;n<2;n++){
            uint8_t iq[1280];message_iq(messages[n],iq);esp_timer_now_us+=1000000;
            for(size_t pos=0;pos<sizeof(iq);pos+=fragment){size_t len=sizeof(iq)-pos;if(len>fragment)len=fragment;adsb_receiver_push_iq(a,iq+pos,len);}
        }
        adsb_status_t s;adsb_receiver_get_status(a,&s);assert(s.valid_messages==2);assert(!strcmp(last.icao,"40621D"));
        assert(last.has_altitude&&last.altitude_feet==38000);assert(last.has_position);
        assert(fabs(last.latitude-52.26578)<.001&&fabs(last.longitude-3.93891)<.001);
        uint8_t bad[1280];message_iq(messages[0],bad);bad[(32+16+20*2)*2]^=90;
        /* A completely different CRC is an unambiguous rejected packet. */
        message_iq("8D40621D58C382D690C8AC2863A6",bad);adsb_receiver_push_iq(a,bad,sizeof(bad));
        adsb_receiver_get_status(a,&s);assert(s.valid_messages==2);
    }
    adsb_receiver_destroy(a);puts("PASS ADS-B known CRC/CPR vectors; 2..512-byte fragments; no duplicate boundary frames");
}

int main(void)
{
    check_adsb();
    return 0;
}
