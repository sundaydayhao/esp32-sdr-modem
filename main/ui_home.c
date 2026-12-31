#include "ui_home.h"
#include "net_uplink.h"
#include "sdr_display.h"
#include "sdr_service.h"
#include "ui_i18n.h"
#include "ui_theme.h"
#include <limits.h>
#include <stdint.h>

typedef struct {
    const char *name, *detail, *icon;
    uint32_t color;
} app_info_t;
static const app_info_t apps[UI_APP_COUNT] = {
    {"FM radio", "88-108 MHz", "FM", 0xE4574C},
    {"Airband", "AM / SAM 118-137 MHz", "AM", 0x3D8BF2},
    {"Two-way radio", "Narrow FM", "NFM", 0x2FA66A},
    {"Shortwave SSB", "USB / LSB / CW / DSB", "SSB", 0xC9822B},
    {"Spectrum", "Live waterfall", LV_SYMBOL_BARS, 0x8A63D2},
    {"Band scan", "Find signals", LV_SYMBOL_LOOP, 0x1E9BA8},
    {"ADS-B aircraft", "1090 MHz map", LV_SYMBOL_GPS, 0x3767C9},
    {"AIS ships", "162 MHz", "AIS", 0x1F7A8C},
    {"LBJ trains", "821.2375 MHz", "LBJ", 0xA8553A},
    {"Remote signals", "Sub-GHz pulses", "OOK", 0xB54C82},
    {"IQ record", "SD capture / replay", LV_SYMBOL_SD_CARD, 0x6E7F96},
    {"PSK Modem", "Text / image / voice", LV_SYMBOL_KEYBOARD, 0x0F9D8A},
    {"Network", "Wi-Fi and phone", LV_SYMBOL_WIFI, 0x4A5FD0},
};
static lv_obj_t *home, *tiles[UI_APP_COUNT], *net_label, *radio_label, *notice;
static uint32_t notice_tick;
static int width, height;

static int x(int n) { return n * width / 1024; }
static int y(int n) { return n * height / 600; }

const char *ui_app_name(ui_app_t app) { return (unsigned)app < UI_APP_COUNT ? apps[app].name : ""; }

static void refresh(lv_timer_t *timer)
{
    (void)timer;
    if (lv_screen_active() != home)
        return;
    net_uplink_status_t net;
    net_uplink_get_status(&net);
    if (net.connected)
        ui_label_set_text_fmt(net_label, LV_SYMBOL_WIFI "  %s / %s", net.ssid, net.ip);
    else
        ui_label_set_text(net_label, ui_tr("Wi-Fi not connected"));
    ui_app_t running = UI_APP_COUNT;
    const sdr_status_t *radio;
    if (sdr_display_running_app(&running, &radio))
        ui_label_set_text_fmt(radio_label, "%s  %.3f MHz", ui_tr(apps[running].name),
                              radio->config.frequency_hz / 1e6);
    else {
        running = UI_APP_COUNT; /* RF is off: highlight nothing. */
        ui_label_set_text(radio_label, ui_tr(radio->usb_status));
    }
    /* A style write invalidates the tile even when the colour is unchanged,
     * which redrew the whole grid four times a second. */
    static unsigned highlighted = UINT_MAX;
    if (highlighted != (unsigned)running) {
        for (unsigned n = 0; n < UI_APP_COUNT; ++n)
            if (n == highlighted || n == (unsigned)running)
                lv_obj_set_style_border_color(tiles[n], lv_color_hex(n == (unsigned)running ? UI_ACCENT : UI_EDGE), 0);
        highlighted = (unsigned)running;
    }
    if (notice_tick && lv_tick_elaps(notice_tick) > 4000) {
        notice_tick = 0;
        lv_label_set_text(notice, "");
    }
}

static void open_app(lv_event_t *e)
{
    const ui_app_t app = (ui_app_t)(uintptr_t)lv_event_get_user_data(e);
    notice_tick = 0;
    lv_label_set_text(notice, "");
    if (app == UI_APP_MODEM) {
        ui_theme_open(UI_MODEM);
    } else if (app == UI_APP_NETWORK) {
        sdr_display_open_network(UI_HOME);
    } else {
        char error[128] = "";
        if (!sdr_display_open_app(app, error, sizeof(error))) {
            ui_label_set_text(notice, error);
            notice_tick = lv_tick_get() | 1;
        }
    }
}

static lv_obj_t *centered(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color, int top)
{
    lv_obj_t *o = ui_theme_label(parent, text, 0, 0, 0, font, color);
    lv_obj_set_width(o, LV_SIZE_CONTENT);
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, top);
    return o;
}

static void create_home(void)
{
    home = lv_obj_create(NULL);
    ui_theme_screen(home, UI_HOME);
    net_label = ui_theme_label(home, "", x(24), y(16), x(480), &ui_font_18, UI_MUTED);
    radio_label = ui_theme_label(home, "", x(520), y(16), x(480), &ui_font_18, UI_ACCENT);
    lv_obj_set_style_text_align(radio_label, LV_TEXT_ALIGN_RIGHT, 0);
    for (unsigned n = 0; n < UI_APP_COUNT; ++n) {
        lv_obj_t *tile = tiles[n] = lv_button_create(home);
        lv_obj_set_pos(tile, x(22 + (int)(n % 5) * 198), y(52 + (int)(n / 5) * 172));
        lv_obj_set_size(tile, x(188), y(158));
        ui_theme_button(tile, false);
        lv_obj_set_style_radius(tile, 18, 0);
        lv_obj_set_style_bg_color(tile, lv_color_hex(UI_PANEL), 0);
        lv_obj_add_event_cb(tile, open_app, LV_EVENT_CLICKED, (void *)(uintptr_t)n);
        lv_obj_t *badge = lv_obj_create(tile);
        lv_obj_remove_style_all(badge);
        lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(badge, y(76), y(76));
        lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, y(14));
        lv_obj_set_style_radius(badge, 20, 0);
        lv_obj_set_style_bg_color(badge, lv_color_hex(apps[n].color), 0);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_t *icon = ui_theme_label(badge, apps[n].icon, 0, 0, 0, &ui_font_26, 0xFFFFFF);
        lv_obj_set_width(icon, LV_SIZE_CONTENT);
        lv_obj_center(icon);
        centered(tile, apps[n].name, &ui_font_18, UI_TEXT, y(100));
        centered(tile, apps[n].detail, &ui_font_14, UI_MUTED, y(128));
    }
    notice = ui_theme_label(home, "", x(20), y(574), x(984), &ui_font_14, 0xF6B36B);
    lv_obj_set_style_text_align(notice, LV_TEXT_ALIGN_CENTER, 0);
    lv_timer_create(refresh, 250, NULL);
}

/* Boot animation: expanding radio waves over a moving spectrum. */
static void ring_step(void *obj, int32_t v)
{
    const int size = y(40) + y(240) * v / 1000;
    lv_obj_set_size(obj, size, size);
    lv_obj_set_style_border_opa(obj, (lv_opa_t)(255 - 255 * v / 1000), 0);
}
static void bar_step(void *obj, int32_t v)
{
    lv_obj_set_height(obj, v);
}
static void progress_step(void *obj, int32_t v)
{
    lv_bar_set_value(obj, v, LV_ANIM_OFF);
}
static void animate(void *obj, lv_anim_exec_xcb_t step, int from, int to, uint32_t ms, uint32_t delay,
                    uint32_t back_ms, uint32_t repeat)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, step);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_reverse_duration(&a, back_ms);
    lv_anim_set_repeat_count(&a, repeat);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}
static lv_obj_t *shape(lv_obj_t *parent, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}
static void finish_boot(lv_timer_t *timer)
{
    (void)timer;
    /* auto_del removes the splash, and LVGL drops its animations with it. */
    lv_screen_load_anim(home, LV_SCREEN_LOAD_ANIM_FADE_IN, 300, 0, true);
}
static void create_splash(void)
{
    lv_obj_t *splash = lv_obj_create(NULL);
    lv_obj_remove_flag(splash, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(splash, lv_color_hex(UI_BG), 0);
    for (unsigned n = 0; n < 3; ++n) {
        lv_obj_t *ring = shape(splash, UI_BG);
        lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
        lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(ring, 3, 0);
        lv_obj_set_style_border_color(ring, lv_color_hex(UI_ACCENT), 0);
        lv_obj_align(ring, LV_ALIGN_CENTER, 0, -y(80));
        ring_step(ring, 1000);
        animate(ring, ring_step, 0, 1000, 1500, n * 450, 0, LV_ANIM_REPEAT_INFINITE);
    }
    lv_obj_t *dot = shape(splash, UI_ACCENT);
    lv_obj_set_size(dot, y(28), y(28));
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(dot, LV_ALIGN_CENTER, 0, -y(80));
    for (unsigned n = 0; n < 32; ++n) {
        lv_obj_t *bar = shape(splash, n % 3 ? UI_BLUE : UI_ACCENT);
        lv_obj_set_size(bar, x(10), y(6));
        lv_obj_set_style_radius(bar, 3, 0);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, x(272 + (int)n * 15), -y(130));
        animate(bar, bar_step, y(6), y(20 + (int)((n * 37) % 71)), 260 + (n * 53) % 240, (n * 29) % 200,
                260, LV_ANIM_REPEAT_INFINITE);
    }
    lv_obj_t *progress = lv_bar_create(splash);
    lv_obj_set_size(progress, x(480), y(6));
    lv_obj_align(progress, LV_ALIGN_BOTTOM_MID, 0, -y(86));
    lv_obj_set_style_bg_color(progress, lv_color_hex(UI_EDGE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(progress, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    animate(progress, progress_step, 0, 100, UI_BOOT_MS, 0, 0, 1);
    lv_obj_t *text = ui_theme_label(splash, "Starting...", 0, 0, 0, &ui_font_18, UI_MUTED);
    lv_obj_set_width(text, LV_SIZE_CONTENT);
    lv_obj_align(text, LV_ALIGN_BOTTOM_MID, 0, -y(46));
    lv_screen_load(splash);
    lv_timer_set_repeat_count(lv_timer_create(finish_boot, UI_BOOT_MS, NULL), 1);
}

void ui_home_init(lv_display_t *display)
{
    width = lv_display_get_horizontal_resolution(display);
    height = lv_display_get_vertical_resolution(display);
    create_home();
    create_splash();
}
