#pragma once
#include "adsb.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Web Mercator view over 256 px XYZ tiles. One tile pixel is one screen pixel,
 * so map lettering is never resampled. Portable: no allocation or I/O. */
#define SDR_MAP_TILE 256
#define SDR_MAP_MIN_ZOOM 2
#define SDR_MAP_MAX_ZOOM 18

typedef struct
{
    double latitude, longitude;
    int zoom;
} sdr_map_view_t;

typedef struct
{
    uint8_t zoom;
    uint32_t x, y;
    int left, top; /* canvas position of the tile's top-left pixel */
} sdr_map_tile_t;

double sdr_map_meters_per_pixel(const sdr_map_view_t *view);
/* True when the position falls inside the width x height canvas. */
bool sdr_map_project(const sdr_map_view_t *view, int width, int height, double latitude, double longitude, int *x,
                     int *y);
/* Centre on the positioned aircraft at the closest zoom that shows them all. */
void sdr_map_fit(sdr_map_view_t *view, int width, int height, const adsb_aircraft_t *aircraft, size_t count);
void sdr_map_zoom(sdr_map_view_t *view, int steps);
/* Move the view centre by a distance in screen pixels. */
void sdr_map_pan(sdr_map_view_t *view, int dx, int dy);
/* List the tiles that cover the canvas; returns how many were written. */
unsigned sdr_map_tiles(const sdr_map_view_t *view, int width, int height, sdr_map_tile_t *tiles, unsigned max);

/* Drawing into a caller-owned, tightly packed RGB565 canvas. All calls clip. */
void sdr_map_clear(uint16_t *pixels, int width, int height);
void sdr_map_blit(uint16_t *pixels, int width, int height, int left, int top, const uint16_t *tile);
void sdr_map_marker(uint16_t *pixels, int width, int height, int x, int y, float heading, bool selected);
