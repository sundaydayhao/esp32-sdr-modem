#pragma once
#include <stdint.h>
#include "esp_err.h"
#include "sdr_map.h"

/* Online XYZ map tiles: downloaded over HTTPS, cached in PSRAM for this boot. */
typedef enum
{
    MAP_TILES_READY,   /* every visible tile is on the canvas */
    MAP_TILES_LOADING, /* downloads in progress */
    MAP_TILES_OFFLINE, /* no uplink, so missing tiles cannot be fetched */
    MAP_TILES_ERROR,   /* the tile server refused or the reply was unusable */
} map_tiles_state_t;

esp_err_t map_tiles_start(void);
/* Blit the cached tiles under the view and request the missing ones. Never
 * blocks on the network; call again to pick up what has arrived. */
map_tiles_state_t map_tiles_draw(uint16_t *pixels, int width, int height, const sdr_map_view_t *view);
/* Credit line that must stay visible on the map. */
const char *map_tiles_attribution(void);
