#pragma once
#include "lvgl.h"
#include "display.h"
#include "sdr_service.h"
#include "ui_home.h"
#include "ui_theme.h"
void sdr_display_init(lv_display_t *display);
/* Show a radio app, retuning the receiver if another function is running. */
bool sdr_display_open_app(ui_app_t app, char *error, size_t size);
/* False while the receiver is switched off (line audio selected). `status`,
 * if not NULL, is valid until the next screen call (LVGL thread only). */
bool sdr_display_running_app(ui_app_t *app, const sdr_status_t **status);
/* `back` is where Close and a successful Connect return to. */
void sdr_display_open_network(ui_page_t back);
void sdr_display_render(const display_state_t *state);
/* Called only while holding the LVGL display lock. */
const char *sdr_display_modem_hint(void);
