#include "terrain.h"

#include <math.h>
#include <string.h>

#define TAU 6.28318530718f

typedef struct {
    uint8_t stone[MAX_WATER_TILES];
    int w, h;
    float size;  // height of the world in tiles; everything below is measured in it
} Map;

// Deciding for each tile with a formula keeps the shapes the same at every size
typedef bool (*Shape)(float x, float y, float width, const float *numbers);

static void carve(Map *m, Shape shape, const float *numbers) {
    for (int y = 0; y < m->h; y++)
        for (int x = 0; x < m->w; x++)
            m->stone[y * m->w + x] |= shape((x + 0.5f) / m->size, (y + 0.5f) / m->size, m->w / m->size, numbers);
}

// A wall around the middle with evenly spaced gaps: radius, number of gaps, width of a gap, turn
static bool ring(float x, float y, float width, const float *n) {
    float dx = x - width / 2, dy = y - 0.5f;
    if (fabsf(sqrtf(dx * dx + dy * dy) - n[0]) > 0.0125f) return false;
    float turn = atan2f(dy, dx) / TAU * n[1] + n[3];
    return fabsf(turn - roundf(turn)) * TAU * n[0] / n[1] > n[2] / 2;
}

// A lump: x from the middle, y, radius
static bool rock(float x, float y, float width, const float *n) {
    float dx = x - width / 2 - n[0], dy = y - n[1], a = atan2f(dy, dx);
    return sqrtf(dx * dx + dy * dy) < n[2] * (1 + 0.18f * sinf(3 * a + 20 * n[0]) + 0.1f * sinf(5 * a + 30 * n[1]));
}

// Hills on the floor. Whole waves, so they continue across the edge.
static bool hills(float x, float y, float width, const float *n) {
    (void)n;
    float a = x / width * TAU;
    return 1 - y < 0.05f + 0.035f * sinf(3 * a + 1) + 0.03f * sinf(7 * a);
}

// A pillar with a flat top: x from the middle, y of the top, half width of the top
static bool table(float x, float y, float width, const float *n) {
    float dx = fabsf(x - width / 2 - n[0]), under = y - n[1];
    return under > 0 && dx < (under < 0.025f ? n[2] : 0.02f + 0.04f * under);
}

void terrain_build(Sim *s, TerrainKind terrain) {
    static Map m;
    memset(m.stone, 0, sizeof m.stone);
    m.w = s->water_w;
    m.h = s->water_h;
    m.size = (float)m.h;
    if (terrain == TERRAIN_MAP && s->params.world == WORLD_FLAT) {
        // Two broken rings around the light, and rocks in the dim corners
        carve(&m, ring, (float[]){0.2f, 5, 0.08f, 0.25f});
        carve(&m, ring, (float[]){0.38f, 8, 0.09f, 0});
        static const float ROCKS[][3] = {{-0.62f, 0.2f, 0.06f}, {-0.68f, 0.55f, 0.045f}, {-0.55f, 0.83f, 0.07f},
                                         {0.6f, 0.16f, 0.05f},  {0.66f, 0.48f, 0.065f},  {0.58f, 0.84f, 0.05f}};
        for (int i = 0; i < (int)(sizeof ROCKS / sizeof ROCKS[0]); i++) carve(&m, rock, ROCKS[i]);
    } else if (terrain == TERRAIN_MAP) {
        carve(&m, hills, NULL);
        carve(&m, table, (float[]){-0.42f, 0.4f, 0.13f});
        carve(&m, table, (float[]){0.2f, 0.28f, 0.09f});
        carve(&m, table, (float[]){0.58f, 0.6f, 0.15f});
    }
    sim_set_stone(s, m.stone);
}
