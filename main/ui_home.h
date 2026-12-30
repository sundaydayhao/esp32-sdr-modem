#pragma once
/* Boot animation and the launcher: one tile per function. The radio apps share
 * the receiver screen (sdr_display.c); the running app follows the receiver
 * configuration, so a change from the phone shows up here too. */
#include "lvgl.h"

typedef enum {
    UI_APP_FM, UI_APP_AIRBAND, UI_APP_NFM, UI_APP_SSB, UI_APP_SPECTRUM, UI_APP_SCAN,
    UI_APP_ADSB, UI_APP_AIS, UI_APP_LBJ, UI_APP_REMOTE, UI_APP_IQ, UI_APP_MODEM, UI_APP_NETWORK, UI_APP_COUNT
} ui_app_t;
#define UI_BOOT_MS 2600

/* English catalog key; translate with ui_tr(). */
const char *ui_app_name(ui_app_t app);
/* Call with the LVGL lock held, after the app screens exist. */
void ui_home_init(lv_display_t *display);
