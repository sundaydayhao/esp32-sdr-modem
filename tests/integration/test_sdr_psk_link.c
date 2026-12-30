/* PSK over RF: TX audio -> IQ -> production demodulator -> PSK receiver. */
#include "sdr_signal.h"
#include "psk_tx.h"
#include "psk_rx.h"

static psk_rx_t rx;
static char decoded[8192];
static size_t decoded_count;

static void modem_pcm(const int16_t *samples, size_t n, void *context)
{
    (void)context;
    char text[256];
    size_t count = psk_rx_process(&rx, samples, n, text, sizeof(text));
    assert(decoded_count + count < sizeof(decoded));
    memcpy(decoded + decoded_count, text, count);
    decoded_count += count;
    decoded[decoded_count] = 0;
}
static const char payload[]="<SDR-BEGIN> Codec2 + PSK125R via USB/LSB IQ. 0123456789 <SDR-END>";
static size_t source_pos;
static int fetch(void *ctx){(void)ctx;if(source_pos<40){source_pos++;return ' ';}size_t n=source_pos++-40;return n<strlen(payload)?payload[n]:' ';}
static void check_modem(sdr_mode_t mode,double level)
{
    psk_tx_t *tx=calloc(1,sizeof(*tx));assert(tx);psk_tx_init(tx,48000);source_pos=0;decoded_count=0;decoded[0]=0;
    psk_rx_config_t c={.mode=PSK_MODE_PSK125R,.sample_rate_hz=48000,.rx_tone_hz=1800,.squelch=20,.afc_enabled=1,.squelch_enabled=0};
    psk_rx_init(&rx,&c);assert(!psk_tx_start_stream(tx,c.mode,1800,fetch,NULL));
    assert(sdr_demod_init(&demod,mode,modem_pcm,NULL));
    for(unsigned b=0;b<48000*30/256;b++){
        int16_t samples[256];uint8_t iq[256*12];size_t count=psk_tx_generate(tx,samples,256);assert(count==256);
        for(unsigned n=0;n<count;n++)for(unsigned k=0;k<6;k++){
            iq[(n*6+k)*2]=u8(samples[n]/40000.0*level);iq[(n*6+k)*2+1]=128;
        }
        sdr_demod_push(&demod,iq,sizeof(iq));if(strstr(decoded,"<SDR-END>"))break;
    }
    if(!strstr(decoded,payload))fprintf(stderr,"SDR decoded: %s\n",decoded);
    assert(strstr(decoded,payload));printf("PASS %s IQ -> 48 kHz PCM -> PSK125R complete %zu-byte payload\n",sdr_mode_name(mode),strlen(payload));free(tx);
}

int main(void)
{
    check_modem(SDR_USB, 1);
    check_modem(SDR_LSB, 1);
    check_modem(SDR_USB, .05);
    check_modem(SDR_LSB, .05);
    return 0;
}
