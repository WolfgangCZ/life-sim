#include "terrain.h"

#include "random.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TAU 6.28318530718f

const TerrainText TERRAINS[TERRAIN_KIND_COUNT] = {
    [TERRAIN_OPEN] = {"Open", "No stone"},
    [TERRAIN_MAP] = {"Map", "A ready-made map of stone"},
    [TERRAIN_WILD] = {"Wild", "Random rocks and currents, new each time"},
    [TERRAIN_SEAS] = {"Seas", "Six seas, rich and poor, narrow doors"},
    [TERRAIN_RIVER] = {"River", "A fast river with islands, calm banks"},
    [TERRAIN_OASES] = {"Oases", "Small bright lights far apart in the dark"},
    [TERRAIN_CAVES] = {"Caves", "A bright hall, dark tunnels to both sides"},
    [TERRAIN_WHIRLS] = {"Whirls", "Four whirlpools, a light in the eye of each"},
    [TERRAIN_MAZE] = {"Maze", "A maze with a few lights, new each time"}};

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

// --- Wild -----------------------------------------------------------------
static float corner(uint32_t seed, int x, int y) { return (float)(mix(((uint64_t)seed << 32) ^ mix((uint64_t)(y * 4096 + x + 1))) >> 40) / 16777216.0f; }

// Smooth random bumps, from 0 to 1. There are across of them from side to side, so they continue across the edge.
static float bumps(uint32_t seed, float x, float y, int across) {
    int left = (int)floorf(x), top = (int)floorf(y), x0 = ((left % across) + across) % across, x1 = (x0 + 1) % across;
    float fx = x - left, fy = y - top;
    fx *= fx * (3 - 2 * fx);
    fy *= fy * (3 - 2 * fy);
    float above = corner(seed, x0, top) + (corner(seed, x1, top) - corner(seed, x0, top)) * fx;
    float below = corner(seed, x0, top + 1) + (corner(seed, x1, top + 1) - corner(seed, x0, top + 1)) * fx;
    return above + (below - above) * fy;
}

static int by_height(const void *a, const void *b) { return (*(const float *)a > *(const float *)b) - (*(const float *)a < *(const float *)b); }

// A landscape of large and small bumps, of which only the highest places rise out of the water. Around each light it is lower.
static void grow_rocks(Map *m, uint32_t seed, const Sim *s) {
    static const float STONE_SHARE = 0.15f;
    static float height[MAX_WATER_TILES], sorted[MAX_WATER_TILES];
    int tiles = m->w * m->h;
    for (int i = 0; i < tiles; i++) {
        float x = (i % m->w + 0.5f) / m->w, y = (i / m->w + 0.5f) / m->size, sum = 0, weight = 1;
        for (int n = 0, across = (int)ceilf(5 * m->w / m->size); n < 4; n++, across *= 2, weight *= 0.5f)
            sum += weight * bumps(seed + n, x * across, y * across * m->size / m->w, across);
        float lower = 0;
        for (int l = 0; l < s->params.light_count && s->params.world == WORLD_FLAT; l++) {
            const Light *light = &s->params.lights[l];
            float dx = wrap_delta(x * s->width - light->x, s->width) / s->height, dy = y - light->y / s->height;
            lower = fmaxf(lower, 1 - sqrtf(dx * dx + dy * dy) / (0.35f * light->reach));
        }
        height[i] = sorted[i] = sum - 0.9f * lower;
    }
    qsort(sorted, tiles, sizeof sorted[0], by_height);
    for (int i = 0; i < tiles; i++) m->stone[i] = height[i] > sorted[(int)(tiles * (1 - STONE_SHARE))];
}

// --- Scenarios ------------------------------------------------------------
// Positions are shares of the width and the height, so that everything fits into any world

static void block(Map *m, float x0, float y0, float x1, float y1, bool stone) {  // at least one tile thick
    int left = (int)(x0 * m->w + 0.5f), top = (int)(y0 * m->h + 0.5f), right = (int)(x1 * m->w + 0.5f), bottom = (int)(y1 * m->h + 0.5f);
    if (left > m->w - 1) left = m->w - 1;
    if (top > m->h - 1) top = m->h - 1;
    for (int y = top; y < m->h && (y < bottom || y == top); y++)
        for (int x = left; x < m->w && (x < right || x == left); x++) m->stone[y * m->w + x] = stone;
}

static void boulder(Map *m, float x, float y, float radius) { carve(m, rock, (float[]){(x - 0.5f) * m->w / m->size, y, radius * fminf(1, m->w / m->size)}); }

typedef struct { float x, y, strength, reach; } Lamp;  // a round light; place as a share of the world

static void lights(Sim *s, Map *m, const Lamp *shares, int count) {  // never in stone
    s->params.light_count = count;
    for (int i = 0; i < count; i++) {
        s->params.lights[i] = (Light){.x = shares[i].x * s->width, .y = shares[i].y * s->height, .strength = shares[i].strength, .reach = shares[i].reach};
        m->stone[(int)(shares[i].y * m->h) * m->w + (int)(shares[i].x * m->w)] = 0;
    }
}

// A warm place: x and y as shares of the world, the radius as a share of its shorter side
static void warm(Sim *s, float x, float y, float radius, float strength) {
    if (s->params.heat_spot_count == MAX_HEAT_SPOTS) return;
    s->params.heat_spots[s->params.heat_spot_count++] = (HeatSpot){x * s->width, y * s->height, radius * fminf(s->width, s->height), strength};
}

// Life can hardly get from one sea to the next, so each goes its own way. Two dim seas have a warm spring instead.
static void build_seas(Sim *s, Map *m) {
    float half_door = 1.5f / m->w;
    block(m, 0, 0.5f, 1, 0.5f, true);
    for (int i = 0; i < 3; i++) {
        block(m, i / 3.0f, 0, i / 3.0f, 1, true);
        block(m, (i + 0.5f) / 3 - half_door, 0.5f, (i + 0.5f) / 3 + half_door, 0.5f, false);
        for (int k = 0; k < 2; k++) block(m, i / 3.0f, k * 0.5f + 0.25f - 1.5f / m->h, i / 3.0f, k * 0.5f + 0.25f + 1.5f / m->h, false);
    }
    lights(s, m, (Lamp[]){{1 / 6.0f, 0.3f, 1.2f, 0.4f}, {0.5f, 0.2f, 0.5f, 0.4f}, {5 / 6.0f, 0.3f, 0.9f, 0.25f},
                        {1 / 6.0f, 0.7f, 0.6f, 0.25f}, {0.5f, 0.8f, 1, 0.4f}, {5 / 6.0f, 0.7f, 0.4f, 0.6f}}, 6);
    warm(s, 0.5f, 0.38f, 0.1f, 1);
    warm(s, 5 / 6.0f, 0.9f, 0.1f, 1);
}

// All around the world. What cannot hold on drifts past light and dark.
static void build_river(Sim *s, Map *m) {
    static const float ISLANDS[][3] = {{0.12f, 0.47f, 0.035f}, {0.36f, 0.55f, 0.05f}, {0.6f, 0.46f, 0.04f}, {0.85f, 0.54f, 0.045f},
                                       {0.24f, 0.25f, 0.06f}, {0.74f, 0.27f, 0.05f}, {0.02f, 0.76f, 0.06f}, {0.5f, 0.78f, 0.05f}};
    for (int i = 0; i < (int)(sizeof ISLANDS / sizeof ISLANDS[0]); i++) boulder(m, ISLANDS[i][0], ISLANDS[i][1], ISLANDS[i][2]);
    for (int i = 0; i < 4; i++) sim_add_current(s, i / 4.0f * s->width, 0.5f * s->height, (i + 1) / 4.0f * s->width, 0.5f * s->height, 0.09f * s->height, 5);
    lights(s, m, (Lamp[]){{0.1f, 0.15f, 1, 0.45f}, {0.5f, 0.2f, 0.8f, 0.35f}, {0.25f, 0.83f, 0.8f, 0.35f}, {0.75f, 0.82f, 1, 0.45f}}, 4);
    warm(s, 0.6f, 0.52f, 0.09f, 1);   // in the river, beside an island
    warm(s, 0.92f, 0.2f, 0.09f, 1);   // on a calm bank in the dark
}

// Between them there is only what drifts there
static void build_oases(Sim *s, Map *m, uint32_t seed) {
    terrain_new_currents(s, seed);
    s->params.flow = 2;
    static const Lamp OASES[] = {{0.12f, 0.2f, 2.0f, 0.27f}, {0.45f, 0.12f, 1.7f, 0.21f}, {0.8f, 0.25f, 2.2f, 0.24f},
                                  {0.28f, 0.62f, 2.2f, 0.24f}, {0.6f, 0.58f, 1.7f, 0.3f}, {0.9f, 0.75f, 2.0f, 0.21f}, {0.5f, 0.9f, 2.0f, 0.24f}};
    int count = (int)(sizeof OASES / sizeof OASES[0]);
    for (int i = 0; i < count; i++) boulder(m, OASES[i].x + 0.07f * m->size / m->w, OASES[i].y + 0.07f, 0.03f);
    lights(s, m, OASES, count);
    // Warm places in the dark between them
    warm(s, 0.3f, 0.36f, 0.09f, 1);
    warm(s, 0.72f, 0.4f, 0.09f, 1);
    warm(s, 0.12f, 0.88f, 0.09f, 1);
}

// Light for leaves only in the middle. The current takes what dies there into the dark, and two tunnels hide a faint light.
static void build_caves(Sim *s, Map *m) {
    block(m, 0, 0, 0, 1, true);
    for (int i = 1; i < 6; i++) {
        block(m, 0, i / 6.0f, 0.34f, i / 6.0f, true);
        block(m, 0.66f, i / 6.0f, 1, i / 6.0f, true);
    }
    sim_add_current(s, 0.5f * s->width, 0.95f * s->height, 0.5f * s->width, 0.05f * s->height, 0.08f * s->height, 5);
    lights(s, m, (Lamp[]){{0.5f, 0.35f, 1.2f, 0.4f}, {0.5f, 0.7f, 1, 0.35f}, {0.06f, 0.25f, 0.5f, 0.15f}, {0.94f, 0.75f, 0.5f, 0.15f}}, 4);
    warm(s, 0.5f, 0.95f, 0.12f, 1);    // where the current rises, like a vent
    warm(s, 0.06f, 0.58f, 0.075f, 1);   // the ends of two dark tunnels
    warm(s, 0.94f, 0.08f, 0.075f, 1);
}

// Neighbours turn opposite ways, so their streams run together where they meet
static void build_whirls(Sim *s, Map *m) {
    float radius = 0.17f * fminf(s->width, s->height);
    for (int i = 0; i < 4; i++) {
        float x = (i % 2 ? 0.75f : 0.25f) * s->width, y = (i / 2 ? 0.75f : 0.25f) * s->height, way = i == 1 || i == 2 ? -1.0f : 1.0f;
        sim_add_whirl(s, x, y, 1.4f * radius, way * 2);  // fastest at 0.7 of that. Faster ones throw everything out of the light in the eye
    }
    boulder(m, 0.5f, 0.5f, 0.06f);
    boulder(m, 0.02f, 0.5f, 0.05f);
    warm(s, 0.5f, 0.5f, 0.18f, 1);  // around the rocks where the whirls meet
    warm(s, 0.02f, 0.5f, 0.15f, 1);
    lights(s, m, (Lamp[]){{0.25f, 0.25f, 1.8f, 0.45f}, {0.75f, 0.25f, 1.2f, 0.45f}, {0.25f, 0.75f, 1.2f, 0.45f}, {0.75f, 0.75f, 1.8f, 0.45f}}, 4);
}

// Walks at random to rooms that were not visited yet, and opens the walls on its way
static void build_maze(Sim *s, Map *m, uint32_t seed) {
    enum { ROOM = 10, MOST = MAX_WATER_TILES / (ROOM * ROOM) + 1024 };  // in tiles, with its wall
    static bool visited[MOST];
    static int path[MOST];
    uint64_t rng = seed;
    int columns = m->w / ROOM > 1 ? m->w / ROOM : 1, rows = m->h / ROOM > 1 ? m->h / ROOM : 1, length = 1;
    memset(visited, 0, sizeof visited);
    for (int i = 0; i < columns; i++) block(m, (float)i / columns, 0, (float)i / columns, 1, true);
    for (int i = 1; i < rows; i++) block(m, 0, (float)i / rows, 1, (float)i / rows, true);
    path[0] = 0;
    visited[0] = true;
    while (length > 0) {
        int x = path[length - 1] % columns, y = path[length - 1] / columns, start = rnd_int(&rng, 4), side = -1, next = 0;
        for (int k = 0; k < 4 && side < 0; k++) {
            int to_x = (x + DX[(start + k) % 4] + columns) % columns, to_y = y + DY[(start + k) % 4];
            if (to_y < 0 || to_y >= rows) continue;
            next = to_y * columns + to_x;
            if (!visited[next] || rnd_int(&rng, 16) == 0) side = (start + k) % 4;  // sometimes a second way, so there are rounds
        }
        if (side < 0) {
            length--;
            continue;
        }
        // The wall belongs to the room on its right, or below it
        int wall_x = side == 0 ? (x + 1) % columns : x, wall_y = side == 1 ? y + 1 : y;
        float inset_x = 1.5f / m->w, inset_y = 1.5f / m->h;
        if (side % 2 == 0) block(m, (float)wall_x / columns, (float)y / rows + inset_y, (float)wall_x / columns, (float)(y + 1) / rows - 0.5f / m->h, false);
        else block(m, (float)x / columns + inset_x, (float)wall_y / rows, (float)(x + 1) / columns - 0.5f / m->w, (float)wall_y / rows, false);
        if (visited[next]) continue;
        visited[next] = true;
        path[length++] = next;
    }
    sim_set_stone(s, m->stone);
    terrain_new_lights(s, seed);
    terrain_new_heat(s, seed);
}

static Map *empty_map(const Sim *s) {
    static Map m;
    memset(m.stone, 0, sizeof m.stone);
    m.w = s->water_w;
    m.h = s->water_h;
    m.size = (float)m.h;
    return &m;
}

void terrain_new_rocks(Sim *s, uint32_t seed) {
    Map *m = empty_map(s);
    grow_rocks(m, seed, s);
    sim_set_stone(s, m->stone);
}

void terrain_new_lights(Sim *s, uint32_t seed) {
    uint64_t rng = seed;
    Params *p = &s->params;
    p->light_count = 2 + rnd_int(&rng, 5);
    for (int i = 0; i < p->light_count; i++) {
        Light *light = &p->lights[i];
        *light = (Light){0};  // nothing of what was there before, such as a circle it went around
        float best = -1;
        for (int tries = 0; tries < 10; tries++) {  // the place farthest from all others, not in stone
            float x = rnd(&rng) * s->width, y = s->height * rnd_range(&rng, 0.1f, 0.9f), space = s->width;
            for (int k = 0; k < i; k++) space = fminf(space, hypotf(wrap_delta(x - p->lights[k].x, s->width), y - p->lights[k].y));
            if (s->stone[(int)(y / WATER_TILE) * s->water_w + (int)fminf(x / WATER_TILE, s->water_w - 1.0f)]) space = 0;
            if (space <= best) continue;
            best = space;
            light->x = x;
            light->y = y;
        }
        light->strength = rnd_range(&rng, 0.5f, 1.2f);
        light->reach = rnd_range(&rng, 0.3f, 0.7f);
        // Every fourth a bar, every fourth a ring
        float size = fminf(s->width, s->height), shape = rnd(&rng);
        light->shape = shape < 0.5f ? LIGHT_SPOT : shape < 0.75f ? LIGHT_BAR : LIGHT_RING;
        light->size = light->shape == LIGHT_BAR ? size * rnd_range(&rng, 0.15f, 0.4f) : light->shape == LIGHT_RING ? size * rnd_range(&rng, 0.06f, 0.15f) : 0;
        light->angle = light->shape == LIGHT_BAR ? floorf(rnd(&rng) * 12) * 15 : 0;
        light_aim(light, s->time);
    }
}

void terrain_new_heat(Sim *s, uint32_t seed) {
    uint64_t rng = mix(seed + 7);
    float size = fminf(s->width, s->height);
    s->params.heat_spot_count = 0;
    for (int i = 1 + rnd_int(&rng, 3); i > 0; i--) {
        float x = 0, y = 0;
        for (int tries = 0; tries < 10; tries++) {  // not in stone
            x = rnd(&rng) * s->width;
            y = rnd_range(&rng, 0.1f, 0.9f) * s->height;
            if (!s->stone[(int)(y / WATER_TILE) * s->water_w + (int)fminf(x / WATER_TILE, s->water_w - 1.0f)]) break;
        }
        s->params.heat_spots[s->params.heat_spot_count++] = (HeatSpot){x, y, size * rnd_range(&rng, 0.06f, 0.14f), rnd_range(&rng, 0.6f, 1.2f)};
    }
}

void terrain_new_currents(Sim *s, uint32_t seed) {
    uint64_t rng = seed;
    if (s->params.world == WORLD_OCEAN) {
        s->params.vent_count = 2 + rnd_int(&rng, 4);
        for (int i = 0; i < s->params.vent_count; i++) {
            s->params.vent_x[i] = rnd(&rng) * s->width;
            s->params.vent_strength[i] = rnd_range(&rng, 0.5f, 1.1f);
        }
    }
    if (s->params.world == WORLD_FLAT) s->params.currents = seed | 1;  // never 0
    if (s->params.flow == 0) s->params.flow = 4;
    sim_clear_drawn(s);
}

void terrain_build(Sim *s, TerrainKind terrain) {
    Map *m = empty_map(s);
    if (s->has_drawn) sim_clear_drawn(s);
    s->params.heat_spot_count = 0;
    s->params.food_spring_count = 0;
    if (terrain != TERRAIN_WILD && s->params.currents) {
        s->params.currents = 0;
        s->params.flow = sim_normal_params(s->params.world).flow;
    }
    if (terrain == TERRAIN_MAP && s->params.world == WORLD_FLAT) {
        // Two broken rings around the light, and rocks in the dim corners
        carve(m, ring, (float[]){0.2f, 5, 0.08f, 0.25f});
        carve(m, ring, (float[]){0.38f, 8, 0.09f, 0});
        static const float ROCKS[][3] = {{-0.62f, 0.2f, 0.06f}, {-0.68f, 0.55f, 0.045f}, {-0.55f, 0.83f, 0.07f},
                                         {0.6f, 0.16f, 0.05f},  {0.66f, 0.48f, 0.065f},  {0.58f, 0.84f, 0.05f}};
        for (int i = 0; i < (int)(sizeof ROCKS / sizeof ROCKS[0]); i++) carve(m, rock, ROCKS[i]);
        warm(s, 0.12f, 0.35f, 0.09f, 1);  // two warm places in the dim corners
        warm(s, 0.88f, 0.68f, 0.09f, 1);
    } else if (terrain == TERRAIN_WILD) {
        uint32_t seed = (uint32_t)mix(s->seed + 1);
        terrain_new_currents(s, seed);
        terrain_new_rocks(s, seed);
        if (s->params.world == WORLD_FLAT) terrain_new_heat(s, seed);  // the ocean has its vents
        return;
    } else if (terrain == TERRAIN_MAP) {
        carve(m, hills, NULL);
        carve(m, table, (float[]){-0.42f, 0.4f, 0.13f});
        carve(m, table, (float[]){0.2f, 0.28f, 0.09f});
        carve(m, table, (float[]){0.58f, 0.6f, 0.15f});
    } else if (terrain == TERRAIN_SEAS) build_seas(s, m);
    else if (terrain == TERRAIN_RIVER) build_river(s, m);
    else if (terrain == TERRAIN_OASES) build_oases(s, m, (uint32_t)mix(s->seed + 1));
    else if (terrain == TERRAIN_CAVES) build_caves(s, m);
    else if (terrain == TERRAIN_WHIRLS) build_whirls(s, m);
    else if (terrain == TERRAIN_MAZE) build_maze(s, m, (uint32_t)mix(s->seed + 1));
    sim_set_stone(s, m->stone);
}
