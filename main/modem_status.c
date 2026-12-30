#include "modem_status.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static modem_status_t s_status = {.mode = PSK_MODE_BPSK31, .tone_hz = PSK_DEFAULT_TONE_HZ};

void modem_status_set(const modem_status_t *status)
{
    portENTER_CRITICAL(&s_lock);
    s_status = *status;
    portEXIT_CRITICAL(&s_lock);
}

void modem_status_get(modem_status_t *status)
{
    portENTER_CRITICAL(&s_lock);
    *status = s_status;
    portEXIT_CRITICAL(&s_lock);
}
