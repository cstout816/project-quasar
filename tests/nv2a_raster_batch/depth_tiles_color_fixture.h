#ifndef DEPTH_TILES_COLOR_FIXTURE_H
#define DEPTH_TILES_COLOR_FIXTURE_H
#include <stdint.h>

#include "nv2a_depth_tiles.h"

static const Nv2aTexturedTriangleAttributes fixture_attributes[3] = {
    {{{1,.75f,.5f,1}, {.5f,1,.75f,1}, {.75f,.5f,1,1}},
     {{-.5f,0,1,1}, {1.5f,0,.5f,.5f}, {0,1.5f,.5f,.5f}},
     {{0,.125f,0}, {.0625f,0,.125f}, {0,.25f,.0625f}}, {.25f,.5f,.75f}},
    {{{.5f,1,.5f,1}, {1,1,.5f,1}, {.5f,.5f,1,1}},
     {{0,0,1,1}, {0,2,1,1}, {2,2,1,1}},
     {{.25f,0,0}, {0,.125f,0}, {0,0,.0625f}}, {.75f,.375f,.125f}},
    {{{1,1,1,1}, {1,1,1,1}, {1,1,1,1}},
     {{0,0,1,1}, {2,0,1,1}, {0,2,1,1}}},
};
static const uint32_t fixture_texture[4] = {0xFF1155AA, 0xDD336699, 0xBBEEF044, 0x99DD8822};
/* First block has four opaque colors. The second has transparent selector 3. */
static const uint32_t fixture_dxt1[4] = {0x001FF800, 0xE4394EE4, 0x07E0001F, 0x1BE4F930};
#define FIXTURE_FOG_COLOR 0x00324719u
#define FIXTURE_FOG_FACTOR 0xFF1F2121u
void set_depth_color_fixture(uint32_t *color, uint32_t stride, int linear, int dxt1, int fog);
void get_depth_color_counts(uint64_t *pixels, uint64_t *depth_fail, uint32_t *max_rgb);

#endif
