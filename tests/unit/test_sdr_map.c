/* Map projection, tile coverage, drawing guards and CN presets. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "adsb.h"
#include "sdr_map.h"
#include "sdr_presets.h"

#define W 452
#define H 340

static void check_projection(void)
{
    sdr_map_view_t v = {0, 0, 2};
    int x, y;
    assert(sdr_map_project(&v, W, H, 0, 0, &x, &y) && x == W / 2 && y == H / 2);
    /* Zoom 2 is a 1024 px world: 45 degrees of longitude is 128 px. */
    assert(sdr_map_project(&v, W, H, 0, 45, &x, &y) && x == W / 2 + 128 && y == H / 2);
    /* Web Mercator stretches latitude: 45 N sits at y = 368.4 in that world. */
    assert(sdr_map_project(&v, W, H, 45, 0, &x, &y) && x == W / 2 && abs(y - (H / 2 - 144)) <= 1);
    assert(!sdr_map_project(&v, W, H, NAN, 0, &x, &y));
    assert(!sdr_map_project(&v, W, H, 95, 0, &x, &y));
    v = (sdr_map_view_t){22.60, 114.05, 10};
    assert(fabs(sdr_map_meters_per_pixel(&v) - 141.2) < 1);
}

static void check_fit_zoom_pan(void)
{
    sdr_map_view_t v = {35, 105, 5};
    int x, y;
    adsb_aircraft_t a[3] = {{.has_position = true, .latitude = 10, .longitude = 179, .last_position_ms = 1000},
                            {.has_position = true, .latitude = 11, .longitude = -179},
                            {.latitude = -80, .longitude = 0}};
    sdr_map_fit(&v, W, H, a, 3);
    assert(fabs(fabs(v.longitude) - 180) < 1e-9 && v.zoom >= 6);
    assert(sdr_map_project(&v, W, H, 10, 179, &x, &y));
    assert(sdr_map_project(&v, W, H, 11, -179, &x, &y));
    assert(adsb_aircraft_position_fresh(a, 16000));
    assert(!adsb_aircraft_position_fresh(a, 16001));
    assert(!adsb_aircraft_position_fresh(a, 999));
    assert(!adsb_aircraft_position_fresh(a + 2, 1000));
    sdr_map_fit(&v, W, H, a, 1);
    assert(v.zoom == 11 && fabs(v.latitude - 10) < 1e-9);
    sdr_map_zoom(&v, 100);
    assert(v.zoom == SDR_MAP_MAX_ZOOM);
    sdr_map_zoom(&v, -100);
    assert(v.zoom == SDR_MAP_MIN_ZOOM);
    v = (sdr_map_view_t){30, 179.9, 8};
    const sdr_map_view_t before = v;
    sdr_map_pan(&v, 200, 100);
    assert(v.longitude < 0 && v.latitude < before.latitude);
    assert(sdr_map_project(&v, W, H, before.latitude, before.longitude, &x, &y));
    assert(abs(x - (W / 2 - 200)) <= 1 && abs(y - (H / 2 - 100)) <= 1);
}

static void check_tiles(void)
{
    sdr_map_tile_t t[24];
    for (int zoom = SDR_MAP_MIN_ZOOM; zoom <= SDR_MAP_MAX_ZOOM; ++zoom)
        for (double lon = -180; lon <= 180; lon += 45) {
            const sdr_map_view_t v = {22.6, lon, zoom};
            const unsigned n = sdr_map_tiles(&v, W, H, t, 24);
            assert(n >= 2 && n <= 9);
            long covered = 0;
            for (unsigned i = 0; i < n; ++i) {
                assert(t[i].zoom == zoom && t[i].x < (1u << zoom) && t[i].y < (1u << zoom));
                const int x0 = t[i].left < 0 ? 0 : t[i].left, y0 = t[i].top < 0 ? 0 : t[i].top;
                const int x1 = t[i].left + SDR_MAP_TILE > W ? W : t[i].left + SDR_MAP_TILE;
                const int y1 = t[i].top + SDR_MAP_TILE > H ? H : t[i].top + SDR_MAP_TILE;
                assert(x1 > x0 && y1 > y0);
                covered += (long)(x1 - x0) * (y1 - y0);
            }
            assert(covered == (long)W * H); /* no gap and no overlap */
        }
    /* The Shenzhen tile every XYZ service agrees on. */
    const sdr_map_view_t city = {22.5431, 114.0579, 10};
    bool found = false;
    const unsigned n = sdr_map_tiles(&city, W, H, t, 24);
    for (unsigned i = 0; i < n; ++i)
        found |= t[i].x == 836 && t[i].y == 446 && t[i].left <= W / 2 && t[i].left + 256 > W / 2;
    assert(found);
}

static void check_drawing(void)
{
    uint16_t *buf = malloc((W * H + 2) * sizeof(*buf));
    uint16_t *tile = malloc(SDR_MAP_TILE * SDR_MAP_TILE * sizeof(*tile));
    assert(buf && tile);
    for (int i = 0; i < SDR_MAP_TILE * SDR_MAP_TILE; ++i) tile[i] = 0xABCD;
    buf[0] = 0x1234;
    buf[W * H + 1] = 0x5678;
    sdr_map_clear(buf + 1, W, H);
    const int places[] = {-300, -256, -255, -1, 0, 100, 339, 340, 451, 452, 900};
    for (unsigned i = 0; i < sizeof(places) / sizeof(places[0]); ++i)
        for (unsigned j = 0; j < sizeof(places) / sizeof(places[0]); ++j) {
            sdr_map_blit(buf + 1, W, H, places[i], places[j], tile);
            sdr_map_marker(buf + 1, W, H, places[i], places[j], (float)(i * 37), j & 1);
        }
    assert(buf[0] == 0x1234 && buf[W * H + 1] == 0x5678);
    sdr_map_clear(buf + 1, W, H);
    sdr_map_blit(buf + 1, W, H, -10, -20, tile);
    assert(buf[1] == 0xABCD && buf[1 + 245] == 0xABCD && buf[1 + 246] != 0xABCD);
    assert(buf[1 + 235 * W] == 0xABCD && buf[1 + 236 * W] != 0xABCD);
    free(tile);
    free(buf);
}

static void check_presets(void)
{
    sdr_config_t c = {.enabled = true, .decode = true, .monitor = true, .converter_hz = 125000000, .volume = 35};
    char error[128];
    assert(sdr_cn_preset_count == 5);
    for (unsigned n = 0; n < sdr_cn_preset_count; n++) {
        c.enabled = false;
        assert(sdr_preset_apply(n, &c));
        assert(sdr_config_validate(&c, error, sizeof(error)));
        assert(c.enabled && !c.decode && !c.monitor && c.frontend == SDR_TUNER);
        assert(c.frequency_hz >= c.scan_start_hz && c.frequency_hz <= c.scan_stop_hz);
    }
    assert(!sdr_preset_apply(5, &c));
}

int main(void)
{
    check_projection();
    check_fit_zoom_pan();
    check_tiles();
    check_drawing();
    check_presets();
    puts("PASS map: Mercator projection, fit/zoom/pan, tile coverage, clipping guards; five CN presets");
    return 0;
}
