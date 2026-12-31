#include "sdr_display.h"
#include "ble_provision.h"
#include "device_auth.h"
#include "esp_heap_caps.h"
#include "map_tiles.h"
#include "net_uplink.h"
#include "sdr_map.h"
#include "sdr_presets.h"
#include "sdr_scan.h"
#include "sdr_service.h"
#include "ui_theme.h"
#include "ui_i18n.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static lv_obj_t *screen, *net_screen, *variant, *mode, *frontend, *freq, *converter, *scan_from, *scan_to;
static lv_obj_t *decode, *monitor, *volume, *status, *metrics, *text, *axis, *error_label;
static lv_obj_t *canvas, *keyboard, *record_button, *record_label, *details_box, *wave_chart, *rf_empty,
    *advanced_error;
static lv_obj_t *advanced, *band, *band_caption, *mode_caption, *plot_title, *details_title;
static lv_obj_t *signal_key;
static lv_obj_t *rf_cursor;
static bool rf_dragging, rf_panning;
static uint32_t rf_drag_epoch, rf_drag_hz;
static double rf_drag_left, rf_drag_span, rf_press_center;
static int rf_press_x;
/* Edges and centre; the wide plot adds quarter marks at indices 3 and 4. */
static lv_obj_t *axis_values[5], *axis_ticks[5], *axis_line;
static double axis_left = NAN, axis_right = NAN;
static lv_obj_t *freq_box, *scan_controls, *apply_button, *settings_button, *refresh_button;
static lv_obj_t *work_progress, *scan_peak_button, *plot_card, *side_card;
/* Pages with no received content give the right column to the plot. */
static bool plot_wide, plot_redraw, record_primary;
/* Scan zoom is a power of two about scan_center; the detail row is in PSRAM. */
static lv_obj_t *zoom_box, *zoom_in, *zoom_out, *zoom_label;
static unsigned scan_zoom = 1;
static double scan_center;
static uint8_t *scan_row;
static lv_obj_t *sub_band_info, *fm_bandwidth, *bandwidth_box;
/* Station search on the voice pages: previous station, Seek/Stop, next. */
static lv_obj_t *seek_box, *seek_prev, *seek_button, *seek_label, *seek_next, *seek_info;
static lv_obj_t *replay_controls,*sd_files,*sd_mode;
static bool replay_page;
static uint32_t sd_catalog=UINT32_MAX;
static const sdr_mode_t replay_modes[]={SDR_WATERFALL,SDR_WFM,SDR_NFM,SDR_AM,SDR_USB,SDR_LSB,SDR_OOK,SDR_CW,SDR_DSB,SDR_SAM};
/* Demodulator choices offered inside the shortwave and AM apps. */
static const sdr_mode_t ssb_modes[]={SDR_USB,SDR_LSB,SDR_CW,SDR_DSB,SDR_DRM};
static const sdr_mode_t am_modes[]={SDR_AM,SDR_SAM};
static unsigned variant_index(const sdr_mode_t *modes,unsigned count,unsigned m)
{
    for(unsigned n=0;n<count;++n)if(modes[n]==m)return n;
    return 0;
}
static int signal_floor_q8 = -1;
static lv_obj_t *map_canvas, *map_hint, *map_caption, *aircraft_list, *map_empty, *list_empty;
static lv_obj_t *map_buttons[3], *aircraft_rows[ADSB_MAX_AIRCRAFT], *aircraft_names[ADSB_MAX_AIRCRAFT];
static lv_obj_t *aircraft_details[ADSB_MAX_AIRCRAFT], *aircraft_pins[ADSB_MAX_AIRCRAFT];
static lv_obj_t *map_scale, *network_button;
static ui_page_t network_back = UI_HOME;
/* Each app returns to the frequency it was last used on. */
static uint32_t app_frequency[UI_APP_COUNT] = {
    [UI_APP_FM] = 106200000, [UI_APP_AIRBAND] = 121500000, [UI_APP_NFM] = 439500000,
    [UI_APP_SSB] = 28400000, [UI_APP_AIS] = SDR_AIS_FREQUENCY_HZ, [UI_APP_LBJ] = SDR_LBJ_FREQUENCY_HZ, [UI_APP_SPECTRUM] = 100000000, [UI_APP_SCAN] = 100000000,
    [UI_APP_ADSB] = 1090000000, [UI_APP_REMOTE] = 433920000, [UI_APP_IQ] = 433920000};
static lv_obj_t *network_panel, *network_ssid, *network_password, *network_state, *network_keys;
static lv_obj_t *network_info, *passkey_box;
static lv_chart_series_t *wave_series;
static uint16_t *pixels, *map_pixels;
static adsb_aircraft_t *aircraft_snapshot;
static size_t aircraft_count;
static char selected_icao[7];
static sdr_map_view_t map_view = {22.60, 114.05, 11};
static bool map_auto = true, map_dirty = true, dirty, filling;
static int width, height, cw, ch, mw, app; /* mw: the ADS-B map keeps the narrow width. */
static uint32_t sequence, generation, map_tick;
static sdr_status_t snapshot;
static unsigned preset_index;
static int x(int n)
{
    return n * width / 1024;
}
static int y(int n)
{
    return n * height / 600;
}
static void layout(void);
static void band_changed(lv_event_t *e);
static ui_app_t mode_app(unsigned m)
{
    switch (m) {
    case SDR_USB: case SDR_LSB: case SDR_CW: case SDR_DSB: case SDR_DRM: return UI_APP_SSB;
    case SDR_AIS: return UI_APP_AIS;
    case SDR_LBJ: return UI_APP_LBJ;
    case SDR_AM: case SDR_SAM: return UI_APP_AIRBAND;
    case SDR_WFM: return UI_APP_FM;
    case SDR_NFM: return UI_APP_NFM;
    case SDR_ADSB: return UI_APP_ADSB;
    case SDR_SCANNER: return UI_APP_SCAN;
    case SDR_OOK: return UI_APP_REMOTE;
    case SDR_WATERFALL: return UI_APP_SPECTRUM;
    default: return UI_APP_IQ;
    }
}
static uint32_t view_epoch(const sdr_status_t *s) { return s->view_generation?s->view_generation:s->generation; }
static lv_obj_t *label(lv_obj_t *p, const char *v, int l, int t, int w)
{
    return ui_theme_label(p, v, x(l), y(t), x(w), &ui_font_18, UI_TEXT);
}
static lv_obj_t *small(lv_obj_t *p, const char *v, int l, int t, int w)
{
    return ui_theme_label(p, v, x(l), y(t), x(w), &ui_font_14, UI_MUTED);
}
static void place_frequency_axis(void)
{
    const int at[] = {0, cw / 2, cw - 1, cw / 4, cw * 3 / 4};
    lv_obj_set_width(axis, cw);
    lv_obj_set_width(axis_line, cw);
    for (unsigned n = 0; n < 5; ++n) {
        lv_obj_set_x(axis_ticks[n], at[n]);
        if (n < 3) continue;
        lv_obj_align(axis_values[n], LV_ALIGN_TOP_MID, at[n] - cw / 2, y(14));
        lv_obj_set_flag(axis_values[n], LV_OBJ_FLAG_HIDDEN, !plot_wide);
        lv_obj_set_flag(axis_ticks[n], LV_OBJ_FLAG_HIDDEN, !plot_wide);
    }
}
static void create_frequency_axis(void)
{
    axis = lv_obj_create(screen);
    lv_obj_remove_style_all(axis);
    lv_obj_remove_flag(axis, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(axis, cw, y(52));
    lv_obj_align_to(axis, canvas, LV_ALIGN_OUT_BOTTOM_LEFT, 0, y(2));
    axis_line = lv_obj_create(axis);
    lv_obj_remove_style_all(axis_line);
    lv_obj_set_size(axis_line, cw, 1);
    lv_obj_set_style_bg_color(axis_line, lv_color_hex(UI_EDGE), 0);
    lv_obj_set_style_bg_opa(axis_line, LV_OPA_COVER, 0);
    const lv_align_t anchors[] = {LV_ALIGN_TOP_LEFT, LV_ALIGN_TOP_MID, LV_ALIGN_TOP_RIGHT};
    for (unsigned n = 0; n < 5; ++n) {
        axis_ticks[n] = lv_obj_create(axis);
        lv_obj_remove_style_all(axis_ticks[n]);
        lv_obj_set_size(axis_ticks[n], 1, y(8));
        lv_obj_set_style_bg_color(axis_ticks[n], lv_color_hex(UI_MUTED), 0);
        lv_obj_set_style_bg_opa(axis_ticks[n], LV_OPA_COVER, 0);
        axis_values[n] = small(axis, "--", 0, 0, 140);
        lv_obj_set_width(axis_values[n], LV_SIZE_CONTENT);
        if (n < 3) lv_obj_align(axis_values[n], anchors[n], 0, y(14));
    }
    lv_obj_t *unit = small(axis, "MHz", 0, 0, 60);
    lv_obj_set_width(unit, LV_SIZE_CONTENT);
    lv_obj_align(unit, LV_ALIGN_TOP_MID, 0, y(35));
    place_frequency_axis();
}
/* Resize the waterfall in place: the PSRAM buffer was sized for the wide plot,
 * and a narrower plot uses its first cw * ch pixels. */
static void plot_resize(bool wide)
{
    const int w = x(wide ? 712 : 452);
    if (w == cw) return;
    cw = w;
    plot_wide = wide;
    lv_obj_set_width(plot_card, x(wide ? 744 : 484));
    lv_obj_set_flag(side_card, LV_OBJ_FLAG_HIDDEN, wide);
    lv_obj_set_x(signal_key, x(wide ? 752 : 492));
    if (pixels) {
        memset(pixels, 0, (size_t)cw * ch * 2);
        lv_canvas_set_buffer(canvas, pixels, cw, ch, LV_COLOR_FORMAT_RGB565);
    }
    lv_obj_set_width(rf_empty, cw - x(40));
    place_frequency_axis();
    rf_dragging = false;
    plot_redraw = true;
}
static void scan_window(uint32_t *lo, uint32_t *hi)
{
    sdr_scan_window(snapshot.config.scan_start_hz, snapshot.config.scan_stop_hz, scan_zoom, scan_center, lo, hi);
}
/* Called only when the zoom or the scan range changes, not per frame. */
static void zoom_refresh(void)
{
    const unsigned max = sdr_scan_max_zoom(snapshot.config.scan_start_hz, snapshot.config.scan_stop_hz);
    if (scan_zoom > max) scan_zoom = max;
    ui_label_set_text_fmt(zoom_label, "%u×", scan_zoom);
    lv_obj_set_state(zoom_out, LV_STATE_DISABLED, scan_zoom <= 1);
    lv_obj_set_state(zoom_in, LV_STATE_DISABLED, scan_zoom >= max);
    plot_redraw = true;
}
static void zoom_reset(void)
{
    scan_zoom = 1;
    scan_center = (snapshot.config.scan_start_hz + (double)snapshot.config.scan_stop_hz) / 2;
    zoom_refresh();
}
static void zoom_action(lv_event_t *e)
{
    const unsigned max = sdr_scan_max_zoom(snapshot.config.scan_start_hz, snapshot.config.scan_stop_hz);
    const unsigned z = lv_event_get_user_data(e) ? scan_zoom * 2 : scan_zoom / 2;
    if (z < 1 || z > max) return;
    uint32_t lo, hi;
    scan_window(&lo, &hi); /* Zoom about the middle of what is on screen. */
    scan_center = (lo + (double)hi) / 2;
    scan_zoom = z;
    rf_dragging = false;
    zoom_refresh();
}
static lv_obj_t *card(int l, int t, int w, int h)
{
    lv_obj_t *o = lv_obj_create(screen);
    lv_obj_set_pos(o, x(l), y(t));
    lv_obj_set_size(o, x(w), y(h));
    ui_theme_card(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static void show_error(const char *message)
{
    ui_label_set_text(error_label, message);
    lv_obj_set_flag(error_label, LV_OBJ_FLAG_HIDDEN, !message[0]);
    lv_obj_set_flag(status, LV_OBJ_FLAG_HIDDEN, message[0] != 0);
}
static void changed(lv_event_t *e)
{
    (void)e;
    if (filling)
        return;
    dirty = true;
    if (error_label)
        show_error("");
}
static void keyboard_close(void)
{
    if (!keyboard) return;
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(keyboard, NULL);
}
static void edit(lv_event_t *e)
{
    lv_obj_t *field = lv_event_get_target(e);
    lv_obj_update_layout(screen);
    lv_area_t bounds;
    lv_obj_get_coords(field, &bounds);
    const int kw = x(320), kh = y(248), gap = x(12), margin = x(20);
    int left = bounds.x2 + 1 + gap;
    if (left + kw > width - margin) left = bounds.x1 - gap - kw;
    if (left < margin) left = margin;
    int top = bounds.y1 - y(12);
    if (top + kh > height - y(20)) top = height - y(20) - kh;
    if (top < y(84)) top = y(84);
    lv_obj_set_pos(keyboard, left, top);
    lv_keyboard_set_textarea(keyboard, field);
    lv_obj_remove_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(keyboard);
}
static void keyboard_done(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL || code == LV_EVENT_SCREEN_UNLOADED) {
        keyboard_close();
        return;
    }
    if (code != LV_EVENT_VALUE_CHANGED) return;
    uint32_t key = lv_keyboard_get_selected_button(keyboard);
    if (key == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char *caption = lv_keyboard_get_button_text(keyboard, key);
    if (!caption) return;
    if (!strcmp(caption, ui_tr("Done"))) keyboard_close();
    else if (!strcmp(caption, ui_tr("Clear"))) {
        lv_obj_t *field = lv_keyboard_get_textarea(keyboard);
        if (field) lv_textarea_set_text(field, "");
    }
    else lv_keyboard_def_event_cb(e);
}
static void create_frequency_keyboard(void)
{
    /* Keep the map alive: LVGL stores its pointer. USER_1 leaves other
     * keyboards' standard numeric maps intact. */
    static const char *keys[] = {"1", "2", "3", LV_SYMBOL_BACKSPACE, "\n",
        "4", "5", "6", NULL, "\n", "7", "8", "9", LV_SYMBOL_KEYBOARD, "\n",
        ".", "0", NULL, ""};
    const lv_buttonmatrix_ctrl_t tap = LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG;
    static lv_buttonmatrix_ctrl_t controls[15];
    for (unsigned n = 0; n < 15; ++n) controls[n] = tap | 1;
    controls[3] = LV_BUTTONMATRIX_CTRL_CLICK_TRIG | 1; /* Hold to erase. */
    controls[14] = tap | 2 | LV_BUTTONMATRIX_CTRL_CHECKED;
    keys[8] = ui_tr("Clear");
    keys[17] = ui_tr("Done");
    keyboard = lv_keyboard_create(screen);
    lv_keyboard_set_map(keyboard, LV_KEYBOARD_MODE_USER_1, keys, controls);
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_USER_1);
    lv_obj_remove_event_cb(keyboard, lv_keyboard_def_event_cb);
    lv_obj_add_event_cb(keyboard, keyboard_done, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(screen, keyboard_done, LV_EVENT_SCREEN_UNLOADED, NULL);
    lv_obj_remove_style_all(keyboard);
    ui_theme_card(keyboard);
    lv_obj_set_style_align(keyboard, LV_ALIGN_TOP_LEFT, 0);
    lv_obj_set_size(keyboard, x(320), y(248));
    lv_obj_set_style_pad_all(keyboard, x(12), 0);
    lv_obj_set_style_pad_row(keyboard, y(8), 0);
    lv_obj_set_style_pad_column(keyboard, x(8), 0);
    lv_obj_set_style_shadow_width(keyboard, 24, 0);
    lv_obj_set_style_shadow_opa(keyboard, LV_OPA_40, 0);
    lv_obj_set_style_shadow_color(keyboard, lv_color_hex(0x000000), 0);
    lv_obj_set_style_radius(keyboard, 8, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(keyboard, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(0x203044), LV_PART_ITEMS);
    lv_obj_set_style_text_color(keyboard, lv_color_hex(UI_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_text_font(keyboard, &ui_font_26, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(0x314B68), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(UI_ACCENT), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(keyboard, lv_color_hex(UI_BG), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(0xA0F2DF), LV_PART_ITEMS | LV_STATE_CHECKED | LV_STATE_PRESSED);
    keyboard_close();
}
static lv_obj_t *input(lv_obj_t *p, const char *caption, int l, int t, int w)
{
    small(p, caption, l, t, w);
    lv_obj_t *o = lv_textarea_create(p);
    lv_obj_set_pos(o, x(l), y(t + 23));
    lv_obj_set_size(o, x(w), y(46));
    ui_theme_control(o);
    lv_textarea_set_one_line(o, true);
    lv_textarea_set_max_length(o, 16);
    lv_textarea_set_accepted_chars(o, "0123456789.");
    lv_obj_add_event_cb(o, edit, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(o, edit, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(o, changed, LV_EVENT_VALUE_CHANGED, NULL);
    return o;
}
static lv_obj_t *button(lv_obj_t *p, const char *caption, int l, int t, int w, bool primary, lv_event_cb_t cb,
                        void *data)
{
    lv_obj_t *o = lv_button_create(p);
    lv_obj_set_pos(o, x(l), y(t));
    lv_obj_set_size(o, x(w), y(44));
    ui_theme_button(o, primary);
    lv_obj_t *v = lv_label_create(o);
    ui_label_set_text(v, caption);
    lv_obj_center(v);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, data);
    return o;
}
static lv_obj_t *dropdown(lv_obj_t *p, const char *options, int l, int t, int w, lv_event_cb_t cb)
{
    lv_obj_t *o = lv_dropdown_create(p);
    ui_dropdown_set_options(o, options);
    lv_obj_set_pos(o, x(l), y(t));
    lv_obj_set_size(o, x(w), y(44));
    ui_theme_control(o);
    lv_obj_add_event_cb(o, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return o;
}
static bool mhz(lv_obj_t *o, uint32_t *hz)
{
    const char *s = lv_textarea_get_text(o);
    char *end;
    double v = strtod(s, &end);
    if (!s[0] || *end || !isfinite(v) || v < 0 || v > 2000)
        return false;
    *hz = (uint32_t)llround(v * 1e6);
    return true;
}
static void fill(const sdr_config_t *c)
{
    filling = true;
    if(c==&snapshot.config)replay_page=snapshot.replay_source;
    lv_dropdown_set_selected(mode, replay_page?SDR_MODE_COUNT:c->mode);
    lv_dropdown_set_selected(frontend, c->frontend);
    char number[24];
    lv_obj_t *entries[] = {freq, converter, scan_from, scan_to};
    uint32_t values[] = {c->frequency_hz, c->converter_hz, c->scan_start_hz, c->scan_stop_hz};
    for (unsigned n = 0; n < 4; n++)
    {
        snprintf(number, sizeof(number), "%.6f", values[n] / 1e6);
        lv_textarea_set_text(entries[n], number);
    }
    lv_obj_set_state(decode, LV_STATE_CHECKED, c->decode);
    lv_obj_set_state(monitor, LV_STATE_CHECKED, c->monitor);
    lv_slider_set_value(volume, c->volume, LV_ANIM_OFF);
    for (unsigned n = 0; n < sdr_cn_preset_count; n++)
        if (c->frequency_hz >= sdr_cn_presets[n].start_hz && c->frequency_hz <= sdr_cn_presets[n].stop_hz)
        {
            preset_index = n;
            lv_dropdown_set_selected(band, n);
            break;
        }
    if (c->mode == SDR_ADSB)
        app = 1;
    else if (c->mode == SDR_OOK)
        app = 2;
    else if (c->mode == SDR_RECORD || c->mode == SDR_SCANNER)
        app = 3;
    else
        app = 0;
    if(replay_page)app=3;
    filling = false;
    dirty = false;
    layout();
}
static void apply(lv_event_t *e)
{
    (void)e;
    sdr_service_get_status(&snapshot);
    if(replay_page){char error[128];show_error("");if(!sdr_storage_refresh(error,sizeof(error)))show_error(error);return;}
    sdr_config_t c = snapshot.config;
    c.mode = lv_dropdown_get_selected(mode);
    c.frontend = lv_dropdown_get_selected(frontend);
    c.enabled = true; /* Applying a tuning always means: receive. */
    c.decode = lv_obj_has_state(decode, LV_STATE_CHECKED);
    c.monitor = lv_obj_has_state(monitor, LV_STATE_CHECKED);
    if(app==3){c.decode=false;c.monitor=false;}
    if(app==2){c.decode=false;c.monitor=false;}
    c.volume = lv_slider_get_value(volume);
    char error[128];snprintf(error,sizeof(error),"%s",ui_tr("Enter a valid frequency in MHz"));
    if (!mhz(freq, &c.frequency_hz) || !mhz(converter, &c.converter_hz) || !mhz(scan_from, &c.scan_start_hz) ||
        !mhz(scan_to, &c.scan_stop_hz) || !sdr_service_configure(&c, error, sizeof(error)))
    {
        show_error(error);
        ui_label_set_text(advanced_error, error);
        return;
    }
    dirty = false;
    show_error("");
    ui_label_set_text(advanced_error, "");
    keyboard_close();
    lv_obj_add_flag(advanced, LV_OBJ_FLAG_HIDDEN);
    map_dirty = true;
}
static void mode_changed(lv_event_t *e)
{
    (void)e;
    if(filling)return;
    sdr_service_get_status(&snapshot);
    if(snapshot.recording||snapshot.record_saving||snapshot.replaying){
        fill(&snapshot.config);
        show_error(ui_tr("Stop recording or replay before changing mode."));
        return;
    }
    unsigned m = lv_dropdown_get_selected(mode);
    if(m==SDR_MODE_COUNT){replay_page=true;app=3;dirty=false;show_error("");layout();return;}
    replay_page=false;
    changed(NULL);
    lv_obj_set_state(decode, LV_STATE_CHECKED, m == SDR_USB || m == SDR_LSB);
    /* IQ/scan and SD spectrum replay turn monitoring off. Entering an
     * audio receiver must restore its output; Apply still honors an
     * explicit mute chosen afterwards in receiver settings. */
    lv_obj_set_state(monitor,LV_STATE_CHECKED,sdr_mode_has_audio(m));
    if (m == SDR_ADSB)
    {
        app = 1;
        lv_textarea_set_text(freq, "1090.000000");
        lv_dropdown_set_selected(frontend, SDR_TUNER);
    }
    else if (m == SDR_OOK)
    {
        app = 2;
        /* Enter the pulse receiver using a pulse preset. A prior spectrum
         * preset must not redirect this explicit mode selection. */
        if (sdr_cn_presets[preset_index].mode != SDR_OOK)
            lv_dropdown_set_selected(band, 0);
        band_changed(NULL);
        return;
    }
    else if (m == SDR_RECORD || m == SDR_SCANNER)
        app = 3;
    else
        app = 0;
    if (m == SDR_AIS || m == SDR_LBJ){
        lv_textarea_set_text(freq, m == SDR_AIS ? "162.000000" : "821.237500");
        lv_dropdown_set_selected(frontend, SDR_TUNER);
    }
    if (m == SDR_WFM){
        uint32_t hz=0;
        if(!mhz(freq,&hz)||hz<88000000||hz>108000000)lv_textarea_set_text(freq,"106.200000");
        lv_dropdown_set_selected(frontend,SDR_TUNER);
    }
    layout();
    apply(NULL);
    if(dirty){char reason[160];snprintf(reason,sizeof(reason),"%s",lv_label_get_text(error_label));
        fill(&snapshot.config);show_error(reason);}
}
static void band_changed(lv_event_t *e)
{
    (void)e;
    replay_page=false;
    preset_index = lv_dropdown_get_selected(band);
    sdr_config_t c = snapshot.config;
    if (!sdr_preset_apply(preset_index, &c))
        return;
    fill(&c);
    changed(NULL);
    layout();
    apply(NULL);
}
static void show_advanced(lv_event_t *e)
{
    (void)e;
    keyboard_close();
    lv_obj_remove_flag(advanced, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(advanced);
}
static void close_advanced(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(advanced, LV_OBJ_FLAG_HIDDEN);
    keyboard_close();
}
static void record(lv_event_t *e)
{
    (void)e;
    show_error("");
    sdr_service_get_status(&snapshot);
    char error[128];
    if(replay_page){
        if(snapshot.replaying)sdr_service_replay_stop();
        else {unsigned file=lv_dropdown_get_selected(sd_files),m=lv_dropdown_get_selected(sd_mode);
            if(file>=snapshot.sd.file_count||m>=sizeof(replay_modes)/sizeof(replay_modes[0]))return;
            if(!sdr_service_replay_start(snapshot.sd.files[file].name,replay_modes[m],error,sizeof(error)))
                show_error(error);
            else dirty=false;
        }
        return;
    }
    if(snapshot.config.mode==SDR_SCANNER){
        /* One button: an edited range starts a new sweep, otherwise pause/resume. */
        if(dirty){apply(NULL);return;}
        sdr_config_t c=snapshot.config;c.enabled=!c.enabled;
        if(!sdr_service_configure(&c,error,sizeof(error)))show_error(error);
        return;
    }
    if (snapshot.recording)
        sdr_service_record_stop();
    else if (!sdr_service_record_start(error, sizeof(error)))
        show_error(error);
}
static bool seek_running(const sdr_status_t *s) { return s->seek_state == SDR_SEEK_SWEEP || s->seek_state == SDR_SEEK_VERIFY; }
/* User data 0: Seek/Stop; +1/-1: next/previous station of the last search. */
static void seek_action(lv_event_t *e)
{
    const int action = (int)(intptr_t)lv_event_get_user_data(e);
    sdr_service_get_status(&snapshot);
    show_error("");
    char error[128];
    if (!action) {
        if (seek_running(&snapshot)) sdr_service_seek_stop();
        else if (!sdr_service_seek_start(error, sizeof(error))) show_error(error);
    } else if (!sdr_service_seek_step(action, error, sizeof(error))) show_error(error);
}
static void render_seek(void)
{
    const sdr_status_t *s = &snapshot;
    const bool running = seek_running(s);
    ui_label_set_text(seek_label, running ? "Stop" : "Seek");
    lv_obj_set_state(seek_prev, LV_STATE_DISABLED, running || !s->seek_count);
    lv_obj_set_state(seek_next, LV_STATE_DISABLED, running || !s->seek_count);
    if (running) {
        ui_label_set_text_fmt(seek_info, "%u%%  %.3f MHz\n%u found", s->seek_progress,
                              s->seek_scan_hz / 1e6, s->seek_found);
        return;
    }
    const sdr_seek_kind_t kind = sdr_seek_kind(s->config.mode);
    sdr_seek_plan_t plan;
    const uint32_t tolerance = sdr_seek_plan(kind, s->config.frequency_hz, &plan) ? plan.step_hz / 2 : 0;
    const int at = sdr_seek_find(s->seek_station, s->seek_count, s->config.frequency_hz, tolerance);
    if (at >= 0) ui_label_set_text_fmt(seek_info, "Station %d of %u", at + 1, s->seek_count);
    else if (s->seek_count) ui_label_set_text_fmt(seek_info, "%u stations found", s->seek_count);
    else if (s->seek_state == SDR_SEEK_FAILED) ui_label_set_text(seek_info, "Search failed: no RF samples");
    else if (s->seek_state == SDR_SEEK_DONE) ui_label_set_text(seek_info, "No stations found");
    else ui_label_set_text(seek_info, "Seek finds the stations in this band");
}
static void inspect_peak(lv_event_t *e)
{
    (void)e;sdr_service_get_status(&snapshot);
    show_error("");
    if(!snapshot.scan_peak_hz)return;
    sdr_config_t c=snapshot.config;c.mode=SDR_RECORD;c.frequency_hz=snapshot.scan_peak_hz;
    c.enabled=true;c.decode=c.monitor=false;char error[128];
    if(sdr_service_configure(&c,error,sizeof(error)))fill(&c);
    else show_error(error);
}
static void marker(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESS_LOST) { rf_dragging = rf_panning = false; return; }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED) return;
    if (lv_screen_active() != screen) { rf_dragging = false; return; }
    lv_indev_t *d = lv_indev_active();
    if (!d || lv_indev_get_type(d) != LV_INDEV_TYPE_POINTER) return;
    sdr_service_get_status(&snapshot);
    lv_point_t p;
    lv_indev_get_point(d, &p);
    if (code == LV_EVENT_PRESSED) {
        rf_dragging = rf_panning = false;
        if (snapshot.recording || snapshot.record_saving || snapshot.replaying) {
            show_error(ui_tr("Stop SD capture/replay before retuning"));
            return;
        }
        if (replay_page || snapshot.replay_source) {
            show_error(ui_tr("Select live reception before tuning RF."));
            return;
        }
        bool scan = snapshot.config.mode == SDR_SCANNER;
        if (view_epoch(&snapshot) != generation) return; /* Wait for the new plot to be drawn. */
        if ((!scan && !snapshot.streaming) || (scan && !snapshot.scan_coverage)) return;
        /* A zoomed scan maps the press onto the visible window. */
        uint32_t lo = 0, hi = 0;
        if (scan) scan_window(&lo, &hi);
        rf_drag_left = scan ? lo : snapshot.view_center_hz - snapshot.sample_rate_hz / 2.0;
        rf_drag_span = scan ? hi - lo : snapshot.sample_rate_hz;
        if (rf_drag_span <= 0 || cw < 2) return;
        rf_press_x = p.x;
        rf_press_center = rf_drag_left + rf_drag_span / 2;
        rf_drag_epoch = view_epoch(&snapshot);
        rf_dragging = true;
        show_error("");
    }
    if (!rf_dragging) return;
    /* Keep one frequency range throughout the gesture. External retunes or
     * mode changes cancel it; scan hops retain the same view generation. */
    if (view_epoch(&snapshot) != rf_drag_epoch || replay_page || snapshot.replay_source ||
        snapshot.recording || snapshot.record_saving || snapshot.replaying || snapshot.tx_busy) {
        rf_dragging = false;
        return;
    }
    /* Zoomed in, a drag pans the sweep and only a tap tunes. */
    if (snapshot.config.mode == SDR_SCANNER && scan_zoom > 1) {
        const int dx = p.x - rf_press_x;
        if (!rf_panning && (dx > x(12) || dx < -x(12))) rf_panning = true;
        if (rf_panning) {
            uint32_t lo, hi;
            scan_center = rf_press_center - dx * rf_drag_span / (cw - 1);
            scan_window(&lo, &hi);
            scan_center = (lo + (double)hi) / 2;
            plot_redraw = true;
            if (code == LV_EVENT_RELEASED) rf_dragging = rf_panning = false;
            return;
        }
    }
    lv_area_t a;
    lv_obj_get_coords(canvas, &a);
    int offset = p.x - a.x1;
    if (offset < 0) offset = 0;
    if (offset >= cw) offset = cw - 1;
    rf_drag_hz = (uint32_t)llround(fmax(0, rf_drag_left + offset * rf_drag_span / (cw - 1)));
    lv_obj_set_x(rf_cursor, offset < cw - 1 ? offset : cw - 2);
    lv_obj_remove_flag(rf_cursor, LV_OBJ_FLAG_HIDDEN);
    if (code != LV_EVENT_RELEASED) return;
    rf_dragging = false;
    sdr_config_t c = snapshot.config;
    c.frequency_hz = rf_drag_hz;
    /* Match Inspect strongest: leave the sweep to inspect/capture this RF. */
    if (c.mode == SDR_SCANNER) { c.mode = SDR_RECORD; c.enabled = true; c.decode = c.monitor = false; }
    char error[128];
    if (sdr_service_configure(&c, error, sizeof(error))) {
        fill(&c);
        keyboard_close();
    } else show_error(error);
}
static void map_action(lv_event_t *e)
{
    unsigned n = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    if (n == 0)
    {
        map_auto = true;
        selected_icao[0] = 0;
    }
    else
    {
        map_auto = false;
        sdr_map_zoom(&map_view, n == 1 ? 1 : -1);
    }
    map_dirty = true;
}
static void aircraft_select(lv_event_t *e)
{
    unsigned n = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    if (n >= aircraft_count)
        return;
    const adsb_aircraft_t *a = aircraft_snapshot + n;
    snprintf(selected_icao, sizeof(selected_icao), "%s", a->icao);
    if (a->has_position)
    {
        map_view.latitude = a->latitude;
        map_view.longitude = a->longitude;
        map_view.zoom = 13;
        map_auto = false;
    }
    map_dirty = true;
}
static void map_pan(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_PRESSING)
        return;
    lv_indev_t *d = lv_indev_active();
    if (!d)
        return;
    lv_point_t delta;
    lv_indev_get_vect(d, &delta);
    if (!delta.x && !delta.y)
        return;
    sdr_map_pan(&map_view, -delta.x, -delta.y);
    map_auto = false;
    map_dirty = true;
}
static void network_close(void)
{
    ui_theme_open(network_back);
}
static void network_status(void)
{
    net_uplink_status_t net;
    net_uplink_get_status(&net);
    if (net.connected)
        ui_label_set_text_fmt(network_state, ui_tr("Connected to %s / %s"), net.ssid, net.ip);
    else if (net.ssid[0])
        ui_label_set_text_fmt(network_state, ui_tr("Connecting to %s..."), net.ssid);
    else
        ui_label_set_text(network_state, ui_tr("No network saved"));
    device_auth_info_t auth;
    if (device_auth_get(&auth))
        ui_label_set_text_fmt(network_info, ui_tr("Bluetooth name %s    Access code %s"), auth.name, auth.code);
    else
        ui_label_set_text(network_info, ui_tr("Wi-Fi is not ready"));
}
/* Keeps the open panel current and shows the Bluetooth passkey over any page. */
static void network_refresh(lv_timer_t *timer)
{
    (void)timer;
    static int shown = -1;
    const int key = ble_provision_passkey();
    if (key != shown) {
        shown = key;
        if (key >= 0) {
            ui_label_set_text_fmt(lv_obj_get_child(passkey_box, 0), ui_tr("Bluetooth pairing code %06d"), key);
            lv_obj_remove_flag(passkey_box, LV_OBJ_FLAG_HIDDEN);
        } else
            lv_obj_add_flag(passkey_box, LV_OBJ_FLAG_HIDDEN);
    }
    if (lv_screen_active() == net_screen)
        network_status();
}
static void network_type(lv_event_t *e)
{
    lv_keyboard_set_textarea(network_keys, lv_event_get_target(e));
}
void sdr_display_open_network(ui_page_t back)
{
    net_uplink_status_t net;
    net_uplink_get_status(&net);
    network_back = back;
    keyboard_close();
    lv_textarea_set_text(network_ssid, net.ssid);
    lv_textarea_set_text(network_password, ""); /* never read back */
    lv_keyboard_set_textarea(network_keys, network_ssid);
    network_status();
    ui_theme_open(UI_NETWORK);
}
static void network_open(lv_event_t *e)
{
    (void)e;
    sdr_display_open_network(UI_RECEIVER);
}
static void network_action(lv_event_t *e)
{
    const unsigned n = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    if (n == 2) { network_close(); return; }
    const char *ssid = n == 0 ? lv_textarea_get_text(network_ssid) : "";
    if (n == 0 && !ssid[0])
        ui_label_set_text(network_state, ui_tr("Enter the network name"));
    else if (net_uplink_set(ssid, n == 0 ? lv_textarea_get_text(network_password) : "") != ESP_OK)
        ui_label_set_text(network_state, ui_tr("Password must be empty or 8 to 63 characters"));
    else if (n == 0)
        network_close();
    else {
        lv_textarea_set_text(network_ssid, "");
        lv_textarea_set_text(network_password, "");
        ui_label_set_text(network_state, ui_tr("No network saved"));
    }
}
static lv_obj_t *network_field(const char *title, int left, uint32_t limit)
{
    small(network_panel, title, left, 58, 300);
    lv_obj_t *field = lv_textarea_create(network_panel);
    lv_obj_set_pos(field, x(left), y(82));
    lv_obj_set_width(field, x(440));
    lv_textarea_set_one_line(field, true);
    lv_textarea_set_max_length(field, limit);
    lv_obj_set_style_text_font(field, &ui_font_18, 0);
    lv_obj_add_event_cb(field, network_type, LV_EVENT_CLICKED, NULL);
    return field;
}
static void create_network_panel(void)
{
    net_screen = lv_obj_create(NULL);
    ui_theme_screen(net_screen, UI_NETWORK);
    ui_theme_title(UI_NETWORK, ui_app_name(UI_APP_NETWORK));
    network_panel = card(20, 84, 984, 222);
    lv_obj_set_parent(network_panel, net_screen);
    label(network_panel, ui_tr("Network"), 24, 16, 300);
    network_state = small(network_panel, "", 340, 20, 610);
    network_ssid = network_field(ui_tr("Wi-Fi name (router or phone hotspot)"), 24, 32);
    network_password = network_field(ui_tr("Wi-Fi password"), 496, 63);
    lv_textarea_set_password_mode(network_password, true);
    button(network_panel, ui_tr("Connect"), 24, 146, 200, true, network_action, (void *)0);
    button(network_panel, ui_tr("Forget network"), 248, 146, 200, false, network_action, (void *)1);
    button(network_panel, ui_tr("Close"), 832, 146, 104, false, network_action, (void *)2);
    network_info = small(network_panel, "", 24, 192, 930);
    network_keys = lv_keyboard_create(net_screen);
    lv_obj_set_style_align(network_keys, LV_ALIGN_TOP_LEFT, 0);
    lv_obj_set_pos(network_keys, x(20), y(314));
    lv_obj_set_size(network_keys, x(984), y(272));
    lv_obj_set_style_text_font(network_keys, &ui_font_18, LV_PART_ITEMS);
    passkey_box = lv_obj_create(lv_layer_top());
    lv_obj_set_size(passkey_box, x(520), y(96));
    lv_obj_align(passkey_box, LV_ALIGN_TOP_MID, 0, y(8));
    lv_obj_remove_flag(passkey_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *text = lv_label_create(passkey_box);
    lv_obj_set_style_text_font(text, &ui_font_26, 0);
    lv_obj_center(text);
    lv_obj_add_flag(passkey_box, LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(network_refresh, 500, NULL);
}
static void layout(void)
{
    if (!canvas || !aircraft_list)
        return;
    keyboard_close();
    const ui_app_t current = replay_page ? UI_APP_IQ : mode_app(lv_dropdown_get_selected(mode));
    const bool choice = current == UI_APP_SSB || current == UI_APP_AIRBAND || current == UI_APP_IQ;
    ui_theme_title(UI_RECEIVER, ui_app_name(current));
    bool adsb = app == 1, sub = app == 2, iq=app==3;
    bool playback=iq&&replay_page;
    bool scanning=iq && !playback && lv_dropdown_get_selected(mode)==SDR_SCANNER;
    bool capture=iq&&!playback&&!scanning;
    /* IQ capture, replay, scan and the spectrum show no received content, so
     * their status and buttons join the left column and the plot widens. */
    const bool wide=iq||current==UI_APP_SPECTRUM;
    plot_resize(wide);
    if(!scanning&&scan_zoom!=1)zoom_reset();
    lv_obj_set_flag(zoom_box,LV_OBJ_FLAG_HIDDEN,!scanning);
    lv_obj_set_flag(variant,LV_OBJ_FLAG_HIDDEN,!choice);
    /* The IQ choice names itself; dropping its caption makes room for status. */
    lv_obj_set_flag(mode_caption,LV_OBJ_FLAG_HIDDEN,!choice||iq);
    lv_obj_set_y(variant,y(iq?103:125));
    if(choice){
        const unsigned m=lv_dropdown_get_selected(mode);
        ui_dropdown_set_options(variant,current==UI_APP_SSB?"USB\nLSB\nCW\nDSB\nDRM IF":
            current==UI_APP_AIRBAND?"AM\nSAM":"IQ capture to SD\nSD IQ replay");
        lv_dropdown_set_selected(variant,current==UI_APP_SSB?variant_index(ssb_modes,5,m):
            current==UI_APP_AIRBAND?variant_index(am_modes,2,m):replay_page);
    }
    lv_obj_set_flag(decode,LV_OBJ_FLAG_HIDDEN,current!=UI_APP_SSB||
        (lv_dropdown_get_selected(mode)!=SDR_USB&&lv_dropdown_get_selected(mode)!=SDR_LSB));
    lv_obj_set_y(freq_box,y(capture?157:sub||choice?188:103));
    lv_obj_set_flag(bandwidth_box,LV_OBJ_FLAG_HIDDEN,current!=UI_APP_FM);
    /* CW, DSB and DRM in the shortwave app have no station search. */
    const bool seekable=!replay_page&&!sub&&(current==UI_APP_FM||current==UI_APP_AIRBAND||current==UI_APP_NFM||
        current==UI_APP_SSB)&&sdr_seek_kind(lv_dropdown_get_selected(mode))!=SDR_SEEK_NONE;
    lv_obj_set_flag(seek_box,LV_OBJ_FLAG_HIDDEN,!seekable);
    lv_obj_set_flag(freq_box,LV_OBJ_FLAG_HIDDEN,scanning||playback);
    lv_obj_set_flag(replay_controls,LV_OBJ_FLAG_HIDDEN,!playback);
    /* Scan starts from its Pause/Resume button; replay refreshes from an icon. */
    lv_obj_set_flag(apply_button,LV_OBJ_FLAG_HIDDEN,scanning||playback);
    lv_obj_set_flag(refresh_button,LV_OBJ_FLAG_HIDDEN,!playback);
    lv_obj_set_y(apply_button,y(capture?378:sub?432:398));
    lv_obj_set_y(settings_button,y(iq||sub?486:466));
    lv_obj_set_width(settings_button,x(playback?140:192));
    ui_label_set_text(lv_obj_get_child(apply_button,0),iq||sub?ui_tr("Connect RTL-SDR"):ui_tr("Apply frequency"));
    if(scan_controls){
        lv_obj_set_parent(scan_controls,scanning?screen:advanced);
        lv_obj_set_pos(scan_controls,x(scanning?36:24),y(scanning?103:176));
        lv_obj_set_size(scan_controls,x(scanning?192:496),y(scanning?151:72));
        lv_obj_set_width(scan_from,x(scanning?192:234));
        lv_obj_set_pos(scan_to,x(scanning?0:258),y(scanning?100:23));
        lv_obj_set_width(scan_to,x(scanning?192:238));
        lv_obj_set_pos(lv_obj_get_child(scan_controls,2),x(scanning?0:258),y(scanning?77:0));
        lv_obj_set_width(lv_obj_get_child(scan_controls,2),x(scanning?192:238));
    }
    lv_obj_set_flag(band, LV_OBJ_FLAG_HIDDEN, !sub);
    lv_obj_set_flag(band_caption, LV_OBJ_FLAG_HIDDEN, !sub);
    lv_obj_set_flag(sub_band_info,LV_OBJ_FLAG_HIDDEN,!sub);
    if(sub)ui_label_set_text(sub_band_info,sdr_cn_presets[preset_index].usage);
    lv_obj_set_flag(plot_title, LV_OBJ_FLAG_HIDDEN, adsb);
    lv_obj_set_flag(signal_key, LV_OBJ_FLAG_HIDDEN, adsb);
    lv_obj_set_flag(canvas, LV_OBJ_FLAG_HIDDEN, adsb);
    lv_obj_set_flag(axis, LV_OBJ_FLAG_HIDDEN, adsb);
    lv_obj_set_flag(map_canvas, LV_OBJ_FLAG_HIDDEN, !adsb);
    lv_obj_set_flag(map_hint, LV_OBJ_FLAG_HIDDEN, !adsb);
    lv_obj_set_flag(map_caption, LV_OBJ_FLAG_HIDDEN, !adsb);
    lv_obj_set_flag(aircraft_list, LV_OBJ_FLAG_HIDDEN, !adsb);
    for (unsigned n = 0; n < 3; n++)
        lv_obj_set_flag(map_buttons[n], LV_OBJ_FLAG_HIDDEN, !adsb);
    lv_obj_set_flag(network_button, LV_OBJ_FLAG_HIDDEN, !adsb);
    lv_obj_set_flag(details_box, LV_OBJ_FLAG_HIDDEN, adsb);
    lv_obj_set_flag(details_title, LV_OBJ_FLAG_HIDDEN, adsb||wide);
    /* Left-column status between the inputs and the buttons; render() places
     * the right-column box of the other pages, which depends on the mode. */
    if(wide){
        /* Capture: six status lines between the frequency and Apply; its SD
         * line names the card state, so no separate hint is needed. */
        const int top=capture?246:scanning?280:playback?324:186,bottom=playback?424:iq?372:388;
        lv_obj_set_pos(details_box,x(36),y(top));
        lv_obj_set_size(details_box,x(192),y(bottom-top));
    } else lv_obj_set_width(details_box,x(212));
    lv_obj_set_width(text,x(wide?192:204));
    lv_obj_set_flag(record_button, LV_OBJ_FLAG_HIDDEN, !iq);
    lv_obj_set_flag(work_progress,LV_OBJ_FLAG_HIDDEN,!scanning&&!playback);
    lv_obj_set_y(work_progress,y(scanning?262:308));
    lv_obj_set_flag(scan_peak_button,LV_OBJ_FLAG_HIDDEN,!scanning);
    lv_obj_add_flag(wave_chart, LV_OBJ_FLAG_HIDDEN);
    if (!adsb&&!wide)
        ui_label_set_text(details_title, sub ? ui_tr("Sub-GHz receiver") : ui_tr("Received content"));
    map_dirty = true;
}
static void bandwidth_changed(lv_event_t *e)
{
    (void)e;
    static const unsigned choices[] = {0, 180000, 130000, 100000, 80000};
    const unsigned n = lv_dropdown_get_selected(fm_bandwidth);
    if (n < sizeof(choices) / sizeof(choices[0])) sdr_service_set_fm_bandwidth(choices[n]);
}
static void variant_changed(lv_event_t *e)
{
    (void)e;
    const unsigned n = lv_dropdown_get_selected(variant);
    const ui_app_t current = replay_page ? UI_APP_IQ : mode_app(lv_dropdown_get_selected(mode));
    if (current == UI_APP_SSB && n < 5) lv_dropdown_set_selected(mode, ssb_modes[n]);
    else if (current == UI_APP_AIRBAND && n < 2) lv_dropdown_set_selected(mode, am_modes[n]);
    else lv_dropdown_set_selected(mode, n ? SDR_MODE_COUNT : SDR_RECORD);
    mode_changed(NULL);
}
/* sdr_status_t is several KB, and static data sits in the internal RAM that
 * HTTP and Bluetooth need: every screen shares this one LVGL-thread copy. */
bool sdr_display_running_app(ui_app_t *out, const sdr_status_t **status)
{
    sdr_service_get_status(&snapshot);
    *out = snapshot.replay_source || snapshot.replaying ? UI_APP_IQ : mode_app(snapshot.config.mode);
    if (status) *status = &snapshot;
    return snapshot.config.enabled;
}
bool sdr_display_open_app(ui_app_t target, char *error, size_t size)
{
    ui_app_t running;
    const bool enabled = sdr_display_running_app(&running, NULL);
    const bool stay = (enabled && running == target) || (replay_page && target == UI_APP_IQ);
    if (!stay) {
        if (snapshot.recording || snapshot.record_saving || snapshot.replaying) {
            snprintf(error, size, "%s", "Stop recording or replay before changing mode.");
            return false;
        }
        sdr_config_t c = snapshot.config;
        if (enabled) app_frequency[running] = c.frequency_hz;
        static const sdr_mode_t modes[] = {
            [UI_APP_FM] = SDR_WFM, [UI_APP_AIRBAND] = SDR_AM, [UI_APP_NFM] = SDR_NFM, [UI_APP_SSB] = SDR_USB,
            [UI_APP_SPECTRUM] = SDR_WATERFALL, [UI_APP_SCAN] = SDR_SCANNER, [UI_APP_ADSB] = SDR_ADSB,
            [UI_APP_REMOTE] = SDR_OOK, [UI_APP_IQ] = SDR_RECORD,
            [UI_APP_AIS] = SDR_AIS, [UI_APP_LBJ] = SDR_LBJ};
        if (target == UI_APP_REMOTE) {
            if (sdr_cn_presets[preset_index].mode != SDR_OOK) preset_index = 0;
            sdr_preset_apply(preset_index, &c);
        } else {
            c.mode = modes[target];
            c.frequency_hz = app_frequency[target];
            c.enabled = true;
            c.monitor = sdr_mode_has_audio(c.mode);
            c.decode = c.mode == SDR_USB;
        }
        /* Broadcast FM and ADS-B are tuner bands; elsewhere keep the user's
         * input hardware unless it cannot reach the frequency. */
        char ignored[8];
        if (target == UI_APP_FM || target == UI_APP_ADSB || !sdr_config_validate(&c, ignored, sizeof(ignored)))
            c.frontend = SDR_TUNER;
        if (!sdr_service_configure(&c, error, size)) return false;
        replay_page = false;
        fill(&c);
        map_dirty = true;
    } else if (replay_page && target != UI_APP_IQ) {
        fill(&snapshot.config);
    }
    show_error("");
    ui_theme_open(UI_RECEIVER);
    return true;
}
void sdr_display_init(lv_display_t *display)
{
    width = lv_display_get_horizontal_resolution(display);
    height = lv_display_get_vertical_resolution(display);
    screen = lv_obj_create(NULL);
    ui_theme_screen(screen, UI_RECEIVER);
    card(20, 84, 224, 456);
    plot_card = card(260, 84, 484, 456);
    side_card = card(760, 84, 244, 456);
    mode_caption = small(screen, ui_tr("Receive mode"), 36, 103, 192);
    mode = dropdown(screen, ui_tr("USB\nLSB\nAM\nWFM\nNFM\nSpectrum\nADS-B aircraft\nBand scan\nSub-GHz receiver\nIQ capture to SD\nCW\nDSB\nSAM\nDRM IF\nAIS\nLBJ\nSD IQ replay"), 36, 125, 192,
                    mode_changed);
    lv_obj_add_flag(mode, LV_OBJ_FLAG_HIDDEN); /* Chosen by the app; see layout(). */
    variant = dropdown(screen, "USB\nLSB", 36, 125, 192, variant_changed);
    band_caption=small(screen,ui_tr("China mainland / RX"),36,103,192);
    band = dropdown(screen, "", 36, 125, 192, band_changed);
    lv_dropdown_clear_options(band);
    for (unsigned n = 0; n < sdr_cn_preset_count; n++)
        lv_dropdown_add_option(band, sdr_cn_presets[n].name, LV_DROPDOWN_POS_LAST);
    freq_box=lv_obj_create(screen);lv_obj_remove_style_all(freq_box);
    lv_obj_set_pos(freq_box,x(36),y(188));lv_obj_set_size(freq_box,x(192),y(75));
    freq = input(freq_box, ui_tr("Receive frequency / MHz"), 0, 0, 192);
    bandwidth_box=lv_obj_create(screen);lv_obj_remove_style_all(bandwidth_box);
    lv_obj_set_pos(bandwidth_box,x(36),y(196));lv_obj_set_size(bandwidth_box,x(192),y(75));
    small(bandwidth_box,ui_tr("FM filter bandwidth"),0,0,192);
    fm_bandwidth=dropdown(bandwidth_box,ui_tr("Auto\n180 kHz\n130 kHz\n100 kHz\n80 kHz"),0,23,192,bandwidth_changed);
    /* Below the frequency (and the FM filter), above Apply. */
    seek_box=lv_obj_create(screen);lv_obj_remove_style_all(seek_box);
    lv_obj_remove_flag(seek_box,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(seek_box,x(36),y(288));lv_obj_set_size(seek_box,x(192),y(100));
    seek_prev=button(seek_box,LV_SYMBOL_PREV,0,0,48,false,seek_action,(void *)(intptr_t)-1);
    seek_button=button(seek_box,ui_tr("Seek"),56,0,80,true,seek_action,NULL);
    seek_label=lv_obj_get_child(seek_button,0);
    seek_next=button(seek_box,LV_SYMBOL_NEXT,144,0,48,false,seek_action,(void *)(intptr_t)1);
    seek_info=small(seek_box,"",0,52,192);
    lv_obj_add_flag(seek_box,LV_OBJ_FLAG_HIDDEN);
    sub_band_info=small(screen,"",776,486,212);
    replay_controls=lv_obj_create(screen);lv_obj_remove_style_all(replay_controls);
    lv_obj_set_pos(replay_controls,x(36),y(188));lv_obj_set_size(replay_controls,x(192),y(155));
    small(replay_controls,ui_tr("SD IQ file / newest first"),0,0,192);
    sd_files=dropdown(replay_controls,ui_tr("No SD IQ files"),0,23,192,changed);
    small(replay_controls,ui_tr("Replay analysis"),0,77,192);
    sd_mode=dropdown(replay_controls,ui_tr("Spectrum\nWFM audio\nNFM audio\nAM audio\nUSB audio\nLSB audio\nOOK pulses\nCW audio\nDSB audio\nSAM audio"),0,100,192,changed);
    apply_button=button(screen, ui_tr("Apply frequency"), 36, 398, 192, true, apply, NULL);
    settings_button=button(screen, ui_tr("Receiver settings"), 36, 466, 192, false, show_advanced, NULL);
    plot_title = small(screen, ui_tr("Waterfall / auto contrast"), 276, 104, 206);
    signal_key = lv_obj_create(screen);
    lv_obj_remove_style_all(signal_key);
    lv_obj_set_pos(signal_key, x(492), y(104));
    lv_obj_set_size(signal_key, x(236), y(20));
    small(signal_key, ui_tr("Weak"), 0, 0, 44);
    small(signal_key, ui_tr("Strong"), 180, 0, 56);
    lv_obj_t *key_canvas = lv_canvas_create(signal_key);
    int kw = x(126), kh = y(10);
    uint16_t *key_pixels = heap_caps_aligned_alloc(LV_DRAW_BUF_ALIGN,
        LV_CANVAS_BUF_SIZE(kw, kh, 16, LV_DRAW_BUF_STRIDE_ALIGN), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (key_pixels) {
        unsigned stride = lv_draw_buf_width_to_stride(kw, LV_COLOR_FORMAT_RGB565) / 2;
        for (int row = 0; row < kh; ++row)
            for (int col = 0; col < kw; ++col)
                key_pixels[row * stride + col] = ui_theme_signal_color(col * 255 / (kw - 1));
        lv_canvas_set_buffer(key_canvas, key_pixels, kw, kh, LV_COLOR_FORMAT_RGB565);
    }
    lv_obj_set_pos(key_canvas, x(47), y(3));
    mw = cw = x(452);
    ch = y(340);
    /* Sized once for the wide plot; plot_resize() re-points the canvas. */
    pixels = heap_caps_aligned_alloc(LV_DRAW_BUF_ALIGN, LV_CANVAS_BUF_SIZE(x(712), ch, 16, LV_DRAW_BUF_STRIDE_ALIGN),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    scan_row = heap_caps_calloc(1, x(712), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    canvas = lv_canvas_create(screen);
    lv_obj_set_pos(canvas, x(276), y(134));
    if (pixels)
    {
        memset(pixels, 0, (size_t)cw * ch * 2);
        lv_canvas_set_buffer(canvas, pixels, cw, ch, LV_COLOR_FORMAT_RGB565);
    }
    lv_obj_add_flag(canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_remove_flag(canvas, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(canvas, marker, LV_EVENT_ALL, NULL);
    rf_empty = label(canvas, ui_tr("No RF samples\nConnect an RTL-SDR receiver"), 20, 146, 412);
    lv_obj_set_style_text_align(rf_empty, LV_TEXT_ALIGN_CENTER, 0);
    rf_cursor = ui_theme_frequency_cursor(canvas, ch);
    lv_obj_set_x(rf_cursor, cw / 2);
    lv_obj_add_flag(rf_cursor, LV_OBJ_FLAG_HIDDEN);
    create_frequency_axis();
    details_title = label(screen, ui_tr("Received content"), 776, 104, 212);
    details_box = lv_obj_create(screen);
    lv_obj_remove_style_all(details_box);
    lv_obj_set_pos(details_box, x(776), y(138));
    lv_obj_set_size(details_box, x(212), y(376));
    lv_obj_set_scroll_dir(details_box, LV_DIR_VER);
    text = label(details_box, ui_tr("Waiting for receiver samples"), 0, 0, 204);
    lv_obj_set_height(text, LV_SIZE_CONTENT);
    lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
    wave_chart = lv_chart_create(screen);
    lv_obj_set_pos(wave_chart, x(776), y(136));
    lv_obj_set_size(wave_chart, x(212), y(92));
    ui_theme_card(wave_chart);
    lv_chart_set_type(wave_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(wave_chart, 64);
    lv_chart_set_range(wave_chart, LV_CHART_AXIS_PRIMARY_Y, -32768, 32767);
    wave_series = lv_chart_add_series(wave_chart, lv_color_hex(UI_ACCENT), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_set_style_size(wave_chart, 0, 0, LV_PART_INDICATOR);
    /* The IQ pages are all wide, so their controls live in the left column. */
    record_button = button(screen, ui_tr("Capture IQ"), 36, 432, 192, false, record, NULL);
    record_label = lv_obj_get_child(record_button, 0);
    work_progress=lv_bar_create(screen);lv_obj_set_pos(work_progress,x(36),y(262));
    lv_obj_set_size(work_progress,x(192),y(10));lv_bar_set_range(work_progress,0,100);
    lv_obj_set_style_bg_color(work_progress,lv_color_hex(UI_EDGE),LV_PART_MAIN);
    lv_obj_set_style_bg_color(work_progress,lv_color_hex(UI_ACCENT),LV_PART_INDICATOR);
    scan_peak_button=button(screen,ui_tr("Inspect strongest"),36,378,192,false,inspect_peak,NULL);
    refresh_button=button(screen,LV_SYMBOL_REFRESH,184,486,44,false,apply,NULL);
    lv_obj_add_flag(refresh_button,LV_OBJ_FLAG_HIDDEN);
    /* Zoom sits between the plot title and the colour key of the wide plot. */
    zoom_box=lv_obj_create(screen);lv_obj_remove_style_all(zoom_box);
    lv_obj_remove_flag(zoom_box,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(zoom_box,x(560),y(96));lv_obj_set_size(zoom_box,x(176),y(34));
    zoom_out=button(zoom_box,"-",0,0,48,false,zoom_action,NULL);
    zoom_label=label(zoom_box,"1×",48,6,80);
    lv_obj_set_style_text_align(zoom_label,LV_TEXT_ALIGN_CENTER,0);
    zoom_in=button(zoom_box,"+",128,0,48,false,zoom_action,(void *)1);
    lv_obj_t *zoom_buttons[]={zoom_out,zoom_in};
    for(unsigned n=0;n<2;++n){lv_obj_set_height(zoom_buttons[n],y(34));lv_obj_set_ext_click_area(zoom_buttons[n],6);}
    lv_obj_add_flag(zoom_box,LV_OBJ_FLAG_HIDDEN);
    status = label(screen, ui_tr("USB receiver not connected"), 20, 553, 984);
    metrics = small(screen, "", 20, 581, 984);
    /* Action failures temporarily use the existing footer; normal operation
     * has no extra heading or success-message row. */
    error_label = small(screen, "", 20, 553, 984);
    lv_obj_set_style_text_color(error_label, lv_color_hex(0xF6B36B), 0);
    lv_obj_add_flag(error_label, LV_OBJ_FLAG_HIDDEN);
    map_pixels = heap_caps_aligned_alloc(LV_DRAW_BUF_ALIGN, LV_CANVAS_BUF_SIZE(mw, ch, 16, LV_DRAW_BUF_STRIDE_ALIGN),
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    aircraft_snapshot =
        heap_caps_calloc(ADSB_MAX_AIRCRAFT, sizeof(*aircraft_snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    map_canvas = lv_canvas_create(screen);
    lv_obj_set_pos(map_canvas, x(276), y(134));
    if (map_pixels)
        lv_canvas_set_buffer(map_canvas, map_pixels, mw, ch, LV_COLOR_FORMAT_RGB565);
    lv_obj_add_flag(map_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(map_canvas, map_pan, LV_EVENT_PRESSING, NULL);
    map_caption = label(screen, ui_tr("Aircraft map"), 276, 101, 452);
    lv_obj_t *scale_line=lv_obj_create(map_canvas);lv_obj_remove_style_all(scale_line);
    lv_obj_set_pos(scale_line,8,ch-14);lv_obj_set_size(scale_line,80,2);
    lv_obj_set_style_bg_opa(scale_line,LV_OPA_COVER,0);lv_obj_set_style_bg_color(scale_line,lv_color_hex(0x000000),0);
    map_scale=small(map_canvas,"",100,315,344);
    lv_obj_set_style_bg_color(map_scale,lv_color_hex(UI_BG),0);
    lv_obj_set_style_bg_opa(map_scale,LV_OPA_80,0);
    map_empty = small(map_canvas, ui_tr("No aircraft positions yet\nWaiting for valid ADS-B coordinates"), 28, 8, 396);
    lv_obj_set_style_text_align(map_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(map_empty, lv_color_hex(UI_TEXT), 0);
    lv_obj_set_style_bg_color(map_empty, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(map_empty, LV_OPA_80, 0);
    map_hint = small(screen, "", 276, 521, 452);
    map_buttons[0] = button(screen, ui_tr("Fit aircraft"), 276, 477, 176, false, map_action, (void *)0);
    map_buttons[1] = button(screen, "+", 616, 477, 48, false, map_action, (void *)1);
    map_buttons[2] = button(screen, "-", 676, 477, 48, false, map_action, (void *)2);
    network_button = button(screen, ui_tr("Network"), 464, 477, 140, false, network_open, NULL);
    aircraft_list = card(760, 84, 244, 456);
    lv_obj_add_flag(aircraft_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(aircraft_list, LV_DIR_VER);
    label(aircraft_list, ui_tr("Aircraft"), 16, 16, 212);
    small(aircraft_list, ui_tr("Callsign / ICAO / altitude"), 16, 43, 212);
    list_empty =
        label(aircraft_list, ui_tr("No aircraft received.\n\nApply ADS-B, then connect a receiver and a 1090 MHz antenna."),
              16, 92, 206);
    for (unsigned n = 0; n < ADSB_MAX_AIRCRAFT; n++)
    {
        lv_obj_t *row = aircraft_rows[n] =
            button(aircraft_list, "", 8, 74 + n * 88, 226, false, aircraft_select, (void *)(uintptr_t)n);
        lv_obj_set_height(row, y(80));
        aircraft_names[n] = label(row, "", 10, 7, 206);
        aircraft_details[n] = small(row, "", 10, 32, 206);
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
        aircraft_pins[n] = small(map_canvas, "", 0, 0, 116);
        lv_obj_set_width(aircraft_pins[n], LV_SIZE_CONTENT);
        lv_obj_set_style_text_color(aircraft_pins[n], lv_color_hex(UI_ACCENT), 0);
        lv_obj_set_style_bg_color(aircraft_pins[n], lv_color_hex(UI_BG), 0);
        lv_obj_set_style_bg_opa(aircraft_pins[n], LV_OPA_80, 0);
        lv_obj_add_flag(aircraft_pins[n], LV_OBJ_FLAG_HIDDEN);
    }
    advanced = card(238, 86, 548, 454);
    lv_obj_set_style_shadow_width(advanced, 40, 0);
    lv_obj_set_style_shadow_opa(advanced, LV_OPA_70, 0);
    label(advanced, ui_tr("Receiver settings"), 24, 20, 340);
    button(advanced, ui_tr("Close"), 420, 12, 104, false, close_advanced, NULL);
    small(advanced, ui_tr("Input hardware"), 24, 79, 230);
    frontend = dropdown(advanced, ui_tr("Tuner\nDirect Q\nBlog V4\nUpconverter"), 24, 103, 234, changed);
    converter = input(advanced, ui_tr("Upconverter LO / MHz"), 282, 79, 238);
    scan_controls=lv_obj_create(advanced);lv_obj_remove_style_all(scan_controls);
    lv_obj_set_pos(scan_controls,x(24),y(176));lv_obj_set_size(scan_controls,x(496),y(72));
    scan_from = input(scan_controls, ui_tr("Scan start / MHz"), 0, 0, 234);
    scan_to = input(scan_controls, ui_tr("Scan stop / MHz"), 258, 0, 238);
    decode = lv_checkbox_create(advanced);
    ui_checkbox_set_text(decode, ui_tr("Modem decode"));
    lv_obj_set_pos(decode, 24, 268);
    monitor = lv_checkbox_create(advanced);
    ui_checkbox_set_text(monitor, ui_tr("Speaker"));
    lv_obj_set_pos(monitor, 306, 268);
    lv_obj_set_ext_click_area(decode, 10);
    lv_obj_set_ext_click_area(monitor, 10);
    small(advanced, ui_tr("Speaker volume"), 24, 323, 210);
    volume = lv_slider_create(advanced);
    lv_obj_set_pos(volume, 24, 360);
    lv_obj_set_size(volume, 310, 16);
    lv_obj_set_ext_click_area(volume, 14);
    button(advanced, ui_tr("Apply settings"), 356, 338, 164, true, apply, NULL);
    advanced_error = small(advanced, ui_tr("Settings are shared with the Android app."), 24, 398, 490);
    lv_obj_set_style_text_color(advanced_error, lv_color_hex(0xF6B36B), 0);
    lv_obj_t *controls[] = {decode, monitor, volume};
    for (unsigned n = 0; n < 3; n++)
        lv_obj_add_event_cb(controls[n], changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(advanced, LV_OBJ_FLAG_HIDDEN);
    create_frequency_keyboard();
    create_network_panel();
    sdr_config_t initial = {.enabled = true,
                            .monitor = true,
                            .mode = SDR_WFM,
                            .frequency_hz = 100000000,
                            .converter_hz = 125000000,
                            .scan_start_hz = 88000000,
                            .scan_stop_hz = 108000000,
                            .volume = 35};
    fill(&initial);
}
const char *sdr_display_modem_hint(void)
{
    sdr_service_get_status(&snapshot);
    if (snapshot.recording)
        return ui_tr("IQ recording: stop it in the IQ record app before Tx / PTT.");
    if(snapshot.record_saving)
        return ui_tr("SD capture: wait for file finalization before Tx / PTT.");
    if(snapshot.replaying)
        return ui_tr("SD IQ replay: stop it in the IQ record app before Tx / PTT.");
    if(snapshot.replay_source)
        return ui_tr("SD replay ended. Apply receiver settings to return to live RF; Tx / PTT uses line audio.");
    if (snapshot.config.enabled) {
        if (!snapshot.config.decode)
            return ui_tr("RTL-SDR is active. Select RTL-SDR in Receive source to enable PSK decoding.");
        static char hint[192];
        snprintf(hint, sizeof(hint), ui_tr("Input: RTL-SDR / %.6f MHz / %s / %s"),
            snapshot.config.frequency_hz / 1e6, sdr_mode_name(snapshot.config.mode),
            snapshot.streaming ? ui_tr("Receiving") : ui_tr("Waiting for receiver samples"));
        return hint;
    }
    return ui_tr("Input: line audio. Select RTL-SDR in Receive source to receive RF.");
}
static void render_aircraft(void)
{
    if (!aircraft_snapshot || !map_pixels)
    {
        ui_label_set_text(map_empty, ui_tr("Map memory unavailable"));
        return;
    }
    if (!map_dirty && lv_tick_elaps(map_tick) < 500)
        return;
    map_tick = lv_tick_get();
    map_dirty = false;
    aircraft_count = sdr_service_get_aircraft(aircraft_snapshot, ADSB_MAX_AIRCRAFT);
    if (map_auto)
        sdr_map_fit(&map_view, mw, ch, aircraft_snapshot, aircraft_count);
    const map_tiles_state_t tiles = map_tiles_draw(map_pixels, mw, ch, &map_view);
    double meters = sdr_map_meters_per_pixel(&map_view) * 80;
    ui_label_set_text_fmt(map_scale, meters >= 1000 ? "%.1f km  %s" : "%.0f m  %s",
                          meters >= 1000 ? meters / 1000 : meters, map_tiles_attribution());
    lv_obj_invalidate(map_canvas);
    unsigned positioned = 0;
    for (unsigned n = 0; n < ADSB_MAX_AIRCRAFT; n++)
    {
        lv_obj_set_flag(aircraft_rows[n], LV_OBJ_FLAG_HIDDEN, n >= aircraft_count);
        lv_obj_add_flag(aircraft_pins[n], LV_OBJ_FLAG_HIDDEN);
        if (n >= aircraft_count)
            continue;
        const adsb_aircraft_t *a = aircraft_snapshot + n;
        bool selected = !strcmp(a->icao, selected_icao);
        ui_theme_button(aircraft_rows[n], false);
        lv_obj_set_style_border_color(aircraft_rows[n], lv_color_hex(selected ? UI_ACCENT : UI_EDGE), 0);
        ui_label_set_text_fmt(aircraft_names[n], "%s  %s", a->callsign[0] ? a->callsign : "------", a->icao);
        char altitude[24] = "-- ft";
        if (a->has_altitude)
            snprintf(altitude, sizeof(altitude), "%d ft", a->altitude_feet);
        char position[100];
        if (a->has_position)
            snprintf(position, sizeof(position), "%.4f, %.4f", a->latitude, a->longitude);
        else
            snprintf(position, sizeof(position), "%s", ui_tr("no fresh position"));
        ui_label_set_text_fmt(aircraft_details[n], "%s\n%s", altitude,position);
        int px, py;
        if (a->has_position)
        {
            ++positioned;
            if (sdr_map_project(&map_view, mw, ch, a->latitude, a->longitude, &px, &py))
            {
                lv_obj_remove_flag(aircraft_pins[n], LV_OBJ_FLAG_HIDDEN);
                sdr_map_marker(map_pixels, mw, ch, px, py, a->has_heading ? a->heading_degrees : 0, selected);
                ui_label_set_text(aircraft_pins[n], a->callsign[0] ? a->callsign : a->icao);
                lv_obj_set_pos(aircraft_pins[n], px > mw - 126 ? px - 116 : px + 10, py > ch - 20 ? ch - 20 : py);
            }
        }
    }
    lv_obj_set_flag(list_empty, LV_OBJ_FLAG_HIDDEN, aircraft_count != 0);
    lv_obj_set_flag(map_empty, LV_OBJ_FLAG_HIDDEN, positioned != 0);
    ui_label_set_text_fmt(map_caption, ui_tr("Aircraft map  /  %u positioned"), positioned);
    static const char *const map_states[] = {"Online map", "Loading map...", "Map offline: tap Network",
                                             "Map server unreachable"};
    ui_label_set_text_fmt(map_hint, ui_tr("Center %.4f, %.4f / %s"), map_view.latitude, map_view.longitude,
                          ui_tr(map_states[tiles]));
    ui_label_set_text_fmt(metrics, ui_tr("1090 MHz / 2 MS/s    %llu valid messages    %u aircraft    Drag map to pan"),
                          (unsigned long long)snapshot.adsb_messages, (unsigned)aircraft_count);
}
static uint16_t color(unsigned v)
{
    return ui_theme_signal_color(v);
}
void sdr_display_render(const display_state_t *state)
{
    if (!screen || lv_screen_active() != screen) {
        rf_dragging = false;
        return;
    }
    sdr_service_get_status(&snapshot);
    if(sd_catalog!=snapshot.sd.catalog_generation){
        char selected[16];lv_dropdown_get_selected_str(sd_files,selected,sizeof(selected));
        lv_dropdown_clear_options(sd_files);unsigned choice=0;
        for(unsigned n=0;n<snapshot.sd.file_count;++n){
            lv_dropdown_add_option(sd_files,snapshot.sd.files[n].name,LV_DROPDOWN_POS_LAST);
            if(!strcmp(selected,snapshot.sd.files[n].name))choice=n;
        }
        if(!snapshot.sd.file_count)lv_dropdown_add_option(sd_files,ui_tr("No SD IQ files"),LV_DROPDOWN_POS_LAST);
        lv_dropdown_set_selected(sd_files,choice);sd_catalog=snapshot.sd.catalog_generation;
    }
    if (generation != view_epoch(&snapshot))
    {
        rf_dragging = false;
        generation = view_epoch(&snapshot);
        signal_floor_q8 = -1;
        zoom_reset(); /* A new range or mode starts from the whole scan. */
        if (!dirty)
            fill(&snapshot.config);
        if (pixels)
        {
            memset(pixels, 0, (size_t)cw * ch * 2);
            lv_obj_invalidate(canvas);
        }
        map_dirty = true;
    }
    ui_label_set_text_fmt(status, "%s   %s",
                          snapshot.streaming        ? ui_tr("Receiving")
                          : snapshot.config.enabled ? ui_tr("Waiting for RF")
                                                    : ui_tr("Line audio selected"),
                          ui_tr(snapshot.usb_status));
    if(snapshot.replay_source)ui_label_set_text_fmt(status,ui_tr("SD REPLAY / %s / recorded IQ"),snapshot.sd.file);
    if (app == 1)
    {
        render_aircraft();
        return;
    }
    ui_label_set_text_fmt(metrics, ui_tr("IQ blocks %lu    Dropped IQ %lu / PCM %lu    DSP %lu us    %.3f MS/s"),
                          (unsigned long)snapshot.iq_blocks, (unsigned long)snapshot.iq_drops,
                          (unsigned long)snapshot.pcm_drops, (unsigned long)snapshot.dsp_max_us,
                          snapshot.sample_rate_hz / 1e6);
    lv_obj_set_flag(rf_empty, LV_OBJ_FLAG_HIDDEN, snapshot.streaming ||
        snapshot.replay_source || (snapshot.config.mode==SDR_SCANNER && snapshot.scan_coverage));
    const sdr_config_t *c = &snapshot.config;
    /* Setting a font restyles the label, so only do it when the page changes. */
    const lv_font_t *font=plot_wide||app==2||c->mode==SDR_AIS||c->mode==SDR_LBJ?&ui_font_14:&ui_font_18;
    if(lv_obj_get_style_text_font(text,0)!=font)lv_obj_set_style_text_font(text,font,0);
    if(c->mode==SDR_SCANNER&&!c->enabled)
        ui_label_set_text(status,ui_tr("Scan paused / measured peaks retained"));
    if(!lv_obj_has_flag(seek_box,LV_OBJ_FLAG_HIDDEN))render_seek();
    /* A waterfall line repaints ~140k px (~60 ms of LVGL time). Pause the
     * scroll while a finger is down and just after so taps redraw first. */
    bool touching = lv_display_get_inactive_time(NULL) < 300;
    bool fm = app == 0 && (c->mode == SDR_WFM || c->mode == SDR_NFM || c->mode == SDR_AM);
    lv_obj_set_flag(wave_chart, LV_OBJ_FLAG_HIDDEN, !fm);
    if(!plot_wide){ /* layout() fixes the left-column box of the wide pages. */
        int top = fm ? 242 : 140;
        lv_obj_set_pos(details_box, x(776), y(top));
        lv_obj_set_height(details_box, y((app==2?476:522)-top));
    }
    /* The wide pages' status sits in a short left-column box: the file,
     * frequency and mode already show in the controls above it. */
    if(replay_page){
        ui_label_set_text_fmt(text,ui_tr("%s\n%.1f / %.1f s, gaps %lu\n%.3f MHz / %s"),
            snapshot.sd.message[0]?ui_tr(snapshot.sd.message):ui_tr("Select a saved IQ file"),
            snapshot.sd.replay_bytes/(2.0*SDR_IQ_RATE),snapshot.sd.replay_total/(2.0*SDR_IQ_RATE),
            (unsigned long)snapshot.sd.gaps,snapshot.sd.frequency_hz/1e6,ui_tr(sdr_mode_name(c->mode)));
    }
    else if (fm)
    {
        if (!touching)
            for (unsigned n = 0; n < 64; n++)
                lv_chart_set_value_by_id(wave_chart, wave_series, n, snapshot.waveform[n]);
        ui_label_set_text_fmt(text, ui_tr("%s / %.3f MHz\n\n48 kHz mono audio\nLevel %u / 32768\n%s"), ui_tr(sdr_mode_name(c->mode)),
                              c->frequency_hz / 1e6, snapshot.audio_level, c->monitor ? ui_tr("Speaker on") : ui_tr("Speaker off"));
    }
    else if (app == 2)
    {
        char received[640];
        if(!c->enabled||!snapshot.streaming)snprintf(received,sizeof(received),ui_tr("Waiting for live USB IQ"));
        else if(c->mode==SDR_OOK){
            if(!snapshot.ook_frames)snprintf(received,sizeof(received),ui_tr("Waiting for OOK bursts\nNo device protocol decoded"));
            else snprintf(received,sizeof(received),ui_tr("%lu raw bursts / %lu edges\nLast burst %.1f s ago\n%s\nNo device protocol decoded"),
                (unsigned long)snapshot.ook_frames,(unsigned long)snapshot.ook_pulses,snapshot.ook_age_ms/1000.0,
                snapshot.ook_age_ms<=5000?snapshot.pulses_text:ui_tr("Waiting for a new burst"));
        } else if(c->mode==SDR_NFM)snprintf(received,sizeof(received),ui_tr("48 kHz mono / speaker %s\nAudio level %u / 32768"),c->monitor?ui_tr("on"):ui_tr("off"),snapshot.audio_level);
        else snprintf(received,sizeof(received),ui_tr("Live spectrum / USB IQ\nNo device protocol decoded"));
        ui_label_set_text_fmt(text,"RTL-SDR / %.3f MHz\n%s / %.0f kS/s\n\n%s",
            snapshot.active_frequency_hz/1e6,ui_tr(sdr_mode_name(c->mode)),snapshot.sample_rate_hz/1e3,received);
    }
    else if (c->mode == SDR_AIS || c->mode == SDR_LBJ)
        ui_label_set_text_fmt(text, "%s / %.4f MHz\n%lu %s\n\n%s", ui_tr(sdr_mode_name(c->mode)),
            c->frequency_hz / 1e6, (unsigned long)snapshot.message_count, ui_tr("reports"),
            snapshot.messages_text[0] ? snapshot.messages_text : ui_tr("Waiting for a transmission"));
    else if (c->mode == SDR_RECORD)
        ui_label_set_text_fmt(
            text,
            ui_tr("%s\nCapture: %.3f MHz\n%lu KiB / %.3f s\nGaps: %lu\nSD: %s"),
            snapshot.record_status[0]?ui_tr(snapshot.record_status):ui_tr("Connect receiver, then capture."),
            snapshot.record_frequency_hz/1e6,
            (unsigned long)(snapshot.record_bytes/1024),snapshot.record_bytes/(2.0*SDR_IQ_RATE),
            (unsigned long)snapshot.record_drops,
            snapshot.sd.file[0]?snapshot.sd.file:ui_tr("Insert SD card, then Refresh"));
    else if (c->mode == SDR_SCANNER)
        ui_label_set_text_fmt(
            text, ui_tr("%s / %lu%% seen\nStep %lu / %lu, sweep %lu\nNow %.3f MHz\nPeak %.3f MHz"),
            !c->enabled?ui_tr("Paused"):snapshot.streaming?ui_tr("Measuring"):ui_tr("Tuning / waiting"),
            (unsigned long)snapshot.scan_coverage,(unsigned long)snapshot.scan_step,(unsigned long)snapshot.scan_steps,
            (unsigned long)snapshot.scan_sweeps,snapshot.active_frequency_hz/1e6,snapshot.scan_peak_hz/1e6);
    else if (c->mode == SDR_WATERFALL)
        ui_label_set_text_fmt(text, ui_tr("%s / %.3f MHz\n%.0f kHz span\n\nTap or drag the waterfall to tune"),
            ui_tr(sdr_mode_name(c->mode)), c->frequency_hz / 1e6, snapshot.sample_rate_hz / 1e3);
    else if (c->decode && state->content_type != CONTENT_TEXT)
    {
        content_status_t content;
        content_get_status(&content);
        if (state->content_type == CONTENT_AUDIO)
            ui_label_set_text_fmt(
                text, ui_tr("Codec2 700C\nDecoded: %lu frames\nCRC errors: %lu\n\nOpen the PSK Modem app for voice controls."),
                (unsigned long)content.decoded_frames, (unsigned long)content.voice_crc_errors);
        else
            ui_label_set_text_fmt(text, ui_tr("Image / %lu of 96 rows\n\nOpen the PSK Modem app to view the image."),
                                  (unsigned long)content.image_rows);
    }
    else
        ui_label_set_text_fmt(text, "%s / %.3f MHz\n\n%s\n\n%s", ui_tr(sdr_mode_name(c->mode)), c->frequency_hz / 1e6,
                              c->decode ? psk_mode_name(state->selected_psk_mode) : ui_tr("Spectrum inspection"),
                              c->decode ? state->text : ui_tr("Enable Modem decode for USB / LSB digital reception."));
    bool scanning=c->mode==SDR_SCANNER;
    /* An edited scan range turns Pause/Resume into the primary Start button. */
    const bool start=scanning&&dirty;
    ui_label_set_text(record_label, replay_page?(snapshot.replaying?ui_tr("Stop SD replay"):ui_tr("Play SD file")):
        start?ui_tr("Start scan"):scanning?(c->enabled?ui_tr("Pause scan"):ui_tr("Resume scan")):
        snapshot.record_saving?ui_tr("Finalizing SD..."):snapshot.recording?ui_tr("Stop / save SD"):ui_tr("Capture to SD"));
    if(start!=record_primary){record_primary=start;ui_theme_button(record_button,start);}
    lv_obj_set_state(record_button,LV_STATE_DISABLED,!scanning && (dirty ||
        c->mode!=SDR_RECORD || !snapshot.streaming || snapshot.record_saving || !snapshot.sd.mounted || snapshot.replay_source));
    if(replay_page)lv_obj_set_state(record_button,LV_STATE_DISABLED,!snapshot.replaying&&
        (!snapshot.sd.mounted||!snapshot.sd.file_count||snapshot.sd.state!=SDR_SD_IDLE));
    lv_obj_set_state(sd_files,LV_STATE_DISABLED,snapshot.sd.state!=SDR_SD_IDLE);
    lv_obj_set_state(sd_mode,LV_STATE_DISABLED,snapshot.sd.state!=SDR_SD_IDLE);
    lv_obj_set_state(refresh_button,LV_STATE_DISABLED,snapshot.sd.state!=SDR_SD_IDLE);
    lv_obj_set_state(scan_peak_button,LV_STATE_DISABLED,dirty||!snapshot.scan_peak_hz);
    lv_bar_set_value(work_progress,replay_page?(snapshot.sd.replay_total?(uint64_t)snapshot.sd.replay_bytes*100/snapshot.sd.replay_total:0):
        scanning?snapshot.scan_coverage:0,LV_ANIM_OFF);
    uint32_t center = snapshot.view_center_hz, span = snapshot.sample_rate_hz;
    uint32_t dial = snapshot.active_frequency_hz, lo = 0, hi = 0;
    if (scanning) scan_window(&lo, &hi); /* The zoomed part of the scan range. */
    double left = scanning ? lo : center - span / 2.0, right = scanning ? hi : center + span / 2.0;
    if (!rf_dragging || rf_panning) {
        int cursor_x = right > left ? (int)llround((dial - left) * (cw - 1) / (right - left)) : cw / 2;
        if (cursor_x < 0) cursor_x = 0;
        if (cursor_x > cw - 2) cursor_x = cw - 2;
        lv_obj_set_x(rf_cursor, cursor_x);
        /* A zoomed scan hides the hop cursor instead of pinning it to an edge. */
        lv_obj_set_flag(rf_cursor, LV_OBJ_FLAG_HIDDEN, (!snapshot.streaming && !snapshot.replay_source &&
            !(scanning && snapshot.scan_coverage)) || (scanning && (dial < lo || dial > hi)));
    }
    /* Anchor each label to the plot, independent of proportional glyph widths.
     * The endpoints describe the displayed band boundaries, including scan.
     * Labels re-render on every set, so only touch them when the band moves. */
    if (left != axis_left || right != axis_right) {
        static const double at[] = {0, .5, 1, .25, .75};
        axis_left = left;
        axis_right = right;
        for (unsigned n = 0; n < 5; ++n)
            ui_label_set_text_fmt(axis_values[n], "%.3f", (left + (right - left) * at[n]) / 1e6);
    }
    /* A zoom, pan or resize redraws the scan from stored peaks without a new
     * hop; other modes simply wait for their next FFT row. */
    const bool fresh = !touching && sequence != snapshot.waterfall_sequence && snapshot.streaming;
    if (!scanning) plot_redraw = false;
    if (pixels && (fresh || (plot_redraw && snapshot.scan_coverage)))
    {
        if (fresh) sequence = snapshot.waterfall_sequence;
        const uint8_t *bins = scanning ? snapshot.scan : snapshot.fft;
        unsigned count = SDR_FFT_BINS;
        /* The floor follows the whole range, so zooming keeps the contrast; a
         * redraw reuses it instead of advancing the smoothing. */
        uint8_t floor = fresh || signal_floor_q8 < 0 ? ui_theme_signal_floor(bins, SDR_FFT_BINS, &signal_floor_q8)
                                                     : (uint8_t)(signal_floor_q8 / 256);
        if (scanning && scan_row) {
            sdr_service_scan_view(lo, hi, scan_row, (unsigned)cw);
            bins = scan_row;
            count = (unsigned)cw;
        }
        int plot = y(64);
        if (fresh)
            memmove(pixels + (size_t)(plot + 1) * cw, pixels + (size_t)plot * cw, (size_t)(ch - plot - 1) * cw * 2);
        memset(pixels, 0, (size_t)plot * cw * 2);
        for (int col = 0; col < cw; col++)
        {
            const unsigned first = (unsigned)col * count / cw, end = (unsigned)(col + 1) * count / cw;
            unsigned v = bins[first];
            /* Preserve narrow peaks when more bins than pixels share a column. */
            for (unsigned n = first + 1; n < end; ++n)
                if (bins[n] > v) v = bins[n];
            pixels[(size_t)plot * cw + col] = color(ui_theme_signal_level(v, floor));
            int h = (int)v * (plot - 2) / 255;
            for (int row = plot - 2; row > plot - 2 - h; row--)
                pixels[(size_t)row * cw + col] = 0x6DFC;
        }
        /* Older rows belong to another window: restart the history from now. */
        if (plot_redraw)
            for (int row = plot + 1; row < ch; ++row)
                memcpy(pixels + (size_t)row * cw, pixels + (size_t)plot * cw, (size_t)cw * 2);
        plot_redraw = false;
        lv_obj_invalidate(canvas);
    }
}
