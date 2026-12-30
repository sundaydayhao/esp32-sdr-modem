/* Controllable clock for code that timestamps with esp_timer. */
#include <stdint.h>
int64_t esp_timer_now_us = 1000000;
int64_t esp_timer_get_time(void) { return esp_timer_now_us; }
