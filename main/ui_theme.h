#pragma once
#include "lvgl.h"

/* Every LCD screen shares these tokens, widgets and navigation. */
#define UI_BG 0x0B111B
#define UI_PANEL 0x131E2C
#define UI_EDGE 0x26364A
#define UI_TEXT 0xECF2FA
#define UI_MUTED 0x90A3BC
#define UI_ACCENT 0x5DE0C0
#define UI_BLUE 0x70B7FF
typedef enum
{
    UI_HOME,
    UI_RECEIVER,
    UI_MODEM,
    UI_NETWORK,
    UI_PAGE_COUNT
} ui_page_t;
/* App screens get a header with a home button and a title. */
void ui_theme_screen(lv_obj_t *screen, ui_page_t page);
void ui_theme_title(ui_page_t page, const char *title);
void ui_theme_open(ui_page_t page);
void ui_theme_control(lv_obj_t *obj);
void ui_theme_card(lv_obj_t *obj);
void ui_theme_button(lv_obj_t *obj, bool primary);
lv_obj_t *ui_theme_frequency_cursor(lv_obj_t *parent, int height);
uint16_t ui_theme_signal_color(uint8_t level);
/* RF waterfall contrast; initialize/reset floor_q8 to -1 on retune. */
uint8_t ui_theme_signal_floor(const uint8_t *bins, size_t count, int *floor_q8);
uint8_t ui_theme_signal_level(uint8_t value, uint8_t floor);
lv_obj_t *ui_theme_label(lv_obj_t *parent, const char *text, int x, int y, int w, const lv_font_t *font,
                         uint32_t color);
