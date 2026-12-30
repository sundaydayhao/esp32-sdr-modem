#include "sdr_map.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.141592653589793
#define MERCATOR_LIMIT 85.05112878 /* latitude where the square world map ends */

static double wrap(double n)
{
    n = fmod(n + 180, 360);
    if (n < 0)
        n += 360;
    return n - 180;
}
static double clamp(double n, double lo, double hi)
{
    return fmin(hi, fmax(lo, n));
}
/* Position in a world that is one unit wide and tall, origin north-west. */
static double world_x(double longitude)
{
    return (wrap(longitude) + 180) / 360;
}
static double world_y(double latitude)
{
    const double s = sin(clamp(latitude, -MERCATOR_LIMIT, MERCATOR_LIMIT) * PI / 180);
    return .5 - log((1 + s) / (1 - s)) / (4 * PI);
}
static double world_latitude(double y)
{
    return atan(sinh(PI * (1 - 2 * y))) * 180 / PI;
}
static double world_pixels(int zoom)
{
    return (double)SDR_MAP_TILE * (double)(1u << zoom);
}
static bool usable(const sdr_map_view_t *v)
{
    return v && isfinite(v->latitude) && isfinite(v->longitude) && v->zoom >= SDR_MAP_MIN_ZOOM &&
           v->zoom <= SDR_MAP_MAX_ZOOM;
}

double sdr_map_meters_per_pixel(const sdr_map_view_t *v)
{
    return usable(v) ? 40075016.686 * cos(v->latitude * PI / 180) / world_pixels(v->zoom) : 0;
}

/* World pixel shown at the canvas's top-left corner. Whole pixels, so tiles and
 * markers move together. */
static void origin(const sdr_map_view_t *v, int width, int height, long *x, long *y)
{
    const double size = world_pixels(v->zoom);
    *x = lround(world_x(v->longitude) * size) - width / 2;
    *y = lround(world_y(v->latitude) * size) - height / 2;
}

bool sdr_map_project(const sdr_map_view_t *v, int w, int h, double lat, double lon, int *x, int *y)
{
    if (!usable(v) || !x || !y || w < 1 || h < 1 || !isfinite(lat) || !isfinite(lon) || fabs(lat) > 90 ||
        fabs(lon) > 180)
        return false;
    const double size = world_pixels(v->zoom);
    long left, top;
    origin(v, w, h, &left, &top);
    /* Take the shorter way round, so the date line is not a seam. */
    double dx = world_x(lon) * size - (left + w / 2);
    dx -= size * floor(dx / size + .5);
    *x = (int)lround(dx) + w / 2;
    *y = (int)(lround(world_y(lat) * size) - top);
    return *x >= 0 && *x < w && *y >= 0 && *y < h;
}

void sdr_map_zoom(sdr_map_view_t *v, int steps)
{
    if (!v)
        return;
    const int zoom = v->zoom + steps;
    v->zoom = zoom < SDR_MAP_MIN_ZOOM ? SDR_MAP_MIN_ZOOM : zoom > SDR_MAP_MAX_ZOOM ? SDR_MAP_MAX_ZOOM : zoom;
    v->latitude = clamp(v->latitude, -MERCATOR_LIMIT, MERCATOR_LIMIT);
    v->longitude = wrap(v->longitude);
}

void sdr_map_pan(sdr_map_view_t *v, int dx, int dy)
{
    if (!usable(v))
        return;
    const double size = world_pixels(v->zoom);
    v->longitude = wrap(v->longitude + dx * 360 / size);
    v->latitude = world_latitude(clamp(world_y(v->latitude) + dy / size, 0, 1));
}

void sdr_map_fit(sdr_map_view_t *v, int w, int h, const adsb_aircraft_t *a, size_t count)
{
    bool first = true;
    double ref = 0, west = 0, east = 0, south = 0, north = 0;
    if (!v || w < 1 || h < 1)
        return;
    for (size_t n = 0; n < count; n++)
        if (a[n].has_position && isfinite(a[n].latitude) && isfinite(a[n].longitude) && fabs(a[n].latitude) <= 90 &&
            fabs(a[n].longitude) <= 180)
        {
            if (first)
            {
                ref = a[n].longitude;
                south = north = a[n].latitude;
                first = false;
            }
            const double d = wrap(a[n].longitude - ref);
            west = fmin(west, d);
            east = fmax(east, d);
            south = fmin(south, a[n].latitude);
            north = fmax(north, a[n].latitude);
        }
    if (first)
        return;
    const double wide = (east - west) / 360, tall = world_y(south) - world_y(north);
    v->longitude = wrap(ref + (west + east) / 2);
    v->latitude = world_latitude((world_y(south) + world_y(north)) / 2);
    /* A lone aircraft gets a city-sized view; markers keep a margin. */
    v->zoom = 11;
    while (v->zoom > SDR_MAP_MIN_ZOOM &&
           (wide * world_pixels(v->zoom) > w * .75 || tall * world_pixels(v->zoom) > h * .75))
        --v->zoom;
}

unsigned sdr_map_tiles(const sdr_map_view_t *v, int w, int h, sdr_map_tile_t *tiles, unsigned max)
{
    if (!usable(v) || !tiles || w < 1 || h < 1)
        return 0;
    const long across = 1L << v->zoom;
    long left, top;
    origin(v, w, h, &left, &top);
    const long first_x = (long)floor((double)left / SDR_MAP_TILE), first_y = (long)floor((double)top / SDR_MAP_TILE);
    unsigned count = 0;
    for (long ty = first_y; ty * SDR_MAP_TILE < top + h; ++ty)
    {
        if (ty < 0 || ty >= across)
            continue; /* nothing lies beyond the poles */
        for (long tx = first_x; tx * SDR_MAP_TILE < left + w && count < max; ++tx)
            tiles[count++] = (sdr_map_tile_t){.zoom = (uint8_t)v->zoom,
                                              .x = (uint32_t)(((tx % across) + across) % across),
                                              .y = (uint32_t)ty,
                                              .left = (int)(tx * SDR_MAP_TILE - left),
                                              .top = (int)(ty * SDR_MAP_TILE - top)};
    }
    return count;
}

void sdr_map_clear(uint16_t *p, int w, int h)
{
    if (!p || w < 1 || h < 1)
        return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            p[y * w + x] = x % 64 && y % 64 ? 0x08E3 : 0x1926;
}

void sdr_map_blit(uint16_t *p, int w, int h, int left, int top, const uint16_t *tile)
{
    if (!p || !tile || w < 1 || h < 1)
        return;
    const int x0 = left < 0 ? -left : 0, y0 = top < 0 ? -top : 0;
    const int x1 = w - left < SDR_MAP_TILE ? w - left : SDR_MAP_TILE;
    const int y1 = h - top < SDR_MAP_TILE ? h - top : SDR_MAP_TILE;
    if (x0 >= x1)
        return;
    for (int y = y0; y < y1; y++)
        memcpy(p + (size_t)(top + y) * w + left + x0, tile + y * SDR_MAP_TILE + x0, (size_t)(x1 - x0) * 2);
}

static void line(uint16_t *p, int w, int h, int x, int y, int ex, int ey, uint16_t color)
{
    int dx = abs(ex - x), sx = x < ex ? 1 : -1, dy = -abs(ey - y), sy = y < ey ? 1 : -1, err = dx + dy;
    for (;;)
    {
        if (x >= 0 && x < w && y >= 0 && y < h)
            p[y * w + x] = color;
        if (x == ex && y == ey)
            break;
        const int e = 2 * err;
        if (e >= dy)
        {
            err += dy;
            x += sx;
        }
        if (e <= dx)
        {
            err += dx;
            y += sy;
        }
    }
}

/* Filled arrow with a dark rim, readable on light map tiles. */
void sdr_map_marker(uint16_t *p, int w, int h, int x, int y, float heading, bool selected)
{
    if (!p || !isfinite(heading) || x < -16 || y < -16 || x >= w + 16 || y >= h + 16)
        return;
    const double a = heading * PI / 180;
    const double angles[] = {a, a + 2.5, a - 2.5};
    int px[3], py[3];
    for (unsigned n = 0; n < 3; n++)
    {
        px[n] = x + (int)lround(sin(angles[n]) * 10);
        py[n] = y - (int)lround(cos(angles[n]) * 10);
    }
    const uint16_t fill = selected ? 0xFD20 : 0x059F;
    for (unsigned step = 0; step <= 24; step++)
        line(p, w, h, px[0], py[0], px[1] + (px[2] - px[1]) * (int)step / 24, py[1] + (py[2] - py[1]) * (int)step / 24,
             fill);
    for (unsigned n = 0; n < 3; n++)
        line(p, w, h, px[n], py[n], px[(n + 1) % 3], py[(n + 1) % 3], 0x0000);
}
