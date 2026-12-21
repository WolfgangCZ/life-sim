// Window, camera and UI. All simulation logic lives in sim.c.
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#define RAYGUI_IMPLEMENTATION
#include "raygui.h"

#include "census.h"
#include "grounds.h"
#include "history.h"
#include "sim.h"
#include "terrain.h"

#define PANEL_W 270
#define PAGE_W 792
#define MECHANICS_H 800
#define STATISTICS_H 740
#define LINEAGES_H 690
#define HISTORY_PAGE_H 640
#define LINEAGE_ROWS 9
#define LINEAGE_BODIES 4  // shown of each: the most common ones and the largest
#define TIMELINE_H 112
#define TIMELINE_STEP 60  // from one picture to the next
#define TIMELINE_MAX 200  // ancestors shown at most, the latest ones
#define CHART_LINES 6  // lineages with a colour of their own
#define INSPECTOR_W 290
#define NETWORK_W 512
#define HISTORY 240
#define SPECKS 700   // drifting particles that make the flow visible; decoration only
#define BUBBLES 120
#define START_CREATURES_MAX 50000

// What the left mouse button does in the world. All but the first belong to the map editor, which is open with any of
// them. With Select it picks and moves what is there; with Light, Current, Whirl, Heat and Vent it also puts a new one
// where nothing is. World only shows the settings of the whole world.
enum { TOOL_LOOK, TOOL_SELECT, TOOL_STONE, TOOL_ERASE, TOOL_LIGHT, TOOL_CURRENT, TOOL_WHIRL, TOOL_HEAT, TOOL_FOOD, TOOL_VENT, TOOL_WORLD, TOOL_COUNT };
static const char *const TOOL_NAMES[TOOL_COUNT] = {"", "Select", "Stone", "Erase", "Light", "Current", "Whirl", "Heat", "Food", "Vent", "World"};

// Something placed in the world that the editor shows and can change: which kind, which one, and which handle of it
typedef enum { PICK_NONE, PICK_LIGHT, PICK_STREAM, PICK_HEAT, PICK_FOOD, PICK_VENT, PICK_DEPTH } PickKind;
enum { HANDLE_MIDDLE, HANDLE_START, HANDLE_END, HANDLE_RIM };
typedef struct { int kind, index, handle; } Pick;

// Windows beside the panel, one at a time. The world keeps running.
typedef enum { PAGE_NONE, PAGE_MECHANICS, PAGE_STATISTICS, PAGE_LINEAGES, PAGE_HISTORY } Page;

// The main menu covers everything, and the world waits while it is open
typedef enum { MENU_CLOSED, MENU_MAIN, MENU_SAVE, MENU_LOAD, MENU_SETTINGS } MenuPage;
// Fine: cells with edges and light, lamps that glow. Plain: flat squares, the fastest drawing that still shows the
// world. None: the world is not drawn at all, so that nearly all the time goes to evolution; the windows still work.
typedef enum { GRAPHICS_FINE, GRAPHICS_PLAIN, GRAPHICS_NONE } Graphics;
#define SAVE_DIR "saves"  // beside the program, like SETTINGS_FILE
#define SAVE_EXT ".life"
#define SETTINGS_FILE "settings.txt"
#define SAVES_SHOWN 10

// A save file is this header and then pieces packed with raylib's DEFLATE (CompressData), each one its packed size
// as a uint32 and the bytes. Unpacked and joined, they are a SavedView, the History and the world from sim_save.
// Pieces, because raylib unpacks at most 64 MB at once. The header is not packed, so that the list can show it.
#define SAVE_MAGIC "LIFEAPP"
#define SAVE_FILE_VERSION 1
#define SAVE_PIECE (16u << 20)
typedef struct {
    char magic[8];
    uint32_t version, view_size, history_size, pieces;
    uint64_t raw_size;  // all pieces unpacked
    double time;
    int32_t creatures, width, height, world;
} SaveFileHeader;

static const Color DIM_TEXT = {150, 160, 175, 255};
static const Color CHART = {57, 135, 229, 255};  // all bars have the same colour; only cell types have their own

// Choices for a new world; floats because the sliders need them
#define KEEP_TERRAIN TERRAIN_KIND_COUNT
#define IS_SCENARIO(TERRAIN) ((TERRAIN) >= TERRAIN_SEAS && (TERRAIN) < TERRAIN_KIND_COUNT)
typedef struct { float creatures, width, height; int kind, terrain; bool wrap; } WorldSetup;  // terrain: a TerrainKind or KEEP_TERRAIN; wrap: top and bottom meet

typedef struct { float x, y, age, life; } Speck;

// Speed: all cells and food are squares, and a large world shows several hundred thousand of them.
// Handing them to raylib corner by corner took more than half as long as simulating (measured: 17 ms per
// frame for 260,000 cells). Instead each square is written into a list as five numbers, the list goes to
// the graphics card in one piece, and a small program there works out the corners.
typedef struct { float x, y, ux, uy; Color color; } Quad;  // centre and one half-axis; the other is (-uy, ux)
#define QUADS_MAX (1 << 19)  // drawn at once; more are drawn in several goes

typedef struct {
    unsigned int shader;  // 0 if the graphics card cannot do it; then raylib draws them one by one
    unsigned int shape, corners, places;  // on the graphics card: what belongs together, a unit square, the list
    int view;             // where the shader expects the camera
    Quad *list;
    int count;
} Quads;

typedef struct {
    Sim *sim;
    Camera2D camera;
    Quads quads;
    bool paused;
    bool turbo;         // as fast as possible, ignores speed
    float speed;        // 1 = real time
    float real_speed;   // what it reaches, smoothed
    float pending_steps;

    WorldSetup setup;  // of the running world
    WorldSetup draft;  // being edited in the New world window
    bool setup_open;   // the simulation waits and the panel is locked meanwhile

    MenuPage menu;
    char save_name[48];
    bool naming;           // typing into save_name
    FilePathList saves;    // listed on the Save and Load pages, newest first
    SaveFileHeader *save_info;  // of each one; zero if it could not be read
    long *save_time;
    int save_scroll;
    bool escape_taken;     // Escape was used for the menu in this frame
    char notice[160];      // what the last save or load did
    double notice_until;
    bool quit;
    int graphics;          // Graphics, kept in SETTINGS_FILE
    bool fullscreen;

    Page page;
    Rectangle page_box;  // area it covers, empty when closed
    bool newcomers_open; // the Newcomers window, over the Mechanics window
    Census census;       // renewed once per second while the statistics are open
    double next_census;
    Filter filter;       // which creatures the most common bodies are about
    History *past;       // of the real world, sampled whatever is open
    int history_group;   // shown in the History window
    uint64_t history_hidden;  // bit per series: switched off in its chart
    bool history_share;  // shares of the group instead of numbers
    int history_unit;    // of the time in the History window: 0 as fits, 1 minutes, 2 hours, 3 days

    LineageOrder lineage_order;
    uint32_t chart_lines[CHART_LINES];  // ids of the lineages shown in the chart, by colour
    struct { uint32_t id; float cells, share[LINEAGE_BODIES]; BodyPlan plans[LINEAGE_BODIES]; } looks[LINEAGE_ROWS];
    int look_row;
    double next_look;

    // Proving grounds run in a world of their own, so that the real one can go on afterwards
    Sim *world, *grounds_sim;  // sim is one of the two; the second is created when first needed
    int ground;                // running now, -1 if none
    bool grounds_open;         // the list, behaves like setup_open
    int verdict;               // of the running one: 0 = not yet, 1 = works, -1 = failed
    double ground_energy;
    char says[200];
    Rectangle banner;          // area it covers, empty without a ground

    // Number field being typed into, NULL if none
    float *editing;
    char edit_text[12];
    float shown;       // number fields show their value times this; 0 means as it is. Set only around the fields it is for.
    float edit_shown;  // of the field that is being edited
    bool edit_fresh;  // the first key replaces the old number

    uint32_t selected_id;
    int selected_part;    // index into the body plan of the selected creature
    bool food_selected;   // a piece of food is selected instead of a creature
    int food_index;       // where it was in the list of food when last seen
    float food_x, food_y; // and where in the world
    double food_seen;     // at this time of the world
    Rectangle inspector;  // area it covers, empty when closed
    bool network_open;    // shows the connections of the selected creature as a diagram
    Rectangle network;

    // The selected creature as it was when last seen. It stays in the inspector after its death, until that is closed.
    Specimen last_seen;
    uint32_t last_seen_id, last_seen_lineage, dead_id;
    double died;
    // The first creatures of the lineages it descends from, copied because those can be forgotten
    Lineage timeline[TIMELINE_MAX];
    int timeline_count, timeline_first;  // the second: the leftmost one shown
    int ancestor;        // the one shown in the inspector instead of the creature, or -1
    bool timeline_open;
    Rectangle timeline_box;
    SimStats stats;  // refreshed a few times per second, not every frame
    double next_stats;
    int history[HISTORY];
    int history_count;
    bool scenario;  // the lights and currents of this world came with its map
    double next_sample;
    float step_ms;  // smoothed
    int tool;
    float stone_brush;  // radius in the world
    Rectangle editor;  // area it covers, empty while closed
    bool brushing;
    Vector2 brushed;   // where the brush was in the last frame
    Pick picked;       // what the editor shows the settings of
    Pick drag;         // being moved with the mouse, kind PICK_NONE if nothing
    Vector2 dragged;   // where the mouse was in the last frame, not brought back into the world
    bool placing;      // the dragged one was just put there; a mere click gives it its normal size
    Speck specks[SPECKS], bubbles[BUBBLES];
    double specks_time;
    Texture2D water;  // one pixel per water tile
    float fit_zoom;
} App;

// Size of the light middle of a bladder in the world: larger the lighter it is now
static float bladder_gas(const Sim *s, int creature, int cell) {
    float fill = s->wirings[creature].connected >> cell & 1 ? sim_input(s, creature, cell, INPUT_MAIN) : bladder_default(s->cells[creature].of[cell].setting);
    return 0.3f * (1 - fmaxf(-1, fminf(1, fill))) + 0.06f;
}

static Color cell_color(int type) {
    const CellDef *d = &CELL_DEFS[type];
    return (Color){d->r, d->g, d->b, 255};
}

// What an eye sees: also the colour of its pupil and of its view
static const Color SEES_COLORS[SEES_COUNT] = {
    [SEES_FOOD] = {255, 150, 60, 255}, [SEES_CREATURES] = {255, 80, 110, 255}};
static const char *const SEES_NAMES[SEES_COUNT] = {"food", "creatures"};
static Vector2 pupil_side(int setting, float far) {  // the pupil is on the side that the eye faces
    float angle = eye_faces(setting) * 90 * DEG2RAD;
    return (Vector2){far * cosf(angle), far * sinf(angle)};
}
static const Color SPOT = {250, 225, 90, 255};  // on the side that an eyespot faces
static const Color VANE_SPOT = {90, 30, 70, 255};  // and a vane
static const Color BLADDER_GAS = {235, 250, 255, 255};  // the middle of a bladder, larger the lighter it is
static const Color JAWS = {110, 12, 24, 255};  // in the middle of mouths that bite, larger the more they are made for it
static float jaws_size(int diet) { return 0.6f * sqrtf(prey_share(diet)); }

static void fit_camera(App *app) {
    float w = (float)GetScreenWidth() - PANEL_W, h = (float)GetScreenHeight();
    app->fit_zoom = fminf(w / (app->sim->width + 8), h / (app->sim->height + 8));
    app->camera.zoom = app->fit_zoom;
    app->camera.offset = (Vector2){PANEL_W + w / 2, h / 2};
    app->camera.target = (Vector2){app->sim->width / 2, app->sim->height / 2};
}

// Adapts the view after app->sim has been replaced or has a new size
static void show_world(App *app) {
    const Sim *s = app->sim;
    if (app->water.id == 0 || app->water.width != s->water_w || app->water.height != s->water_h) {
        if (app->water.id) UnloadTexture(app->water);
        Image blank = GenImageColor(s->water_w, s->water_h, BLACK);
        app->water = LoadTextureFromImage(blank);
        UnloadImage(blank);
        SetTextureFilter(app->water, TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(app->water, TEXTURE_WRAP_REPEAT);
        fit_camera(app);
    }
    app->selected_id = app->last_seen_id = app->dead_id = 0;  // creatures are numbered from the start again
    app->food_selected = false;
    app->next_stats = app->next_census = 0;
    memset(app->chart_lines, 0, sizeof app->chart_lines);  // they belong to the other world
    memset(app->looks, 0, sizeof app->looks);
    if (app->filter.kind == FILTER_LINEAGE) app->filter = (Filter){0};
}

static void restart(App *app, uint64_t seed) {
    Sim *s = app->sim = app->world;
    app->ground = -1;
    app->banner = (Rectangle){0};
    // Otherwise what was set stays, but not the lights that came with the last map
    if ((int)s->params.world != app->setup.kind || (app->scenario && app->setup.terrain != KEEP_TERRAIN)) sim_set_world(s, app->setup.kind);
    sim_set_wrap(s, app->setup.kind == WORLD_FLAT && app->setup.wrap);
    if (app->setup.terrain != KEEP_TERRAIN) app->scenario = IS_SCENARIO(app->setup.terrain);
    // Old stone goes first, or the water would start empty where it was
    if (app->setup.terrain != KEEP_TERRAIN) terrain_build(s, TERRAIN_OPEN);
    sim_reset(s, seed, (int)(app->setup.width + 0.5f), (int)(app->setup.height + 0.5f), 0);
    if (app->setup.terrain != KEEP_TERRAIN && app->setup.terrain != TERRAIN_OPEN) terrain_build(s, app->setup.terrain);
    app->setup.terrain = KEEP_TERRAIN;
    sim_spawn_random(s, (int)(app->setup.creatures + 0.5f));
    app->setup.width = s->width;  // the size really used
    app->setup.height = s->height;
    show_world(app);
    app->history_count = 0;
    app->next_sample = 0;
    history_reset(app->past);
}

static int find_selected(App *app) {
    if (app->selected_id && app->selected_id != app->dead_id)
        for (int i = 0; i < app->sim->creature_count; i++)
            if (app->sim->bodies[i].id == app->selected_id) {
                int cells = app->sim->bodies[i].cell_count;  // it may have lost some
                if (app->selected_part >= cells) app->selected_part = cells - 1;
                return i;
            }
    return -1;
}

// Where the creature is that the inspector shows: the selected one, a copy of it after its death, or one of its ancestors.
// Returns -1 if there is none.
static int find_shown(App *app) {
    if (!app->selected_id) return -1;
    Sim *s = app->sim;
    int i = find_selected(app);
    if (i >= 0) {
        sim_copy(s, i, &app->last_seen);
        if (app->last_seen_id != app->selected_id) {
            const Lineage *chain[TIMELINE_MAX];
            app->timeline_count = lineage_history(s->lineages, s->lineage_of[i], chain, TIMELINE_MAX);
            for (int k = 0; k < app->timeline_count; k++) app->timeline[k] = *chain[k];
            app->timeline_first = TIMELINE_MAX;  // as far to the right as possible
            app->ancestor = -1;
            app->last_seen_id = app->selected_id;
            app->last_seen_lineage = s->lineages->slots[s->lineage_of[i]].id;
        }
    } else if (app->last_seen_id != app->selected_id) {
        app->selected_id = 0;  // died before it was shown
        return -1;
    } else if (app->dead_id != app->selected_id) {
        app->dead_id = app->selected_id;
        app->died = s->time;
    }
    if (i < 0 || app->ancestor >= 0) {
        Specimen newborn;
        if (app->ancestor >= 0) newborn = sim_newborn(s, &app->timeline[app->ancestor].dna);
        sim_exhibit(s, app->ancestor >= 0 ? &newborn : &app->last_seen);
        i = EXHIBIT;
    }
    if (app->selected_part >= s->bodies[i].cell_count) app->selected_part = s->bodies[i].cell_count - 1;
    return i;
}

// Food has no number of its own and changes its place in the list, so the selected piece is followed by where it was
// last seen. Returns its index, or -1 once it has been eaten or has dissolved; then it is no longer selected.
static int find_food(App *app) {
    const Sim *s = app->sim;
    if (!app->food_selected) return -1;
    float reach = 1 + 8 * (float)fabs(s->time - app->food_seen);  // it may have drifted since
    float best = reach * reach;
    int found = -1;
    for (int round = 0; round < 2 && found < 0; round++)  // first where it was in the list, which is mostly still right
        for (int i = round ? 0 : app->food_index; i < (round || app->food_index >= s->food_count ? s->food_count : app->food_index + 1); i++) {
            float dx = wrap_delta(s->food[i].x - app->food_x, s->width), dy = wrap_delta(s->food[i].y - app->food_y, s->wrap_h);
            if (s->food[i].energy > 0 && dx * dx + dy * dy < best) {
                best = dx * dx + dy * dy;
                found = i;
            }
        }
    app->food_selected = found >= 0;
    if (found >= 0) {
        app->food_index = found;
        app->food_x = s->food[found].x;
        app->food_y = s->food[found].y;
        app->food_seen = s->time;
    }
    return found;
}

// Selects the cell or the piece of food nearest to the click
static void pick_creature(App *app, Vector2 p) {
    const Sim *s = app->sim;
    p.x -= floorf(p.x / s->width) * s->width;
    if (s->wraps) p.y -= floorf(p.y / s->height) * s->height;
    float best = 4.0f;  // squared pick distance
    app->selected_id = 0;
    app->ancestor = -1;
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        float px = wrap_delta(p.x - b->x, s->width), py = wrap_delta(p.y - b->y, s->wrap_h);
        if (fabsf(px) > body_reach(b) + 2 || fabsf(py) > body_reach(b) + 2) continue;
        for (int k = 0; k < b->cell_count; k++) {
            float x, y;
            body_cell_position(b, s->cells[i].of[k].x, s->cells[i].of[k].y, &x, &y);
            float dx = x - b->x - px, dy = y - b->y - py;
            float d = dx * dx + dy * dy;
            if (d < best) {
                best = d;
                app->selected_id = b->id;
                app->selected_part = k;
            }
        }
    }
    app->food_selected = false;
    for (int i = 0; i < s->food_count; i++) {
        float dx = wrap_delta(p.x - s->food[i].x, s->width), dy = wrap_delta(p.y - s->food[i].y, s->wrap_h);
        if (s->food[i].energy <= 0 || dx * dx + dy * dy >= best) continue;
        best = dx * dx + dy * dy;
        app->food_selected = true;
        app->food_index = i;
        app->food_x = s->food[i].x;
        app->food_y = s->food[i].y;
        app->food_seen = s->time;
    }
    if (app->food_selected) app->selected_id = 0;
}

static uint64_t time_seed(void) { return (uint64_t)time(NULL) * 1000003u + (uint64_t)(GetTime() * 1e6); }

// Selects a random creature with this body and moves the view there
static void visit_body(App *app, const BodyPlan *body, Filter filter) {
    uint64_t rng = time_seed();
    int i = census_find(app->sim, body, filter, &rng);
    if (i < 0) return;
    const Body *b = &app->sim->bodies[i];
    app->selected_id = b->id;
    app->selected_part = 0;
    app->ancestor = -1;
    app->camera.zoom = fmaxf(app->camera.zoom, 14);
    // In the middle of what the inspector and the diagram leave free
    float right = GetScreenWidth() - INSPECTOR_W - 12.0f - (app->network_open ? NETWORK_W + 8 : 0);
    app->camera.offset = (Vector2){(PANEL_W + right) / 2, GetScreenHeight() / 2.0f};
    app->camera.target = (Vector2){b->x, b->y};
}

static void start_ground(App *app, int ground) {
    if (!app->grounds_sim) app->grounds_sim = sim_create(1, 1);  // tiny worlds gain nothing from more threads
    if (!app->grounds_sim) return;
    app->sim = app->grounds_sim;
    app->ground = ground;
    app->ground_energy = ground_start(app->sim, &GROUNDS[ground]);
    app->verdict = 0;
    app->editing = NULL;
    app->paused = app->turbo = false;
    app->pending_steps = 0;
    show_world(app);
}

static void leave_ground(App *app) {
    app->sim = app->world;
    app->ground = -1;
    app->banner = (Rectangle){0};
    app->paused = true;  // the world waits where it was left
    show_world(app);
}

static void open_setup(App *app) {
    app->draft = app->setup;
    app->draft.wrap = app->world->params.wrap_y;
    app->draft.terrain = app->world->stone_count > 0 || app->world->has_drawn || app->world->params.currents || app->world->params.food_spring_count ? KEEP_TERRAIN : TERRAIN_OPEN;
    app->setup_open = true;
}

static bool is_flat(const Sim *s) { return s->params.world == WORLD_FLAT; }
static bool has_vents(const Sim *s) { return !is_flat(s) && (s->params.flow > 0 || s->params.heat_reach > 0); }  // without any effect they would only hide the floor
static bool editing_map(const App *app) { return app->tool != TOOL_LOOK; }

// --- Things placed in the world, and their handles ---------------------------
// Each has a handle in its middle that moves all of it. A current also has one at each end, a whirl and a heat spot
// one on their rim for the size. In the ocean the depth of the light has a handle too, in the middle of its line.
#define HANDLES_MOST 3
static int count_of(const Sim *s, int kind) {
    switch (kind) {
        case PICK_LIGHT: return is_flat(s) ? s->params.light_count : 0;
        case PICK_STREAM: return s->params.stream_count;
        case PICK_HEAT: return s->params.heat_spot_count;
        case PICK_FOOD: return s->params.food_spring_count;
        case PICK_VENT: return is_flat(s) ? 0 : s->params.vent_count;
        case PICK_DEPTH: return is_flat(s) ? 0 : 1;
        default: return 0;
    }
}

// Where its handles are; returns how many. A current's end may lie outside the world.
static int handles_of(const Sim *s, int kind, int i, Vector2 *at, int *handle) {
    const Params *p = &s->params;
    switch (kind) {
        case PICK_LIGHT: at[0] = (Vector2){p->lights[i].x, p->lights[i].y}; handle[0] = HANDLE_MIDDLE; return 1;
        case PICK_VENT: at[0] = (Vector2){p->vent_x[i], s->height + 5}; handle[0] = HANDLE_MIDDLE; return 1;
        case PICK_DEPTH: at[0] = (Vector2){s->width / 2, p->light_depth}; handle[0] = HANDLE_MIDDLE; return 1;
        case PICK_HEAT: {
            const HeatSpot *h = &p->heat_spots[i];
            at[0] = (Vector2){h->x, h->y}, at[1] = (Vector2){h->x + h->radius, h->y};
            handle[0] = HANDLE_MIDDLE, handle[1] = HANDLE_RIM;
            return 2;
        }
        case PICK_FOOD: {
            const FoodSpring *f = &p->food_springs[i];
            at[0] = (Vector2){f->x, f->y}, at[1] = (Vector2){f->x + f->radius, f->y};
            handle[0] = HANDLE_MIDDLE, handle[1] = HANDLE_RIM;
            return 2;
        }
        case PICK_STREAM: {
            const Stream *st = &p->streams[i];
            if (st->kind == STREAM_WHIRL) {
                at[0] = (Vector2){st->x0, st->y0}, at[1] = (Vector2){st->x0 + st->width, st->y0};
                handle[0] = HANDLE_MIDDLE, handle[1] = HANDLE_RIM;
                return 2;
            }
            at[0] = (Vector2){0.5f * (st->x0 + st->x1), 0.5f * (st->y0 + st->y1)}, at[1] = (Vector2){st->x0, st->y0}, at[2] = (Vector2){st->x1, st->y1};
            handle[0] = HANDLE_MIDDLE, handle[1] = HANDLE_START, handle[2] = HANDLE_END;
            return 3;
        }
        default: return 0;
    }
}

// The handle under the mouse: those of the picked one first, then the others, the last placed first
static Pick pick_at(const App *app, Vector2 mouse) {
    const Sim *s = app->sim;
    float reach = fmaxf(9 / app->camera.zoom, 1.5f);
    Vector2 at[HANDLES_MOST];
    int handle[HANDLES_MOST];
    for (int round = 0; round < 2; round++)
        for (int kind = PICK_LIGHT; kind <= PICK_DEPTH; kind++)
            for (int i = count_of(s, kind) - 1; i >= 0; i--) {
                bool picked = app->picked.kind == kind && app->picked.index == i;
                if (picked != (round == 0)) continue;
                if (kind == PICK_VENT && !has_vents(s) && !editing_map(app)) continue;  // hidden then
                int n = handles_of(s, kind, i, at, handle);
                for (int k = n - 1; k >= 0; k--)  // the ends before the middle, which may lie between them
                    if (hypotf(wrap_delta(mouse.x - at[k].x, s->width), wrap_delta(mouse.y - at[k].y, s->wrap_h)) < reach * (kind == PICK_VENT ? 1.5f : 1))
                        return (Pick){kind, i, handle[k]};
            }
    return (Pick){PICK_NONE, -1, 0};
}

// What moves the world, the currents and the heat must be worked out again after a change, also while paused
static void changed(App *app, int kind) {
    if (kind == PICK_STREAM) sim_streams_changed(app->sim);
    if (kind == PICK_LIGHT) sim_place_lights(app->sim);
}

// Moves a handle by d, or for a rim to where the mouse is
static void move_handle(App *app, Pick g, Vector2 d, Vector2 mouse) {
    Sim *s = app->sim;
    Params *p = &s->params;
    float top = s->wraps ? -1e9f : 0, bottom = s->wraps ? 1e9f : s->height;
    switch (g.kind) {
        case PICK_LIGHT: {
            Light *l = &p->lights[g.index];
            l->x = wrap_position(l->x + d.x, s->width);
            l->y = s->wraps ? wrap_position(l->y + d.y, s->height) : fminf(fmaxf(l->y + d.y, 0), s->height);
            break;
        }
        case PICK_VENT: p->vent_x[g.index] = wrap_position(p->vent_x[g.index] + d.x, s->width); break;
        case PICK_DEPTH: p->light_depth = fminf(fmaxf(p->light_depth + d.y, 10), 2 * s->height); break;
        case PICK_HEAT: {
            HeatSpot *h = &p->heat_spots[g.index];
            if (g.handle == HANDLE_RIM) h->radius = fmaxf(4, hypotf(wrap_delta(mouse.x - h->x, s->width), wrap_delta(mouse.y - h->y, s->wrap_h)));
            else {
                h->x = wrap_position(h->x + d.x, s->width);
                h->y = s->wraps ? wrap_position(h->y + d.y, s->height) : fminf(fmaxf(h->y + d.y, top), bottom);
            }
            break;
        }
        case PICK_FOOD: {
            FoodSpring *f = &p->food_springs[g.index];
            if (g.handle == HANDLE_RIM) f->radius = fmaxf(2, hypotf(wrap_delta(mouse.x - f->x, s->width), wrap_delta(mouse.y - f->y, s->wrap_h)));
            else {
                f->x = wrap_position(f->x + d.x, s->width);
                f->y = s->wraps ? wrap_position(f->y + d.y, s->height) : fminf(fmaxf(f->y + d.y, top), bottom);
            }
            break;
        }
        case PICK_STREAM: {
            Stream *st = &p->streams[g.index];
            if (g.handle == HANDLE_RIM) st->width = fmaxf(2 * WATER_TILE, hypotf(wrap_delta(mouse.x - st->x0, s->width), wrap_delta(mouse.y - st->y0, s->wrap_h)));
            if (g.handle == HANDLE_MIDDLE || g.handle == HANDLE_START) st->x0 += d.x, st->y0 += d.y;
            if (g.handle == HANDLE_MIDDLE || g.handle == HANDLE_END) st->x1 += d.x, st->y1 += d.y;
            float back = floorf(st->x0 / s->width) * s->width;  // the start stays in the world, the end goes along
            st->x0 -= back, st->x1 -= back;
            if (s->wraps) {
                back = floorf(st->y0 / s->height) * s->height;
                st->y0 -= back, st->y1 -= back;
            } else {
                st->y0 = fminf(fmaxf(st->y0, 0), s->height);
                st->y1 = fminf(fmaxf(st->y1, 0), s->height);
            }
            break;
        }
        default: break;
    }
    changed(app, g.kind);
}

static void remove_picked(App *app) {
    Params *p = &app->sim->params;
    Pick g = app->picked;
    if (g.kind == PICK_NONE || g.index >= count_of(app->sim, g.kind)) return;
    if (g.kind == PICK_LIGHT && p->light_count > 1)  // a flat world keeps at least one light
        memmove(&p->lights[g.index], &p->lights[g.index + 1], (--p->light_count - g.index) * sizeof(Light));
    if (g.kind == PICK_STREAM) memmove(&p->streams[g.index], &p->streams[g.index + 1], (--p->stream_count - g.index) * sizeof(Stream));
    if (g.kind == PICK_HEAT) memmove(&p->heat_spots[g.index], &p->heat_spots[g.index + 1], (--p->heat_spot_count - g.index) * sizeof(HeatSpot));
    if (g.kind == PICK_FOOD) memmove(&p->food_springs[g.index], &p->food_springs[g.index + 1], (--p->food_spring_count - g.index) * sizeof(FoodSpring));
    if (g.kind == PICK_VENT && p->vent_count > 1) {
        int after = --p->vent_count - g.index;
        memmove(&p->vent_x[g.index], &p->vent_x[g.index + 1], after * sizeof(float));
        memmove(&p->vent_strength[g.index], &p->vent_strength[g.index + 1], after * sizeof(float));
    }
    changed(app, g.kind);
    app->picked = (Pick){PICK_NONE, -1, 0};
    app->editing = NULL;
}

// Puts a new one of what the tool makes at this place and returns its handle to drag, or kind PICK_NONE
static Pick place_new(App *app, Vector2 at) {
    Sim *s = app->sim;
    Params *p = &s->params;
    float size = fminf(s->width, s->height);
    switch (app->tool) {
        case TOOL_LIGHT:
            if (!is_flat(s) || p->light_count == MAX_LIGHTS) return (Pick){PICK_NONE, -1, 0};
            // Like the picked one, else a plain spot
            p->lights[p->light_count] = app->picked.kind == PICK_LIGHT ? p->lights[app->picked.index] : (Light){.strength = 1, .reach = 0.5f};
            p->lights[p->light_count].x = at.x;
            p->lights[p->light_count].y = at.y;
            sim_place_lights(s);
            return (Pick){PICK_LIGHT, p->light_count++, HANDLE_MIDDLE};
        case TOOL_CURRENT: {
            int i = sim_add_current(s, at.x, at.y, at.x, at.y, fmaxf(8, 0.03f * size), 4);
            return (Pick){i < 0 ? PICK_NONE : PICK_STREAM, i, HANDLE_END};
        }
        case TOOL_WHIRL: {
            int i = sim_add_whirl(s, at.x, at.y, 2 * WATER_TILE, 4);
            return (Pick){i < 0 ? PICK_NONE : PICK_STREAM, i, HANDLE_RIM};
        }
        case TOOL_HEAT:
            if (p->heat_spot_count == MAX_HEAT_SPOTS) return (Pick){PICK_NONE, -1, 0};
            p->heat_spots[p->heat_spot_count] = (HeatSpot){at.x, at.y, 4, 1};
            if (p->heat_boost <= 0) p->heat_boost = sim_normal_params(p->world).heat_boost;  // else it would do nothing
            return (Pick){PICK_HEAT, p->heat_spot_count++, HANDLE_RIM};
        case TOOL_FOOD:
            if (p->food_spring_count == MAX_FOOD_SPRINGS) return (Pick){PICK_NONE, -1, 0};
            p->food_springs[p->food_spring_count] = (FoodSpring){at.x, at.y, 2, 30, 2};
            return (Pick){PICK_FOOD, p->food_spring_count++, HANDLE_RIM};
        case TOOL_VENT:
            if (is_flat(s) || p->vent_count == MAX_VENTS) return (Pick){PICK_NONE, -1, 0};
            p->vent_x[p->vent_count] = at.x;
            p->vent_strength[p->vent_count] = 1;
            if (p->flow == 0 && p->heat_reach == 0) p->flow = 4;  // else it would do nothing
            return (Pick){PICK_VENT, p->vent_count++, HANDLE_MIDDLE};
        default: return (Pick){PICK_NONE, -1, 0};
    }
}

// A mere click gives what was just placed its normal size: a current reaches to the right, a whirl, a heat spot and a
// food spring get a radius
static void finish_placing(App *app) {
    Sim *s = app->sim;
    Pick g = app->drag;
    float size = fminf(s->width, s->height);
    if (g.kind == PICK_STREAM) {
        Stream *st = &s->params.streams[g.index];
        if (st->kind == STREAM_LINE && hypotf(st->x1 - st->x0, st->y1 - st->y0) < 3) st->x1 = st->x0 + fmaxf(30, 0.15f * size);
        if (st->kind == STREAM_WHIRL && st->width < 3 * WATER_TILE) st->width = fmaxf(16, 0.08f * size);
        sim_streams_changed(s);
    }
    if (g.kind == PICK_HEAT && s->params.heat_spots[g.index].radius < 6) s->params.heat_spots[g.index].radius = fmaxf(16, 0.1f * size);
    if (g.kind == PICK_FOOD && s->params.food_springs[g.index].radius < 4) s->params.food_springs[g.index].radius = fmaxf(10, 0.05f * size);
}

// Returns whether a handle uses the mouse, so that the click does not select a creature. Outside the map editor only
// lights, vents and the depth of the light can be moved.
static bool drag_handles(App *app, Vector2 world, Vector2 raw) {
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        Pick g = pick_at(app, world);
        if (g.kind != PICK_NONE && (editing_map(app) || g.kind == PICK_LIGHT || g.kind == PICK_VENT || g.kind == PICK_DEPTH)) {
            app->drag = g;
            app->dragged = raw;
            app->placing = false;
            if (editing_map(app)) {
                if (app->picked.kind != g.kind || app->picked.index != g.index) app->editing = NULL;
                app->picked = g;
            }
        }
    }
    if (app->drag.kind == PICK_NONE) return false;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (app->placing) finish_placing(app);
        app->drag.kind = PICK_NONE;
        app->placing = false;
        return true;
    }
    Vector2 d = {raw.x - app->dragged.x, raw.y - app->dragged.y};
    if (d.x != 0 || d.y != 0) move_handle(app, app->drag, d, world);
    app->dragged = raw;
    return true;
}

static bool mouse_over_ui(const App *app) {
    Vector2 mouse = GetMousePosition();
    return mouse.x < PANEL_W || CheckCollisionPointRec(mouse, app->inspector) ||
           CheckCollisionPointRec(mouse, app->network) || CheckCollisionPointRec(mouse, app->timeline_box) ||
           CheckCollisionPointRec(mouse, app->banner) || CheckCollisionPointRec(mouse, app->editor) || CheckCollisionPointRec(mouse, app->page_box);
}

static void toggle_turbo(App *app) {
    app->turbo = !app->turbo;
    if (app->turbo) app->paused = false;
}

// Opens a page instead of the current one or the map editor, or closes it
static void toggle_page(App *app, Page page) {
    app->editing = NULL;
    app->tool = TOOL_LOOK;
    app->editor = (Rectangle){0};
    app->picked = (Pick){PICK_NONE, -1, 0};
    app->page = app->page == page ? PAGE_NONE : page;
    app->newcomers_open = false;
    float h = page == PAGE_MECHANICS ? MECHANICS_H : page == PAGE_STATISTICS ? STATISTICS_H : page == PAGE_HISTORY ? HISTORY_PAGE_H : LINEAGES_H;
    app->page_box = app->page == PAGE_NONE ? (Rectangle){0} : (Rectangle){PANEL_W + 12, 12, PAGE_W, h};
    app->next_census = 0;
}

// Opens the map editor with this tool, or closes it
static void toggle_tool(App *app, int tool) {
    if (app->page != PAGE_NONE) toggle_page(app, app->page);
    app->tool = app->tool == tool ? TOOL_LOOK : tool;
    app->editing = NULL;
    app->editor = (Rectangle){0};  // until it is drawn
    if (!editing_map(app)) app->picked = (Pick){PICK_NONE, -1, 0};
}

// The main menu covers whatever is open; a page or the map editor would only wait behind it
static void open_menu(App *app) {
    if (app->page != PAGE_NONE) toggle_page(app, app->page);
    if (app->tool != TOOL_LOOK) toggle_tool(app, app->tool);
    app->editing = NULL;
    app->menu = MENU_MAIN;
}

static bool is_brush(int tool) { return tool == TOOL_STONE || tool == TOOL_ERASE; }

static void handle_input(App *app) {
    if (IsWindowResized()) fit_camera(app);
    app->escape_taken = false;
    if (app->menu != MENU_CLOSED) {  // Escape goes back one step: stops typing, to the first page, out of the menu
        if (IsKeyPressed(KEY_ESCAPE)) {
            if (app->naming) app->naming = false;
            else app->menu = app->menu == MENU_MAIN ? MENU_CLOSED : MENU_MAIN;
            app->escape_taken = true;
        }
        return;
    }
    if (app->setup_open || app->grounds_open) return;
    if (!app->editing) {
        // Escape first closes what is open; the menu comes when nothing is
        if (IsKeyPressed(KEY_ESCAPE) && app->tool == TOOL_LOOK && app->page == PAGE_NONE && !app->selected_id && !app->food_selected) {
            open_menu(app);
            app->escape_taken = true;
            return;
        }
        if (IsKeyPressed(KEY_SPACE)) app->paused = !app->paused;
        if (IsKeyPressed(KEY_T)) toggle_turbo(app);
        if (IsKeyPressed(KEY_R)) open_setup(app);
        if (IsKeyPressed(KEY_G)) app->grounds_open = true;
        if (IsKeyPressed(KEY_M)) toggle_page(app, PAGE_MECHANICS);
        if (IsKeyPressed(KEY_S)) toggle_page(app, PAGE_STATISTICS);
        if (IsKeyPressed(KEY_L)) toggle_page(app, PAGE_LINEAGES);
        if (IsKeyPressed(KEY_H)) toggle_page(app, PAGE_HISTORY);
        if (IsKeyPressed(KEY_F)) fit_camera(app);
        if (IsKeyPressed(KEY_B)) toggle_tool(app, TOOL_STONE);
        if (IsKeyPressed(KEY_E)) toggle_tool(app, TOOL_ERASE);
        if (IsKeyPressed(KEY_C)) toggle_tool(app, TOOL_CURRENT);
        if ((IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE)) && editing_map(app)) remove_picked(app);
        // Escape first lets go of what is picked, then closes the editor
        if (IsKeyPressed(KEY_ESCAPE) && editing_map(app)) {
            if (app->picked.kind != PICK_NONE) app->picked = (Pick){PICK_NONE, -1, 0};
            else toggle_tool(app, app->tool);
        }
    }

    Vector2 mouse = GetMousePosition();
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) app->brushing = false;
    if (app->drag.kind == PICK_NONE && !app->brushing && mouse_over_ui(app)) return;

    float wheel = GetMouseWheelMove();
    if (wheel != 0) {
        app->camera.target = GetScreenToWorld2D(mouse, app->camera);
        app->camera.offset = mouse;
        app->camera.zoom = fminf(fmaxf(app->camera.zoom * powf(1.2f, wheel), app->fit_zoom * 0.6f), 80.0f);
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
        Vector2 d = GetMouseDelta();
        app->camera.target.x -= d.x / app->camera.zoom;
        app->camera.target.y -= d.y / app->camera.zoom;
    }
    // Keep the view centre inside the world, so panning sideways can go on forever
    Vector2 centre = GetScreenToWorld2D((Vector2){(PANEL_W + GetScreenWidth()) / 2.0f, GetScreenHeight() / 2.0f}, app->camera);
    app->camera.target.x -= floorf(centre.x / app->sim->width) * app->sim->width;
    if (app->sim->wraps) app->camera.target.y -= floorf(centre.y / app->sim->height) * app->sim->height;
    else app->camera.target.y += fminf(fmaxf(centre.y, 0), app->sim->height) - centre.y;
    Vector2 raw = GetScreenToWorld2D(mouse, app->camera), world = raw;
    world.x -= floorf(world.x / app->sim->width) * app->sim->width;
    if (app->sim->wraps) world.y -= floorf(world.y / app->sim->height) * app->sim->height;
    if (is_brush(app->tool)) {  // stone is painted, nothing else is picked meanwhile
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app->brushing = true;
            app->brushed = world;
        }
        if (app->brushing) sim_paint_stone(app->sim, app->brushed.x, app->brushed.y, world.x, world.y, app->stone_brush, app->tool == TOOL_STONE);
        app->brushed = world;
        return;
    }
    if (drag_handles(app, world, raw) || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return;
    if (!editing_map(app)) {
        pick_creature(app, world);
        return;
    }
    // A click where nothing is: puts a new one there with the tools that make one, else lets go of the picked one
    Pick made = place_new(app, world);
    app->editing = NULL;
    app->picked = made;
    if (made.kind == PICK_NONE) return;
    app->drag = made;
    app->dragged = raw;
    app->placing = true;
}

static void step_once(App *app) {
    sim_step(app->sim);
    if (app->ground >= 0) {
        const Ground *g = &GROUNDS[app->ground];
        if (app->verdict == 0 && app->sim->step >= (uint64_t)g->seconds * 30) {
            app->verdict = ground_check(app->sim, g, app->ground_energy, app->says, sizeof app->says) ? 1 : -1;
            app->paused = true;
        }
        return;
    }
    history_note(app->past, app->sim);
    if (app->sim->time < app->next_sample) return;
    if (app->history_count == HISTORY) memmove(app->history, app->history + 1, sizeof(int) * --app->history_count);
    app->history[app->history_count++] = app->sim->creature_count;
    app->next_sample = app->sim->time + 2.0;
}

static void advance(App *app) {
    app->pending_steps += app->speed * fminf(GetFrameTime(), 0.05f) / SIM_DT;
    int steps = (int)app->pending_steps, done = 0;
    app->pending_steps -= steps;
    // The time limit keeps the window responsive, in turbo or when the world is too busy for the chosen
    // speed. With much longer frames, quick clicks would get lost.
    // Without drawing, a frame may be longer: the window only has to stay usable.
    double start = GetTime(), budget = app->graphics == GRAPHICS_NONE && app->ground < 0 ? 0.1 : 0.030;
    while (!app->paused && (app->turbo || done < steps) && GetTime() - start < budget) {
        step_once(app);
        done++;
    }
    if (done) app->step_ms += 0.05f * ((float)((GetTime() - start) * 1000.0 / done) - app->step_ms);
    if (GetFrameTime() > 0) app->real_speed += 0.05f * (done * SIM_DT / GetFrameTime() - app->real_speed);
}

// --- Drawing --------------------------------------------------------------
static void quads_load(Quads *q) {
    static const char *VERTEX =
        "#version 330\n"
        "in vec2 corner;\n"  // of the unit square, -1 to 1
        "in vec4 place;\n"   // Quad.x, y, ux, uy
        "in vec4 tint;\n"
        "uniform mat4 view;\n"
        "out vec4 colour;\n"
        "void main() {\n"
        "    vec2 at = place.xy + corner.x * place.zw + corner.y * vec2(-place.w, place.z);\n"
        "    gl_Position = view * vec4(at, 0.0, 1.0);\n"
        "    colour = tint;\n"
        "}\n";
    static const char *FRAGMENT =
        "#version 330\n"
        "in vec4 colour;\n"
        "out vec4 result;\n"
        "void main() { result = colour; }\n";
    // Two triangles, in the order in which raylib draws its own rectangles
    static const float CORNERS[12] = {-1, -1, -1, 1, 1, 1, -1, -1, 1, 1, 1, -1};

    q->list = malloc(sizeof(Quad) * QUADS_MAX);
    q->shader = q->list ? rlLoadShaderCode(VERTEX, FRAGMENT) : 0;
    if (q->shader == rlGetShaderIdDefault()) q->shader = 0;
    int corner = q->shader ? rlGetLocationAttrib(q->shader, "corner") : -1;
    int place = q->shader ? rlGetLocationAttrib(q->shader, "place") : -1;
    int tint = q->shader ? rlGetLocationAttrib(q->shader, "tint") : -1;
    if (corner < 0 || place < 0 || tint < 0) {
        q->shader = 0;
        return;
    }
    q->view = rlGetLocationUniform(q->shader, "view");
    q->shape = rlLoadVertexArray();
    rlEnableVertexArray(q->shape);
    q->corners = rlLoadVertexBuffer(CORNERS, sizeof CORNERS, false);
    rlSetVertexAttribute(corner, 2, RL_FLOAT, false, 0, 0);
    rlEnableVertexAttribute(corner);
    q->places = rlLoadVertexBuffer(NULL, sizeof(Quad) * QUADS_MAX, true);
    rlSetVertexAttribute(place, 4, RL_FLOAT, false, sizeof(Quad), 0);
    rlEnableVertexAttribute(place);
    rlSetVertexAttributeDivisor(place, 1);  // one per square, not per corner
    rlSetVertexAttribute(tint, 4, RL_UNSIGNED_BYTE, true, sizeof(Quad), offsetof(Quad, color));
    rlEnableVertexAttribute(tint);
    rlSetVertexAttributeDivisor(tint, 1);
    rlDisableVertexArray();
}

static void quads_unload(Quads *q) {
    if (q->shader) {
        rlUnloadVertexArray(q->shape);
        rlUnloadVertexBuffer(q->corners);
        rlUnloadVertexBuffer(q->places);
        rlUnloadShaderProgram(q->shader);
    }
    free(q->list);
}

// Draws the collected squares, in the order in which they were added
static void quads_draw(Quads *q) {
    if (q->count == 0) return;
    if (q->shader) {
        rlDrawRenderBatchActive();  // what raylib has collected so far lies below them
        rlEnableShader(q->shader);
        rlSetUniformMatrix(q->view, MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()));
        rlEnableVertexArray(q->shape);
        rlUpdateVertexBuffer(q->places, q->list, (int)sizeof(Quad) * q->count, 0);
        rlDrawVertexArrayInstanced(0, 6, q->count);
        rlDisableVertexArray();
        rlDisableShader();
    } else {
        rlSetTexture(rlGetTextureIdDefault());  // plain colours, not the water texture
        rlBegin(RL_QUADS);
        for (int i = 0; i < q->count; i++) {
            Quad s = q->list[i];
            rlColor4ub(s.color.r, s.color.g, s.color.b, s.color.a);
            rlVertex2f(s.x - s.ux + s.uy, s.y - s.uy - s.ux);
            rlVertex2f(s.x - s.ux - s.uy, s.y - s.uy + s.ux);
            rlVertex2f(s.x + s.ux - s.uy, s.y + s.uy + s.ux);
            rlVertex2f(s.x + s.ux + s.uy, s.y + s.uy - s.ux);
        }
        rlEnd();
    }
    q->count = 0;
}

// Square with half-axes (ux, uy) and (-uy, ux). Shows up at the next quads_draw.
static void quad(Quads *q, float x, float y, float ux, float uy, Color color) {
    if (!q->list) return;
    if (q->count == QUADS_MAX) quads_draw(q);
    q->list[q->count++] = (Quad){x, y, ux, uy, color};
}

static void update_water_texture(const App *app) {
    static Color pixels[MAX_WATER_TILES];
    const Sim *s = app->sim;
    for (int y = 0, i = 0; y < s->water_h; y++) {
        float depth = is_flat(s) ? 0.5f : (y + 0.5f) / s->water_h;
        for (int x = 0; x < s->water_w; x++, i++) {
            // A water tile covers several tiles of shade
            float shade = 0;
            for (int k = 0; k < 4; k++) shade += 0.25f * sim_shade(s, (x + 0.25f + 0.5f * (k % 2)) * WATER_TILE, (y + 0.25f + 0.5f * (k / 2)) * WATER_TILE);
            float l = fminf(sim_light(s, (x + 0.5f) * WATER_TILE, (y + 0.5f) * WATER_TILE) * shade / 1.5f, 1.3f);
            float rich = fminf(energy_value(s->water[i]) / 64.0f, 1.0f);  // dissolved energy looks greenish
            float heat = fminf(s->heat[i], 1);
            pixels[i] = (Color){(unsigned char)(5 + 14 * l + 10 * rich + 85 * heat), (unsigned char)(16 - 8 * depth + 62 * l + 34 * rich + 14 * heat),
                                (unsigned char)(38 - 16 * depth + 84 * l + 16 * rich), 255};
        }
    }
    UpdateTexture(app->water, pixels);
}

// --- Drifting particles ---------------------------------------------------
static float random01(void) { return GetRandomValue(0, 10000) / 10000.0f; }

static void update_specks(App *app) {
    const Sim *s = app->sim;
    float dt = (float)(s->time - app->specks_time);
    app->specks_time = s->time;
    if (dt == 0) return;
    if (dt < 0) dt = 0;
    dt = fminf(dt, 0.5f);
    for (int i = 0; i < SPECKS + BUBBLES; i++) {
        bool bubble = i >= SPECKS;
        Speck *p = bubble ? &app->bubbles[i - SPECKS] : &app->specks[i];
        p->age += dt;
        if (p->age >= p->life || p->y < 0.5f || p->y > s->height || p->x > s->width) {
            p->age = 0;
            p->life = 5 + 15 * random01();
            p->x = random01() * s->width;
            p->y = 1 + random01() * (s->height - 1);
            if (bubble) {
                p->x = s->params.vent_x[i % s->params.vent_count] + (random01() - 0.5f) * 6;
                p->y = s->height - 1;
                p->life = 20 + 60 * random01();
                p->age = -10 * random01();  // waits in the vent
            }
        }
        if (p->age < 0) continue;
        float vx, vy;
        p->x = wrap_position(p->x, s->width);
        water_velocity(s, p->x, p->y, &vx, &vy);
        if (bubble) {
            vy -= 4;
            vx += 1.5f * sinf(p->age * 3 + i);
        }
        p->x = wrap_position(p->x + vx * dt, s->width);
        p->y += vy * dt;
    }
}

// Draws one copy of the ocean's scenery behind (specks) or in front of (the rest) the creatures
static void draw_specks(const App *app, float ox) {
    float px = 1 / app->camera.zoom;
    for (int i = 0; i < SPECKS; i++) {
        const Speck *p = &app->specks[i];
        float size = fmaxf(0.25f, 1.5f * px), fade = fminf(1, fminf(p->age, p->life - p->age));
        DrawRectangleV((Vector2){p->x + ox, p->y}, (Vector2){size, size}, Fade((Color){170, 215, 225, 255}, 0.35f * fmaxf(fade, 0)));
    }
}

// Short lines along which the water flows, faint where it comes from and bright where it goes
static void draw_currents(const App *app, float ox, Vector2 lo, Vector2 hi) {
    const Sim *s = app->sim;
    float px = 1 / app->camera.zoom, gap = fmaxf(WATER_TILE, 24 * px);
    int left = (int)fmaxf(0, (lo.x - ox) / gap), right = (int)(fminf(s->width - 1, hi.x - ox) / gap);
    int top = (int)fmaxf(0, lo.y / gap), bottom = (int)(fminf(s->height - 1, hi.y) / gap);
    for (int row = top; row <= bottom; row++)
        for (int column = left; column <= right; column++) {
            float x = (column + 0.5f) * gap, y = (row + 0.5f) * gap, vx, vy;
            for (int k = 1; k <= 8 && x >= 0 && x < s->width && y > 0 && y < s->height; k++) {
                water_velocity(s, x, y, &vx, &vy);
                float step = fminf(0.06f * gap, 0.3f * gap / (hypotf(vx, vy) + 1e-6f));  // seconds; fast ones do not get longer than the gaps allow
                Vector2 next = {x + vx * step, y + vy * step};
                DrawLineEx((Vector2){x + ox, y}, (Vector2){next.x + ox, next.y}, 1.5f * px, Fade((Color){190, 230, 255, 255}, 0.08f * k));
                x = next.x;
                y = next.y;
            }
        }
}

static void draw_scenery(const App *app, float ox) {
    const Sim *s = app->sim;
    float px = 1 / app->camera.zoom, h = s->height;
    for (int i = 0; i < BUBBLES && !is_flat(s); i++) {
        const Speck *p = &app->bubbles[i];
        if (p->age < 0 || p->life == 0) continue;
        float r = fmaxf(0.35f + 0.08f * (i % 5), 1.2f * px);
        DrawCircleLinesV((Vector2){p->x + ox, p->y}, r, (Color){190, 230, 240, 150});
    }
    for (int i = 0; i < count_of(s, PICK_VENT) && (has_vents(s) || editing_map(app)); i++) {
        Vector2 at = {s->params.vent_x[i] + ox, s->height + 5};
        bool chosen = (app->drag.kind == PICK_VENT && app->drag.index == i) || (app->picked.kind == PICK_VENT && app->picked.index == i);
        Color rock = chosen ? (Color){150, 110, 85, 255} : (Color){88, 70, 62, 255};
        DrawTriangle((Vector2){at.x - 3, h - 2}, (Vector2){at.x - 9, h + 1}, (Vector2){at.x + 9, h + 1}, rock);
        DrawTriangle((Vector2){at.x - 3, h - 2}, (Vector2){at.x + 9, h + 1}, (Vector2){at.x + 3, h - 2}, rock);
        DrawRectangleRec((Rectangle){at.x - 2.2f, h - 2, 4.4f, 1.2f}, (Color){225, 120, 60, 255});
        DrawCircleV(at, fmaxf(1.6f, 5 * px), (Color){235, 175, 110, 255});
    }
}

// Everything the eyes of the selected creature can see, the selected eye stronger
static void draw_views(const App *app, int creature, float ox) {
    const Sim *s = app->sim;
    const Body *b = &s->bodies[creature];
    for (int k = 0; k < b->cell_count; k++) {
        const Cell *cell = &s->cells[creature].of[k];
        if (cell->type != CELL_EYE) continue;
        View v = sim_view(s, creature, k);
        Color color = SEES_COLORS[eye_sees(cell->setting)];
        float x, y, alpha = k == app->selected_part ? 0.28f : 0.13f;
        body_cell_position(b, cell->x, cell->y, &x, &y);
        Vector2 at = {x + ox, y};
        float from = (v.middle - v.half_width) * RAD2DEG, to = (v.middle + v.half_width) * RAD2DEG, line = fmaxf(0.08f, 1.5f / app->camera.zoom);
        int parts = 12 * eye_width(cell->setting);
        DrawCircleSector(at, v.range, from, to, parts, Fade(color, alpha));
        DrawRing(at, v.range - line, v.range, from, to, parts, Fade(color, 0.8f));
    }
}

// Draws one copy of the world moved sideways by ox; lo and hi are the visible area
static void draw_objects(App *app, float ox, Vector2 lo, Vector2 hi) {
    const Sim *s = app->sim;
    bool details = app->camera.zoom > 5.0f;

    int sel = find_selected(app);
    if (sel >= 0) draw_views(app, sel, ox);
    Quads *q = &app->quads;
    if (s->stone_count > 0) {
        const float half = 0.5f * WATER_TILE;
        int left = (int)fmaxf(0, (lo.x - ox) / WATER_TILE), right = (int)fminf((float)s->water_w - 1, (hi.x - ox) / WATER_TILE);
        int top = (int)fmaxf(0, lo.y / WATER_TILE), bottom = (int)fminf((float)s->water_h - 1, hi.y / WATER_TILE);
        for (int y = top; y <= bottom; y++)
            for (int x = left; x <= right; x++)
                if (s->stone[y * s->water_w + x]) {
                    int shade = (int)((unsigned)(x * 7919 + y * 104729) * 2654435761u >> 29);  // uneven like real stone
                    quad(q, (x + 0.5f) * WATER_TILE + ox, (y + 0.5f) * WATER_TILE, half, 0, (Color){(unsigned char)(84 + shade), (unsigned char)(78 + shade), (unsigned char)(76 + shade), 255});
                }
    }
    // Fine: food is a diamond of the same area, and cells seen up close get a dark rim and a lighter middle
    bool fine = app->graphics == GRAPHICS_FINE, rims = fine && app->camera.zoom > 8.0f;
    float food_x = fine ? FOOD_RADIUS * 0.9f * 0.7071f : FOOD_RADIUS * 0.9f, food_y = fine ? food_x : 0;
    for (int i = 0; i < s->food_count; i++) {
        const Food *f = &s->food[i];
        float x = f->x + ox, y = f->y;
        if (f->energy <= 0 || x < lo.x || y < lo.y || x > hi.x || y > hi.y) continue;
        float energy = energy_value(f->energy), rich = 0.5f + 0.1f * fminf(energy, 5.0f);  // rotten food is darker
        // and smaller: the area shows the energy, up to four times that of what a normal cell leaves. It is as solid as ever.
        float size = fminf(fmaxf(sqrtf(energy * 0.25f), 0.55f), 2.0f);
        quad(q, x, y, food_x * size, food_y * size, (Color){(unsigned char)(165 * rich), (unsigned char)(130 * rich), (unsigned char)(105 * rich), 255});
    }
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        float r = body_reach(b), bx = b->x + ox, by = b->y;
        if (bx + r < lo.x || by + r < lo.y || bx - r > hi.x || by - r > hi.y) continue;
        // Creatures darken as they run out of energy
        float life = 0.45f + 0.55f * fminf(1.0f, (float)b->energy / (0.3f * (float)b->max_energy + 1));
        for (int k = 0; k < b->cell_count; k++) {
            const Cell *g = &s->cells[i].of[k];
            const CellDef *d = &CELL_DEFS[g->type];
            float x, y;
            body_cell_position(b, g->x, g->y, &x, &y);
            x += ox;
            Color c = {(unsigned char)(d->r * life), (unsigned char)(d->g * life), (unsigned char)(d->b * life), 255};
            if (rims) {
                quad(q, x, y, 0.5f * b->co, 0.5f * b->si, (Color){c.r / 3, c.g / 3, c.b / 3, 255});
                quad(q, x, y, 0.42f * b->co, 0.42f * b->si, c);
                quad(q, x - 0.06f, y - 0.06f, 0.2f * b->co, 0.2f * b->si,  // light from the upper left
                     (Color){(unsigned char)(c.r + (255 - c.r) / 4), (unsigned char)(c.g + (255 - c.g) / 4), (unsigned char)(c.b + (255 - c.b) / 4), 255});
            } else quad(q, x, y, 0.5f * b->co, 0.5f * b->si, c);
            if (details && g->type == CELL_THRUSTER) {  // dark nozzle opposite to the push
                float px = DX[g->setting] * b->co - DY[g->setting] * b->si, py = DX[g->setting] * b->si + DY[g->setting] * b->co;
                if (s->wirings[i].turned >> k & 1) {
                    float angle = b->angle + g->setting * PI / 2 + PI * sim_input(s, i, k, INPUT_TURN);
                    px = cosf(angle);
                    py = sinf(angle);
                }
                quad(q, x - px * 0.3f, y - py * 0.3f, 0.2f * b->co, 0.2f * b->si, (Color){15, 40, 70, 255});
            }
            if (details && g->type == CELL_EYESPOT) {
                float px = DX[g->setting] * b->co - DY[g->setting] * b->si, py = DX[g->setting] * b->si + DY[g->setting] * b->co;
                quad(q, x + px * 0.2f, y + py * 0.2f, 0.18f * b->co, 0.18f * b->si, SPOT);
            }
            if (details && g->type == CELL_VANE) {
                float px = DX[g->setting] * b->co - DY[g->setting] * b->si, py = DX[g->setting] * b->si + DY[g->setting] * b->co;
                quad(q, x + px * 0.2f, y + py * 0.2f, 0.18f * b->co, 0.18f * b->si, VANE_SPOT);
            }
            if (details && g->type == CELL_BLADDER) {
                float half = bladder_gas(s, i, k) / 2;
                quad(q, x, y, half * b->co, half * b->si, BLADDER_GAS);
            }
            if (details && g->type == CELL_GRAB) {  // dark palm
                quad(q, x, y, 0.22f * b->co, 0.22f * b->si, (Color){5, 60, 66, 255});
            }
            if (details && g->type == CELL_MOUTH && g->setting >= DIET_BOTH) {
                float half = jaws_size(g->setting) / 2;
                quad(q, x, y, half * b->co, half * b->si, (Color){JAWS.r, JAWS.g, JAWS.b, 255});
            }
            if (details && g->type == CELL_EYE) {
                Color pupil = SEES_COLORS[eye_sees(g->setting)];
                Vector2 to = pupil_side(g->setting, 0.13f);
                quad(q, x, y, 0.3f * b->co, 0.3f * b->si, (Color){20, 26, 36, 255});
                quad(q, x + to.x * b->co - to.y * b->si, y + to.x * b->si + to.y * b->co, 0.16f * b->co, 0.16f * b->si, (Color){pupil.r, pupil.g, pupil.b, 255});
            }
        }
    }
    quads_draw(q);

    if (sel >= 0) {
        const Body *b = &s->bodies[sel];
        float w = fmaxf(0.25f, 2.0f / app->camera.zoom), r = sim_radius(s, sel) + 0.5f;
        DrawRing((Vector2){b->x + ox, b->y}, r, r + w, 0, 360, 48, RAYWHITE);
        float x, y;
        body_cell_position(b, s->cells[sel].of[app->selected_part].x, s->cells[sel].of[app->selected_part].y, &x, &y);
        DrawRectanglePro((Rectangle){x + ox, y, 0.4f, 0.4f}, (Vector2){0.2f, 0.2f}, b->angle * RAD2DEG, RAYWHITE);
    }
    int food = find_food(app);
    if (food >= 0) {
        float w = fmaxf(0.12f, 2.0f / app->camera.zoom);
        DrawRing((Vector2){s->food[food].x + ox, s->food[food].y}, 1.0f, 1.0f + w, 0, 360, 32, RAYWHITE);
    }
}

// The outline of a rectangle turned by angle (degrees) around its middle, grown by grow on all sides
static void draw_turned_box(Vector2 at, float length, float width, float angle, float grow, float line, Color color) {
    float c = cosf(angle * DEG2RAD), s = sinf(angle * DEG2RAD), hx = 0.5f * length + grow, hy = 0.5f * width + grow;
    Vector2 corner[4];
    for (int k = 0; k < 4; k++) {
        float x = (k == 1 || k == 2) ? hx : -hx, y = k >= 2 ? hy : -hy;
        corner[k] = (Vector2){at.x + x * c - y * s, at.y + x * s + y * c};
    }
    for (int k = 0; k < 4; k++) DrawLineEx(corner[k], corner[(k + 1) % 4], line, color);
}

// A lamp of a flat world, and the line where its light has faded out. A lamp that goes around a circle is drawn where
// it is now; its handle stays in the middle of the circle, which the editor shows.
static void draw_lamp(const App *app, const Light *l, float ox, float oy, bool chosen) {
    const Color light = {255, 225, 140, 255};
    float px = 1 / app->camera.zoom, reach = app->sim->params.light_depth * l->reach;
    Color edge = Fade(light, 0.3f);
    Vector2 at = {l->cx + ox, l->cy + oy}, anchor = {l->x + ox, l->y + oy};
    if (l->orbit > 0 && l->orbit_time != 0 && editing_map(app)) {
        DrawRing(anchor, l->orbit - 0.5f * px, l->orbit + 0.5f * px, 0, 360, 96, Fade(light, chosen ? 0.6f : 0.3f));
        DrawRectangleV((Vector2){anchor.x - 3 * px, anchor.y - 3 * px}, (Vector2){6 * px, 6 * px}, chosen ? RAYWHITE : light);
    }
    if (l->shape == LIGHT_BOX) {
        draw_turned_box(at, l->size, l->width, l->angle, reach, px, edge);
        draw_turned_box(at, l->size, l->width, l->angle, 0, 3 * px, light);
        if (chosen) draw_turned_box(at, l->size, l->width, l->angle, 0, px, RAYWHITE);
    } else if (l->shape == LIGHT_BAR) {
        Vector2 half = {0.5f * l->size * cosf(l->angle * DEG2RAD), 0.5f * l->size * sinf(l->angle * DEG2RAD)};
        Vector2 a = {at.x - half.x, at.y - half.y}, b = {at.x + half.x, at.y + half.y};
        float side = l->angle * DEG2RAD + PI / 2;
        Vector2 off = {reach * cosf(side), reach * sinf(side)};
        DrawLineEx((Vector2){a.x + off.x, a.y + off.y}, (Vector2){b.x + off.x, b.y + off.y}, px, edge);
        DrawLineEx((Vector2){a.x - off.x, a.y - off.y}, (Vector2){b.x - off.x, b.y - off.y}, px, edge);
        DrawRing(a, reach - px, reach, l->angle + 90, l->angle + 270, 48, edge);
        DrawRing(b, reach - px, reach, l->angle - 90, l->angle + 90, 48, edge);
        DrawLineEx(a, b, 4 * px, light);
        if (chosen) DrawLineEx(a, b, 1.5f * px, RAYWHITE);
    } else if (l->shape == LIGHT_RING) {
        DrawRing(at, l->size + reach - px, l->size + reach, 0, 360, 96, edge);
        if (l->size > reach) DrawRing(at, l->size - reach, l->size - reach + px, 0, 360, 96, edge);
        DrawRing(at, l->size - 2 * px, l->size + 2 * px, 0, 360, 96, light);
        if (chosen) DrawRing(at, l->size - 0.75f * px, l->size + 0.75f * px, 0, 360, 96, RAYWHITE);
    } else DrawRing(at, reach - px, reach, 0, 360, 96, edge);
    DrawCircleV(at, 6 * px, light);
    if (chosen) DrawRing(at, 9 * px, 11 * px, 0, 360, 24, RAYWHITE);
}

// --- What the map editor shows of the things placed in the world -------------
static const Color STREAM_COLOR = {120, 210, 255, 255}, HEAT_COLOR = {255, 140, 70, 255}, SPRING_COLOR = {215, 180, 120, 255};

static void draw_handle(Vector2 at, float px, Color color, bool square) {
    float r = 5 * px;
    if (square) DrawRectangleV((Vector2){at.x - r, at.y - r}, (Vector2){2 * r, 2 * r}, color);
    else DrawCircleV(at, r, color);
    DrawRing(at, r, r + 1.5f * px, 0, 360, 16, (Color){15, 20, 28, 255});
}

static void draw_arrow(Vector2 from, Vector2 to, float width, float head, Color color) {
    float dx = to.x - from.x, dy = to.y - from.y, length = hypotf(dx, dy);
    if (length < 1e-3f) return;
    dx /= length, dy /= length;
    Vector2 back = {to.x - head * dx, to.y - head * dy};
    DrawLineEx(from, back, width, color);
    DrawTriangle(to, (Vector2){back.x + 0.5f * head * dy, back.y - 0.5f * head * dx}, (Vector2){back.x - 0.5f * head * dy, back.y + 0.5f * head * dx}, color);
    DrawTriangle(to, (Vector2){back.x - 0.5f * head * dy, back.y + 0.5f * head * dx}, (Vector2){back.x + 0.5f * head * dy, back.y - 0.5f * head * dx}, color);
}

// A current as an arrow inside the band it pushes; a whirl as a circle with arrow heads the way it turns. A swinging
// one has heads at both ends, and dashes.
static void draw_stream(const App *app, const Stream *st, float ox, float oy, bool chosen) {
    float px = 1 / app->camera.zoom, line = (chosen ? 2.5f : 1.5f) * px, head = 10 * px;
    Color color = chosen ? RAYWHITE : STREAM_COLOR, band = Fade(STREAM_COLOR, chosen ? 0.35f : 0.18f);
    bool swings = st->swing > 0;
    if (st->kind == STREAM_WHIRL) {
        Vector2 at = {st->x0 + ox, st->y0 + oy};
        float r = 0.7f * st->width, way = st->speed >= 0 ? 1.0f : -1.0f;
        DrawRing(at, st->width - 0.5f * px, st->width + 0.5f * px, 0, 360, 64, band);
        for (int k = 0; k < 24; k++)
            if (!swings || k % 2 == 0) DrawRing(at, r - 0.5f * line, r + 0.5f * line, 15.0f * k, 15.0f * k + 15, 4, color);
        for (int k = 0; k < 3; k++) {  // heads pointing the way it turns
            float a = 2 * PI * k / 3, b = a + way * 0.35f;
            Vector2 from = {at.x + r * cosf(a), at.y + r * sinf(a)}, to = {at.x + r * cosf(b), at.y + r * sinf(b)};
            draw_arrow(from, to, line, head, color);
            if (swings) draw_arrow(to, from, line, head, color);
        }
        if (chosen || editing_map(app)) {
            draw_handle(at, px, color, true);
            draw_handle((Vector2){at.x + st->width, at.y}, px, color, false);
        }
        return;
    }
    Vector2 a = {st->x0 + ox, st->y0 + oy}, b = {st->x1 + ox, st->y1 + oy};
    float dx = b.x - a.x, dy = b.y - a.y, length = fmaxf(hypotf(dx, dy), 1e-3f);
    Vector2 side = {-dy / length * st->width, dx / length * st->width};
    DrawLineEx((Vector2){a.x + side.x, a.y + side.y}, (Vector2){b.x + side.x, b.y + side.y}, px, band);
    DrawLineEx((Vector2){a.x - side.x, a.y - side.y}, (Vector2){b.x - side.x, b.y - side.y}, px, band);
    if (swings) {
        Vector2 middle = {0.5f * (a.x + b.x), 0.5f * (a.y + b.y)};
        draw_arrow(middle, b, line, head, color);
        draw_arrow(middle, a, line, head, color);
    } else draw_arrow(a, b, line, head, color);
    draw_handle((Vector2){0.5f * (a.x + b.x), 0.5f * (a.y + b.y)}, px, color, true);
    draw_handle(a, px, color, false);
    draw_handle(b, px, color, false);
}

static void draw_heat_spot(const App *app, const HeatSpot *h, float ox, float oy, bool chosen) {
    float px = 1 / app->camera.zoom;
    Vector2 at = {h->x + ox, h->y + oy};
    Color color = chosen ? RAYWHITE : HEAT_COLOR;
    DrawCircleV(at, h->radius, Fade(HEAT_COLOR, 0.08f + 0.1f * fminf(h->strength, 2)));
    DrawRing(at, h->radius - (chosen ? 1.5f : 0.75f) * px, h->radius + (chosen ? 1.5f : 0.75f) * px, 0, 360, 64, color);
    for (int k = -1; k <= 1; k++) {  // three wavy lines rising, as over something hot
        float x = at.x + k * 5 * px;
        for (int j = 0; j < 6; j++) {
            float y0 = at.y + 6 * px - j * 2.5f * px, y1 = y0 - 2.5f * px;
            DrawLineEx((Vector2){x + 1.5f * px * sinf(j * 1.6f), y0}, (Vector2){x + 1.5f * px * sinf((j + 1) * 1.6f), y1}, 1.5f * px, color);
        }
    }
    draw_handle((Vector2){at.x + h->radius, at.y}, px, color, false);
}

static void draw_food_spring(const App *app, const FoodSpring *f, float ox, float oy, bool chosen) {
    float px = 1 / app->camera.zoom;
    Vector2 at = {f->x + ox, f->y + oy};
    Color color = chosen ? RAYWHITE : SPRING_COLOR;
    DrawCircleV(at, f->radius, Fade(SPRING_COLOR, 0.12f));
    DrawRing(at, f->radius - (chosen ? 1.5f : 0.75f) * px, f->radius + (chosen ? 1.5f : 0.75f) * px, 0, 360, 64, color);
    for (int k = 0; k < 3; k++) {  // three crumbs, like the food it makes
        Vector2 c = {at.x + (k - 1) * 5 * px, at.y + (k == 1 ? -3 : 2) * px};
        float r = 2.5f * px;
        DrawTriangle((Vector2){c.x, c.y - r}, (Vector2){c.x - r, c.y}, (Vector2){c.x, c.y + r}, color);
        DrawTriangle((Vector2){c.x, c.y - r}, (Vector2){c.x, c.y + r}, (Vector2){c.x + r, c.y}, color);
    }
    draw_handle((Vector2){at.x + f->radius, at.y}, px, color, false);
}

// Streams, heat spots and food springs in the map editor; lamps and vents are drawn anyway
static void draw_placed(const App *app, float ox, float oy) {
    const Sim *s = app->sim;
    for (int i = 0; i < s->params.food_spring_count; i++)
        draw_food_spring(app, &s->params.food_springs[i], ox, oy, app->picked.kind == PICK_FOOD && app->picked.index == i);
    for (int i = 0; i < s->params.heat_spot_count; i++)
        draw_heat_spot(app, &s->params.heat_spots[i], ox, oy, app->picked.kind == PICK_HEAT && app->picked.index == i);
    for (int i = 0; i < s->params.stream_count; i++)
        draw_stream(app, &s->params.streams[i], ox, oy, app->picked.kind == PICK_STREAM && app->picked.index == i);
}

// --- Glow (fine graphics only; decoration, the light itself is in the water's colour) ---
static void glow_vertex(float x, float y, Color c, unsigned char alpha) {
    rlColor4ub(c.r, c.g, c.b, alpha);
    rlVertex2f(x, y);
}

// Bright at the centre, fading out at radius r, between two angles in radians
static void glow_sector(Vector2 c, float r, float from, float to, Color color) {
    int parts = 32;
    for (int k = 0; k < parts; k++) {
        float a = from + (to - from) * k / parts, b = from + (to - from) * (k + 1) / parts;
        glow_vertex(c.x, c.y, color, color.a);
        glow_vertex(c.x + r * cosf(a), c.y + r * sinf(a), color, 0);
        glow_vertex(c.x + r * cosf(b), c.y + r * sinf(b), color, 0);
    }
}

// Bright along a to b, fading out towards a + off and b + off
static void glow_band(Vector2 a, Vector2 b, Vector2 off, Color color) {
    glow_vertex(a.x, a.y, color, color.a);
    glow_vertex(a.x + off.x, a.y + off.y, color, 0);
    glow_vertex(b.x + off.x, b.y + off.y, color, 0);
    glow_vertex(a.x, a.y, color, color.a);
    glow_vertex(b.x + off.x, b.y + off.y, color, 0);
    glow_vertex(b.x, b.y, color, color.a);
}

// Lamps of a flat world glow in their shape; in the ocean, light falls from the surface in slowly swaying rays
static void draw_glow(const App *app, float ox) {
    const Sim *s = app->sim;
    const Color warm = {255, 225, 140, 255};
    float brightness = fminf(1, s->params.light / 2) * s->daylight;
    BeginBlendMode(BLEND_ADDITIVE);
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();  // the triangles are not all wound the same way
    rlSetTexture(rlGetTextureIdDefault());
    rlBegin(RL_TRIANGLES);
    if (is_flat(s)) {
        for (int i = 0; i < s->params.light_count; i++) {
            const Light *l = &s->params.lights[i];
            Color c = warm;
            c.a = (unsigned char)(70 * brightness * fminf(1, l->strength));
            float reach = 0.7f * s->params.light_depth * l->reach;
            Vector2 at = {l->cx + ox, l->cy};
            if (l->shape == LIGHT_BOX) {  // even inside, fading out from each side and round each corner
                float angle = l->angle * DEG2RAD, co = cosf(angle), si = sinf(angle), hx = 0.5f * l->size, hy = 0.5f * l->width;
                Vector2 p[4];
                for (int k = 0; k < 4; k++) {
                    float x = (k == 1 || k == 2) ? hx : -hx, y = k >= 2 ? hy : -hy;
                    p[k] = (Vector2){at.x + x * co - y * si, at.y + x * si + y * co};
                }
                glow_vertex(p[0].x, p[0].y, c, c.a), glow_vertex(p[1].x, p[1].y, c, c.a), glow_vertex(p[2].x, p[2].y, c, c.a);
                glow_vertex(p[0].x, p[0].y, c, c.a), glow_vertex(p[2].x, p[2].y, c, c.a), glow_vertex(p[3].x, p[3].y, c, c.a);
                for (int k = 0; k < 4; k++) {  // the sides face up, right, down and left of the box, turned by its angle
                    float out = angle - PI / 2 + k * PI / 2;
                    glow_band(p[k], p[(k + 1) % 4], (Vector2){reach * cosf(out), reach * sinf(out)}, c);
                    glow_sector(p[(k + 1) % 4], reach, out, out + PI / 2, c);
                }
            } else if (l->shape == LIGHT_BAR) {
                float angle = l->angle * DEG2RAD;
                Vector2 half = {0.5f * l->size * cosf(angle), 0.5f * l->size * sinf(angle)}, side = {-reach * sinf(angle), reach * cosf(angle)};
                Vector2 a = {at.x - half.x, at.y - half.y}, b = {at.x + half.x, at.y + half.y};
                glow_band(a, b, side, c);
                glow_band(a, b, (Vector2){-side.x, -side.y}, c);
                glow_sector(a, reach, angle + PI / 2, angle + 3 * PI / 2, c);
                glow_sector(b, reach, angle - PI / 2, angle + PI / 2, c);
            } else if (l->shape == LIGHT_RING) {
                int parts = 96;
                float inside = fmaxf(l->size - reach, 0);
                for (int k = 0; k < parts; k++) {
                    float a = 2 * PI * k / parts, b = 2 * PI * (k + 1) / parts;
                    Vector2 pa = {at.x + l->size * cosf(a), at.y + l->size * sinf(a)}, pb = {at.x + l->size * cosf(b), at.y + l->size * sinf(b)};
                    glow_band(pa, pb, (Vector2){reach * cosf(a), reach * sinf(a)}, c);
                    Vector2 ia = {at.x + inside * cosf(a), at.y + inside * sinf(a)}, ib = {at.x + inside * cosf(b), at.y + inside * sinf(b)};
                    glow_vertex(pa.x, pa.y, c, c.a);
                    glow_vertex(ia.x, ia.y, c, 0);
                    glow_vertex(ib.x, ib.y, c, 0);
                    glow_vertex(pa.x, pa.y, c, c.a);
                    glow_vertex(ib.x, ib.y, c, 0);
                    glow_vertex(pb.x, pb.y, c, c.a);
                }
            } else glow_sector(at, reach, 0, 2 * PI, c);
            Color core = c;
            core.a = (unsigned char)fminf(255, 2.5f * c.a);
            glow_sector(at, fmaxf(2, 8 / app->camera.zoom), 0, 2 * PI, core);  // the lamp itself
        }
    } else {
        float w = s->width, depth = fminf(s->params.light_depth, s->height), t = (float)s->time;
        int rays = (int)fmaxf(4, w / 36);
        for (int i = 0; i < rays; i++) {
            float x = (i + 0.5f) * w / rays + 6 * sinf(0.15f * t + 1.7f * i) + ox;
            float half = 2.5f + 1.5f * ((i * 37) % 5) / 4.0f, slant = 0.12f * depth;
            Color c = {200, 235, 255, (unsigned char)(26 * brightness * (0.6f + 0.4f * sinf(0.4f * t + 2.3f * i)))};
            glow_vertex(x - half, 0, c, c.a);
            glow_vertex(x - 2 * half + slant, depth, c, 0);
            glow_vertex(x + 2 * half + slant, depth, c, 0);
            glow_vertex(x - half, 0, c, c.a);
            glow_vertex(x + 2 * half + slant, depth, c, 0);
            glow_vertex(x + half, 0, c, c.a);
        }
    }
    rlEnd();
    rlSetTexture(0);
    EndBlendMode();
    rlEnableBackfaceCulling();
}

static void draw_world(App *app) {
    const Sim *s = app->sim;
    float w = s->width, h = s->height, px = 1 / app->camera.zoom;
    Vector2 lo = GetScreenToWorld2D((Vector2){PANEL_W, 0}, app->camera);
    Vector2 hi = GetScreenToWorld2D((Vector2){(float)GetScreenWidth(), (float)GetScreenHeight()}, app->camera);
    float view_w = hi.x - lo.x;

    update_water_texture(app);
    // To the sides the world repeats. The margin catches bodies lying across an edge. Where the top and the bottom
    // meet, it also repeats upwards and downwards; those copies are drawn with the camera moved.
    const float margin = MAX_BODY_CELLS;
    bool flat = is_flat(s), wrap = s->wraps;
    int first = (int)floorf((lo.x - margin) / w), last = (int)floorf((hi.x + margin) / w);
    int above = wrap ? (int)floorf((lo.y - margin) / h) : 0, below = wrap ? (int)floorf((hi.y + margin) / h) : 0;
    for (int r = above; r <= below; r++) {
        Camera2D moved = app->camera;
        moved.target.y -= r * h;
        Vector2 lo_r = {lo.x, lo.y - r * h}, hi_r = {hi.x, hi.y - r * h};
        BeginMode2D(moved);
        // Half a tile is left out at the top and bottom, where smoothing would mix surface and floor
        float cut = wrap ? 0 : 0.5f;
        DrawTexturePro(app->water, (Rectangle){lo.x / WATER_TILE, cut, view_w / WATER_TILE, s->water_h - 2 * cut},
                       (Rectangle){lo.x, 0, view_w, h}, (Vector2){0, 0}, 0, WHITE);
        if (app->graphics == GRAPHICS_FINE)
            for (int c = first; c <= last; c++) draw_glow(app, c * w);
        for (int c = first; c <= last; c++) draw_specks(app, c * w);
        for (int c = first; c <= last; c++) draw_objects(app, c * w, lo_r, hi_r);
        // How the water flows, while what moves it is being changed
        if (app->tool == TOOL_CURRENT || app->tool == TOOL_WHIRL || app->tool == TOOL_VENT || app->tool == TOOL_WORLD ||
            app->picked.kind == PICK_STREAM || app->picked.kind == PICK_VENT)
            for (int c = first; c <= last; c++) draw_currents(app, c * w, lo_r, hi_r);
        EndMode2D();
    }
    BeginMode2D(app->camera);

    // Sky, waves and sand, or the walls of a flat world
    if (flat && !wrap) {
        Color wall = {44, 48, 56, 255};
        if (lo.y < 0) DrawRectangleRec((Rectangle){lo.x, lo.y, view_w, -lo.y}, wall);
        if (hi.y > h) DrawRectangleRec((Rectangle){lo.x, h, view_w, hi.y - h}, wall);
    }
    if (!flat && lo.y < 0) DrawRectangleGradientV((int)floorf(lo.x), (int)floorf(lo.y), (int)view_w + 2, (int)ceilf(-lo.y), (Color){44, 78, 104, 255}, (Color){128, 176, 196, 255});
    int waves = (int)roundf(w / 40);  // whole waves, so they continue across the edge
    Vector2 before = {0};
    for (int i = 0; i <= 200 && !flat; i++) {
        float x = lo.x + view_w * i / 200, t = (float)s->time;
        Vector2 at = {x, 0.6f * sinf(x / w * waves * 2 * PI + t) + 0.4f * sinf(x / w * waves * 3 * 2 * PI - 1.7f * t)};
        if (i) DrawLineEx(before, at, fmaxf(1.2f, 2 * px), (Color){205, 235, 240, 255});
        before = at;
    }
    if (!flat && hi.y > h) DrawRectangleGradientV((int)floorf(lo.x), (int)h, (int)view_w + 2, (int)ceilf(hi.y - h) + 1, (Color){104, 88, 66, 255}, (Color){48, 40, 32, 255});

    Color light = {255, 225, 140, 255};
    float depth = s->params.light_depth;
    if (!flat && depth < h) DrawLineEx((Vector2){lo.x, depth}, (Vector2){hi.x, depth}, px, Fade(light, 0.3f));
    for (int r = above; r <= below; r++)
        for (int c = first; c <= last; c++) {
            if (r == 0) draw_scenery(app, c * w);
            if (editing_map(app)) draw_placed(app, c * w, r * h);
            for (int i = 0; i < count_of(s, PICK_LIGHT); i++)
                draw_lamp(app, &s->params.lights[i], c * w, r * h, app->picked.kind == PICK_LIGHT && app->picked.index == i);
            if (!flat) {
                Vector2 at = {s->width / 2 + c * w, depth};
                DrawCircleV(at, 6 * px, light);
                if (app->picked.kind == PICK_DEPTH) DrawRing(at, 9 * px, 11 * px, 0, 360, 24, RAYWHITE);
            }
        }

    // Where the mouse is, what a click would do: a brush shows its size, the others what they put there
    if (editing_map(app) && !mouse_over_ui(app) && !app->setup_open && !app->grounds_open && app->drag.kind == PICK_NONE) {
        static const Color RINGS[TOOL_COUNT] = {[TOOL_STONE] = {245, 245, 245, 255}, [TOOL_ERASE] = {255, 120, 110, 255},
                                                [TOOL_CURRENT] = {120, 210, 255, 255}, [TOOL_WHIRL] = {120, 210, 255, 255},
                                                [TOOL_HEAT] = {255, 140, 70, 255}, [TOOL_FOOD] = {215, 180, 120, 255}, [TOOL_LIGHT] = {255, 225, 130, 255}, [TOOL_VENT] = {235, 175, 110, 255}};
        Vector2 at = GetScreenToWorld2D(GetMousePosition(), app->camera), wrapped = at;
        wrapped.x -= floorf(wrapped.x / w) * w;
        if (wrap) wrapped.y -= floorf(wrapped.y / h) * h;
        bool over = !is_brush(app->tool) && pick_at(app, wrapped).kind != PICK_NONE;
        if (is_brush(app->tool)) DrawCircleLinesV(at, app->stone_brush, RINGS[app->tool]);
        else if (over) DrawRing(at, 12 * px, 13.5f * px, 0, 360, 24, RAYWHITE);  // a click picks what is here
        else if (RINGS[app->tool].a) {
            DrawCircleLinesV(at, 10 * px, RINGS[app->tool]);  // a click puts a new one here
            DrawLineEx((Vector2){at.x - 4 * px, at.y}, (Vector2){at.x + 4 * px, at.y}, 1.5f * px, RINGS[app->tool]);
            DrawLineEx((Vector2){at.x, at.y - 4 * px}, (Vector2){at.x, at.y + 4 * px}, 1.5f * px, RINGS[app->tool]);
        }
    }

    // Dim the repeated parts, so it is clear where the world itself is
    Color shade = {10, 13, 18, 150};
    if (lo.x < 0) DrawRectangleRec((Rectangle){lo.x, lo.y, -lo.x, hi.y - lo.y}, shade);
    if (hi.x > w) DrawRectangleRec((Rectangle){w, lo.y, hi.x - w, hi.y - lo.y}, shade);
    if (wrap && lo.y < 0) DrawRectangleRec((Rectangle){fmaxf(lo.x, 0), lo.y, fminf(hi.x, w) - fmaxf(lo.x, 0), -lo.y}, shade);
    if (wrap && hi.y > h) DrawRectangleRec((Rectangle){fmaxf(lo.x, 0), h, fminf(hi.x, w) - fmaxf(lo.x, 0), hi.y - h}, shade);
    EndMode2D();
}

static void text_row(float *y, const char *label, const char *value) {
    DrawText(label, 16, (int)*y, 10, DIM_TEXT);
    DrawText(value, 150, (int)*y, 10, RAYWHITE);
    *y += 16;
}

static void finish_edit(App *app, float lo, float hi) {
    char *end;
    float v = strtof(app->edit_text, &end);
    if (end != app->edit_text) *app->editing = fminf(fmaxf(v / app->edit_shown, lo), hi);
    app->editing = NULL;
}

// Click, type a number, confirm with Enter or a click elsewhere; Escape cancels
static void number_field(App *app, Rectangle r, float *value, float lo, float hi, const char *fmt) {
    float shown = app->shown > 0 ? app->shown : 1;
    bool hover = !GuiIsLocked() && CheckCollisionPointRec(GetMousePosition(), r);
    bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

    if (app->editing == value) {
        size_t len = strlen(app->edit_text);
        for (int c = GetCharPressed(); c; c = GetCharPressed()) {
            if (c == ',') c = '.';
            if ((c < '0' || c > '9') && c != '.') continue;
            if (app->edit_fresh) len = 0;
            app->edit_fresh = false;
            if (len + 1 < sizeof app->edit_text && len < 9) app->edit_text[len++] = (char)c;
            app->edit_text[len] = 0;
        }
        if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) {
            if (app->edit_fresh) len = 0;
            app->edit_fresh = false;
            app->edit_text[len ? len - 1 : 0] = 0;
        }
        if (IsKeyPressed(KEY_ESCAPE)) app->editing = NULL;
        else if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || (click && !hover)) finish_edit(app, lo, hi);
    } else if (click && hover && !app->editing) {
        app->editing = value;
        app->edit_shown = shown;
        app->edit_fresh = true;
        strcpy(app->edit_text, TextFormat(fmt, *value * shown));
        while (GetCharPressed()) {}  // forget keys typed before the click
    }

    bool active = app->editing == value;
    DrawRectangleRec(r, active ? (Color){16, 22, 30, 255} : (Color){36, 43, 54, 255});
    DrawRectangleLinesEx(r, 1, active ? (Color){151, 232, 255, 255} : hover ? DIM_TEXT : (Color){60, 70, 86, 255});
    const char *text = active ? app->edit_text : TextFormat(fmt, *value * shown);
    int x = (int)r.x + 6, y = (int)r.y + 4;
    if (active && app->edit_fresh) DrawRectangle(x - 2, y - 1, MeasureText(text, 10) + 4, 12, (Color){50, 100, 140, 255});
    DrawText(text, x, y, 10, RAYWHITE);
    if (active && !app->edit_fresh) DrawRectangle(x + MeasureText(text, 10) + 2, y - 1, 1, 12, RAYWHITE);
}

static void slider(App *app, Rectangle bar, Rectangle number, float *value, float lo, float hi, const char *fmt) {
    // The number field goes first: a click on a slider must confirm the edit before it moves the value
    number_field(app, number, value, lo, hi, fmt);
    // Drawing a slider squeezes its value into the range, so it gets a copy. Proving grounds use values outside.
    float before = fminf(fmaxf(*value, lo), hi), now = before;
    GuiSlider(bar, NULL, NULL, &now, lo, hi);
    if (now != before) *value = now;
}

// A setting of the mechanics: the number is shown in its own unit, see Setting.shown, and without decimals where it has
// none. What the slider is dragged to is rounded to three digits of that number.
static void setting_slider(App *app, Rectangle bar, Rectangle number, float *value, float lo, float hi, float shown) {
    float before = *value;
    bool typed = app->editing == value;  // a typed number stays as it was typed
    app->shown = shown;
    slider(app, bar, number, value, lo, hi, "%.6g");
    app->shown = 0;
    if (*value != before && !typed && *value != 0) {
        float v = *value * shown, digits = powf(10, 2 - floorf(log10f(fabsf(v))));
        *value = fminf(fmaxf(roundf(v * digits) / digits / shown, lo), hi);
    }
}

static void slider_row(App *app, float x, float *y, float pitch, const char *label, float *value, float lo, float hi, const char *fmt) {
    DrawText(label, (int)x, (int)*y + 4, 10, DIM_TEXT);
    slider(app, (Rectangle){x + 76, *y, 104, 18}, (Rectangle){x + 188, *y, 50, 18}, value, lo, hi, fmt);
    *y += pitch;
}

static void draw_graph(const App *app, Rectangle r) {
    DrawRectangleRec(r, (Color){16, 22, 30, 255});
    int peak = 1;
    for (int i = 0; i < app->history_count; i++)
        if (app->history[i] > peak) peak = app->history[i];
    Vector2 prev = {0};
    for (int i = 0; i < app->history_count; i++) {
        Vector2 p = {r.x + i * r.width / (HISTORY - 1), r.y + r.height * (1 - 0.75f * app->history[i] / peak)};
        if (i) DrawLineV(prev, p, (Color){120, 220, 150, 255});
        prev = p;
    }
    DrawText(TextFormat("Population, peak %d", peak), (int)r.x + 4, (int)r.y + 3, 10, DIM_TEXT);
}

static void draw_panel(App *app) {
    Sim *s = app->sim;
    if (GetTime() >= app->next_stats) {
        app->stats = sim_stats(s);
        app->next_stats = GetTime() + 0.25;
    }
    const SimStats *st = &app->stats;
    DrawRectangle(0, 0, PANEL_W, GetScreenHeight(), (Color){26, 31, 40, 255});

    float y = 16;
    if (GuiButton((Rectangle){16, y, 48, 26}, app->paused ? "Play" : "Pause")) app->paused = !app->paused;
    bool turbo = app->turbo;
    GuiToggle((Rectangle){68, y, 48, 26}, "Turbo", &turbo);
    if (turbo != app->turbo) toggle_turbo(app);
    if (GuiButton((Rectangle){120, y, 60, 26}, "Menu")) open_menu(app);
    if (GuiButton((Rectangle){184, y, 70, 26}, s->params.new_life_basic ? "+200 basic" : "+200 random")) sim_spawn_random(s, 200);
    y += 40;

    float speed = app->speed;
    slider_row(app, 16, &y, 21, "Speed", &app->speed, 0.25f, 30.0f, "%.2f");
    if (app->speed != speed) app->turbo = false;  // choosing a speed ends turbo
    y += 6;

    text_row(&y, "Time", TextFormat("%d s", (int)s->time));
    text_row(&y, "Creatures", TextFormat("%d", st->creatures));
    text_row(&y, "  live on the water", TextFormat("%d", st->leaf_only));
    text_row(&y, "  live on food", TextFormat("%d", st->mouth_only));
    text_row(&y, "  live on both", TextFormat("%d", st->mixed));
    text_row(&y, "With thruster", TextFormat("%d", st->movers));
    text_row(&y, "With connections", TextFormat("%d", st->wired));
    text_row(&y, "Average size", TextFormat("%.1f cells", st->avg_cells));
    text_row(&y, "Newest generation", TextFormat("%d", st->max_generation));
    text_row(&y, "Food pieces", TextFormat("%d", st->food));
    double total = st->energy_living + st->energy_food + st->energy_water;
    text_row(&y, "Energy", "living / food / water");
    text_row(&y, "", TextFormat("%.0f / %.0f / %.0f %%", 100 * st->energy_living / total, 100 * st->energy_food / total, 100 * st->energy_water / total));
    if (s->params.day > 0) {
        double turns = s->time / s->params.day;
        float hour = (float)(24 * (turns - floor(turns))) + 12;  // the world starts at noon
        text_row(&y, "Time of day", TextFormat("%02d:%02d, light %.0f %%", (int)fmodf(hour, 24), (int)(60 * (hour - floorf(hour))), 100 * s->daylight));
    }
    text_row(&y, "Running at", app->paused ? "paused" : TextFormat("%.1f x real time", app->real_speed));
    text_row(&y, "Performance", TextFormat("%d fps, %.2f ms/step", GetFPS(), app->step_ms));
    y += 8;

    for (int t = 0; t < CELL_TYPE_COUNT; t++) {
        DrawRectangle(16, (int)y, 10, 10, cell_color(t));
        DrawText(CELL_DEFS[t].name, 32, (int)y, 10, RAYWHITE);
        DrawText(TextFormat("%d", st->cells_by_type[t]), 150, (int)y, 10, RAYWHITE);
        y += 16;
    }
    y += 8;
    draw_graph(app, (Rectangle){16, y, PANEL_W - 32, 64});
    y += 76;

    if (GuiButton((Rectangle){16, y, 117, 22}, app->tool == TOOL_LOOK ? "Edit map" : "Close map editor")) toggle_tool(app, app->tool == TOOL_LOOK ? TOOL_STONE : app->tool);
    if (GuiButton((Rectangle){137, y, 117, 22}, "History")) toggle_page(app, PAGE_HISTORY);
    float bottom = (float)GetScreenHeight();
    if (GuiButton((Rectangle){16, bottom - 86, 57, 24}, "Mechanics")) toggle_page(app, PAGE_MECHANICS);
    if (GuiButton((Rectangle){76, bottom - 86, 57, 24}, "Statistics")) toggle_page(app, PAGE_STATISTICS);
    if (GuiButton((Rectangle){136, bottom - 86, 57, 24}, "Lineages")) toggle_page(app, PAGE_LINEAGES);
    if (GuiButton((Rectangle){196, bottom - 86, 58, 24}, "Grounds")) app->grounds_open = true;
    DrawText("Edit map: lights, currents, heat, the world", 16, (int)bottom - 52, 10, DIM_TEXT);
    DrawText("Space pause, T turbo, F fit the view, Esc menu", 16, (int)bottom - 36, 10, DIM_TEXT);
    DrawText("Wheel to zoom, right-drag to pan, B edit map", 16, (int)bottom - 20, 10, DIM_TEXT);
}

// --- Inspector ------------------------------------------------------------

// Draws text broken into lines that fit the width; returns the height used
static float wrapped_text(const char *text, float x, float y, int width, Color color) {
    char line[128] = "";
    float top = y;
    while (*text) {
        int word = (int)strcspn(text, " ");
        const char *longer = TextFormat(line[0] ? "%s %.*s" : "%s%.*s", line, word, text);
        if (line[0] && MeasureText(longer, 10) > width) {
            DrawText(line, (int)x, (int)y, 10, color);
            y += 14;
            longer = TextFormat("%.*s", word, text);
        }
        TextCopy(line, longer);
        text += word;
        if (*text == ' ') text++;
    }
    DrawText(line, (int)x, (int)y, 10, color);
    return y + 14 - top;
}

static void info_row(float x, float *y, const char *label, const char *value) {
    DrawText(label, (int)x, (int)*y, 10, DIM_TEXT);
    DrawText(value, (int)x + 110, (int)*y, 10, RAYWHITE);
    *y += 16;
}

static int open_sides(const BodyPlan *g, int part) {
    int open = 4;
    for (int i = 0; i < g->count; i++)
        if (abs(g->cells[i].x - g->cells[part].x) + abs(g->cells[i].y - g->cells[part].y) == 1) open--;
    return open;
}

static Color signal_color(float value) {
    return value > 0.01f ? (Color){255, 240, 90, 255} : value < -0.01f ? (Color){255, 80, 80, 255} : (Color){170, 180, 195, 255};
}

// Where the cells of a body go when it is drawn, not rotated, in the middle of an area
typedef struct { float left, top, size; } BodyLayout;

static BodyLayout fit_body(const BodyPlan *g, Rectangle area, float margin, float largest) {
    int x0 = g->cells[0].x, x1 = x0, y0 = g->cells[0].y, y1 = y0;
    for (int i = 1; i < g->count; i++) {
        if (g->cells[i].x < x0) x0 = g->cells[i].x;
        if (g->cells[i].x > x1) x1 = g->cells[i].x;
        if (g->cells[i].y < y0) y0 = g->cells[i].y;
        if (g->cells[i].y > y1) y1 = g->cells[i].y;
    }
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    float size = floorf(fminf(largest, fminf((area.width - margin) / w, (area.height - margin) / h)));
    return (BodyLayout){floorf(area.x + (area.width - w * size) / 2) - x0 * size,
                        floorf(area.y + (area.height - h * size) / 2) - y0 * size, size};
}

// turn is how far a thruster is turned, see INPUT_TURN
static Rectangle draw_cell(BodyLayout l, const BodyCell *cell, float turn) {
    Rectangle r = {l.left + cell->x * l.size, l.top + cell->y * l.size, l.size - 1, l.size - 1};
    DrawRectangleRec(r, cell_color(cell->type));
    if (cell->type == CELL_THRUSTER)
        DrawRectanglePro((Rectangle){r.x + r.width / 2, r.y + r.height / 2, l.size * 0.4f, l.size * 0.4f},
                         (Vector2){l.size * 0.5f, l.size * 0.2f}, cell->setting * 90.0f + turn * 180, (Color){15, 40, 70, 255});
    if (cell->type == CELL_GRAB)
        DrawRectangleRec((Rectangle){r.x + r.width * 0.28f, r.y + r.height * 0.28f, r.width * 0.44f, r.height * 0.44f}, (Color){5, 60, 66, 255});
    if (cell->type == CELL_MOUTH && cell->setting >= DIET_BOTH) {
        float size = jaws_size(cell->setting) * r.width;
        DrawRectangleRec((Rectangle){r.x + (r.width - size) / 2, r.y + (r.height - size) / 2, size, size}, JAWS);
    }
    if (cell->type == CELL_EYESPOT || cell->type == CELL_VANE) {
        float size = r.width * 0.36f, shift = r.width * 0.2f;
        DrawRectangleRec((Rectangle){r.x + (r.width - size) / 2 + DX[cell->setting] * shift, r.y + (r.height - size) / 2 + DY[cell->setting] * shift, size, size},
                         cell->type == CELL_VANE ? VANE_SPOT : SPOT);
    }
    if (cell->type == CELL_BLADDER) {  // as full as it is when nothing is connected
        float size = r.width * 0.3f * (1 - bladder_default(cell->setting)) + 1;
        DrawRectangleRec((Rectangle){r.x + (r.width - size) / 2, r.y + (r.height - size) / 2, size, size}, BLADDER_GAS);
    }
    if (cell->type == CELL_EYE) {
        Vector2 middle = {r.x + r.width / 2, r.y + r.height / 2};
        DrawCircleV(middle, l.size * 0.32f, (Color){20, 26, 36, 255});
        Vector2 to = pupil_side(cell->setting, l.size * 0.13f);
        DrawCircleV((Vector2){middle.x + to.x, middle.y + to.y}, l.size * 0.18f, SEES_COLORS[eye_sees(cell->setting)]);
    }
    return r;
}

static void draw_small_body(const BodyPlan *plan, Rectangle r) {
    DrawRectangleRec(r, (Color){16, 22, 30, 255});
    BodyLayout l = fit_body(plan, r, 6, 12);
    for (int k = 0; k < plan->count; k++) draw_cell(l, &plan->cells[k], 0);
}

static float turn_of(const Sim *s, int creature, int cell) {
    return s->wirings[creature].turned >> cell & 1 ? sim_input(s, creature, cell, INPUT_TURN) : 0;
}

// The whole body. Clicking a part selects it.
static void draw_body(App *app, int creature, Rectangle area) {
    const BodyPlan plan = sim_plan(app->sim, creature), *g = &plan;
    const Wiring *wiring = &app->sim->wirings[creature];
    const Signals *signals = &app->sim->signals[creature];
    BodyLayout l = fit_body(g, area, 16, 40);
    float size = l.size;
    DrawRectangleRec(area, (Color){16, 22, 30, 255});
    for (int i = 0; i < g->count; i++) {
        Rectangle r = draw_cell(l, &g->cells[i], turn_of(app->sim, creature, i));
        bool hover = !GuiIsLocked() && CheckCollisionPointRec(GetMousePosition(), r);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) app->selected_part = i;
        if (i == app->selected_part) DrawRectangleLinesEx(r, 3, RAYWHITE);
        else if (hover) DrawRectangleLinesEx(r, 1, RAYWHITE);
    }
    // Dots run along each wire towards its end. Wires of other parts than the selected one are faint.
    for (int i = 0; i < wiring->count; i++) {
        Wire w = wiring->wires[i];
        const BodyCell *from = &g->cells[w.from], *to = &g->cells[w.to];
        Vector2 a = {l.left + (from->x + 0.5f) * size, l.top + (from->y + 0.5f) * size};
        Vector2 b = {l.left + (to->x + 0.5f) * size, l.top + (to->y + 0.5f) * size};
        float value = wire_source(signals, w) * w.weight / WEIGHT_ONE;
        Color color = signal_color(value);
        bool own = w.from == app->selected_part || w.to == app->selected_part;
        Color outline = {10, 14, 20, 255};
        if (!own) color.a = outline.a = 130;
        if (w.from == w.to) {
            DrawCircleLinesV((Vector2){a.x, a.y - size * 0.25f}, size * 0.2f, color);
            continue;
        }
        // Bent to one side, so that wires in both directions and along a row of cells stay apart
        Vector2 bend = {(a.x + b.x) / 2 - (b.y - a.y) * 0.25f, (a.y + b.y) / 2 + (b.x - a.x) * 0.25f};
        DrawSplineSegmentBezierQuadratic(a, bend, b, own ? 6 : 4, outline);
        DrawSplineSegmentBezierQuadratic(a, bend, b, own ? 3 : 2, color);
        Vector2 dot = GetSplinePointBezierQuad(a, bend, b, (float)fmod(GetTime(), 1.0));
        DrawCircleV(dot, own ? 6 : 4, outline);
        DrawCircleV(dot, own ? 4.5f : 3, color);
    }
}

static void draw_part_details(const App *app, int creature, float x, float *y) {
    static const char *DIRECTIONS[4] = {"right", "down", "left", "up"};
    static const char *FUNCTIONS[NEURON_FUNCTION_COUNT] = {
        "add: passes on the sum", "ReLU: negative becomes 0", "cosine", "tangent", "first input / all others", "first input x all others",
        "size, without the sign", "1 if above 0, else 0", "memory: follows slowly", "rhythm: swings", "random: changes at times",
        "pain: its most damaged cell"};
    const Sim *s = app->sim;
    const BodyPlan plan = sim_plan(s, creature), *g = &plan;
    const Wiring *wiring = &s->wirings[creature];
    const BodyCell *part = &g->cells[app->selected_part];
    const CellDef *def = &CELL_DEFS[part->type];
    const CellStats *stats = &s->params.cells[part->type];

    DrawText(TextFormat("Selected part: %s", def->name), (int)x, (int)*y, 10, RAYWHITE);
    *y += 18;
    *y += wrapped_text(def->description, x, *y, INSPECTOR_W - 32, DIM_TEXT) + 4;
    info_row(x, y, "Health", TextFormat("%.0f %%", 100 * (1 - s->cells[creature].of[app->selected_part].damage / stats->toughness)));
    info_row(x, y, "Open sides", TextFormat("%d of 4, they let the wear in", sim_open_sides(s, creature, app->selected_part)));
    info_row(x, y, "Wears out by", TextFormat("%.2f damage per 100 s", 100 * sim_cell_wear(s, creature, app->selected_part)));
    info_row(x, y, "Weight", TextFormat("%.1f", stats->mass));
    info_row(x, y, "Built for", TextFormat("%.1f energy", energy_value(s->prices[creature].of[part->type])));
    info_row(x, y, "Stores", TextFormat("%.0f energy", stats->storage));
    bool in_world = app->ancestor < 0;
    if (part->type == CELL_LEAF && in_world) {
        float px, py;
        body_cell_position(&s->bodies[creature], part->x, part->y, &px, &py);
        info_row(x, y, "Light here", TextFormat("%.2f", sim_light(s, px, py) * sim_shade(s, px, py)));
        info_row(x, y, "Offers now", TextFormat("%.2f energy/s", sim_leaf_income(s, px, py)));
    } else if (part->type == CELL_MOUTH) {
        info_row(x, y, "Can use", TextFormat("%.0f %% of food, %.0f %% of prey", 100 - 100 * prey_share(part->setting), 100 * prey_share(part->setting)));
        if (part->setting >= DIET_BOTH) {
            bool connected = wiring->connected >> app->selected_part & 1;
            float bite = connected ? fmaxf(0, sim_input(s, creature, app->selected_part, INPUT_MAIN)) : g->traits[TRAIT_BITE];
            info_row(x, y, "Bites", TextFormat("at %.0f %%%s", 100 * bite, connected ? "" : " (default)"));
        }
        info_row(x, y, "Digesting", TextFormat("%.1f of %.0f energy", energy_value(s->cells[creature].of[app->selected_part].content), s->params.mouth_size));
        info_row(x, y, "Open sides", TextFormat("%d of 4", open_sides(g, app->selected_part)));
    } else if (part->type == CELL_THRUSTER) {
        bool connected = wiring->connected >> app->selected_part & 1;
        float push = connected ? sim_input(s, creature, app->selected_part, INPUT_MAIN) : s->bodies[creature].push;
        info_row(x, y, "Pushes", TextFormat("%s, at %.0f %%%s", DIRECTIONS[push < 0 ? (part->setting + 2) % 4 : part->setting],
                                            100 * fabsf(push), connected ? "" : " (default)"));
        if (wiring->turned >> app->selected_part & 1)
            info_row(x, y, "Turned from there", TextFormat("%+.0f degrees", 180 * turn_of(s, creature, app->selected_part)));
    } else if (part->type == CELL_GRAB) {
        bool connected = wiring->connected >> app->selected_part & 1;
        float grip = connected ? fmaxf(0, sim_input(s, creature, app->selected_part, INPUT_MAIN)) : g->traits[TRAIT_GRIP];
        info_row(x, y, "Holds", TextFormat("at %.0f %%%s", 100 * grip, connected ? "" : " (default)"));
    } else if (part->type == CELL_NEURON) {
        info_row(x, y, "Function", FUNCTIONS[part->setting]);
    } else if (part->type == CELL_EYE) {
        View v = sim_view(s, creature, app->selected_part);
        info_row(x, y, "Sees", TextFormat("%s, %.0f far", SEES_NAMES[eye_sees(part->setting)], v.range));
        info_row(x, y, "Faces", TextFormat("%s, %d deg wide", DIRECTIONS[eye_faces(part->setting)], eye_width(part->setting) * EYE_STEP));
    } else if (part->type == CELL_EYESPOT) {
        float px, py;
        body_cell_position(&s->bodies[creature], part->x, part->y, &px, &py);
        if (in_world) info_row(x, y, "Light here", TextFormat("%.2f", sim_light(s, px, py) * sim_shade(s, px, py)));
        info_row(x, y, "Faces", DIRECTIONS[part->setting]);
    } else if (part->type == CELL_CHEMO && in_world) {
        float px, py;
        body_cell_position(&s->bodies[creature], part->x, part->y, &px, &py);
        info_row(x, y, "Heat here", TextFormat("%.2f", sim_heat(s, px, py)));
    } else if (part->type == CELL_VANE) {
        info_row(x, y, "Faces", DIRECTIONS[part->setting]);
    } else if (part->type == CELL_BLADDER) {
        bool connected = wiring->connected >> app->selected_part & 1;
        float fill = connected ? sim_input(s, creature, app->selected_part, INPUT_MAIN) : bladder_default(part->setting);
        info_row(x, y, "Weight now", TextFormat("%.2f%s", 1 + s->params.bladder_lift * fmaxf(-1, fminf(1, fill)), connected ? "" : " (default)"));
    }
    int in = 0, out = 0;
    for (int i = 0; i < wiring->count; i++) {
        in += wiring->wires[i].to == app->selected_part;
        out += wiring->wires[i].from == app->selected_part;
    }
    info_row(x, y, "Connections", takes_input(part->type) ? TextFormat("%d in, %d out", in, out) : TextFormat("%d out, takes none", out));
    if (wiring->connected >> app->selected_part & 1) info_row(x, y, "Receives", TextFormat("%+.2f", sim_input(s, creature, app->selected_part, INPUT_MAIN)));
    if (out && part->type == CELL_EYE) {
        const Signals *signals = &s->signals[creature];
        int k = app->selected_part;
        info_row(x, y, "How much, near", TextFormat("%+.2f, %+.2f", signals->of[k], signals->nearness[k]));
        info_row(x, y, "Angle, alike", TextFormat("%+.2f, %+.2f", signals->angle[k], signals->kin[k]));
    } else if (out && part->type == CELL_EYESPOT) {
        const Signals *signals = &s->signals[creature];
        info_row(x, y, "Light, angle", TextFormat("%+.2f, %+.2f", signals->of[app->selected_part], signals->angle[app->selected_part]));
    } else if (out && part->type == CELL_VANE) {
        const Signals *signals = &s->signals[creature];
        info_row(x, y, "Flow, angle", TextFormat("%+.2f, %+.2f", signals->of[app->selected_part], signals->angle[app->selected_part]));
    } else if (out && part->type == CELL_THRUSTER) {
        const Signals *signals = &s->signals[creature];
        info_row(x, y, "Sends push, turn", TextFormat("%+.2f, %+.2f", signals->of[app->selected_part], signals->angle[app->selected_part]));
    } else if (out) info_row(x, y, "Sends", TextFormat("%+.2f", s->signals[creature].of[app->selected_part]));
}

// The selected piece of food, in the place of the inspector
static void draw_food_info(App *app, int i) {
    const Sim *s = app->sim;
    const Food *f = &s->food[i];
    Rectangle box = {(float)(GetScreenWidth() - INSPECTOR_W - 12), 12, INSPECTOR_W, app->inspector.height};
    float x = box.x + 16, y = box.y + 14, energy = energy_value(f->energy), sinks = f->sink * s->params.sink;
    DrawRectangleRec(box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(box, 1, (Color){70, 80, 95, 255});
    DrawText("Food", (int)x, (int)y, 20, RAYWHITE);
    bool close = GuiButton((Rectangle){box.x + box.width - 38, y - 2, 24, 22}, "x");
    y += 32;
    info_row(x, &y, "Energy", TextFormat("%.2f", energy));
    info_row(x, &y, "Rots", TextFormat("%.3f energy/s, half in %.0f s", energy * 0.6931f / s->params.food_half_life, s->params.food_half_life));
    info_row(x, &y, "In the water", fabsf(sinks) < 0.005f ? "floats" : TextFormat(sinks > 0 ? "sinks, %.2f per s" : "rises, %.2f per s", fabsf(sinks)));
    info_row(x, &y, "Moves", TextFormat("%.2f per s", hypotf(f->vx, f->vy)));
    info_row(x, &y, "Place", TextFormat("%.0f, %.0f", f->x, f->y));
    y += 4;
    y += wrapped_text("What a broken or dead cell left behind, or what a food spring made. A mouth made for food eats it; what nobody eats rots "
                      "into the water, and a small rest dissolves at once. The larger and brighter it is drawn, the more energy it holds.",
                      x, y, INSPECTOR_W - 32, DIM_TEXT) + 8;
    box.height = y - box.y + 6;
    app->inspector = box;
    app->network = (Rectangle){0};
    if (close || (!app->editing && !app->setup_open && !app->grounds_open && app->page == PAGE_NONE && !app->escape_taken && IsKeyPressed(KEY_ESCAPE))) {
        app->food_selected = false;
        app->inspector = (Rectangle){0};
    }
}

static void draw_inspector(App *app) {
    const Sim *s = app->sim;
    if (app->selected_id) app->food_selected = false;  // a creature was chosen elsewhere, like in the statistics
    int food = find_food(app);
    if (food >= 0) {
        draw_food_info(app, food);
        return;
    }
    int sel = find_shown(app);
    if (sel < 0) {
        app->inspector = app->network = (Rectangle){0};
        return;
    }
    const Body *b = &s->bodies[sel];
    const BodyPlan plan = sim_plan(s, sel), *g = &plan;
    // The height depends on the content, so the background uses the one from the last frame
    Rectangle box = {(float)(GetScreenWidth() - INSPECTOR_W - 12), 12, INSPECTOR_W, app->inspector.height};
    float x = box.x + 16, y = box.y + 14;
    int width = INSPECTOR_W - 32;
    DrawRectangleRec(box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(box, 1, (Color){70, 80, 95, 255});

    const Lineage *ancestor = app->ancestor >= 0 ? &app->timeline[app->ancestor] : NULL;
    DrawText(ancestor ? TextFormat("First of #%u", ancestor->id) : TextFormat("Creature #%u", b->id), (int)x, (int)y, 20, RAYWHITE);
    if (!ancestor && app->dead_id == app->selected_id) DrawText("DEAD", (int)(box.x + box.width) - 76, (int)y + 5, 10, (Color){255, 110, 100, 255});
    bool close = GuiButton((Rectangle){box.x + box.width - 38, y - 2, 24, 22}, "x");
    y += 32;
    if (ancestor) {
        info_row(x, &y, "Lineage", TextFormat("#%u, generation %d", ancestor->id, ancestor->first_generation));
        info_row(x, &y, "Began", TextFormat("after %.0f s", ancestor->start));
        info_row(x, &y, "Came from", ancestor->from ? TextFormat("lineage #%u", ancestor->from) : "no other lineage");
    } else {
        info_row(x, &y, "Lineage", TextFormat("#%u, generation %d", app->last_seen_lineage, b->generation));
        info_row(x, &y, "Energy", TextFormat("%.1f of %.1f", energy_value(b->energy), energy_value(b->max_energy)));
        info_row(x, &y, "Divides at", TextFormat("%.1f energy, to %.0f deg.", energy_value(b->divide_at), 360 * g->traits[TRAIT_CHILD_SIDE]));
    }
    info_row(x, &y, "Costs in total", TextFormat("%.2f energy/s", (b->upkeep + b->effort) * s->params.upkeep));
    info_row(x, &y, "Weight", TextFormat("%.1f", 1 / b->inv_mass));
    info_row(x, &y, "DNA", TextFormat("%d bits, %d connections", s->dna[sel].length, s->wirings[sel].count));
    if (!ancestor) info_row(x, &y, "Age", TextFormat(app->dead_id == app->selected_id ? "%.0f s, died after %.0f s" : "%.0f s", b->age, app->died));
    float least_wear = INFINITY, most_wear = 0;  // the water and the light wear a cell through its open sides
    for (int k = 0; k < b->cell_count; k++) {
        float wear = 100 * sim_cell_wear(s, sel, k);
        least_wear = fminf(least_wear, wear);
        most_wear = fmaxf(most_wear, wear);
    }
    info_row(x, &y, "Wears out by", most_wear - least_wear < 0.005f ? TextFormat("%.2f damage per 100 s", most_wear) : TextFormat("%.2f to %.2f damage per 100 s", least_wear, most_wear));
    info_row(x, &y, "Heals up to", TextFormat("%.1f damage per 100 s", 100 * b->pace * s->params.heal_rate));
    info_row(x, &y, "Pace", TextFormat("%.2f x normal", b->pace));
    info_row(x, &y, "Mutates", TextFormat("%.0f %% of children, impact %.1f", 100 * fminf(1, g->traits[TRAIT_MUTATION_CHANCE] * s->params.mutation_chance),
                                           fmaxf(1, 10 * g->traits[TRAIT_MUTATION_IMPACT] * s->params.mutation_impact)));
    info_row(x, &y, "Lost cells", TextFormat("%d, regrows with %.0f %%", b->missing, 100 * g->traits[TRAIT_REGROW]));
    y += 6;

    draw_body(app, sel, (Rectangle){x, y, (float)width, 170});
    y += 182;
    draw_part_details(app, sel, x, &y);
    y += 8;

    DrawLine((int)x, (int)y, (int)x + width, (int)y, (Color){60, 70, 86, 255});
    y += 12;
    int kinds = 0;
    for (int t = 0; t < CELL_TYPE_COUNT; t++) {  // in two columns
        int count = 0;
        for (int k = 0; k < g->count; k++) count += g->cells[k].type == t;
        if (count == 0) continue;
        int left = (int)x + 134 * (kinds % 2), top = (int)y + 16 * (kinds / 2);
        DrawRectangle(left, top, 10, 10, cell_color(t));
        DrawText(TextFormat("%s x %d", CELL_DEFS[t].name, count), left + 18, top, 10, RAYWHITE);
        kinds++;
    }
    y += 16 * ((kinds + 1) / 2) + 4;
    if (GuiButton((Rectangle){x, y, 124, 22}, app->network_open ? "Hide network" : "Show network")) app->network_open = !app->network_open;
    bool another = GuiButton((Rectangle){x + 134, y, 124, 22}, "Visit another like it");
    y += 28;
    if (GuiButton((Rectangle){x, y, (float)width, 22}, app->timeline_open ? "Hide evolution" : "Show how it evolved")) app->timeline_open = !app->timeline_open;
    y += 30;
    box.height = y - box.y + 6;
    app->inspector = box;
    if (close || (!app->editing && !app->setup_open && !app->grounds_open && app->page == PAGE_NONE && !app->escape_taken && IsKeyPressed(KEY_ESCAPE))) {
        app->selected_id = 0;
        app->inspector = app->network = (Rectangle){0};
    } else if (another) {
        visit_body(app, g, (Filter){0});
    }
}

// --- Network --------------------------------------------------------------
// The cells of a creature by what they do with signals: senses on the left, neurons in the middle, what acts on
// the right. Cells with several outputs or inputs have a row for each. Everything is shown, connected or not.
// A wire leaves a cell on its right and ends in an arrow at the left of the cell it feeds. One that leads back, to
// its own column or an earlier one, or that would pass behind the neurons, runs below all cells in a lane of its own.
typedef struct { Vector2 in, turn, out[OUTPUT_COUNT]; } Ports;
enum { WIRE_POINTS = 20, BACK_LANES = 8 };
#define LANE_STEP 12.0f  // room for a weight between two lanes

static int count_outputs(int type) {
    int n = 0;
    for (int o = 0; o < OUTPUT_COUNT; o++) n += has_output(type, o);
    return n;
}

static float path_length(const Vector2 *points, int count) {
    float length = 0;
    for (int i = 1; i < count; i++) length += Vector2Distance(points[i - 1], points[i]);
    return length;
}

static Vector2 point_along(const Vector2 *points, int count, float at) {  // at a distance from the start
    for (int i = 1; i < count; i++) {
        float step = Vector2Distance(points[i - 1], points[i]);
        if (at <= step && step > 0) return Vector2Lerp(points[i - 1], points[i], at / step);
        at -= step;
    }
    return points[count - 1];
}

// Draws a wire along points, with an arrow at the end, and returns the place at that share of its length
static Vector2 draw_wire(const Vector2 *points, int count, float thick, Color color, float phase, float label_at) {
    for (int i = 1; i < count; i++) DrawLineEx(points[i - 1], points[i], thick, color);
    for (int i = 1; i < count - 1; i++) DrawCircleV(points[i], thick / 2, color);  // round joints
    Vector2 tip = points[count - 1];
    float head = 5 + thick;
    DrawTriangle(tip, (Vector2){tip.x - head, tip.y - head * 0.6f}, (Vector2){tip.x - head, tip.y + head * 0.6f}, color);
    float length = path_length(points, count);
    DrawCircleV(point_along(points, count, phase * (length - head)), thick / 2 + 2, color);
    return point_along(points, count, length * label_at);
}

// Shortens text with a dot until it fits into width
static const char *fit_text(const char *text, int width) {
    static char fitted[32];
    TextCopy(fitted, text);
    for (int n = (int)strlen(fitted); n > 1 && MeasureText(fitted, 10) > width; n--) fitted[n - 1] = '.', fitted[n] = 0;
    return fitted;
}

static void draw_network(App *app) {
    static const char *const OUTPUTS[4][OUTPUT_COUNT] = {{"how much", "near", "angle", "alike"}, {"light", "", "light angle", ""}, {"push", "", "turn", ""},
                                                         {"flow", "", "flow angle", ""}};
    static const char *const FUNCTIONS[NEURON_FUNCTION_COUNT] = {"add", "ReLU", "cos", "tan", "divide", "multiply", "size", "switch", "memory", "rhythm", "random", "pain"};
    static const char *const COLUMNS[3] = {"Senses", "Neurons", "Actions"};
    static const float LEFTS[3] = {14, 206, 366}, WIDTHS[3] = {122, 100, 112};  // from the left of the box
    int sel = find_shown(app);
    if (!app->network_open || sel < 0) {
        app->network = (Rectangle){0};
        return;
    }
    const Sim *s = app->sim;
    const BodyPlan plan = sim_plan(s, sel), *g = &plan;
    const Wiring *wiring = &s->wirings[sel];
    const Signals *signals = &s->signals[sel];

    int rows[3] = {0}, column[MAX_BODY_CELLS];
    for (int k = 0; k < g->count; k++) {
        int type = g->cells[k].type;
        column[k] = type == CELL_NEURON ? 1 : takes_input(type) ? 2 : 0;
        rows[column[k]] += count_outputs(type);
    }
    bool around[MAX_WIRES];
    int back_count = 0;
    for (int w = 0; w < wiring->count; w++) {
        int from = column[wiring->wires[w].from], to = column[wiring->wires[w].to];
        around[w] = to <= from || (to - from > 1 && rows[1] > 0);
        back_count += around[w];
    }
    int lanes = back_count < BACK_LANES ? back_count : BACK_LANES;
    float lanes_height = lanes ? 8 + lanes * LANE_STEP : 0;
    int most = rows[0] > rows[1] ? rows[0] : rows[1];
    if (rows[2] > most) most = rows[2];
    float space = GetScreenHeight() - 24.0f - 84 - lanes_height, pitch = fminf(26, space / most);
    float height = fmaxf(most, 4) * pitch;
    Rectangle box = {app->inspector.x - NETWORK_W - 8, 12, NETWORK_W, height + lanes_height + 84};
    app->network = box;
    DrawRectangleRec(box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(box, 1, (Color){70, 80, 95, 255});
    DrawText("Network", (int)box.x + 14, (int)box.y + 10, 20, RAYWHITE);
    for (int c = 0; c < 3; c++) DrawText(COLUMNS[c], (int)(box.x + LEFTS[c]), (int)box.y + 40, 10, DIM_TEXT);
    float top = box.y + 60;

    // Places first, then wires, then cells on top
    Ports ports[MAX_BODY_CELLS];
    Rectangle areas[MAX_BODY_CELLS];
    float next[3];
    for (int c = 0; c < 3; c++) next[c] = top + (height - rows[c] * pitch) / 2;
    int hovered = -1;
    for (int k = 0; k < g->count; k++) {
        int type = g->cells[k].type, c = column[k];
        int outputs = count_outputs(type), line = 0;
        float left = box.x + LEFTS[c], right = left + WIDTHS[c];
        for (int o = 0; o < OUTPUT_COUNT; o++)
            if (has_output(type, o)) ports[k].out[o] = (Vector2){right, next[c] + pitch * (line++ + 0.5f)};
        ports[k].in = (Vector2){left - 3, next[c] + pitch * 0.5f};
        ports[k].turn = (Vector2){left - 3, next[c] + pitch * 1.5f};
        areas[k] = (Rectangle){left - 3, next[c], right - left + 3, outputs * pitch - 1};
        if (!GuiIsLocked() && CheckCollisionPointRec(GetMousePosition(), areas[k])) hovered = k;
        next[c] += outputs * pitch;
    }
    int focus = hovered >= 0 ? hovered : app->selected_part;
    float lanes_top = top + height + 8;
    Vector2 labels[MAX_WIRES];
    float label_weights[MAX_WIRES];
    Color label_colors[MAX_WIRES];
    int label_count = 0;
    for (int pass = 0; pass < 2; pass++) {  // those of the cell in focus on top
        int back = 0;
        for (int w = 0; w < wiring->count; w++) {
            Wire wire = wiring->wires[w];
            bool own = wire.from == focus || wire.to == focus, leads_back = around[w];
            int lane = leads_back ? back++ % BACK_LANES : 0;
            if (own != (pass == 1)) continue;
            float weight = (float)wire.weight / WEIGHT_ONE;
            Vector2 a = ports[wire.from].out[wire.output], b = wire.input == INPUT_TURN ? ports[wire.to].turn : ports[wire.to].in;
            Color color = signal_color(wire_source(signals, wire) * weight);
            if (!own) color.a = hovered >= 0 ? 60 : 110;
            Vector2 points[WIRE_POINTS];
            int count = 0;
            if (leads_back) {  // out to the right, down into its lane, along it and up to the input
                float right = a.x + 6 + 5.0f * (lane % 4), left = b.x - 12 - 5.0f * (lane % 4), y = lanes_top + LANE_STEP * lane;
                points[count++] = a, points[count++] = (Vector2){right, a.y}, points[count++] = (Vector2){right, y};
                points[count++] = (Vector2){left, y}, points[count++] = (Vector2){left, b.y}, points[count++] = b;
            } else {  // a smooth curve that ends level with the input
                Vector2 end = {b.x - 8, b.y}, c1 = {a.x + (end.x - a.x) * 0.5f, a.y}, c2 = {end.x - (end.x - a.x) * 0.5f, end.y};
                for (int i = 0; i < WIRE_POINTS - 1; i++) points[count++] = GetSplinePointBezierCubic(a, c1, c2, end, i / (WIRE_POINTS - 2.0f));
                points[count++] = b;
            }
            // Several wires that meet at the cell in focus would put their weights in one place, so each goes towards its other end
            Vector2 label = draw_wire(points, count, 1 + 2.5f * fabsf(weight), color, (float)fmod(GetTime(), 1.0), wire.to == focus ? 0.3f : 0.7f);
            if (leads_back) label = Vector2Lerp(points[2], points[3], 0.5f);  // on its lane, where no other weight is
            if (own) labels[label_count] = label, label_weights[label_count] = weight, label_colors[label_count++] = color;
        }
    }
    uint32_t used = wiring->connected | wiring->turned | wiring->read;
    for (int k = 0; k < g->count; k++) {
        const BodyCell *cell = &g->cells[k];
        bool connected = used >> k & 1, selected = k == app->selected_part, hover = k == hovered;
        int outputs = count_outputs(cell->type);
        float left = ports[k].in.x + 3, size = fminf(12, pitch - 2);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) app->selected_part = k;
        DrawRectangleRec(areas[k], selected ? (Color){58, 72, 94, 255} : hover ? (Color){44, 54, 70, 255} : (Color){34, 41, 53, 255});
        if (selected || hover) DrawRectangleLinesEx(areas[k], 1, (Color){110, 130, 160, 255});
        float alpha = connected ? 1 : 0.4f;
        draw_cell((BodyLayout){left - cell->x * size, ports[k].in.y - size / 2 - cell->y * size, size}, cell, turn_of(s, sel, k));
        if (!connected) DrawRectangleRec((Rectangle){left, ports[k].in.y - size / 2, size, size}, Fade((Color){34, 41, 53, 255}, 0.6f));
        if (pitch < 11) continue;  // too many for text
        const char *name = cell->type == CELL_NEURON ? FUNCTIONS[cell->setting] : cell->type == CELL_MOUTH ? "Bite" : CELL_DEFS[cell->type].name;
        for (int o = 0; o < OUTPUT_COUNT; o++) {
            if (!has_output(cell->type, o)) continue;
            float y = ports[k].out[o].y - 5, text_left = left + size + 4;
            if (outputs > 1) name = OUTPUTS[cell->type == CELL_EYESPOT ? 1 : cell->type == CELL_THRUSTER ? 2 : cell->type == CELL_VANE ? 3 : 0][o];
            const char *value = "";
            if (wiring->count > 0) {  // otherwise nothing is worked out
                Wire source = {.from = (uint8_t)k, .output = (uint8_t)o};
                value = cell->type == CELL_EYE && !connected ? "-" : TextFormat("%.2f", wire_source(signals, source));  // such eyes do not look
                DrawText(value, (int)(ports[k].out[o].x - MeasureText(value, 10) - 4), (int)y, 10, Fade(RAYWHITE, alpha));
            }
            int room = (int)(ports[k].out[o].x - 4 - MeasureText(value, 10) - 6 - text_left);
            DrawText(fit_text(name, room), (int)text_left, (int)y, 10, Fade(DIM_TEXT, alpha));
        }
    }
    for (int i = 0; i < label_count; i++) {  // last, so that no wire or cell covers a weight
        const char *text = TextFormat("%+.2f", label_weights[i]);
        int width = MeasureText(text, 10), tx = (int)labels[i].x - width / 2, ty = (int)labels[i].y - 5;
        DrawRectangle(tx - 3, ty - 2, width + 6, 13, (Color){26, 31, 40, 235});
        DrawText(text, tx, ty, 10, label_colors[i]);
    }
    DrawText(wiring->count ? "Yellow is positive, red negative. Point at a cell to follow its wires, click it for details."
                           : "No connections: thrusters and grab cells use their defaults.",
             (int)box.x + 14, (int)(box.y + box.height - 18), 10, DIM_TEXT);
}

// --- Evolution -------------------------------------------------------------
// The ancestors of the selected creature from the oldest to itself. Clicking one shows it in the inspector.
static void draw_timeline(App *app) {
    app->timeline_box = (Rectangle){0};
    if (!app->timeline_open || app->page != PAGE_NONE || app->inspector.height <= 0 || find_shown(app) < 0) return;
    int count = app->timeline_count + 1;  // and the creature itself
    float free_width = GetScreenWidth() - INSPECTOR_W - 12.0f - PANEL_W - 24;
    int fit = (int)((free_width - 28) / TIMELINE_STEP);
    if (fit < 2) return;
    int shown = count < fit ? count : fit;
    Rectangle box = {PANEL_W + 12, GetScreenHeight() - TIMELINE_H - 12.0f, fmaxf(28.0f + shown * TIMELINE_STEP, 340), TIMELINE_H};
    app->timeline_box = box;
    DrawRectangleRec(box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(box, 1, (Color){70, 80, 95, 255});
    float x = box.x + 14, y = box.y + 10;
    DrawText(TextFormat("How it evolved: %d branches", app->timeline_count - 1), (int)x, (int)y, 10, RAYWHITE);
    if (app->timeline_first > count - shown) app->timeline_first = count - shown;
    if (count > shown) {
        if (GuiButton((Rectangle){box.x + box.width - 66, y - 4, 24, 18}, "<")) app->timeline_first -= shown / 2;
        if (GuiButton((Rectangle){box.x + box.width - 38, y - 4, 24, 18}, ">")) app->timeline_first += shown / 2;
        app->timeline_first = app->timeline_first < 0 ? 0 : app->timeline_first > count - shown ? count - shown : app->timeline_first;
    }
    y += 20;
    for (int i = 0; i < shown; i++, x += TIMELINE_STEP) {
        int at = app->timeline_first + i;
        bool itself = at == count - 1, chosen = itself ? app->ancestor < 0 : app->ancestor == at;
        const Lineage *line = itself ? NULL : &app->timeline[at];
        Rectangle picture = {x, y, 46, 46};
        const BodyPlan seen = living_plan(&app->last_seen.bodies, &app->last_seen.cells, &app->last_seen.traits);
        draw_small_body(itself ? &seen : &line->first, picture);
        bool hover = !GuiIsLocked() && CheckCollisionPointRec(GetMousePosition(), picture);
        if (chosen || hover) DrawRectangleLinesEx(picture, chosen ? 2 : 1, RAYWHITE);
        if (!itself) DrawText(">", (int)x + 50, (int)y + 18, 10, DIM_TEXT);
        DrawText(itself ? "itself" : TextFormat("#%u", line->id), (int)x, (int)y + 50, 10, chosen ? RAYWHITE : DIM_TEXT);
        if (!itself) DrawText(TextFormat("%.0f s", line->start), (int)x, (int)y + 63, 10, DIM_TEXT);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app->ancestor = itself ? -1 : at;
            app->selected_part = 0;
        }
    }
}

static void draw_setup(App *app) {
    // Enter and Escape first belong to a number being typed
    bool typing = app->editing != NULL;
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), (Color){5, 7, 10, 150});

    Rectangle box = {(float)((PANEL_W + GetScreenWidth() - 290) / 2), (float)((GetScreenHeight() - 380) / 2), 290, 380};
    DrawRectangleRec(box, (Color){26, 31, 40, 255});
    DrawRectangleLinesEx(box, 1, (Color){90, 102, 122, 255});

    float x = box.x + 26, y = box.y + 20;
    DrawText("New world", (int)x, (int)y, 20, RAYWHITE);
    y += 36;
    slider_row(app, x, &y, 24, "Creatures", &app->draft.creatures, 10, START_CREATURES_MAX, "%.0f");
    slider_row(app, x, &y, 24, "Width", &app->draft.width, WORLD_MIN, WORLD_MAX_W, "%.0f");
    slider_row(app, x, &y, 24, "Height", &app->draft.height, WORLD_MIN, WORLD_MAX_H, "%.0f");
    y += 6;
    int kind = app->draft.kind;
    GuiToggleGroup((Rectangle){x, y, 118, 24}, "Ocean;Flat", &app->draft.kind);
    if (app->draft.kind != kind) app->draft.terrain = app->draft.kind == WORLD_FLAT ? TERRAIN_MAP : TERRAIN_OPEN;
    y += 30;
    DrawText(app->draft.kind == WORLD_FLAT ? "Seen from above: lights in the water,\nnothing sinks" : "Seen from the side: light from above,\nthings sink, currents from the floor", (int)x, (int)y, 10, DIM_TEXT);
    y += 34;
    if (app->draft.kind == WORLD_FLAT) {
        for (int i = 0; i <= TERRAIN_KIND_COUNT; i++) {
            bool chosen = i == app->draft.terrain;
            GuiToggle((Rectangle){x + 60 * (i % 4), y + 26 * (i / 4), 58, 24}, i == KEEP_TERRAIN ? "Keep" : TERRAINS[i].name, &chosen);
            if (chosen) app->draft.terrain = i;
        }
    }
    else {  // has its own currents
        int choice = app->draft.terrain == KEEP_TERRAIN ? 2 : app->draft.terrain;
        GuiToggleGroup((Rectangle){x, y, 78, 24}, "Open;Map;Keep", &choice);
        app->draft.terrain = choice == 2 ? KEEP_TERRAIN : choice;
    }
    y += 52;
    DrawText(app->draft.terrain == KEEP_TERRAIN ? "The stone and currents that are there now" : TERRAINS[app->draft.terrain].about, (int)x, (int)y + 30, 10, DIM_TEXT);
    y += 56;
    if (app->draft.kind == WORLD_FLAT) GuiCheckBox((Rectangle){x, y, 14, 14}, "The top and the bottom meet", &app->draft.wrap);
    else DrawText("An ocean has a surface and a floor", (int)x, (int)y + 2, 10, DIM_TEXT);
    y += 26;

    bool start = GuiButton((Rectangle){x, y, 115, 28}, "Start");
    bool cancel = GuiButton((Rectangle){x + 123, y, 115, 28}, "Cancel");
    if (!typing) {
        start |= IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER);
        cancel |= IsKeyPressed(KEY_ESCAPE);
    }
    if (!start && !cancel) return;
    app->editing = NULL;
    app->setup_open = false;
    if (cancel) return;
    app->setup = app->draft;
    app->paused = false;
    restart(app, time_seed());
}

// --- Mechanics ------------------------------------------------------------
typedef struct {
    const char *name;
    size_t offset;  // of a float in CellStats or Params
    float lo, hi;
    float shown;  // the window shows the number times this, so that normal values are whole numbers
    const char *help;
} Setting;

static const struct { const char *name, *help; } TRAITS[TRAIT_COUNT] = {
    {"Divide at", "When to divide: 0 as soon as it can pay for a child, 100 only when its reserve is full."},
    {"Push", "How hard thrusters push that nothing is connected to."},
    {"Pace", "How fast the body gains energy, wears out and ages. 50 is normal, 0 slowest, 100 fastest."},
    {"Regrow", "How much of its reserve it spends on growing back a lost cell."},
    {"Sight", "How large an area each eye covers."},
    {"Grip", "How firmly grab cells hold that nothing is connected to."},
    {"Bite", "How hard mouths bite that nothing is connected to."},
    {"Child side", "To which side a child leaves: 100 is a full turn clockwise, 0 = right."},
    {"Mutates", "How often its children are changed. The slider Mut. chance multiplies it."},
    {"Impact", "How much they are changed, 100 = ten changes on average. The slider Mut. impact multiplies it."},
    {"Mark", "A number that eyes compare: they report how alike the nearest creature is. Close relatives have nearly the same, see Kin."},
    {"Child share", "How much of the reserve left after paying for a child the child gets, in percent. 50: they share equally, 100: all it can store."}};

static const Setting CELL_SETTINGS[] = {
    {"Upkeep", offsetof(CellStats, upkeep), 0, 1, 1000, "Energy that a cell of this type costs its creature in 1000 seconds."},
    {"To build", offsetof(CellStats, build_cost), 0, 20, 1, "Energy needed to build it, released as food when it dies. Applies to new creatures; living ones keep what theirs cost."},
    {"Stores", offsetof(CellStats, storage), 0, 100, 1, "How much it adds to the energy its creature can hold in reserve."},
    {"Weight", offsetof(CellStats, mass), 0.2f, 20, 100, "Its weight in percent of water. Heavier bodies are slower to speed up and harder to push away. Above 100 they sink, below 100 they rise, and so does what is left of the cell."},
    {"Toughness", offsetof(CellStats, toughness), 0.1f, 20, 1, "How much damage it takes before it breaks."},
    {"Sunburn", offsetof(CellStats, sunburn), 0, 2, 100, "How much of the light damage it takes, in percent, see Sunburn under Wear and ageing: 100 all of it, 0 none. Leaves and eyespots carry pigment that soaks the light up."},
};
#define CELL_COLUMN 116  // width of a column of the cell table

// A group may have a switch beside its title, which is a whole number in Params: 1 = on
typedef struct { const char *name, *help; size_t offset; } Switch;
typedef struct { const char *title; Setting settings[10]; Switch toggle; } SettingGroup;  // the settings end at the first one without a name
static const SettingGroup GROUPS[] = {
    {"Energy costs and neurons", {
        {"Upkeep", offsetof(Params, upkeep), 0, 3, 100, "What all cells cost, in percent of their upkeep in the table above."},
        {"Pushing", offsetof(Params, push_upkeep), 0, 1, 1000, "Energy in 1000 seconds of a thruster at full power, on top of its upkeep."},
        {"Connection", offsetof(Params, wire_upkeep), 0, 0.2f, 1000, "Energy in 1000 seconds for each connection between cells."},
        {"Birth", offsetof(Params, divide_cost), 0, 10, 1, "Energy used up per child, whatever its size, and per cell that grows back, on top of building the cells."},
        {"Healing", offsetof(Params, heal_cost), 0, 2, 100, "Energy for healing a cell completely, in percent of what building one costs."},
        {"Seeing", offsetof(Params, sight_cost), 0, 0.5f, 1000, "Energy in 1000 seconds of an eye that covers the largest area, on top of its upkeep. Smaller areas cost less."},
        {"Biting", offsetof(Params, bite_upkeep), 0, 5, 1000, "Energy in 1000 seconds of a mouth that bites a creature at full strength."},
        {"Holding", offsetof(Params, grip_upkeep), 0, 0.5f, 1000, "Energy in 1000 seconds of a grab cell that holds at full strength, on top of its upkeep."},
        {"Floating", offsetof(Params, bladder_upkeep), 0, 0.5f, 1000, "Energy in 1000 seconds of a bladder that is kept completely full or empty, on top of its upkeep. Half full or empty costs half."},
        {"Neuron time", offsetof(Params, neuron_time), 0.1f, 20, 1, "Seconds in which a Memory neuron follows its input, a Rhythm neuron swings once, and a Random neuron picks a new value."}}},
    {"Wear, ageing and mutation", {
        {"Wear", offsetof(Params, wear), 0, 0.1f, 1000, "How rough the water is: damage in 1000 seconds to a cell with all four sides open. Each side covered by a cell of its own body keeps a quarter out. A normal cell breaks at 1, see Toughness."},
        {"Sunburn", offsetof(Params, sunburn), 0, 0.1f, 1000, "How much light burns: more damage in 1000 seconds in light 1, for a cell with all four sides open whose type takes all of it (see Sunburn among the cells). It comes in through the open sides like the wear. 0: light does no harm."},
        {"Ageing", offsetof(Params, ageing), 0, 0.002f, 1000000, "How fast bodies grow old, because their DNA gets damaged: at an age of 1000 seconds a cell takes this much more damage in 1000 seconds, at half that age half as much."},
        {"Healing", offsetof(Params, heal_rate), 0, 0.2f, 1000, "Damage healed in 1000 seconds by each cell. Bodies grow old when their wear becomes faster than this."},
        {"Pace", offsetof(Params, pace_range), 1, 10, 1, "How much faster than normal the fastest bodies gain energy and wear out, and how much slower the slowest. At 1, all are the same."},
        {"Mut. chance", offsetof(Params, mutation_chance), 0, 5, 100, "How many children are changed, in percent of what their parents' DNA says (the trait Mutates)."},
        {"Mut. impact", offsetof(Params, mutation_impact), 0, 5, 100, "How much the changed children are changed, in percent of what their parents' DNA says (the trait Impact)."},
        {"Kin", offsetof(Params, kin_range), 0.01f, 1, 100, "Eyes report how alike the nearest creature is: fully with the same Mark, not at all when the Marks, which go from 0 to 100, differ by this much or more."}}},
    {"Eating, hurting and seeing", {
        {"Food lasts", offsetof(Params, food_half_life), 10, 1200, 1, "Seconds in which food loses half its energy to the water."},
        {"Leaf uptake", offsetof(Params, leaf_rate), 0, 0.1f, 1000, "Thousandths of the energy in the water around it that a leaf takes per second at light 1."},
        {"Heat uptake", offsetof(Params, chemo_rate), 0, 0.1f, 1000, "Thousandths of the energy in the water around it that a chemo cell takes per second at heat 1, as at the mouth of the strongest vent."},
        {"Water mixes", offsetof(Params, water_spread), 0, 0.5f, 100, "How quickly energy spreads from rich water to poor water: percent of a difference between neighbours levelled out per second."},
        {"Digesting", offsetof(Params, digest_cost), 0, 0.9f, 100, "Percent of the food that digesting uses up."},
        {"Digest speed", offsetof(Params, digest_rate), 0, 10, 1, "Energy a mouth digests per second."},
        {"Mouth size", offsetof(Params, mouth_size), 1, 50, 1, "Energy that fits in a mouth at once."},
        {"Bite", offsetof(Params, bite), 0, 5, 100, "Damage per second to a cell that is bitten, in percent of what breaks a normal cell, see Toughness."},
        {"Spike damage", offsetof(Params, spike_damage), 0, 2, 100, "Damage per second and unit of force, in percent of what breaks a normal cell. A thruster pushes with the force set below."},
        {"Sight", offsetof(Params, sight), 0, 40, 1, "How far an eye sees that covers the largest area in all directions. A narrower view reaches farther."}}},
    {"Forces and shade", {
        {"Thrust", offsetof(Params, thrust), 0, 40, 1, "Force of a thruster at full power."},
        {"Water drag", offsetof(Params, drag), 0.1f, 10, 100, "How quickly things take on the speed of the water: percent of the difference per second."},
        {"Spin drag", offsetof(Params, spin_drag), 0, 10, 100, "How quickly the water stops a spin: percent of it per second."},
        {"Sinking", offsetof(Params, sink), 0, 5, 1, "Sinking speed of a body whose cells weigh 2 on average. At weight 1 it floats, below that it rises. What is left of a cell sinks like a body of that cell."},
        {"Bladder", offsetof(Params, bladder_lift), 0, 3, 100, "How much heavier than water a full bladder makes the body, and how much lighter an empty one, in percent of water like the weight of a cell. Only where things sink."},
        {"Dividing", offsetof(Params, parting), 0, 40, 1, "Force per touching cell that moves a newborn off its parent. At 0 they stay together until something else parts them."},
        {"Grip", offsetof(Params, grip), 0, 40, 1, "Force that holds what a grab cell touches. A stronger pull breaks it loose; compare with Thrust."},
        {"Light taken", offsetof(Params, shade), 0, 1, 100, "Percent of the light that a layer of cells, one cell thick, takes from whatever lies behind it: below it in the ocean, farther from a lamp in a flat world. Only with Shade ticked."},
        {"Shade reach", offsetof(Params, shade_reach), 1, 400, 1, "How far behind the cells half of their shade is gone again, because light from the sides fills it in. At the highest value a shadow hardly fades at all."}},
     {"Shade", "Ticked: cells take light from what lies behind them, as set below. Not ticked: light passes through everything.", offsetof(Params, shading)}},
};
#define COUNT(array) (int)(sizeof(array) / sizeof(array)[0])
#define WEAR_GROUP 1  // the Newcomers button goes below it

// In the Newcomers window, which opens over the Mechanics window
static const Setting NEWCOMER_SETTINGS[] = {
    {"How often", offsetof(Params, new_life), 0, 1, 1000, "Creatures that arise per minute for every million energy in cold water. The water there pays for their cells and half a reserve."},
    {"Stop at", offsetof(Params, new_life_until), 0, 20000, 1, "None arise while the world has this many creatures or more, so they only start life and fill it up again when it dies out. 0: no limit."},
    {"Smallest", offsetof(Params, new_life_min_cells), 1, 8, 1, "Newcomers have at least this many random cells. If it is more than Largest, Largest counts."},
    {"Largest", offsetof(Params, new_life_cells), 1, 8, 1, "Newcomers have at most this many random cells. At 1, only single cells arise."},
    {"Connections", offsetof(Params, new_life_wiring), 0, 3, 1, "Up to this many random connections per cell, besides those that about half of the cells bring to the cell they grow from. At 0 they have none at all."},
    {"Heat reaches", offsetof(Params, heat_reach), 0, 600, 1, "How far from the vents, or from the lights of a flat world, the water is warm. Newcomers arise more often there, see Heat helps."},
    {"Heat helps", offsetof(Params, heat_boost), 0, 500, 1, "How many times more newcomers arise in the hottest water, on top of those that arise everywhere."},
};

static void normal_newcomers(Params *p, const Params *usual) {
    for (int k = 0; k < COUNT(NEWCOMER_SETTINGS); k++)
        *(float *)((char *)p + NEWCOMER_SETTINGS[k].offset) = *(const float *)((const char *)usual + NEWCOMER_SETTINGS[k].offset);
    p->newcomers = usual->newcomers;
    p->new_life_basic = usual->new_life_basic;
    p->new_life_types = usual->new_life_types;
}

static float *setting_value(void *owner, const Setting *setting) { return (float *)((char *)owner + setting->offset); }

// Background, title and close button. Returns whether it stays open; y is moved below the title.
static bool begin_page(App *app, const char *title, float *x, float *y) {
    bool typing = app->editing != NULL;  // then Escape belongs to the number
    Rectangle *box = &app->page_box;
    box->y = app->ground >= 0 ? app->banner.y + app->banner.height + 2 : 12;
    DrawRectangleRec(*box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(*box, 1, (Color){70, 80, 95, 255});
    *x = box->x + 16;
    *y = box->y + 14;
    DrawText(title, (int)*x, (int)*y, 20, RAYWHITE);
    bool close = GuiButton((Rectangle){box->x + box->width - 38, *y - 2, 24, 22}, "x") ||
                 (!typing && !app->setup_open && !app->grounds_open && !app->escape_taken && !app->newcomers_open && IsKeyPressed(KEY_ESCAPE));
    *y += 34;
    if (close) toggle_page(app, app->page);
    return !close;
}

// What arises by itself: how often, until when, how large, wired how and of which cell types
static void draw_newcomers(App *app) {
    Sim *s = app->sim;
    Params *p = &s->params;
    const Rectangle *page = &app->page_box;
    Rectangle box = {page->x + floorf((page->width - 580) / 2), page->y + 56, 580, 362};
    Vector2 mouse = GetMousePosition();
    const char *help = "Newcomers are small random creatures that arise from the water. Point at a setting to see what it does.";
    DrawRectangle((int)page->x, (int)page->y, (int)page->width, (int)page->height, (Color){5, 7, 10, 120});
    DrawRectangleRec(box, (Color){26, 31, 40, 252});
    DrawRectangleLinesEx(box, 1, (Color){90, 102, 122, 255});
    float x = box.x + 18, y = box.y + 14, right = x + 304;
    DrawText("Newcomers", (int)x, (int)y, 20, RAYWHITE);
    bool normal = GuiButton((Rectangle){box.x + box.width - 170, y - 2, 120, 22}, "Back to normal");
    bool close = GuiButton((Rectangle){box.x + box.width - 38, y - 2, 24, 22}, "x") ||
                 (!app->editing && !app->escape_taken && IsKeyPressed(KEY_ESCAPE));
    y += 36;

    bool on = p->newcomers;
    GuiCheckBox((Rectangle){x, y, 14, 14}, "", &on);
    if (on) DrawRectangleRec((Rectangle){x + 3, y + 3, 8, 8}, (Color){151, 232, 255, 255});
    DrawText("They arise by themselves", (int)x + 20, (int)y + 2, 10, on ? RAYWHITE : DIM_TEXT);
    if (CheckCollisionPointRec(mouse, (Rectangle){x, y - 2, 200, 18}))
        help = "Ticked: newcomers arise as set here. Not ticked: creatures only come from division and the random button.";
    p->newcomers = on;
    y += 22;
    bool basic = p->new_life_basic;
    GuiCheckBox((Rectangle){x, y, 14, 14}, "", &basic);
    if (basic) DrawRectangleRec((Rectangle){x + 3, y + 3, 8, 8}, (Color){151, 232, 255, 255});
    DrawText("They are basic creatures, not random ones", (int)x + 20, (int)y + 2, 10, basic ? RAYWHITE : DIM_TEXT);
    if (CheckCollisionPointRec(mouse, (Rectangle){x, y - 2, 260, 18}))
        help = "Ticked: every newcomer, and every creature from the random button or at the start of a world, is the same basic creature: a thruster, an eye and a mouth for food in a row. The eye turns the thruster, so it swims to the food it sees. Its children mutate as usual. Size, connections and cell types below then do not matter.";
    p->new_life_basic = basic;
    y += 26;

    float top = y;
    for (int k = 0; k < COUNT(NEWCOMER_SETTINGS); k++) {
        const Setting *g = &NEWCOMER_SETTINGS[k];
        if (CheckCollisionPointRec(mouse, (Rectangle){x, y, 250, 22})) help = g->help;
        float *value = setting_value(p, g);
        DrawText(g->name, (int)x, (int)y + 4, 10, DIM_TEXT);
        setting_slider(app, (Rectangle){x + 76, y, 104, 18}, (Rectangle){x + 188, y, 50, 18}, value, g->lo, g->hi, g->shown);
        y += 24;
        if (value == &p->new_life_until) DrawText(*value < 1 ? "no limit" : "creatures", (int)x + 244, (int)y - 20, 10, DIM_TEXT);
    }

    // Which cell types they may have
    y = top;
    DrawText("Their cells can be", (int)right, (int)y + 4, 10, RAYWHITE);
    const uint32_t all = (1u << CELL_TYPE_COUNT) - 1;
    if (GuiButton((Rectangle){right + 140, y, 40, 18}, "All")) p->new_life_types = all;
    if (GuiButton((Rectangle){right + 184, y, 40, 18}, "None")) p->new_life_types = 0;
    if (CheckCollisionPointRec(mouse, (Rectangle){right, y, 240, 20}))
        help = "Each cell of a newcomer is of one of the ticked types, each as likely. Their children inherit and mutate as usual, so other types can appear later. To keep a type out of all new bodies, use the boxes in the Mechanics window.";
    y += 24;
    for (int t = 0; t < CELL_TYPE_COUNT; t++) {
        float cx = right + 120 * (t % 2), cy = y + 22 * (t / 2);
        bool allowed = p->new_life_types >> t & 1, was = allowed;
        GuiCheckBox((Rectangle){cx, cy + 2, 14, 14}, "", &allowed);
        if (allowed != was) p->new_life_types ^= 1u << t;
        if (allowed) DrawRectangleRec((Rectangle){cx + 3, cy + 5, 8, 8}, (Color){151, 232, 255, 255});
        DrawRectangle((int)cx + 20, (int)cy + 5, 8, 8, allowed ? cell_color(t) : Fade(cell_color(t), 0.3f));
        DrawText(CELL_DEFS[t].name, (int)cx + 32, (int)cy + 4, 10, allowed ? RAYWHITE : (Color){90, 98, 110, 255});
        if (CheckCollisionPointRec(mouse, (Rectangle){cx, cy, 116, 20})) help = CELL_DEFS[t].description;
    }
    y = fmaxf(top + COUNT(NEWCOMER_SETTINGS) * 24, y + 22 * ((CELL_TYPE_COUNT + 1) / 2)) + 10;

    // What is happening now
    float until = p->new_life_until;
    const char *now = !p->newcomers || p->new_life <= 0 ? "None arise now."
                      : !p->new_life_basic && !(p->new_life_types & all) ? "None arise now: no cell type is ticked."
                      : until >= 1 && s->creature_count >= (int)lroundf(until) ? TextFormat("None arise now: there are %d creatures, the limit is %.0f.", s->creature_count, until)
                                                                                : "They arise now.";
    DrawText(TextFormat("%s %ld have arisen in this world so far.", now, s->arisen), (int)x, (int)y, 10, RAYWHITE);
    y += 22;
    wrapped_text(help, x, y, (int)box.width - 36, (Color){151, 232, 255, 255});

    if (normal) {
        Params usual = sim_normal_params(p->world);
        normal_newcomers(p, &usual);
        app->editing = NULL;
    }
    if (close) {
        app->newcomers_open = false;
        app->editing = NULL;
        app->escape_taken = true;  // the Mechanics window stays
    }
}

static void draw_mechanics(App *app) {
    float x, y;
    if (!begin_page(app, "Mechanics", &x, &y)) return;
    // The Newcomers window lies on top; what is below waits
    bool over = app->newcomers_open, was_locked = GuiIsLocked();
    if (over) GuiLock();
    Params *p = &app->sim->params;
    const Rectangle *box = &app->page_box;
    Vector2 mouse = GetMousePosition();
    const char *help = "Changes apply at once. Point at a setting to see what it does.";

    bool normal = GuiButton((Rectangle){box->x + box->width - 170, box->y + 12, 120, 22}, "Back to normal");

    for (int c = 0; c < COUNT(CELL_SETTINGS); c++) DrawText(CELL_SETTINGS[c].name, (int)x + 80 + CELL_COLUMN * c, (int)y, 10, RAYWHITE);
    y += 18;
    for (int t = 0; t < CELL_TYPE_COUNT; t++, y += 19) {
        // A tick locks the type out of new bodies
        bool out = p->left_out >> t & 1, was = out;
        GuiCheckBox((Rectangle){x, y + 2, 14, 14}, "", &out);
        if (out != was) p->left_out ^= 1u << t;
        if (out) DrawRectangleRec((Rectangle){x + 3, y + 5, 8, 8}, (Color){151, 232, 255, 255});
        DrawRectangle((int)x + 20, (int)y + 5, 8, 8, out ? Fade(cell_color(t), 0.3f) : cell_color(t));
        DrawText(CELL_DEFS[t].name, (int)x + 32, (int)y + 4, 10, out ? (Color){90, 98, 110, 255} : DIM_TEXT);
        if (CheckCollisionPointRec(mouse, (Rectangle){x, y, 78, 20}))
            help = "Ticked: the type is locked out. Its genes build nothing in creatures born or grown from now on, and stay in the DNA. Those alive keep their cells.";
        for (int c = 0; c < COUNT(CELL_SETTINGS); c++) {
            const Setting *g = &CELL_SETTINGS[c];
            float left = x + 80 + CELL_COLUMN * c;
            setting_slider(app, (Rectangle){left, y, 58, 18}, (Rectangle){left + 62, y, 46, 18}, setting_value(&p->cells[t], g), g->lo, g->hi, g->shown);
            if (CheckCollisionPointRec(mouse, (Rectangle){left, y, 110, 20})) help = g->help;
        }
    }
    y += 2;

    float top = y;
    for (int i = 0; i < COUNT(GROUPS); i++) {
        float left = x + 256 * (i % 2);
        y = top + 240 * (i / 2);
        DrawText(GROUPS[i].title, (int)left, (int)y, 10, RAYWHITE);
        const Switch *toggle = &GROUPS[i].toggle;
        if (toggle->name) {
            int32_t *value = (int32_t *)((char *)p + toggle->offset);
            bool on = *value;
            GuiCheckBox((Rectangle){left + 154, y - 2, 14, 14}, "", &on);
            if (on) DrawRectangleRec((Rectangle){left + 157, y + 1, 8, 8}, (Color){151, 232, 255, 255});
            DrawText(toggle->name, (int)left + 174, (int)y, 10, on ? RAYWHITE : DIM_TEXT);
            if (CheckCollisionPointRec(mouse, (Rectangle){left + 154, y - 2, 96, 16})) help = toggle->help;
            *value = on;
        }
        y += 18;
        for (int k = 0; k < COUNT(GROUPS[i].settings) && GROUPS[i].settings[k].name; k++) {
            const Setting *g = &GROUPS[i].settings[k];
            if (CheckCollisionPointRec(mouse, (Rectangle){left, y, 250, 22})) help = g->help;
            DrawText(g->name, (int)left, (int)y + 4, 10, DIM_TEXT);
            setting_slider(app, (Rectangle){left + 76, y, 104, 18}, (Rectangle){left + 188, y, 50, 18}, setting_value(p, g), g->lo, g->hi, g->shown);
            y += 22;
        }
        if (i == WEAR_GROUP) {
            DrawText("Newcomers", (int)left, (int)y + 10, 10, RAYWHITE);
            if (GuiButton((Rectangle){left + 76, y + 6, 162, 22}, p->newcomers ? "Newcomers arise..." : "Newcomers are off...")) {
                app->newcomers_open = true;
                app->editing = NULL;
            }
            if (CheckCollisionPointRec(mouse, (Rectangle){left, y + 6, 238, 22}))
                help = "Small random creatures that arise from the water by themselves: how often, until there are how many, how large, how wired, of which cell types.";
        }
    }
    // Traits are inherited, but can be fixed for everyone born from now on
    float right = x + 512;
    y = top;
    DrawText("Inherited traits, 0 to 100: tick to lock", (int)right, (int)y, 10, RAYWHITE);
    y += 18;
    for (int t = 0; t < TRAIT_COUNT; t++, y += 22) {
        bool locked = p->locked >> t & 1, was = locked;
        GuiCheckBox((Rectangle){right, y + 2, 14, 14}, "", &locked);
        if (locked != was) p->locked ^= 1u << t;
        if (locked) DrawRectangleRec((Rectangle){right + 3, y + 5, 8, 8}, (Color){151, 232, 255, 255});
        DrawText(TRAITS[t].name, (int)right + 20, (int)y + 4, 10, locked ? RAYWHITE : DIM_TEXT);
        setting_slider(app, (Rectangle){right + 84, y, 106, 18}, (Rectangle){right + 198, y, 50, 18}, &p->locked_traits[t], 0, 1, 100);
        if (CheckCollisionPointRec(mouse, (Rectangle){right, y, 248, 22})) help = TRAITS[t].help;
    }
    bool kept = p->body_kept;
    GuiCheckBox((Rectangle){right, y + 2, 14, 14}, "", &kept);
    p->body_kept = kept;
    if (kept) DrawRectangleRec((Rectangle){right + 3, y + 5, 8, 8}, (Color){151, 232, 255, 255});
    DrawText("Body: the DNA string, cells and connections", (int)right + 20, (int)y + 4, 10, kept ? RAYWHITE : DIM_TEXT);
    if (CheckCollisionPointRec(mouse, (Rectangle){right, y, 248, 22}))
        help = "Ticked: children get the DNA string of their parent unchanged, so the same cells and connections. Mutations only move the traits that are not locked.";
    y += 22;
    y += 4;
    y += wrapped_text("Locked: everyone born from now on has this value. Unlocked: the value here has no effect, children inherit and mutate.", right, y, 244, DIM_TEXT) + 10;
    wrapped_text(help, right, y, 244, (Color){151, 232, 255, 255});

    if (normal) {  // only what this window shows
        Params usual = sim_normal_params(p->world);
        memcpy(p->cells, usual.cells, sizeof p->cells);
        memcpy(p->locked_traits, usual.locked_traits, sizeof p->locked_traits);
        p->locked = usual.locked;
        p->left_out = usual.left_out;
        p->body_kept = usual.body_kept;
        for (int i = 0; i < COUNT(GROUPS); i++) {
            const Switch *toggle = &GROUPS[i].toggle;
            if (toggle->name) memcpy((char *)p + toggle->offset, (const char *)&usual + toggle->offset, sizeof(int32_t));
            for (int k = 0; k < COUNT(GROUPS[i].settings) && GROUPS[i].settings[k].name; k++)
                *setting_value(p, &GROUPS[i].settings[k]) = *setting_value(&usual, &GROUPS[i].settings[k]);
        }
        normal_newcomers(p, &usual);
        app->editing = NULL;
    }
    if (over) {
        if (!was_locked) GuiUnlock();  // back as it was before; while the menu is open it stays locked
        draw_newcomers(app);
    }
}

// --- Statistics -----------------------------------------------------------
static float percent(int part, int whole) { return whole ? 100.0f * part / whole : 0; }

// Bars from 0 on, with the number above the tallest. Pointing at one writes its value to tip.
// Without names, bars are numbered from first on; if more is set, the last one stands for all above it too.
// Returns the bar that was clicked, or -1. The selected one is drawn white.
static int draw_bars(Rectangle r, const char *title, const int *counts, int n, const char *const *names, int first,
                      bool more, const char *what, int selected, char *tip) {
    int clicked = -1;
    DrawText(title, (int)r.x, (int)r.y, 10, RAYWHITE);
    float top = r.y + 30, base = r.y + r.height - 16, step = floorf(r.width / n);
    int tallest = 0, total = 0;
    for (int i = 0; i < n; i++) {
        total += counts[i];
        if (counts[i] > counts[tallest]) tallest = i;
    }
    int peak = counts[tallest] > 0 ? counts[tallest] : 1;
    DrawLine((int)r.x, (int)base, (int)(r.x + step * n), (int)base, (Color){60, 70, 86, 255});
    const char *widest = names ? names[n - 1] : TextFormat("%d", first + n - 1);
    int label_every = (int)(MeasureText(widest, 10) / step) + 1;
    for (int i = 0; i < n; i++) {
        float x = r.x + step * i;
        bool hover = CheckCollisionPointRec(GetMousePosition(), (Rectangle){x, top - 14, step, base - top + 30});
        // Even a single creature stays visible
        float h = counts[i] ? fmaxf(2, roundf((base - top) * counts[i] / peak)) : 0;
        DrawRectangleRec((Rectangle){x + 1, base - h, step - 2, h}, i == selected ? RAYWHITE : hover ? ColorBrightness(CHART, 0.35f) : CHART);
        char name[24];
        TextCopy(name, names ? names[i] : TextFormat("%d%s", first + i, more && i == n - 1 ? "+" : ""));
        float width = (float)MeasureText(name, 10), left = x + (step - width) / 2;
        if (i % label_every == 0 && left + width < r.x + r.width + 4) DrawText(name, (int)left, (int)base + 4, 10, DIM_TEXT);
        if (i == tallest && counts[i]) {
            const char *value = TextFormat("%d", counts[i]);
            float at = fmaxf(r.x, x + (step - MeasureText(value, 10)) / 2);
            DrawText(value, (int)at, (int)top - 12, 10, DIM_TEXT);
        }
        if (!hover) continue;
        TextCopy(tip, TextFormat("%s%s: %d, %.1f %%", name, what, counts[i], percent(counts[i], total)));
        if (!GuiIsLocked() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) clicked = i;
    }
    return clicked;
}

// Filters by a clicked bar; clicking it again ends that
static void choose_filter(App *app, Filter filter) {
    bool same = app->filter.kind == filter.kind && app->filter.value == filter.value && app->filter.trait == filter.trait;
    app->filter = same ? (Filter){0} : filter;
    app->next_census = 0;
}

static int filtered(const App *app, FilterKind kind) { return app->filter.kind == kind ? app->filter.value : -1; }

// Text beside the mouse, over everything else on the page
static void draw_tip(const App *app, const char *tip) {
    if (!tip[0]) return;
    Vector2 mouse = GetMousePosition();
    int width = MeasureText(tip, 10) + 16;
    int left = (int)fminf(mouse.x + 14, app->page_box.x + app->page_box.width - width - 4), at = (int)mouse.y - 28;
    DrawRectangle(left, at, width, 22, (Color){10, 14, 20, 255});
    DrawRectangleLines(left, at, width, 22, (Color){90, 102, 122, 255});
    DrawText(tip, left + 8, at + 6, 10, RAYWHITE);
}

static void draw_statistics(App *app) {
    static const char *const FUNCTIONS[NEURON_FUNCTION_COUNT] = {"Add", "ReLU", "Cos", "Tan", "Divide", "Multiply", "Size", "Switch", "Memory", "Rhythm", "Random", "Pain"};
    static const char *const TENTHS[CENSUS_BINS] = {"0-10", "10-20", "20-30", "30-40", "40-50",
                                                    "50-60", "60-70", "70-80", "80-90", "90-100"};
    float x, y;
    if (!begin_page(app, "Statistics", &x, &y)) return;
    const Sim *s = app->sim;
    const Census *c = &app->census;
    if (GetTime() >= app->next_census) {
        census_take(&app->census, s, app->filter);
        app->next_census = GetTime() + 1;
    }
    Vector2 mouse = GetMousePosition();
    char tip[160] = "";

    DrawText(TextFormat("%d creatures. On average: %.1f cells, %.0f bits of DNA, %.0f s old, generation %.1f, reserve %.0f %% full", c->creatures,
                        c->avg_cells, c->avg_dna, c->avg_age, c->avg_generation, 100 * c->avg_reserve), (int)x, (int)y, 10, DIM_TEXT);
    y += 16;
    DrawText(TextFormat("Since the start: %ld born, %ld arose from the water, %ld starved, %ld wore out, %ld were killed, %ld cells broken", s->births, s->arisen,
                        s->starved, s->aged, s->killed, s->cells_lost), (int)x, (int)y, 10, DIM_TEXT);
    y += 30;

    // How many of each cell
    float row = y;
    DrawText("Cells", (int)x, (int)row, 10, RAYWHITE);
    DrawText("number", (int)x + 226, (int)row, 10, DIM_TEXT);
    DrawText("creatures with it", (int)x + 280, (int)row, 10, DIM_TEXT);
    row += 20;
    int most = 1;
    for (int t = 0; t < CELL_TYPE_COUNT; t++)
        if (c->cells_by_type[t] > most) most = c->cells_by_type[t];
    for (int t = 0; t < CELL_TYPE_COUNT; t++, row += 19) {
        int count = c->cells_by_type[t], owners = c->owners_by_type[t];
        bool chosen = filtered(app, FILTER_CELL) == t, hover = CheckCollisionPointRec(mouse, (Rectangle){x, row - 4, 364, 19});
        if (chosen || hover) DrawRectangleRec((Rectangle){x - 6, row - 5, 376, 19}, chosen ? (Color){58, 72, 94, 255} : (Color){36, 43, 54, 255});
        DrawText(CELL_DEFS[t].name, (int)x, (int)row, 10, DIM_TEXT);
        DrawRectangleRec((Rectangle){x + 60, row - 1, count ? fmaxf(2, 150.0f * count / most) : 0, 12}, cell_color(t));
        DrawText(TextFormat("%d", count), (int)x + 226, (int)row, 10, RAYWHITE);
        DrawText(TextFormat("%.1f %%", percent(owners, c->creatures)), (int)x + 280, (int)row, 10, RAYWHITE);
        if (!hover) continue;
        if (!GuiIsLocked() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) choose_filter(app, (Filter){FILTER_CELL, t, 0});
        TextCopy(tip, TextFormat("%s: %.1f %% of all cells, in %d creatures", CELL_DEFS[t].name, percent(count, c->cells), owners));
    }
    int bar = draw_bars((Rectangle){x + 390, y, 370, 200}, "Creatures by number of cells", c->by_size + 1, MAX_BODY_CELLS, NULL, 1, false,
                        " cells", app->filter.kind == FILTER_SIZE ? app->filter.value - 1 : -1, tip);
    if (bar >= 0) choose_filter(app, (Filter){FILTER_SIZE, bar + 1, 0});
    y += fmaxf(218, 20 + 19 * CELL_TYPE_COUNT + 6);

    const float h = 98;
    const float quarter = 175, next = quarter + 20;
    bar = draw_bars((Rectangle){x, y, quarter, h}, "Creatures by connections", c->by_wires, CENSUS_WIRES + 1, NULL, 0, true, " connections", filtered(app, FILTER_WIRES), tip);
    if (bar >= 0) choose_filter(app, (Filter){FILTER_WIRES, bar, 0});
    bar = draw_bars((Rectangle){x + next, y, quarter, h}, "Neurons by function", c->neurons, NEURON_FUNCTION_COUNT, FUNCTIONS, 0, false, "", filtered(app, FILTER_NEURON), tip);
    if (bar >= 0) choose_filter(app, (Filter){FILTER_NEURON, bar, 0});
    bar = draw_bars((Rectangle){x + 2 * next, y, quarter, h}, "Eyes by what they see", c->eyes, SEES_COUNT, SEES_NAMES, 0, false, "", filtered(app, FILTER_EYE), tip);
    if (bar >= 0) choose_filter(app, (Filter){FILTER_EYE, bar, 0});
    bar = draw_bars((Rectangle){x + 3 * next, y, quarter, h}, "Mouths made for prey, %", c->mouths, CENSUS_BINS, TENTHS, 0, false, " %", filtered(app, FILTER_MOUTH), tip);
    if (bar >= 0) choose_filter(app, (Filter){FILTER_MOUTH, bar, 0});
    y += h + 16;
    const float gap = 14, w = (760 - gap * (TRAIT_COUNT - 1)) / TRAIT_COUNT;  // the titles are the traits; the bars are their values in %
    for (int t = 0; t < TRAIT_COUNT; t++) {
        bar = draw_bars((Rectangle){x + t * (w + gap), y, w, h}, TRAITS[t].name, c->by_trait[t], CENSUS_BINS, TENTHS, 0, false, " %",
                        app->filter.trait == t ? filtered(app, FILTER_TRAIT) : -1, tip);
        if (bar >= 0) choose_filter(app, (Filter){FILTER_TRAIT, bar, t});
    }
    y += h + 16;

    char about[64] = "";
    int value = app->filter.value;
    switch (app->filter.kind) {
        case FILTER_NONE: break;
        case FILTER_SIZE: TextCopy(about, TextFormat(" with %d cells", value)); break;
        case FILTER_CELL: TextCopy(about, TextFormat(" with a cell of type %s", CELL_DEFS[value].name)); break;
        case FILTER_WIRES: TextCopy(about, TextFormat(" with %d%s connections", value, value == CENSUS_WIRES ? " or more" : "")); break;
        case FILTER_NEURON: TextCopy(about, TextFormat(" with the neuron function %s", FUNCTIONS[value])); break;
        case FILTER_EYE: TextCopy(about, TextFormat(" with an eye for %s", SEES_NAMES[value])); break;
        case FILTER_MOUTH: TextCopy(about, TextFormat(" with a mouth made %s %% for prey", TENTHS[value])); break;
        case FILTER_TRAIT: TextCopy(about, TextFormat(" with \"%s\" at %s %%", TRAITS[app->filter.trait].name, TENTHS[value])); break;
        case FILTER_LINEAGE: TextCopy(about, TextFormat(" of lineage #%d", value)); break;
    }
    const char *head = app->filter.kind ? TextFormat("Most common of %d different bodies among the %d creatures%s", c->kinds, c->matching, about)
                                        : TextFormat("Most common of %d different bodies. Click a bar or a cell above to see only those with it.", c->kinds);
    DrawText(head, (int)x, (int)y, 10, RAYWHITE);
    if (app->filter.kind && GuiButton((Rectangle){x + 680, y - 5, 80, 18}, "Show all")) choose_filter(app, app->filter);
    y += 18;
    for (int i = 0; i < c->common_count; i++) {
        Rectangle r = {x + 96 * i, y, 88, 88};
        const BodyPlan *plan = &c->common[i].plan;
        DrawRectangleRec(r, (Color){16, 22, 30, 255});
        BodyLayout l = fit_body(plan, r, 12, 20);
        for (int k = 0; k < plan->count; k++) draw_cell(l, &plan->cells[k], 0);
        const char *text = TextFormat("%d", c->common[i].count);
        DrawText(text, (int)(r.x + (r.width - MeasureText(text, 10)) / 2), (int)y + 94, 10, RAYWHITE);
        if (!CheckCollisionPointRec(mouse, r)) continue;
        DrawRectangleLinesEx(r, 1, RAYWHITE);
        TextCopy(tip, TextFormat("%d creatures look like this, %.1f %%. Click to visit one.", c->common[i].count, percent(c->common[i].count, c->matching)));
        if (!GuiIsLocked() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            visit_body(app, plan, app->filter);
            toggle_page(app, PAGE_STATISTICS);  // it would cover the creature
            return;
        }
    }

    draw_tip(app, tip);
}

// --- History ----------------------------------------------------------------
// Series of one chart get these colours in this order; only cell types have their own
static const Color SERIES_COLORS[8] = {
    {51, 140, 237, 255}, {231, 102, 36, 255}, {0, 168, 136, 255}, {210, 142, 5, 255},
    {226, 77, 139, 255}, {10, 172, 35, 255}, {152, 135, 239, 255}, {235, 98, 99, 255}};
static const char *const HISTORY_TABS = "Population;Sizes;Cell types;Ways of living;Energy;Births, deaths;Traits";
static const char *const HISTORY_ABOUT[HG_COUNT] = {
    "Each chart has its own scale.",
    "Creatures by the number of cells they have now.",
    "Cells of each type, in all creatures together.",
    "Creatures by how they gain energy: leaves without a mouth, mouths without a leaf, both or neither.",
    "Where the energy is. The total never changes.",
    "Per minute, on average since the sample before.",
    "Average of each trait over all creatures, from 0 to 1."};

static int time_unit;  // how time_text writes times: 0 as fits, 1 minutes, 2 hours, 3 days
static const double UNIT_SECONDS[4] = {1, 60, 3600, 86400};
static const char *const UNIT_NAMES[4] = {"s", "min", "h", "days"};

// A number of this many decimals at most, without zeros at the end
static const char *short_number(double v) {
    const char *text = TextFormat("%.2f", v);
    static char kept[32];
    TextCopy(kept, text);
    char *end = kept + strlen(kept) - 1;
    while (*end == '0') *end-- = 0;
    if (*end == '.') *end = 0;
    return kept;
}

static const char *time_text(double seconds) {
    if (time_unit > 0) return TextFormat("%s %s", short_number(seconds / UNIT_SECONDS[time_unit]), UNIT_NAMES[time_unit]);
    if (seconds < 120) return TextFormat("%.0f s", seconds);
    if (seconds < 7200) return TextFormat("%.0f min", seconds / 60);
    if (seconds < 3 * 86400) return TextFormat("%.1f h", seconds / 3600);
    return TextFormat("%.1f days", seconds / 86400);
}

static const char *amount_text(float v) {
    if (fabsf(v) >= 1e6f) return TextFormat("%.1fM", v / 1e6f);
    if (fabsf(v) >= 1e4f) return TextFormat("%.0fk", v / 1e3f);
    if (fabsf(v) >= 100 || v == floorf(v)) return TextFormat("%.0f", v);
    return TextFormat("%.2f", v);
}

// The value of a series in a sample, or its share of the given series together, in %
static float history_value(const HistorySample *sample, int series, const int *all, int n, bool share) {
    if (!share) return sample->value[series];
    float sum = 0;
    for (int k = 0; k < n; k++) sum += sample->value[all[k]];
    return sum > 0 ? 100 * sample->value[series] / sum : 0;
}

// The highest value worth showing: 1, 2 or 5 times a power of ten
static float round_up(float v) {
    if (v <= 0) return 1;
    float ten = powf(10, floorf(log10f(v)));
    return v <= ten ? ten : v <= 2 * ten ? 2 * ten : v <= 5 * ten ? 5 * ten : 10 * ten;
}

// One chart of some series of the history over the whole run. top: the highest value, 0 to find it. at: the sample the mouse
// points at somewhere, -1 if none; set if it points here. Returns whether it points here.
static bool history_chart(const App *app, Rectangle r, const int *series, int n, const Color *colors, bool share, float top, int *at) {
    const History *h = app->past;
    DrawRectangleRec(r, (Color){16, 22, 30, 255});
    if (h->count < 2) {
        DrawText("Collecting...", (int)r.x + 8, (int)r.y + 8, 10, DIM_TEXT);
        return false;
    }
    Rectangle plot = {r.x + 40, r.y + 8, r.width - 48, r.height - 24};
    if (top <= 0) {
        for (int i = 0; i < h->count; i++)
            for (int k = 0; k < n; k++)
                if (!(app->history_hidden >> series[k] & 1)) top = fmaxf(top, history_value(&h->samples[i], series[k], series, n, share));
        top = share ? fminf(round_up(top), 100) : round_up(top);
    }
    // Recessive grid and axes: the top, the middle and 0
    Color grid = {44, 52, 64, 255};
    for (int g = 0; g <= 2; g++) {
        float y = plot.y + plot.height * g / 2;
        DrawLine((int)plot.x, (int)y, (int)(plot.x + plot.width), (int)y, grid);
        const char *label = share ? TextFormat("%.0f%%", top * (2 - g) / 2) : amount_text(top * (2 - g) / 2);
        DrawText(label, (int)(plot.x - 6 - MeasureText(label, 10)), (int)y - 5, 10, DIM_TEXT);
    }
    double t0 = h->samples[0].time, t1 = h->samples[h->count - 1].time, span = fmax(t1 - t0, 1e-6);
    DrawText(time_text(t0), (int)plot.x, (int)(plot.y + plot.height + 4), 10, DIM_TEXT);
    const char *end = time_text(t1);
    float end_x = plot.x + plot.width - MeasureText(end, 10);
    DrawText(end, (int)end_x, (int)(plot.y + plot.height + 4), 10, DIM_TEXT);
    if (time_unit > 0 && plot.width > 200) {  // round times between, in the chosen unit
        double unit = UNIT_SECONDS[time_unit], step = round_up((float)(span / unit / (plot.width / 120))) * unit;
        for (double t = ceil(t0 / step) * step; t < t1; t += step) {
            float tx = plot.x + (float)((t - t0) / span) * plot.width;
            const char *label = time_text(t);
            int w = MeasureText(label, 10);
            if (tx - w / 2 < plot.x + 50 || tx + w / 2 > end_x - 10) continue;
            DrawLine((int)tx, (int)(plot.y + plot.height), (int)tx, (int)(plot.y + plot.height + 3), DIM_TEXT);
            DrawText(label, (int)tx - w / 2, (int)(plot.y + plot.height + 4), 10, DIM_TEXT);
        }
    }
    BeginScissorMode((int)plot.x - 1, (int)plot.y - 2, (int)plot.width + 2, (int)plot.height + 4);
    for (int k = 0; k < n; k++) {
        if (app->history_hidden >> series[k] & 1) continue;
        Vector2 before = {0};
        for (int i = 0; i < h->count; i++) {
            float v = history_value(&h->samples[i], series[k], series, n, share);
            Vector2 p = {plot.x + (float)((h->samples[i].time - t0) / span) * plot.width, plot.y + plot.height * (1 - fminf(v / top, 1.05f))};
            if (i) DrawLineEx(before, p, 2, colors[k]);
            before = p;
        }
    }
    EndScissorMode();
    Vector2 mouse = GetMousePosition();
    bool here = CheckCollisionPointRec(mouse, (Rectangle){plot.x, r.y, plot.width + 1, r.height});
    if (here) {
        double t = t0 + (mouse.x - plot.x) / plot.width * span;
        int best = 0;
        for (int i = 1; i < h->count; i++)
            if (fabs(h->samples[i].time - t) < fabs(h->samples[best].time - t)) best = i;
        *at = best;
    }
    if (*at >= 0) {  // the crosshair, in every chart at the same time
        float x = plot.x + (float)((h->samples[*at].time - t0) / span) * plot.width;
        DrawLine((int)x, (int)plot.y, (int)x, (int)(plot.y + plot.height), (Color){200, 208, 220, 140});
        for (int k = 0; k < n; k++) {
            if (app->history_hidden >> series[k] & 1) continue;
            float v = history_value(&h->samples[*at], series[k], series, n, share);
            DrawCircleV((Vector2){x, plot.y + plot.height * (1 - fminf(v / top, 1.05f))}, 4, (Color){16, 22, 30, 255});
            DrawCircleV((Vector2){x, plot.y + plot.height * (1 - fminf(v / top, 1.05f))}, 3, colors[k]);
        }
    }
    return here;
}

static void draw_history(App *app) {
    float x, y;
    if (!begin_page(app, "History", &x, &y)) return;
    const History *h = app->past;
    const Rectangle *box = &app->page_box;
    GuiToggleGroup((Rectangle){x, y, 106, 22}, HISTORY_TABS, &app->history_group);
    y += 32;
    int group = app->history_group, series[H_COUNT], n = 0;
    for (int k = 0; k < H_COUNT; k++)
        if (HISTORY_GROUP[k] == group) series[n++] = k;
    bool shares = group == HG_SIZES || group == HG_CELL_TYPES || group == HG_LIVING || group == HG_ENERGY;
    DrawText(HISTORY_ABOUT[group], (int)x, (int)y + 4, 10, DIM_TEXT);
    y += 22;
    DrawText("Time in", (int)x, (int)y + 4, 10, DIM_TEXT);
    GuiToggleGroup((Rectangle){x + 44, y, 50, 20}, "Auto;Min;Hours;Days", &app->history_unit);
    time_unit = app->history_unit;
    if (shares) {
        int share = app->history_share;
        GuiToggleGroup((Rectangle){box->x + box->width - 16 - 2 * 76 - 2, y, 76, 20}, "Numbers;Shares", &share);
        app->history_share = share;
    }
    if (h->count > 0)
        DrawText(TextFormat("%d samples, one every %s", h->count, time_text(h->every)), (int)x + 270, (int)y + 4, 10, DIM_TEXT);
    y += 28;
    float bottom = box->y + box->height - 16, width = box->width - 32;
    int at = -1;
    char tip[96] = "";

    if (group == HG_POPULATION || group == HG_TRAITS) {
        // Small multiples: one series each
        int columns = group == HG_TRAITS ? 5 : 3, rows = (n + columns - 1) / columns;
        float gap = 14, w = (width - gap * (columns - 1)) / columns, hgt = (bottom - y - gap * (rows - 1)) / rows;
        // Twice: the first finds where the mouse is, the second draws the crosshair in all of them
        for (int pass = 0; pass < 2; pass++)
            for (int k = 0; k < n; k++) {
                Rectangle r = {x + (k % columns) * (w + gap), y + (k / columns) * (hgt + gap), w, hgt};
                Rectangle chart = {r.x, r.y + 16, r.width, r.height - 16};
                if (pass == 0) {
                    if (CheckCollisionPointRec(GetMousePosition(), chart) && h->count >= 2) {
                        double t0 = h->samples[0].time, span = fmax(h->samples[h->count - 1].time - t0, 1e-6);
                        double t = t0 + (GetMousePosition().x - chart.x - 40) / (chart.width - 48) * span;
                        for (int i = 0; i < h->count; i++)
                            if (at < 0 || fabs(h->samples[i].time - t) < fabs(h->samples[at].time - t)) at = i;
                    }
                    continue;
                }
                const HistorySample *shown = h->count ? &h->samples[at >= 0 ? at : h->count - 1] : NULL;
                DrawText(HISTORY_LABELS[series[k]], (int)r.x, (int)r.y, 10, RAYWHITE);
                if (shown) {
                    const char *value = amount_text(shown->value[series[k]]);
                    DrawText(value, (int)(r.x + r.width - MeasureText(value, 10)), (int)r.y, 10, at >= 0 ? (Color){151, 232, 255, 255} : RAYWHITE);
                }
                int hover = at;
                history_chart(app, chart, &series[k], 1, &CHART, false, group == HG_TRAITS ? 1 : 0, &hover);
            }
        if (at >= 0) TextCopy(tip, TextFormat("At %s", time_text(h->samples[at].time)));
        draw_tip(app, tip);
        return;
    }

    // One chart, with a legend beside it that switches series on and off
    float legend_w = 200;
    Rectangle chart = {x, y, width - legend_w - 12, bottom - y};
    Color colors[H_COUNT];
    for (int k = 0; k < n; k++) colors[k] = group == HG_CELL_TYPES ? cell_color(k) : SERIES_COLORS[k % 8];
    bool share = shares && app->history_share;
    history_chart(app, chart, series, n, colors, share, 0, &at);
    float lx = chart.x + chart.width + 12, ly = y;
    const HistorySample *shown = h->count ? &h->samples[at >= 0 ? at : h->count - 1] : NULL;
    DrawText(shown ? (at >= 0 ? TextFormat("At %s", time_text(shown->time)) : "Now") : "", (int)lx, (int)ly, 10, RAYWHITE);
    ly += 18;
    for (int k = 0; k < n; k++, ly += 20) {
        bool hidden = app->history_hidden >> series[k] & 1;
        Rectangle row = {lx - 4, ly - 4, legend_w + 4, 19};
        bool hover = CheckCollisionPointRec(GetMousePosition(), row);
        if (hover) DrawRectangleRec(row, (Color){36, 43, 54, 255});
        if (hover && !GuiIsLocked() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) app->history_hidden ^= 1ull << series[k];
        DrawRectangle((int)lx, (int)ly, 10, 10, hidden ? (Color){60, 70, 86, 255} : colors[k]);
        DrawText(HISTORY_LABELS[series[k]], (int)lx + 16, (int)ly, 10, hidden ? (Color){90, 98, 110, 255} : DIM_TEXT);
        if (shown) {
            float v = history_value(shown, series[k], series, n, share);
            const char *value = share ? TextFormat("%.1f %%", v) : amount_text(v);
            DrawText(value, (int)(lx + legend_w - 8 - MeasureText(value, 10)), (int)ly, 10, hidden ? (Color){90, 98, 110, 255} : RAYWHITE);
        }
    }
    ly += 6;
    wrapped_text("Click a name to hide or show it. Point at the chart to read a moment.", lx, ly, (int)legend_w - 8, DIM_TEXT);
}

// --- Lineages ---------------------------------------------------------------
// In the order in which they are stacked in the chart
static const Color LINEAGE_COLORS[CHART_LINES] = {
    {51, 140, 237, 255}, {231, 102, 36, 255}, {0, 168, 136, 255}, {210, 142, 5, 255}, {226, 77, 139, 255}, {10, 172, 35, 255}};
static const Color OTHER_LINEAGES = {72, 82, 98, 255};

static int sample_living(const LineageSample *sample, uint32_t id) {
    for (int i = 0; i < LINEAGE_TOP; i++)
        if (sample->top[i].id == id) return sample->top[i].living;
    return 0;
}

static int chart_line(const App *app, uint32_t id) {
    for (int i = 0; i < CHART_LINES; i++)
        if (id && app->chart_lines[i] == id) return i;
    return -1;
}

// Chooses the lineages with the largest share over the whole time. Those already shown keep their colour.
static void choose_chart_lines(App *app) {
    static struct { uint32_t id; float share; } sums[LINEAGE_SAMPLES * LINEAGE_TOP];
    const Lineages *l = app->sim->lineages;
    int count = 0;
    for (int i = 0; i < l->sample_count; i++)
        for (int k = 0; k < LINEAGE_TOP && l->history[i].top[k].id; k++) {
            int at = 0;
            while (at < count && sums[at].id != l->history[i].top[k].id) at++;
            if (at == count) sums[count++].id = l->history[i].top[k].id, sums[at].share = 0;
            sums[at].share += (float)l->history[i].top[k].living / l->history[i].creatures;
        }
    uint32_t chosen[CHART_LINES] = {0};
    for (int n = 0; n < CHART_LINES && n < count; n++) {
        int best = n;
        for (int i = n + 1; i < count; i++)
            if (sums[i].share > sums[best].share) best = i;
        chosen[n] = sums[best].id;
        sums[best] = sums[n];
    }
    for (int i = 0; i < CHART_LINES; i++) {
        bool stays = false;
        for (int n = 0; n < CHART_LINES; n++)
            if (chosen[n] && chosen[n] == app->chart_lines[i]) stays = true, chosen[n] = 0;
        if (!stays) app->chart_lines[i] = 0;
    }
    for (int n = 0; n < CHART_LINES; n++)
        for (int i = 0; i < CHART_LINES && chosen[n]; i++)
            if (!app->chart_lines[i]) app->chart_lines[i] = chosen[n], chosen[n] = 0;
}

// Share of all creatures over time, stacked
static void draw_lineage_chart(App *app, Rectangle r, char *tip) {
    const Lineages *l = app->sim->lineages;
    choose_chart_lines(app);
    DrawRectangleRec(r, (Color){16, 22, 30, 255});
    if (l->sample_count < 2) return;
    Vector2 mouse = GetMousePosition();
    double interval = l->sample_steps * (double)SIM_DT;
    for (int px = 0; px < (int)r.width; px++) {
        float at = px * (l->sample_count - 1) / (r.width - 1);
        int i = (int)at < l->sample_count - 1 ? (int)at : l->sample_count - 2;
        const LineageSample *a = &l->history[i], *b = a + 1;
        float part = at - i, base = r.y + r.height, left = a->creatures || b->creatures ? r.height : 0;
        bool hover = mouse.y >= r.y && mouse.y < r.y + r.height && (int)mouse.x == (int)r.x + px;
        for (int k = 0; k <= CHART_LINES; k++) {
            uint32_t id = k < CHART_LINES ? app->chart_lines[k] : 0;
            if (k < CHART_LINES && !id) continue;
            float share_a = a->creatures ? (float)sample_living(a, id) / a->creatures : 0;
            float share_b = b->creatures ? (float)sample_living(b, id) / b->creatures : 0;
            float share = share_a + (share_b - share_a) * part, h = k < CHART_LINES ? share * r.height : left;
            float top = base - h;
            if (h <= 0) continue;
            DrawRectangleRec((Rectangle){r.x + px, top, 1, h}, k < CHART_LINES ? LINEAGE_COLORS[k] : OTHER_LINEAGES);
            if (k < CHART_LINES) DrawRectangleRec((Rectangle){r.x + px, top, 1, fminf(1, h)}, (Color){16, 22, 30, 255});
            if (hover && mouse.y >= top && mouse.y < base)
                TextCopy(tip, k < CHART_LINES ? TextFormat("After %.0f s: lineage #%u had %.1f %% of all creatures", at * interval, id, 100 * share)
                                              : TextFormat("After %.0f s: all other lineages together had %.1f %%", at * interval, 100 * h / r.height));
            base = top;
            left -= h;
        }
        if (hover) DrawRectangleRec((Rectangle){r.x + px, r.y, 1, r.height}, RAYWHITE);
    }
    // Names at the right end, where there is space
    const LineageSample *last = &l->history[l->sample_count - 1];
    float base = r.y + r.height;
    for (int k = 0; k < CHART_LINES && last->creatures; k++) {
        float h = r.height * sample_living(last, app->chart_lines[k]) / last->creatures;
        const char *name = TextFormat("#%u", app->chart_lines[k]);
        if (app->chart_lines[k] && h >= 14) {
            int width = MeasureText(name, 10), x = (int)(r.x + r.width) - width - 8, y = (int)(base - h / 2) - 5;
            DrawRectangle(x - 4, y - 2, width + 8, 14, (Color){16, 22, 30, 210});
            DrawText(name, x, y, 10, RAYWHITE);
        }
        base -= h;
    }
    DrawText("0 s", (int)r.x, (int)(r.y + r.height) + 4, 10, DIM_TEXT);
    const char *end = TextFormat("%.0f s", (l->sample_count - 1) * interval);
    DrawText(end, (int)(r.x + r.width) - MeasureText(end, 10), (int)(r.y + r.height) + 4, 10, DIM_TEXT);
}

// The most common body of a lineage in a row of the table. Searching all creatures takes time,
// so only one row is renewed at a time.
static void update_looks(App *app, const Lineage **rows, int count) {
    static Census c;
    int row = -1;
    for (int i = 0; i < count && row < 0; i++)
        if (rows[i]->living && app->looks[i].id != rows[i]->id) row = i;
    if (row < 0 && GetTime() >= app->next_look) {
        app->next_look = GetTime() + 0.15;
        row = app->look_row = (app->look_row + 1) % LINEAGE_ROWS;
    }
    if (row < 0 || row >= count || !rows[row]->living) return;
    census_take(&c, app->sim, (Filter){FILTER_LINEAGE, (int)rows[row]->id, 0});
    app->looks[row].id = rows[row]->id;
    app->looks[row].cells = c.matching ? (float)c.matching_cells / c.matching : 0;
    for (int i = 0; i < LINEAGE_BODIES; i++) {
        bool last = i == LINEAGE_BODIES - 1, common = !last && i < c.common_count;
        app->looks[row].plans[i] = last ? c.largest : common ? c.common[i].plan : (BodyPlan){0};
        app->looks[row].share[i] = common ? percent(c.common[i].count, c.matching) : 0;
    }
}

// Selects any member of a lineage and shows the first one, with those it descends from
static void show_evolution(App *app, const Lineage *line) {
    const Sim *s = app->sim;
    for (int i = 0; i < s->creature_count; i++) {
        if (&s->lineages->slots[s->lineage_of[i]] != line) continue;
        app->selected_id = s->bodies[i].id;
        app->selected_part = 0;
        app->last_seen_id = 0;
        find_shown(app);
        app->ancestor = app->timeline_count - 1;
        app->timeline_open = true;
        toggle_page(app, PAGE_LINEAGES);
        return;
    }
}

static void draw_lineages(App *app) {
    static const char *const ORDERS[LINEAGE_ORDERS] = {"Largest now", "Lasted longest", "Largest ever"};
    static const struct { const char *name; int x; } COLUMNS[] = {
        {"Lineage", 0}, {"first", 72}, {"most common now", 122}, {"largest", 254}, {"alive", 312}, {"share", 356}, {"cells", 406},
        {"most at once", 446}, {"lasted", 524}, {"generations", 576}, {"born", 644}};
    float x, y;
    if (!begin_page(app, "Lineages", &x, &y)) return;
    const Sim *s = app->sim;
    const Lineages *l = s->lineages;
    Vector2 mouse = GetMousePosition();
    bool click = !GuiIsLocked() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    char tip[160] = "";

    DrawText(TextFormat("Everyone who descends from the same first body, until a child differs too much and begins a branch. %d of %u are alive, %u were branches.",
                        l->living, l->count, l->branches),
             (int)x, (int)y, 10, DIM_TEXT);
    y += 22;
    DrawText("Share of all creatures over time. Grey: all other lineages.", (int)x, (int)y, 10, RAYWHITE);
    y += 16;
    draw_lineage_chart(app, (Rectangle){x, y, 760, 136}, tip);
    y += 164;

    for (int i = 0; i < LINEAGE_ORDERS; i++) {
        bool chosen = app->lineage_order == (LineageOrder)i;
        GuiToggle((Rectangle){x + 110 * i, y, 104, 20}, ORDERS[i], &chosen);
        if (chosen) app->lineage_order = (LineageOrder)i;
    }
    DrawText("Branch at", (int)x + 400, (int)y + 5, 10, DIM_TEXT);
    setting_slider(app, (Rectangle){x + 460, y, 120, 20}, (Rectangle){x + 586, y, 50, 20}, &app->sim->params.branch_at, 0, 1, 100);
    if (CheckCollisionPointRec(mouse, (Rectangle){x + 400, y, 236, 20}))
        TextCopy(tip, "Share of its cells in which a child must differ from the first body to begin a branch. At 1, none ever do.");
    y += 30;
    for (int i = 0; i < (int)(sizeof COLUMNS / sizeof COLUMNS[0]); i++) DrawText(COLUMNS[i].name, (int)x + COLUMNS[i].x, (int)y, 10, DIM_TEXT);
    y += 16;

    const Lineage *rows[LINEAGE_ROWS];
    int count = lineages_rank(l, app->lineage_order, s->time, rows, LINEAGE_ROWS);
    update_looks(app, rows, count);
    for (int i = 0; i < count; i++, y += 43) {
        const Lineage *line = rows[i];
        int at = (int)y + 15, shown = chart_line(app, line->id);
        Color ink = line->living ? RAYWHITE : DIM_TEXT;
        if (shown >= 0) DrawRectangle((int)x, at, 10, 10, LINEAGE_COLORS[shown]);
        DrawText(TextFormat("#%u", line->id), (int)x + 16, at, 10, ink);
        if (line->from) DrawText(TextFormat("of #%u", line->from), (int)x, at + 14, 10, DIM_TEXT);
        Rectangle founder = {x + 72, y, 40, 40};
        draw_small_body(&line->first, founder);
        if (line->living && CheckCollisionPointRec(mouse, founder)) {
            DrawRectangleLinesEx(founder, 1, RAYWHITE);
            TextCopy(tip, "The first body of this lineage. Click to see how it evolved.");
            if (click) {
                show_evolution(app, line);
                return;
            }
        }
        bool known = line->living && app->looks[i].id == line->id;
        if (!line->living) DrawText("extinct", (int)x + 122, at, 10, DIM_TEXT);
        for (int k = 0; k < LINEAGE_BODIES && known; k++) {
            const BodyPlan *plan = &app->looks[i].plans[k];
            bool largest = k == LINEAGE_BODIES - 1;
            Rectangle now = {x + (largest ? 254 : 122 + 43 * k), y, 40, 40};
            if (plan->count == 0) continue;
            draw_small_body(plan, now);
            if (!CheckCollisionPointRec(mouse, now)) continue;
            DrawRectangleLinesEx(now, 1, RAYWHITE);
            TextCopy(tip, largest ? TextFormat("The largest body of this lineage now, %d cells. Click to visit it.", plan->count)
                                  : TextFormat("%.1f %% of this lineage have this body. Click to visit one.", app->looks[i].share[k]));
            if (!click) continue;
            visit_body(app, plan, (Filter){FILTER_LINEAGE, (int)line->id, 0});
            toggle_page(app, PAGE_LINEAGES);  // it would cover the creature
            return;
        }
        if (known) DrawText(TextFormat("%.1f", app->looks[i].cells), (int)x + 406, at, 10, ink);
        const char *values[] = {TextFormat("%d", line->living), TextFormat("%.1f %%", percent(line->living, s->creature_count))};
        DrawText(values[0], (int)x + 312, at, 10, ink);
        DrawText(values[1], (int)x + 356, at, 10, ink);
        DrawText(TextFormat("%d", line->peak), (int)x + 446, at, 10, ink);
        DrawText(TextFormat("%.0f s", lineage_duration(line, s->time)), (int)x + 524, at, 10, ink);
        DrawText(TextFormat("%d", line->generations), (int)x + 576, at, 10, ink);
        DrawText(TextFormat("%d", line->members), (int)x + 644, at, 10, ink);
        if (line->living && GuiButton((Rectangle){x + 694, y + 10, 66, 20}, "All bodies")) {
            app->filter = (Filter){FILTER_LINEAGE, (int)line->id, 0};
            toggle_page(app, PAGE_STATISTICS);
            return;
        }
    }
    draw_tip(app, tip);
}

// --- Proving grounds --------------------------------------------------------
static void draw_ground_banner(App *app) {
    const Ground *g = &GROUNDS[app->ground];
    float w = 560, x = floorf((PANEL_W + GetScreenWidth() - w) / 2);
    if (app->inspector.height > 0) x = fminf(x, (app->network.width > 0 ? app->network.x : app->inspector.x) - w - 12);  // stay clear of the inspector
    app->banner = (Rectangle){fmaxf(x, PANEL_W + 8), 12, w, 112};
    Rectangle b = app->banner;
    DrawRectangleRec(b, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(b, 1, (Color){70, 80, 95, 255});
    DrawText(g->name, (int)b.x + 14, (int)b.y + 10, 20, RAYWHITE);
    DrawText(g->expected, (int)b.x + 14, (int)b.y + 36, 10, DIM_TEXT);
    if (app->verdict == 0) {
        DrawText(TextFormat("Checked after %d s, now at %.1f s", g->seconds, app->sim->time), (int)b.x + 14, (int)b.y + 56, 10, RAYWHITE);
    } else {
        Color color = app->verdict > 0 ? (Color){120, 220, 150, 255} : (Color){255, 110, 100, 255};
        DrawText(app->verdict > 0 ? "WORKS" : "FAILED", (int)b.x + 14, (int)b.y + 56, 10, color);
        wrapped_text(app->says, b.x + 64, b.y + 56, (int)w - 78, RAYWHITE);
    }
    float y = b.y + 84, step = 92;
    if (GuiButton((Rectangle){b.x + 14, y, 84, 20}, "Again")) start_ground(app, app->ground);
    else if (GuiButton((Rectangle){b.x + 14 + step, y, 84, 20}, "Next")) start_ground(app, (app->ground + 1) % GROUND_COUNT);
    else if (GuiButton((Rectangle){b.x + 14 + 2 * step, y, 84, 20}, "All grounds")) app->grounds_open = true;
    else if (GuiButton((Rectangle){b.x + 14 + 3 * step, y, 130, 20}, "Back to the world")) leave_ground(app);
}

static void draw_grounds_list(App *app) {
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), (Color){5, 7, 10, 150});
    float row = floorf(fminf(24, (GetScreenHeight() - 128.0f) / GROUND_COUNT));  // closer together if there is little space
    float w = 640, h = 84.0f + row * GROUND_COUNT + 44;
    Rectangle box = {floorf((PANEL_W + GetScreenWidth() - w) / 2), floorf(fmaxf(0, (GetScreenHeight() - h) / 2)), w, h};
    DrawRectangleRec(box, (Color){26, 31, 40, 255});
    DrawRectangleLinesEx(box, 1, (Color){90, 102, 122, 255});
    float x = box.x + 20, y = box.y + 18;
    DrawText("Proving grounds", (int)x, (int)y, 20, RAYWHITE);
    DrawText("Small worlds that show and check one mechanic at a time. Your world waits meanwhile.", (int)x, (int)y + 28, 10, DIM_TEXT);
    y += 54;
    int chosen = -1;
    for (int i = 0; i < GROUND_COUNT; i++, y += row) {
        if (GuiButton((Rectangle){x, y, 130, row - 3}, GROUNDS[i].name)) chosen = i;
        DrawText(GROUNDS[i].expected, (int)x + 144, (int)(y + (row - 13) / 2), 10, DIM_TEXT);
    }
    y += 10;
    bool close = GuiButton((Rectangle){x, y, 130, 24}, "Cancel") || IsKeyPressed(KEY_ESCAPE);
    if (chosen >= 0) start_ground(app, chosen);
    if (chosen >= 0 || close) app->grounds_open = false;
}

// --- Map editor -------------------------------------------------------------
// Each tool places one kind of thing; whatever is placed shows on the map with handles, and a click on one of them
// picks it, so that its settings show here. What belongs to the whole world is under World.
static const int FLAT_TOOLS[] = {TOOL_SELECT, TOOL_STONE, TOOL_ERASE, TOOL_LIGHT, TOOL_CURRENT, TOOL_WHIRL, TOOL_HEAT, TOOL_FOOD, TOOL_WORLD};
static const int OCEAN_TOOLS[] = {TOOL_SELECT, TOOL_STONE, TOOL_ERASE, TOOL_CURRENT, TOOL_WHIRL, TOOL_HEAT, TOOL_FOOD, TOOL_VENT, TOOL_WORLD};
#define EDITOR_TOOLS 9

static void editor_help(const App *app, float x, float *y) {
    static const char *const HELP[TOOL_COUNT] = {
        [TOOL_SELECT] = "Click a handle on the map to see and change what it belongs to. Drag it to move it.\nDelete removes the picked one, Escape lets it go.",
        [TOOL_STONE] = "Draw stone. It dissolves the creatures and food it covers; their energy goes into the water.",
        [TOOL_ERASE] = "Take stone away.",
        [TOOL_LIGHT] = "Click to add a light, like the picked one if there is one. Drag its handle to move it.",
        [TOOL_CURRENT] = "Drag from where the water should start to flow to where it goes. A click makes a short one.\nIt goes around stone. Drag its ends or its middle later to change it.",
        [TOOL_WHIRL] = "Click to make the water turn around that place; drag to set how far it reaches.",
        [TOOL_HEAT] = "Click to warm the water around a place; drag to set how far. Newcomers arise more often in warm water.",
        [TOOL_FOOD] = "Click to make food form by itself around a place; drag to set how far.\nEach piece takes its energy from the water where it forms.",
        [TOOL_VENT] = "Click to add a vent on the floor below. Its water rises and is warm.",
        [TOOL_WORLD] = "What belongs to the whole world."};
    DrawText(HELP[app->tool], (int)x, (int)*y + 2, 10, DIM_TEXT);
    *y += 18 + 12 * (strchr(HELP[app->tool], '\n') != NULL);
}

// The settings of what is picked; returns false when nothing is
static bool edit_picked(App *app, float x, float *y) {
    Sim *s = app->sim;
    Params *p = &s->params;
    Pick g = app->picked;
    if (g.kind == PICK_NONE) return false;
    float right = x + 272, y2 = *y + 28, most = fminf(s->width, s->height);
    float top = *y;
    *y += 28;
    char name[40] = "";  // TextFormat would be overwritten by the sliders
    bool removable = true;
    switch (g.kind) {
        case PICK_LIGHT: {
            Light *l = &p->lights[g.index];
            snprintf(name, sizeof name, "Light %d of %d", g.index + 1, p->light_count);
            removable = p->light_count > 1;
            DrawText("Shape", (int)x, (int)*y + 4, 10, DIM_TEXT);
            int shape = l->shape;
            GuiToggleGroup((Rectangle){x + 76, *y - 2, 40, 22}, "Spot;Bar;Ring;Box", &shape);
            if (shape != l->shape && l->size < 4) l->size = shape == LIGHT_RING ? 0.1f * most : 0.3f * most;
            if (shape == LIGHT_BOX && l->width < 4) l->width = 0.15f * most;
            l->shape = shape;
            *y += 26;
            slider_row(app, x, y, 24, "Strength", &l->strength, 0, 3, "%.2f");
            slider_row(app, x, y, 24, "Reach", &l->reach, 0.05f, 2, "%.2f");
            if (shape != LIGHT_SPOT) slider_row(app, x, y, 24, shape == LIGHT_RING ? "Radius" : "Length", &l->size, 4, shape == LIGHT_RING ? most / 2 : most, "%.0f");
            if (shape == LIGHT_BOX) slider_row(app, x, y, 24, "Width", &l->width, 4, most, "%.0f");
            if (shape == LIGHT_BAR || shape == LIGHT_BOX) slider_row(app, right, &y2, 24, "Angle", &l->angle, 0, 180, "%.0f");
            slider_row(app, right, &y2, 24, "Circle", &l->orbit, 0, most / 2, "%.0f");
            if (l->orbit > 0) slider_row(app, right, &y2, 24, "Round, s", &l->orbit_time, -300, 300, "%.0f");
            if (l->orbit > 0) {
                DrawText("Moves in a circle this wide;\nbelow 0 the other way round.", (int)right, (int)y2 + 2, 10, DIM_TEXT);
                y2 += 30;
            }
            sim_place_lights(s);
            break;
        }
        case PICK_STREAM: {
            Stream *st = &p->streams[g.index], before = *st;
            bool whirl = st->kind == STREAM_WHIRL;
            snprintf(name, sizeof name, "%s, stream %d of %d", whirl ? "Whirl" : "Current", g.index + 1, p->stream_count);
            float speed = fabsf(st->speed);
            slider_row(app, x, y, 24, "Speed", &speed, 0.5f, 10, "%.1f");
            slider_row(app, x, y, 24, whirl ? "Radius" : "Width", &st->width, 2 * WATER_TILE, most / 2, "%.0f");
            slider_row(app, right, &y2, 24, "Swing, s", &st->swing, 0, 600, "%.0f");
            DrawText(st->swing > 0 ? "Turns back and forth in this time." : "Always the same way.", (int)right, (int)y2 + 2, 10, DIM_TEXT);
            y2 += 20;
            if (whirl) {
                int way = st->speed < 0;
                DrawText("Turning", (int)x, (int)*y + 4, 10, DIM_TEXT);
                GuiToggleGroup((Rectangle){x + 76, *y - 2, 80, 22}, "Clockwise;Other way", &way);
                st->speed = way ? -speed : speed;
                *y += 26;
            } else {
                st->speed = speed;
                if (GuiButton((Rectangle){x + 76, *y, 104, 22}, "Reverse")) {
                    float x0 = st->x0, y0 = st->y0;
                    st->x0 = st->x1, st->y0 = st->y1, st->x1 = x0, st->y1 = y0;
                    move_handle(app, (Pick){PICK_STREAM, g.index, HANDLE_START}, (Vector2){0, 0}, (Vector2){0, 0});  // the start back into the world
                }
                *y += 26;
            }
            if (memcmp(&before, st, sizeof before)) sim_streams_changed(s);
            break;
        }
        case PICK_HEAT: {
            HeatSpot *h = &p->heat_spots[g.index];
            snprintf(name, sizeof name, "Heat spot %d of %d", g.index + 1, p->heat_spot_count);
            slider_row(app, x, y, 24, "Strength", &h->strength, 0, 3, "%.2f");
            slider_row(app, x, y, 24, "Radius", &h->radius, 4, most / 2, "%.0f");
            slider_row(app, right, &y2, 24, "Heat helps", &p->heat_boost, 0, 500, "%.0f");
            DrawText("Newcomers arise this many times\nmore often in the hottest water.", (int)right, (int)y2 + 2, 10, DIM_TEXT);
            y2 += 30;
            break;
        }
        case PICK_FOOD: {
            FoodSpring *f = &p->food_springs[g.index];
            snprintf(name, sizeof name, "Food spring %d of %d", g.index + 1, p->food_spring_count);
            slider_row(app, x, y, 24, "Per minute", &f->rate, 0, 600, "%.0f");
            slider_row(app, x, y, 24, "Energy each", &f->piece, 0.3f, 10, "%.1f");
            slider_row(app, x, y, 24, "Radius", &f->radius, 2, most / 2, "%.0f");
            DrawText("Pieces of food form at random spots\nin the circle. The water there pays\nfor them; where it is empty, none do.", (int)right, (int)y2 + 2, 10, DIM_TEXT);
            y2 += 42;
            break;
        }
        case PICK_VENT:
            snprintf(name, sizeof name, "Vent %d of %d", g.index + 1, p->vent_count);
            removable = p->vent_count > 1;
            slider_row(app, x, y, 24, "Strength", &p->vent_strength[g.index], 0, 2, "%.2f");
            DrawText("Multiplies Flow and Heat reaches,\nwhich are under World.", (int)right, (int)y2 + 2, 10, DIM_TEXT);
            y2 += 30;
            break;
        case PICK_DEPTH:
            snprintf(name, sizeof name, "Light from above");
            removable = false;
            slider_row(app, x, y, 24, "Depth", &p->light_depth, 10, 2 * s->height, "%.0f");
            slider_row(app, right, &y2, 24, "Strength", &p->light, 0, 5, "%.2f");
            break;
        default: break;
    }
    DrawText(name, (int)x, (int)top + 5, 10, RAYWHITE);
    if (removable && GuiButton((Rectangle){x + 160, top, 80, 22}, "Remove")) remove_picked(app);
    else if (GuiButton((Rectangle){x + (removable ? 245 : 160), top, 80, 22}, "Let go")) {
        app->picked = (Pick){PICK_NONE, -1, 0};
        app->editing = NULL;
    }
    *y = fmaxf(*y, y2);
    return true;
}

static void edit_world(App *app, float x, float *y) {
    static const uint8_t NO_STONE[MAX_WATER_TILES];
    Sim *s = app->sim;
    Params *p = &s->params;
    float right = x + 272, y2 = *y;
    slider_row(app, x, y, 24, "Light", &p->light, 0, 5, "%.2f");
    if (is_flat(s)) slider_row(app, x, y, 24, "Light reach", &p->light_depth, 10, fmaxf(s->width, s->height), "%.0f");
    else slider_row(app, x, y, 24, "Light depth", &p->light_depth, 10, 2 * s->height, "%.0f");
    slider_row(app, x, y, 24, "Day, s", &p->day, 0, 1200, "%.0f");
    DrawText(p->day > 0 ? "A day and a night together; all light\nfollows it." : "0: always day.", (int)x, (int)*y + 2, 10, DIM_TEXT);
    *y += p->day > 0 ? 32 : 20;
    slider_row(app, right, &y2, 24, "Flow", &p->flow, 0, 8, "%.2f");
    slider_row(app, right, &y2, 24, "Heat reaches", &p->heat_reach, 0, 600, "%.0f");
    slider_row(app, right, &y2, 24, "Heat helps", &p->heat_boost, 0, 500, "%.0f");
    if (is_flat(s)) {
        DrawText("Background water", (int)right, (int)y2 + 4, 10, DIM_TEXT);
        int random = p->currents != 0;
        GuiToggleGroup((Rectangle){right + 96, y2 - 2, 70, 22}, "Whirl;Random", &random);
        if (random != (p->currents != 0)) p->currents = random ? (uint32_t)time_seed() | 1 : 0;
        y2 += 26;
        bool wrap = p->wrap_y;
        GuiCheckBox((Rectangle){right, y2, 14, 14}, "The top and the bottom meet", &wrap);
        if (wrap != (bool)p->wrap_y) sim_set_wrap(s, wrap);
        app->setup.wrap = wrap;  // and stay so in the next world
        y2 += 24;
    }
    *y = fmaxf(*y, y2) + 4;
    float w = 100, gap = 6;
    if (GuiButton((Rectangle){x, *y, w, 22}, "Random rocks")) terrain_new_rocks(s, (uint32_t)time_seed());
    if (is_flat(s) ? GuiButton((Rectangle){x + w + gap, *y, w, 22}, "Random lights") : GuiButton((Rectangle){x + w + gap, *y, w, 22}, "Random vents")) {
        if (is_flat(s)) terrain_new_lights(s, (uint32_t)time_seed());
        else terrain_new_currents(s, (uint32_t)time_seed());
        app->picked = (Pick){PICK_NONE, -1, 0};
    }
    if (GuiButton((Rectangle){x + 2 * (w + gap), *y, w, 22}, "Remove stone")) sim_set_stone(s, NO_STONE);
    if (GuiButton((Rectangle){x + 3 * (w + gap), *y, w, 22}, "Remove streams")) {
        sim_clear_drawn(s);
        app->picked = (Pick){PICK_NONE, -1, 0};
    }
    if (GuiButton((Rectangle){x + 4 * (w + gap), *y, w, 22}, "Remove heat")) {
        p->heat_spot_count = 0;
        app->picked = (Pick){PICK_NONE, -1, 0};
    }
    *y += 28;
    if (GuiButton((Rectangle){x, *y, w, 22}, "Still water")) {
        p->currents = 0;
        p->flow = 0;
        sim_clear_drawn(s);
        app->picked = (Pick){PICK_NONE, -1, 0};
    }
    if (GuiButton((Rectangle){x + w + gap, *y, w, 22}, "Remove springs")) {
        p->food_spring_count = 0;
        app->picked = (Pick){PICK_NONE, -1, 0};
    }
    *y += 26;
}

static void draw_editor(App *app) {
    static float height = 120;  // of the last frame, for the background
    Sim *s = app->sim;
    const int *tools = is_flat(s) ? FLAT_TOOLS : OCEAN_TOOLS;
    int tool = 0;
    for (int i = 0; i < EDITOR_TOOLS; i++)
        if (tools[i] == app->tool) tool = i;
    app->tool = tools[tool];  // the world may have been changed under it
    if (app->picked.kind != PICK_NONE && app->picked.index >= count_of(s, app->picked.kind)) app->picked = (Pick){PICK_NONE, -1, 0};
    Rectangle box = {PANEL_W + 12, app->ground >= 0 ? app->banner.y + app->banner.height + 8 : 12, 560, height};
    app->editor = box;
    DrawRectangleRec(box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(box, 1, (Color){70, 80, 95, 255});
    float x = box.x + 14, y = box.y + 12;
    GuiToggleGroup((Rectangle){x, y, 54, 22}, is_flat(s) ? "Select;Stone;Erase;Light;Current;Whirl;Heat;Food;World" : "Select;Stone;Erase;Current;Whirl;Heat;Food;Vent;World", &tool);
    if (tools[tool] != app->tool) app->editing = NULL;
    app->tool = tools[tool];
    bool close = GuiButton((Rectangle){box.x + box.width - 38, y, 24, 22}, "x");
    y += 34;
    if (app->tool == TOOL_WORLD) edit_world(app, x, &y);
    else {
        if (is_brush(app->tool)) slider_row(app, x, &y, 24, "Brush size", &app->stone_brush, 2, 80, "%.0f");
        editor_help(app, x, &y);
        if (!is_brush(app->tool) && edit_picked(app, x, &y)) y += 4;
    }
    height = y - box.y + 6;
    if (close) toggle_tool(app, app->tool);
}

// --- Main menu, saved worlds and settings ------------------------------------
// What the window adds to the world in a save file
typedef struct {
    WorldSetup setup;
    int32_t scenario, history_count;
    int32_t history[HISTORY];  // the population graph of the panel
} SavedView;

static void notify(App *app, const char *text) {
    snprintf(app->notice, sizeof app->notice, "%s", text);
    app->notice_until = GetTime() + 6;
}

static void beside_program(char *path, size_t size, const char *name) { snprintf(path, size, "%s%s", GetApplicationDirectory(), name); }

static void save_path(char *path, size_t size, const char *name) {
    snprintf(path, size, "%s%s/%s%s", GetApplicationDirectory(), SAVE_DIR, name, SAVE_EXT);
}

static void save_settings(const App *app) {
    char path[600];
    beside_program(path, sizeof path, SETTINGS_FILE);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "graphics=%d\nfullscreen=%d\n", app->graphics, app->fullscreen);
    fclose(f);
}

static void load_settings(App *app) {
    char path[600];
    beside_program(path, sizeof path, SETTINGS_FILE);
    char *text = FileExists(path) ? LoadFileText(path) : NULL;
    if (!text) return;
    const char *at;
    int value;
    if ((at = strstr(text, "graphics=")) && sscanf(at, "graphics=%d", &value) == 1 && value >= 0 && value <= GRAPHICS_NONE) app->graphics = value;
    if ((at = strstr(text, "fullscreen=")) && sscanf(at, "fullscreen=%d", &value) == 1) app->fullscreen = value != 0;
    UnloadFileText(text);
}

static void default_save_name(App *app) {
    time_t now = time(NULL);
    strftime(app->save_name, sizeof app->save_name, "World %Y-%m-%d %H-%M", localtime(&now));
}

// What the file system does not allow in a name becomes '_'
static void clean_name(char *name) {
    for (char *c = name; *c; c++)
        if ((unsigned char)*c < 32 || strchr("<>:\"/\\|?*", *c)) *c = '_';
    size_t n = strlen(name);
    while (n && (name[n - 1] == ' ' || name[n - 1] == '.')) name[--n] = 0;
}

// Fills the list of saved worlds, newest first
static void list_saves(App *app) {
    if (app->saves.paths) UnloadDirectoryFiles(app->saves);
    free(app->save_info);
    free(app->save_time);
    app->saves = (FilePathList){0};
    app->save_info = NULL;
    app->save_time = NULL;
    app->save_scroll = 0;
    char dir[600];
    beside_program(dir, sizeof dir, SAVE_DIR);
    if (!DirectoryExists(dir)) return;
    app->saves = LoadDirectoryFilesEx(dir, SAVE_EXT, false);
    int n = (int)app->saves.count;
    app->save_info = calloc(n + 1, sizeof *app->save_info);
    app->save_time = calloc(n + 1, sizeof *app->save_time);
    if (!app->save_info || !app->save_time) {
        UnloadDirectoryFiles(app->saves);
        app->saves = (FilePathList){0};
        return;
    }
    for (int i = 0; i < n; i++) {
        app->save_time[i] = GetFileModTime(app->saves.paths[i]);
        FILE *f = fopen(app->saves.paths[i], "rb");
        if (f && fread(&app->save_info[i], sizeof *app->save_info, 1, f) != 1) memset(&app->save_info[i], 0, sizeof *app->save_info);
        if (f) fclose(f);
    }
    for (int i = 1; i < n; i++)  // few files: sorting by insertion is enough
        for (int k = i; k > 0 && app->save_time[k] > app->save_time[k - 1]; k--) {
            char *path = app->saves.paths[k];
            app->saves.paths[k] = app->saves.paths[k - 1];
            app->saves.paths[k - 1] = path;
            long t = app->save_time[k];
            app->save_time[k] = app->save_time[k - 1];
            app->save_time[k - 1] = t;
            SaveFileHeader h = app->save_info[k];
            app->save_info[k] = app->save_info[k - 1];
            app->save_info[k - 1] = h;
        }
}

static bool save_world(App *app, const char *name) {
    const Sim *s = app->world;  // also while a proving ground runs
    size_t world_size = 0;
    void *world = sim_save(s, &world_size);
    SavedView view = {.setup = app->setup, .scenario = app->scenario, .history_count = app->history_count};
    memcpy(view.history, app->history, sizeof view.history);
    size_t raw_size = sizeof view + sizeof(History) + world_size;
    unsigned char *raw = world ? malloc(raw_size) : NULL;
    if (!raw) {
        free(world);
        notify(app, "There is not enough memory to save this world.");
        return false;
    }
    memcpy(raw, &view, sizeof view);
    memcpy(raw + sizeof view, app->past, sizeof(History));
    memcpy(raw + sizeof view + sizeof(History), world, world_size);
    free(world);

    char dir[600], path[700], part[720];
    beside_program(dir, sizeof dir, SAVE_DIR);
    if (!DirectoryExists(dir)) MakeDirectory(dir);
    save_path(path, sizeof path, name);
    snprintf(part, sizeof part, "%s.part", path);  // an old save of this name stays until the new one is complete
    SaveFileHeader h = {SAVE_MAGIC, SAVE_FILE_VERSION, sizeof(SavedView), sizeof(History), (uint32_t)((raw_size + SAVE_PIECE - 1) / SAVE_PIECE),
                        raw_size, s->time, s->creature_count, (int32_t)s->width, (int32_t)s->height, (int32_t)s->params.world};
    FILE *f = fopen(part, "wb");
    bool ok = f && fwrite(&h, sizeof h, 1, f) == 1;
    size_t written = sizeof h;
    for (size_t at = 0; ok && at < raw_size; at += SAVE_PIECE) {
        int piece = (int)(raw_size - at < SAVE_PIECE ? raw_size - at : SAVE_PIECE), packed = 0;
        unsigned char *data = CompressData(raw + at, piece, &packed);
        uint32_t n = (uint32_t)packed;
        ok = data && packed > 0 && fwrite(&n, sizeof n, 1, f) == 1 && fwrite(data, 1, n, f) == n;
        written += sizeof n + n;
        MemFree(data);
    }
    if (f && fclose(f) != 0) ok = false;
    free(raw);
    if (ok) {
        remove(path);
        ok = rename(part, path) == 0;
    }
    if (!ok) {
        remove(part);
        notify(app, TextFormat("The world could not be saved in %s.", dir));
        return false;
    }
    notify(app, TextFormat("Saved as \"%s\", %.1f MB.", name, written / 1048576.0));
    return true;
}

static bool load_world(App *app, const char *path) {
    int size = 0;
    unsigned char *file = LoadFileData(path, &size), *raw = NULL;
    SaveFileHeader h = {0};
    const char *problem = NULL, *damaged = "The file is damaged.";
    if (!file || size < (int)sizeof h) problem = "The file could not be read.";
    else {
        memcpy(&h, file, sizeof h);
        if (memcmp(h.magic, SAVE_MAGIC, sizeof h.magic) != 0) problem = "This is not a saved world.";
        else if (h.version != SAVE_FILE_VERSION || h.view_size != sizeof(SavedView) || h.history_size != sizeof(History))
            problem = "This world was saved by another version of Life Sim.";
        else if (h.raw_size <= sizeof(SavedView) + sizeof(History) || h.raw_size > (uint64_t)h.pieces * SAVE_PIECE || h.raw_size > ((uint64_t)1 << 40))
            problem = damaged;
        else if (!(raw = malloc((size_t)h.raw_size))) problem = "There is not enough memory to load this world.";
    }
    size_t at = sizeof h, filled = 0;
    for (uint32_t i = 0; !problem && i < h.pieces; i++) {
        uint32_t n;
        if ((size_t)size - at < sizeof n) problem = damaged;
        else {
            memcpy(&n, file + at, sizeof n);
            at += sizeof n;
            if (n == 0 || n > (size_t)size - at) problem = damaged;
        }
        if (problem) break;
        int got = 0;
        unsigned char *data = DecompressData(file + at, (int)n, &got);
        at += n;
        if (!data || got <= 0 || (uint64_t)got > h.raw_size - filled) problem = damaged;
        else {
            memcpy(raw + filled, data, (size_t)got);
            filled += (size_t)got;
        }
        MemFree(data);
    }
    if (!problem && filled != h.raw_size) problem = damaged;
    if (!problem) {
        const unsigned char *world = raw + sizeof(SavedView) + sizeof(History);
        if (!sim_load(app->world, world, (size_t)h.raw_size - sizeof(SavedView) - sizeof(History))) problem = "The world in this file does not fit this version of Life Sim.";
    }
    if (!problem) {
        SavedView view;
        memcpy(&view, raw, sizeof view);
        memcpy(app->past, raw + sizeof view, sizeof(History));
        if (app->ground >= 0) leave_ground(app);
        app->sim = app->world;
        app->setup = view.setup;
        app->setup.terrain = KEEP_TERRAIN;
        app->scenario = view.scenario != 0;
        app->history_count = view.history_count < 0 ? 0 : view.history_count > HISTORY ? HISTORY : view.history_count;
        memcpy(app->history, view.history, sizeof app->history);
        app->next_sample = 0;
        app->editing = NULL;
        app->specks_time = app->sim->time;
        show_world(app);
        fit_camera(app);
        snprintf(app->save_name, sizeof app->save_name, "%s", GetFileNameWithoutExt(path));
        notify(app, TextFormat("Loaded \"%s\".", app->save_name));
    } else notify(app, problem);
    free(raw);
    UnloadFileData(file);
    return problem == NULL;
}

// A row of the list of saved worlds; returns whether it was clicked
static bool save_row(App *app, Rectangle r, int i) {
    bool hover = CheckCollisionPointRec(GetMousePosition(), r);
    DrawRectangleRec(r, hover ? (Color){52, 64, 82, 255} : (Color){34, 41, 52, 255});
    DrawText(GetFileNameWithoutExt(app->saves.paths[i]), (int)r.x + 10, (int)r.y + 7, 10, RAYWHITE);
    const SaveFileHeader *h = &app->save_info[i];
    char when[40] = "";
    time_t t = (time_t)app->save_time[i];
    struct tm *local = localtime(&t);
    if (local) strftime(when, sizeof when, "%Y-%m-%d %H:%M", local);
    const char *about = memcmp(h->magic, SAVE_MAGIC, sizeof h->magic) != 0 ? "not a saved world"
                        : h->version != SAVE_FILE_VERSION ? "from another version"
                        : TextFormat("%s world %dx%d, %d creatures, %s", h->world == WORLD_FLAT ? "flat" : "ocean", h->width, h->height, h->creatures, time_text(h->time));
    DrawText(about, (int)r.x + 220, (int)r.y + 7, 10, DIM_TEXT);
    DrawText(when, (int)(r.x + r.width) - 10 - MeasureText(when, 10), (int)r.y + 7, 10, DIM_TEXT);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

// The saved worlds from save_scroll on; returns the one clicked or -1. y is moved below the list.
static int saves_list(App *app, float x, float *y, float w) {
    int n = (int)app->saves.count, clicked = -1;
    Rectangle area = {x, *y, w, SAVES_SHOWN * 26.0f};
    if (CheckCollisionPointRec(GetMousePosition(), area)) app->save_scroll -= (int)GetMouseWheelMove();
    app->save_scroll = n <= SAVES_SHOWN ? 0 : app->save_scroll < 0 ? 0 : app->save_scroll > n - SAVES_SHOWN ? n - SAVES_SHOWN : app->save_scroll;
    for (int i = app->save_scroll; i < n && i < app->save_scroll + SAVES_SHOWN; i++)
        if (save_row(app, (Rectangle){x, *y + 26.0f * (i - app->save_scroll), w, 24}, i)) clicked = i;
    if (n == 0) {
        char dir[600];
        beside_program(dir, sizeof dir, SAVE_DIR);
        DrawText(TextFormat("No saved worlds yet. They are kept in %s", dir), (int)x, (int)*y + 6, 10, DIM_TEXT);
    } else if (n > SAVES_SHOWN)
        DrawText(TextFormat("%d to %d of %d, scroll for more", app->save_scroll + 1, app->save_scroll + SAVES_SHOWN, n), (int)x, (int)(*y + area.height + 2), 10, DIM_TEXT);
    *y += area.height + 18;
    return clicked;
}

static void open_menu_page(App *app, MenuPage page) {
    app->menu = page;
    app->naming = false;
    if (page == MENU_SAVE || page == MENU_LOAD) list_saves(app);
    if (page == MENU_SAVE && !app->save_name[0]) default_save_name(app);
}

static bool menu_button(Rectangle r, const char *text) {
    GuiSetStyle(DEFAULT, TEXT_SIZE, 20);
    bool pressed = GuiButton(r, text);
    GuiSetStyle(DEFAULT, TEXT_SIZE, 10);
    return pressed;
}

static void draw_menu(App *app) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    DrawRectangle(0, 0, (int)sw, (int)sh, (Color){5, 7, 10, 185});
    bool main_page = app->menu == MENU_MAIN;
    float w = main_page ? 340 : 640, h = main_page ? 470 : app->menu == MENU_SETTINGS ? 300 : (app->menu == MENU_SAVE ? 150 : 110) + SAVES_SHOWN * 26 + 30;
    Rectangle box = {floorf((sw - w) / 2), floorf(fmaxf(0, (sh - h) / 2)), w, h};
    DrawRectangleRec(box, (Color){26, 31, 40, 250});
    DrawRectangleLinesEx(box, 1, (Color){90, 102, 122, 255});
    float x = box.x + 30, y = box.y + 26, inner = w - 60;

    if (main_page) {
        DrawText("Life Sim", (int)(box.x + (w - MeasureText("Life Sim", 40)) / 2), (int)y, 40, RAYWHITE);
        const char *about = "Creatures made of cells, evolving in water";
        DrawText(about, (int)(box.x + (w - MeasureText(about, 10)) / 2), (int)y + 46, 10, DIM_TEXT);
        y += 80;
        const float pitch = 46;
        if (menu_button((Rectangle){x, y, inner, 38}, "Continue")) app->menu = MENU_CLOSED;
        if (menu_button((Rectangle){x, y += pitch, inner, 38}, "New simulation")) {
            app->menu = MENU_CLOSED;
            open_setup(app);
        }
        if (menu_button((Rectangle){x, y += pitch, inner, 38}, "Save")) open_menu_page(app, MENU_SAVE);
        if (menu_button((Rectangle){x, y += pitch, inner, 38}, "Load")) open_menu_page(app, MENU_LOAD);
        if (menu_button((Rectangle){x, y += pitch, inner, 38}, "Proving grounds")) {
            app->menu = MENU_CLOSED;
            app->grounds_open = true;
        }
        if (menu_button((Rectangle){x, y += pitch, inner, 38}, "Settings")) open_menu_page(app, MENU_SETTINGS);
        if (menu_button((Rectangle){x, y += pitch, inner, 38}, "Quit")) app->quit = true;
        return;
    }

    static const char *const TITLES[] = {[MENU_SAVE] = "Save the world", [MENU_LOAD] = "Load a world", [MENU_SETTINGS] = "Settings"};
    DrawText(TITLES[app->menu], (int)x, (int)y, 20, RAYWHITE);
    y += 40;
    if (app->menu == MENU_SAVE) {
        DrawText("Name", (int)x, (int)y + 8, 10, DIM_TEXT);
        bool enter = app->naming && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER));
        if (GuiTextBox((Rectangle){x + 44, y, inner - 44 - 110, 28}, app->save_name, sizeof app->save_name, app->naming)) app->naming = !app->naming;
        bool save = GuiButton((Rectangle){x + inner - 100, y, 100, 28}, "Save") || enter;
        y += 40;
        DrawText("Saved worlds; click one to save over it", (int)x, (int)y, 10, DIM_TEXT);
        y += 16;
        int chosen = saves_list(app, x, &y, inner);
        if (chosen >= 0) {
            snprintf(app->save_name, sizeof app->save_name, "%s", GetFileNameWithoutExt(app->saves.paths[chosen]));
            app->naming = false;
        }
        if (save) {
            clean_name(app->save_name);
            if (!app->save_name[0]) default_save_name(app);
            app->naming = false;
            if (save_world(app, app->save_name)) app->menu = MENU_CLOSED;
        }
    } else if (app->menu == MENU_LOAD) {
        DrawText(app->ground >= 0 ? "Click one to load it. The proving ground is left." : "Click one to load it. The running world is replaced; save it first to keep it.", (int)x, (int)y, 10, DIM_TEXT);
        y += 16;
        int chosen = saves_list(app, x, &y, inner);
        if (chosen >= 0 && load_world(app, app->saves.paths[chosen])) app->menu = MENU_CLOSED;
    } else {
        static const char *const ABOUT[] = {
            "Cells have edges and a lighter middle when you zoom in, food is drawn as\ndiamonds, lamps glow and light falls into the ocean in rays.",
            "Flat squares and no glow: what the first versions looked like.\nSlightly less work for the graphics card.",
            "The world is not drawn at all, so that nearly all the time goes to the simulation.\nThe panel and the windows (History, Statistics, Lineages) still show what happens."};
        DrawText("Graphics", (int)x, (int)y + 8, 10, DIM_TEXT);
        int graphics = app->graphics;
        GuiToggleGroup((Rectangle){x + 70, y, 160, 28}, "Fine;Plain;Evolution only", &graphics);
        y += 38;
        DrawText(ABOUT[graphics], (int)x + 70, (int)y, 10, DIM_TEXT);
        y += 46;
        bool fullscreen = app->fullscreen;
        GuiCheckBox((Rectangle){x + 70, y, 16, 16}, "Full screen", &fullscreen);
        if (graphics != app->graphics || fullscreen != app->fullscreen) {
            if (fullscreen != app->fullscreen) ToggleBorderlessWindowed();
            app->graphics = graphics;
            app->fullscreen = fullscreen;
            save_settings(app);
        }
        y += 34;
        DrawText("Kept in settings.txt beside the program.", (int)x + 70, (int)y, 10, DIM_TEXT);
    }
    if (GuiButton((Rectangle){x, box.y + box.height - 46, 120, 28}, "Back")) open_menu_page(app, MENU_MAIN);
}

// What the last save or load did, for a few seconds at the bottom
static void draw_notice(const App *app) {
    if (GetTime() >= app->notice_until) return;
    int w = MeasureText(app->notice, 10) + 32, x = (PANEL_W + GetScreenWidth() - w) / 2, y = GetScreenHeight() - 44;
    if (app->menu != MENU_CLOSED) x = (GetScreenWidth() - w) / 2;
    DrawRectangle(x, y, w, 28, (Color){26, 31, 40, 245});
    DrawRectangleLines(x, y, w, 28, (Color){90, 102, 122, 255});
    DrawText(app->notice, x + 16, y + 9, 10, RAYWHITE);
}

static void draw_ui(App *app) {
    bool setup = app->setup_open, list = app->grounds_open, menu = app->menu != MENU_CLOSED;  // an open window keeps clicks away from the rest
    if (setup || list || menu) GuiLock();
    draw_panel(app);
    draw_inspector(app);
    draw_network(app);
    draw_timeline(app);
    if (app->ground >= 0) draw_ground_banner(app);
    if (app->tool != TOOL_LOOK) draw_editor(app);
    if (app->page == PAGE_MECHANICS) draw_mechanics(app);
    else if (app->page == PAGE_STATISTICS) draw_statistics(app);
    else if (app->page == PAGE_LINEAGES) draw_lineages(app);
    else if (app->page == PAGE_HISTORY) {
        draw_history(app);
        time_unit = 0;  // elsewhere times are written as fits
    }
    GuiUnlock();
    if (menu) draw_menu(app);
    else if (setup) draw_setup(app);
    else if (list) draw_grounds_list(app);
    draw_notice(app);
}

// Instead of the world when it is not drawn
static void draw_resting(const App *app) {
    const char *lines[2] = {"The world is not drawn, so that the processor is free for evolution.",
                            "The panel and the windows still show what happens. Esc, Settings switches drawing on again."};
    float cx = (PANEL_W + GetScreenWidth()) / 2.0f, cy = GetScreenHeight() / 2.0f;
    DrawText(lines[0], (int)(cx - MeasureText(lines[0], 20) / 2), (int)cy - 24, 20, DIM_TEXT);
    DrawText(lines[1], (int)(cx - MeasureText(lines[1], 10) / 2), (int)cy + 8, 10, DIM_TEXT);
    const char *pace = TextFormat("%.0f x real time, %.2f ms per step", app->real_speed, app->step_ms);
    DrawText(pace, (int)(cx - MeasureText(pace, 10) / 2), (int)cy + 26, 10, DIM_TEXT);
}

int main(int argc, char **argv) {
    // Development aid: --shot <seconds> [zoom] simulates, saves screenshot.png and exits.
    // A third argument "setup" opens the New world window first, "mechanics" the Mechanics window, "history" or "history3"
    // the History window at that tab; a fourth one shows shares there. "edit3" opens the map editor with tool 3.
    // "network" shows the network of the creature with the most connections, "network2" of the third.
    // "menu" opens the main menu ("menu1" save, "menu2" load, "menu3" settings), "graphics1" draws plainly, "graphics2" not at all.
    // "saveload" saves the world as saves/shot.life, goes on, loads it again and prints whether it came back.
    bool shot = argc > 2 && strcmp(argv[1], "--shot") == 0;

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(1440, 820, "Life Sim");
    SetExitKey(KEY_NULL);  // Escape cancels typing, it must not close the program
    GuiSetStyle(DEFAULT, TEXT_SIZE, 10);
    GuiSetStyle(DEFAULT, TEXT_COLOR_NORMAL, 0xd0d6e0ff);
    GuiSetStyle(DEFAULT, BASE_COLOR_NORMAL, 0x2f3846ff);
    GuiSetStyle(DEFAULT, BORDER_COLOR_NORMAL, 0x4a5568ff);

    App app = {.speed = 1.0f, .drag = {PICK_NONE, -1, 0}, .picked = {PICK_NONE, -1, 0}, .setup = {1500, 640, 400}, .ground = -1, .ancestor = -1, .stone_brush = 8};
    app.sim = app.world = sim_create(1, 0);
    app.past = malloc(sizeof *app.past);
    if (!app.sim || !app.past) {
        CloseWindow();
        return 1;
    }
    if (!shot) {  // screenshots always look the same
        load_settings(&app);
        if (app.fullscreen) ToggleBorderlessWindowed();
        app.menu = MENU_MAIN;  // like a game; the random world behind it waits
    }
    quads_load(&app.quads);
    restart(&app, shot ? 1 : time_seed());
    if (shot) {
        for (int i = atoi(argv[2]) * 30; i > 0; i--) {
            step_once(&app);
            update_specks(&app);
        }
        if (argc > 3) app.camera.zoom = (float)atof(argv[3]);
        pick_creature(&app, app.camera.target);
        if (argc > 4 && strcmp(argv[4], "setup") == 0) open_setup(&app);
        if (argc > 4 && strcmp(argv[4], "mechanics") == 0) toggle_page(&app, PAGE_MECHANICS);
        if (argc > 4 && strcmp(argv[4], "food") == 0) {  // the richest piece of food, selected and seen up close
            const Sim *s = app.sim;
            int best = 0;
            for (int i = 1; i < s->food_count; i++)
                if (s->food[i].energy > s->food[best].energy) best = i;
            if (s->food_count > 0) {
                pick_creature(&app, (Vector2){s->food[best].x, s->food[best].y});
                app.camera.zoom = 14;
                app.camera.target = (Vector2){s->food[best].x, s->food[best].y};
            }
        }
        if (argc > 4 && strcmp(argv[4], "statistics") == 0) toggle_page(&app, PAGE_STATISTICS);
        if (argc > 4 && strncmp(argv[4], "history", 7) == 0) {  // "history2" opens the third tab
            toggle_page(&app, PAGE_HISTORY);
            app.history_group = atoi(argv[4] + 7);
            app.history_share = argc > 5;
            if (strchr(argv[4] + 7, 'u')) app.history_unit = 1;  // "history0u": in minutes
        }
        if (argc > 4 && strncmp(argv[4], "edit", 4) == 0) {  // "edit6" opens the map editor with the light; "edit6f" in a flat world with random lights
            if (strchr(argv[4], 'f')) {
                sim_set_world(app.sim, WORLD_FLAT);
                terrain_new_lights(app.sim, 7);
                for (int i = app.sim->params.light_count - 1; i >= 0; i--)
                    if (app.sim->params.lights[i].shape != LIGHT_SPOT) app.picked = (Pick){PICK_LIGHT, i, 0};  // show the sliders of a shape
            }
            if (strchr(argv[4], 'w')) sim_set_wrap(app.sim, true);  // "edit6fw": and the top and the bottom meet
            if (strchr(argv[4], 's')) {  // "edit1s": a current, a whirl, a heat spot and a food spring, the current picked
                Sim *s = app.sim;
                sim_add_whirl(s, 0.7f * s->width, 0.5f * s->height, 40, 4);
                int i = sim_add_current(s, 0.2f * s->width, 0.3f * s->height, 0.5f * s->width, 0.4f * s->height, 16, 4);
                s->params.streams[i].swing = 60;
                s->params.heat_spots[s->params.heat_spot_count++] = (HeatSpot){0.3f * s->width, 0.7f * s->height, 40, 1};
                s->params.food_springs[s->params.food_spring_count++] = (FoodSpring){0.6f * s->width, 0.75f * s->height, 30, 120, 2};
                sim_streams_changed(s);
                app.picked = (Pick){PICK_STREAM, i, 0};
            }
            toggle_tool(&app, atoi(argv[4] + 4));
        }
        if (argc > 4 && strncmp(argv[4], "network", 7) == 0) {  // "network2": the network of the creature with the third most connections
            const Sim *s = app.sim;
            int skip = atoi(argv[4] + 7), best = -1;
            uint32_t taken[8] = {0};
            for (int round = 0; round <= skip && round < 8; round++) {
                best = -1;
                for (int i = 0; i < s->creature_count; i++) {
                    bool before = false;
                    for (int r = 0; r < round; r++) before |= taken[r] == s->bodies[i].id;
                    if (!before && (best < 0 || s->wirings[i].count > s->wirings[best].count)) best = i;
                }
                if (best >= 0) taken[round] = s->bodies[best].id;
            }
            if (best >= 0) {
                app.selected_id = s->bodies[best].id;
                app.camera.target = (Vector2){s->bodies[best].x, s->bodies[best].y};
                app.network_open = true;
            }
        }
        if (argc > 4 && strncmp(argv[4], "menu", 4) == 0) open_menu_page(&app, MENU_MAIN + atoi(argv[4] + 4));  // "menu3": settings
        if (argc > 4 && strncmp(argv[4], "graphics", 8) == 0) app.graphics = atoi(argv[4] + 8);  // "graphics1": plain
        if (argc > 4 && strcmp(argv[4], "newcomers") == 0) {  // the Newcomers window over the Mechanics window
            toggle_page(&app, PAGE_MECHANICS);
            app.newcomers_open = true;
        }
        if (argc > 4 && strcmp(argv[4], "saveload") == 0) {  // saves as "shot", goes on, loads it and lists the saves
            double then = app.sim->time;
            int creatures = app.sim->creature_count;
            bool saved = save_world(&app, "shot");
            for (int i = 0; i < 60; i++) step_once(&app);
            bool loaded = load_world(&app, TextFormat("%s%s/shot%s", GetApplicationDirectory(), SAVE_DIR, SAVE_EXT));
            printf("saved %d, loaded %d, time %.2f -> %.2f, creatures %d -> %d\n", saved, loaded, then, app.sim->time, creatures, app.sim->creature_count);
            open_menu_page(&app, MENU_LOAD);
        }
    }

    for (int frame = 0; !WindowShouldClose() && !app.quit; frame++) {
        if (!shot) {
            handle_input(&app);
            if (!app.paused && app.menu == MENU_CLOSED && !app.setup_open && !app.grounds_open) advance(&app);
        }
        bool drawn = app.graphics != GRAPHICS_NONE || app.ground >= 0;  // proving grounds are there to be watched
        if (drawn) update_specks(&app);
        BeginDrawing();
        ClearBackground((Color){10, 13, 18, 255});
        if (drawn) draw_world(&app);
        else draw_resting(&app);
        draw_ui(&app);
        EndDrawing();
        if (shot && frame == 3) {
            TakeScreenshot("screenshot.png");
            break;
        }
    }
    if (app.saves.paths) UnloadDirectoryFiles(app.saves);
    free(app.save_info);
    free(app.save_time);
    UnloadTexture(app.water);
    quads_unload(&app.quads);
    sim_destroy(app.world);
    sim_destroy(app.grounds_sim);
    free(app.past);
    CloseWindow();
    return 0;
}
