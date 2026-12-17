// Window, camera and UI. All simulation logic lives in sim.c.
#include <math.h>
#include <stddef.h>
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
#include "sim.h"
#include "terrain.h"

#define PANEL_W 270
#define PAGE_W 792
#define MECHANICS_H 694
#define STATISTICS_H 684
#define LINEAGES_H 690
#define LINEAGE_ROWS 9
#define LINEAGE_BODIES 4  // shown of each: the most common ones and the largest
#define TIMELINE_H 112
#define TIMELINE_STEP 60  // from one picture to the next
#define TIMELINE_MAX 200  // ancestors shown at most, the latest ones
#define CHART_LINES 6  // lineages with a colour of their own
#define INSPECTOR_W 290
#define NETWORK_W 400
#define HISTORY 240
#define SPECKS 700   // drifting particles that make the flow visible; decoration only
#define BUBBLES 120
#define START_CREATURES_MAX 50000

enum { DRAG_NONE = -1, DRAG_LIGHT = VENTS };  // the numbers below DRAG_LIGHT are the vents, those from it on the lights
// What the left mouse button does in the world. All but the first belong to the map editor, which is open with any of them.
enum { TOOL_LOOK, TOOL_STONE, TOOL_ERASE, TOOL_CURRENT, TOOL_CALM, TOOL_LIGHT, TOOL_COUNT };

// Windows beside the panel, one at a time. The world keeps running.
typedef enum { PAGE_NONE, PAGE_MECHANICS, PAGE_STATISTICS, PAGE_LINEAGES } Page;

static const Color DIM_TEXT = {150, 160, 175, 255};
static const Color CHART = {57, 135, 229, 255};  // all bars have the same colour; only cell types have their own

// Choices for a new world; floats because the sliders need them
#define KEEP_TERRAIN TERRAIN_KIND_COUNT
#define IS_SCENARIO(TERRAIN) ((TERRAIN) >= TERRAIN_SEAS && (TERRAIN) < TERRAIN_KIND_COUNT)
typedef struct { float creatures, width, height; int kind, terrain; } WorldSetup;  // terrain: a TerrainKind or KEEP_TERRAIN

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

    Page page;
    Rectangle page_box;  // area it covers, empty when closed
    Census census;       // renewed once per second while the statistics are open
    double next_census;
    Filter filter;       // which creatures the most common bodies are about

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
    bool edit_fresh;  // the first key replaces the old number

    uint32_t selected_id;
    int selected_part;    // index into the body plan of the selected creature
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
    float stone_brush, current_brush;  // radius in the world
    float current_speed;
    Rectangle editor;  // area it covers, empty while closed
    bool brushing;
    Vector2 brushed;  // where the brush was in the last frame
    int drag;   // DRAG_NONE, the number of a vent, or DRAG_LIGHT + the number of a light
    int light;  // selected in the map editor
    Speck specks[SPECKS], bubbles[BUBBLES];
    double specks_time;
    Texture2D water;  // one pixel per water tile
    float fit_zoom;
} App;

static Color cell_color(int type) {
    const CellDef *d = &CELL_DEFS[type];
    return (Color){d->r, d->g, d->b, 255};
}

// What an eye sees: also the colour of its pupil and of its view
static const Color SEES_COLORS[SEES_COUNT] = {
    [SEES_FOOD] = {255, 150, 60, 255}, [SEES_CREATURES] = {255, 80, 110, 255}};
static const char *const SEES_NAMES[SEES_COUNT] = {"food", "creatures"};
static Vector2 pupil_side(int setting, float far) {  // the pupil is on the side that the eye faces
    float angle = eye_faces(setting) * EYE_STEP * DEG2RAD;
    return (Vector2){far * cosf(angle), far * sinf(angle)};
}
static const Color SPOT = {250, 225, 90, 255};  // on the side that an eyespot faces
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

static void pick_creature(App *app, Vector2 p) {
    const Sim *s = app->sim;
    p.x -= floorf(p.x / s->width) * s->width;
    float best = 4.0f;  // squared pick distance
    app->selected_id = 0;
    app->ancestor = -1;
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        float px = wrap_delta(p.x - b->x, s->width), py = p.y - b->y;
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
    app->draft.terrain = app->world->stone_count > 0 || app->world->has_drawn || app->world->params.currents ? KEEP_TERRAIN : TERRAIN_OPEN;
    app->setup_open = true;
}

// Handles in the world: one for the depth of the light, one below each vent. In a flat world, one moves each light.
static bool is_flat(const Sim *s) { return s->params.world == WORLD_FLAT; }
static bool has_vents(const Sim *s) { return !is_flat(s) && (s->params.flow > 0 || s->params.heat_reach > 0); }  // without any effect they would only hide the floor
static int light_handles(const Sim *s) { return is_flat(s) ? s->params.light_count : 1; }
static Vector2 light_handle(const Sim *s, int i) {
    return is_flat(s) ? (Vector2){s->params.lights[i].x, s->params.lights[i].y} : (Vector2){s->width / 2, s->params.light_depth};
}
static Vector2 vent_handle(const Sim *s, int vent) { return (Vector2){s->params.vent_x[vent], s->height + 5}; }

// Returns whether a handle uses the mouse, so that the click does not select a creature
static bool drag_handles(App *app, Vector2 mouse) {
    Sim *s = app->sim;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        for (int i = has_vents(s) ? 0 : DRAG_LIGHT; i < DRAG_LIGHT + light_handles(s); i++) {
            Vector2 handle = i >= DRAG_LIGHT ? light_handle(s, i - DRAG_LIGHT) : vent_handle(s, i);
            float reach = fmaxf(12 / app->camera.zoom, i >= DRAG_LIGHT ? 0 : 5);
            if (hypotf(wrap_delta(mouse.x - handle.x, s->width), mouse.y - handle.y) < reach) app->drag = i;
        }
    }
    if (app->drag == DRAG_NONE) return false;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        app->drag = DRAG_NONE;
        return false;
    }
    Vector2 d = GetMouseDelta();
    if (app->drag >= DRAG_LIGHT && is_flat(s)) {
        Light *light = &s->params.lights[app->drag - DRAG_LIGHT];
        light->x = wrap_position(light->x + d.x / app->camera.zoom, s->width);
        light->y = fminf(fmaxf(light->y + d.y / app->camera.zoom, 0), s->height);
    } else if (app->drag >= DRAG_LIGHT)
        s->params.light_depth = fminf(fmaxf(s->params.light_depth + d.y / app->camera.zoom, 10), 2 * s->height);
    else
        s->params.vent_x[app->drag] = wrap_position(s->params.vent_x[app->drag] + d.x / app->camera.zoom, s->width);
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
    app->page = app->page == page ? PAGE_NONE : page;
    float h = page == PAGE_MECHANICS ? MECHANICS_H : page == PAGE_STATISTICS ? STATISTICS_H : LINEAGES_H;
    app->page_box = app->page == PAGE_NONE ? (Rectangle){0} : (Rectangle){PANEL_W + 12, 12, PAGE_W, h};
    app->next_census = 0;
}

// Opens the map editor with this tool, or closes it
static void toggle_tool(App *app, int tool) {
    if (app->page != PAGE_NONE) toggle_page(app, app->page);
    app->tool = app->tool == tool ? TOOL_LOOK : tool;
    app->editing = NULL;
    app->editor = (Rectangle){0};  // until it is drawn
}

static float *brush_of(App *app) { return app->tool == TOOL_CURRENT || app->tool == TOOL_CALM ? &app->current_brush : &app->stone_brush; }

// Selects the light at this place, or puts a new one there. Returns false if there are too many.
static bool take_light(App *app, Vector2 at) {
    Params *p = &app->sim->params;
    if (!is_flat(app->sim)) return true;
    for (int i = 0; i < p->light_count; i++)
        if (hypotf(wrap_delta(at.x - p->lights[i].x, app->sim->width), at.y - p->lights[i].y) < 12 / app->camera.zoom) {
            app->light = i;
            return true;
        }
    if (p->light_count == MAX_LIGHTS) return false;
    Light like = p->lights[app->light < p->light_count ? app->light : 0];  // as strong as the selected one
    app->light = p->light_count++;
    p->lights[app->light] = like;
    return true;
}

// The tool moved from one place to another while the mouse button was down
static void use_tool(App *app, Vector2 from, Vector2 to) {
    Sim *s = app->sim;
    float radius = *brush_of(app);
    switch (app->tool) {
        case TOOL_STONE: case TOOL_ERASE: sim_paint_stone(s, from.x, from.y, to.x, to.y, radius, app->tool == TOOL_STONE); break;
        case TOOL_CURRENT: sim_draw_current(s, from.x, from.y, to.x, to.y, radius, app->current_speed); break;
        case TOOL_CALM: sim_draw_current(s, from.x, from.y, to.x, to.y, radius, 0); break;
        case TOOL_LIGHT:
            if (is_flat(s)) {
                s->params.lights[app->light].x = to.x;
                s->params.lights[app->light].y = fminf(fmaxf(to.y, 0), s->height);
            } else s->params.light_depth = fminf(fmaxf(to.y, 10), 2 * s->height);
            break;
        default: break;
    }
}

static void handle_input(App *app) {
    if (IsWindowResized()) fit_camera(app);
    if (app->setup_open || app->grounds_open) return;
    if (!app->editing) {
        if (IsKeyPressed(KEY_SPACE)) app->paused = !app->paused;
        if (IsKeyPressed(KEY_T)) toggle_turbo(app);
        if (IsKeyPressed(KEY_R)) open_setup(app);
        if (IsKeyPressed(KEY_G)) app->grounds_open = true;
        if (IsKeyPressed(KEY_M)) toggle_page(app, PAGE_MECHANICS);
        if (IsKeyPressed(KEY_S)) toggle_page(app, PAGE_STATISTICS);
        if (IsKeyPressed(KEY_L)) toggle_page(app, PAGE_LINEAGES);
        if (IsKeyPressed(KEY_F)) fit_camera(app);
        if (IsKeyPressed(KEY_B)) toggle_tool(app, TOOL_STONE);
        if (IsKeyPressed(KEY_E)) toggle_tool(app, TOOL_ERASE);
        if (IsKeyPressed(KEY_C)) toggle_tool(app, TOOL_CURRENT);
        if (IsKeyPressed(KEY_ESCAPE) && app->tool != TOOL_LOOK) toggle_tool(app, app->tool);
    }

    Vector2 mouse = GetMousePosition();
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) app->brushing = false;
    if (app->drag == DRAG_NONE && !app->brushing && mouse_over_ui(app)) return;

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
    app->camera.target.y += fminf(fmaxf(centre.y, 0), app->sim->height) - centre.y;
    Vector2 world = GetScreenToWorld2D(mouse, app->camera);
    world.x -= floorf(world.x / app->sim->width) * app->sim->width;
    if (app->tool != TOOL_LOOK) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app->brushing = app->tool != TOOL_LIGHT || take_light(app, world);
            app->brushed = world;
        }
        if (app->brushing) use_tool(app, app->brushed, world);
        app->brushed = world;
        return;
    }
    if (!drag_handles(app, world) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pick_creature(app, world);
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
    double start = GetTime();
    while (!app->paused && (app->turbo || done < steps) && GetTime() - start < 0.030) {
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
            float l = fminf(sim_light(s, (x + 0.5f) * WATER_TILE, (y + 0.5f) * WATER_TILE) / 1.5f, 1.3f);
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
                p->x = s->params.vent_x[i % VENTS] + (random01() - 0.5f) * 6;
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
    for (int i = 0; i < VENTS && has_vents(s); i++) {
        Vector2 at = vent_handle(s, i);
        at.x += ox;
        Color rock = app->drag == i ? (Color){150, 110, 85, 255} : (Color){88, 70, 62, 255};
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
    for (int i = 0; i < s->food_count; i++) {
        const Food *f = &s->food[i];
        float x = f->x + ox, y = f->y;
        if (f->energy <= 0 || x < lo.x || y < lo.y || x > hi.x || y > hi.y) continue;
        float rich = 0.5f + 0.1f * fminf(energy_value(f->energy), 5.0f);  // rotten food is darker
        quad(q, x, y, FOOD_RADIUS * 0.9f, 0, (Color){(unsigned char)(165 * rich), (unsigned char)(130 * rich), (unsigned char)(105 * rich), 255});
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
            quad(q, x, y, 0.5f * b->co, 0.5f * b->si, (Color){(unsigned char)(d->r * life), (unsigned char)(d->g * life), (unsigned char)(d->b * life), 255});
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
}

static void draw_world(App *app) {
    const Sim *s = app->sim;
    float w = s->width, h = s->height, px = 1 / app->camera.zoom;
    Vector2 lo = GetScreenToWorld2D((Vector2){PANEL_W, 0}, app->camera);
    Vector2 hi = GetScreenToWorld2D((Vector2){(float)GetScreenWidth(), (float)GetScreenHeight()}, app->camera);
    float view_w = hi.x - lo.x;

    update_water_texture(app);
    BeginMode2D(app->camera);
    // Half a tile is left out at the top and bottom, where smoothing would mix surface and floor
    DrawTexturePro(app->water, (Rectangle){lo.x / WATER_TILE, 0.5f, view_w / WATER_TILE, s->water_h - 1.0f},
                   (Rectangle){lo.x, 0, view_w, h}, (Vector2){0, 0}, 0, WHITE);

    // To the sides the world repeats. The margin catches bodies lying across an edge.
    const float margin = MAX_BODY_CELLS;
    int first = (int)floorf((lo.x - margin) / w), last = (int)floorf((hi.x + margin) / w);
    for (int c = first; c <= last; c++) draw_specks(app, c * w);
    for (int c = first; c <= last; c++) draw_objects(app, c * w, lo, hi);
    if (app->tool == TOOL_CURRENT || app->tool == TOOL_CALM)
        for (int c = first; c <= last; c++) draw_currents(app, c * w, lo, hi);

    // Sky, waves and sand, or the walls of a flat world
    bool flat = is_flat(s);
    if (flat) {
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
    for (int c = first; c <= last; c++) {
        draw_scenery(app, c * w);
        for (int i = 0; i < light_handles(s); i++) {
            Vector2 at = light_handle(s, i);
            at.x += c * w;
            float reach = depth * s->params.lights[i].reach;
            if (flat) DrawRing(at, reach - px, reach, 0, 360, 96, Fade(light, 0.3f));
            DrawCircleV(at, 6 * px, light);
            if (flat && app->tool == TOOL_LIGHT && i == app->light) DrawRing(at, 9 * px, 11 * px, 0, 360, 24, RAYWHITE);
        }
    }

    if (app->tool != TOOL_LOOK && !mouse_over_ui(app) && !app->setup_open && !app->grounds_open) {
        static const Color RINGS[TOOL_COUNT] = {[TOOL_STONE] = {245, 245, 245, 255}, [TOOL_ERASE] = {255, 120, 110, 255},
                                                [TOOL_CURRENT] = {120, 210, 255, 255}, [TOOL_CALM] = {255, 120, 110, 255}, [TOOL_LIGHT] = {255, 225, 130, 255}};
        Vector2 at = GetScreenToWorld2D(GetMousePosition(), app->camera);
        DrawCircleLinesV(at, app->tool == TOOL_LIGHT ? 10 * px : *brush_of(app), RINGS[app->tool]);
    }

    // Dim the repeated parts, so it is clear where the world itself is
    Color shade = {10, 13, 18, 150};
    if (lo.x < 0) DrawRectangleRec((Rectangle){lo.x, lo.y, -lo.x, hi.y - lo.y}, shade);
    if (hi.x > w) DrawRectangleRec((Rectangle){w, lo.y, hi.x - w, hi.y - lo.y}, shade);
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
    if (end != app->edit_text) *app->editing = fminf(fmaxf(v, lo), hi);
    app->editing = NULL;
}

// Click, type a number, confirm with Enter or a click elsewhere; Escape cancels
static void number_field(App *app, Rectangle r, float *value, float lo, float hi, const char *fmt) {
    bool hover = !GuiIsLocked() && CheckCollisionPointRec(GetMousePosition(), r);
    bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

    if (app->editing == value) {
        size_t len = strlen(app->edit_text);
        for (int c = GetCharPressed(); c; c = GetCharPressed()) {
            if (c == ',') c = '.';
            if ((c < '0' || c > '9') && c != '.') continue;
            if (app->edit_fresh) len = 0;
            app->edit_fresh = false;
            if (len + 1 < sizeof app->edit_text && len < 6) app->edit_text[len++] = (char)c;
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
        app->edit_fresh = true;
        strcpy(app->edit_text, TextFormat(fmt, *value));
        while (GetCharPressed()) {}  // forget keys typed before the click
    }

    bool active = app->editing == value;
    DrawRectangleRec(r, active ? (Color){16, 22, 30, 255} : (Color){36, 43, 54, 255});
    DrawRectangleLinesEx(r, 1, active ? (Color){151, 232, 255, 255} : hover ? DIM_TEXT : (Color){60, 70, 86, 255});
    const char *text = active ? app->edit_text : TextFormat(fmt, *value);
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
    if (GuiButton((Rectangle){120, y, 60, 26}, "Restart...")) open_setup(app);
    if (GuiButton((Rectangle){184, y, 70, 26}, "+200 random")) sim_spawn_random(s, 200);
    y += 40;

    float speed = app->speed;
    slider_row(app, 16, &y, 21, "Speed", &app->speed, 0.25f, 30.0f, "%.2f");
    if (app->speed != speed) app->turbo = false;  // choosing a speed ends turbo
    slider_row(app, 16, &y, 21, "Light", &s->params.light, 0.0f, 5.0f, "%.2f");
    slider_row(app, 16, &y, 21, is_flat(s) ? "Light reach" : "Light depth", &s->params.light_depth, 10, 2 * s->height, "%.0f");
    slider_row(app, 16, &y, 21, "Flow", &s->params.flow, 0.0f, 8.0f, "%.2f");
    slider_row(app, 16, &y, 21, "Upkeep", &s->params.upkeep, 0.0f, 3.0f, "%.2f");
    slider_row(app, 16, &y, 21, "Mut. chance", &s->params.mutation_chance, 0.0f, 5.0f, "%.2f");
    slider_row(app, 16, &y, 21, "Mut. impact", &s->params.mutation_impact, 0.0f, 5.0f, "%.2f");
    slider_row(app, 16, &y, 21, "Food lasts", &s->params.food_half_life, 10.0f, 1200.0f, "%.0f");
    y += 10;

    text_row(&y, "Time", TextFormat("%d s", (int)s->time));
    text_row(&y, "Creatures", TextFormat("%d", st->creatures));
    text_row(&y, "  live on light", TextFormat("%d", st->leaf_only));
    text_row(&y, "  live on food", TextFormat("%d", st->mouth_only));
    text_row(&y, "  live on both", TextFormat("%d", st->mixed));
    text_row(&y, "With thruster", TextFormat("%d", st->movers));
    text_row(&y, "With connections", TextFormat("%d", st->wired));
    text_row(&y, "Average size", TextFormat("%.1f cells", st->avg_cells));
    text_row(&y, "Newest generation", TextFormat("%d", st->max_generation));
    text_row(&y, "Food pieces", TextFormat("%d", st->food));
    double total = st->energy_living + st->energy_food + st->energy_water;
    text_row(&y, "Energy total", TextFormat("%.0f", total));
    text_row(&y, "  living / food / water", TextFormat("%.0f / %.0f / %.0f %%", 100 * st->energy_living / total,
                                                  100 * st->energy_food / total, 100 * st->energy_water / total));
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

    if (GuiButton((Rectangle){16, y, 238, 22}, app->tool == TOOL_LOOK ? "Edit map" : "Close map editor")) toggle_tool(app, app->tool == TOOL_LOOK ? TOOL_STONE : app->tool);
    float bottom = (float)GetScreenHeight();
    if (GuiButton((Rectangle){16, bottom - 86, 57, 24}, "Mechanics")) toggle_page(app, PAGE_MECHANICS);
    if (GuiButton((Rectangle){76, bottom - 86, 57, 24}, "Statistics")) toggle_page(app, PAGE_STATISTICS);
    if (GuiButton((Rectangle){136, bottom - 86, 57, 24}, "Lineages")) toggle_page(app, PAGE_LINEAGES);
    if (GuiButton((Rectangle){196, bottom - 86, 58, 24}, "Grounds")) app->grounds_open = true;
    DrawText(is_flat(s) ? "Drag a yellow dot to move a light" : "Drag the yellow dot for light, vents to move", 16, (int)bottom - 52, 10, DIM_TEXT);
    DrawText("Space pause, T turbo, F fit the view, B edit map", 16, (int)bottom - 36, 10, DIM_TEXT);
    DrawText("Wheel to zoom, right-drag to pan", 16, (int)bottom - 20, 10, DIM_TEXT);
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
    if (cell->type == CELL_EYESPOT) {
        float size = r.width * 0.36f, shift = r.width * 0.2f;
        DrawRectangleRec((Rectangle){r.x + (r.width - size) / 2 + DX[cell->setting] * shift, r.y + (r.height - size) / 2 + DY[cell->setting] * shift, size, size}, SPOT);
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
        "size, without the sign", "1 if above 0, else 0", "memory: follows slowly", "rhythm: swings", "random: changes at times"};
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
    info_row(x, y, "Weight", TextFormat("%.1f", stats->mass));
    info_row(x, y, "Built for", TextFormat("%.1f energy", energy_value(s->prices[creature].of[part->type])));
    info_row(x, y, "Stores", TextFormat("%.0f energy", stats->storage));
    bool in_world = app->ancestor < 0;
    if (part->type == CELL_LEAF && in_world) {
        float px, py;
        body_cell_position(&s->bodies[creature], part->x, part->y, &px, &py);
        info_row(x, y, "Light here", TextFormat("%.2f", sim_light(s, px, py)));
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
        int faces = eye_faces(part->setting), width = eye_width(part->setting) * EYE_STEP;
        info_row(x, y, "Faces", faces % 2 ? TextFormat("%s and %s, %d deg wide", DIRECTIONS[faces > 4 ? 3 : 1], DIRECTIONS[faces == 3 || faces == 5 ? 2 : 0], width)
                                          : TextFormat("%s, %d deg wide", DIRECTIONS[faces / 2], width));
    } else if (part->type == CELL_EYESPOT) {
        float px, py;
        body_cell_position(&s->bodies[creature], part->x, part->y, &px, &py);
        if (in_world) info_row(x, y, "Light here", TextFormat("%.2f", sim_light(s, px, py)));
        info_row(x, y, "Faces", DIRECTIONS[part->setting]);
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
        info_row(x, y, "Angle", TextFormat("%+.2f", signals->angle[k]));
    } else if (out && part->type == CELL_EYESPOT) {
        const Signals *signals = &s->signals[creature];
        info_row(x, y, "Light, angle", TextFormat("%+.2f, %+.2f", signals->of[app->selected_part], signals->angle[app->selected_part]));
    } else if (out && part->type == CELL_THRUSTER) {
        const Signals *signals = &s->signals[creature];
        info_row(x, y, "Sends push, turn", TextFormat("%+.2f, %+.2f", signals->of[app->selected_part], signals->angle[app->selected_part]));
    } else if (out) info_row(x, y, "Sends", TextFormat("%+.2f", s->signals[creature].of[app->selected_part]));
}

static void draw_inspector(App *app) {
    const Sim *s = app->sim;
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
    info_row(x, &y, "Wears out by", TextFormat("%.1f damage per 100 s", 100 * b->pace * (s->params.wear + b->dna_damage)));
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
    if (close || (!app->editing && !app->setup_open && !app->grounds_open && app->page == PAGE_NONE && IsKeyPressed(KEY_ESCAPE))) {
        app->selected_id = 0;
        app->inspector = app->network = (Rectangle){0};
    } else if (another) {
        visit_body(app, g, (Filter){0});
    }
}

// --- Network --------------------------------------------------------------
// The cells of a creature by what they do with signals: senses on the left, neurons in the middle, what acts on
// the right. Cells with several outputs or inputs have a row for each. Everything is shown, connected or not.
typedef struct { Vector2 in, turn, out[OUTPUT_COUNT]; } Ports;

static int count_outputs(int type) {
    int n = 0;
    for (int o = 0; o < OUTPUT_COUNT; o++) n += has_output(type, o);
    return n;
}

static void draw_wire(Vector2 a, Vector2 b, float bend, float sag, float thick, Color color, float phase) {
    Vector2 c = {a.x + bend, a.y + sag}, d = {b.x - bend, b.y + sag};
    DrawSplineSegmentBezierCubic(a, c, d, b, thick, color);
    if (phase >= 0) DrawCircleV(GetSplinePointBezierCubic(a, c, d, b, phase), thick / 2 + 2, color);
}

static void draw_network(App *app) {
    static const char *const OUTPUTS[3][OUTPUT_COUNT] = {{"how much", "near", "angle"}, {"light", "", "light angle"}, {"push", "", "turn"}};
    static const char *const FUNCTIONS[NEURON_FUNCTION_COUNT] = {"add", "ReLU", "cos", "tan", "divide", "multiply", "size", "switch", "memory", "rhythm", "random"};
    static const char *const COLUMNS[3] = {"Senses", "Neurons", "Actions"};
    int sel = find_shown(app);
    if (!app->network_open || sel < 0) {
        app->network = (Rectangle){0};
        return;
    }
    const Sim *s = app->sim;
    const BodyPlan plan = sim_plan(s, sel), *g = &plan;
    const Wiring *wiring = &s->wirings[sel];
    const Signals *signals = &s->signals[sel];

    int rows[3] = {0};
    for (int k = 0; k < g->count; k++) {
        int type = g->cells[k].type;
        rows[type == CELL_NEURON ? 1 : takes_input(type) ? 2 : 0] += count_outputs(type);
    }
    int most = rows[0] > rows[1] ? rows[0] : rows[1];
    if (rows[2] > most) most = rows[2];
    float space = GetScreenHeight() - 24.0f - 84, pitch = fminf(26, space / most);
    float height = fmaxf(most, 4) * pitch;
    Rectangle box = {app->inspector.x - NETWORK_W - 8, 12, NETWORK_W, height + 84};
    app->network = box;
    DrawRectangleRec(box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(box, 1, (Color){70, 80, 95, 255});
    DrawText("Network", (int)box.x + 14, (int)box.y + 10, 20, RAYWHITE);
    const float lefts[3] = {box.x + 14, box.x + 186, box.x + 312};
    for (int c = 0; c < 3; c++) DrawText(COLUMNS[c], (int)lefts[c], (int)box.y + 40, 10, DIM_TEXT);
    float top = box.y + 60;

    // Places first, then wires, then cells on top
    Ports ports[MAX_BODY_CELLS];
    float next[3];
    for (int c = 0; c < 3; c++) next[c] = top + (height - rows[c] * pitch) / 2;
    uint32_t used = wiring->connected | wiring->turned | wiring->read;
    for (int k = 0; k < g->count; k++) {
        int type = g->cells[k].type, c = type == CELL_NEURON ? 1 : takes_input(type) ? 2 : 0;
        int outputs = count_outputs(type), line = 0;
        float right = lefts[c] + (c == 0 ? 118 : 68);
        for (int o = 0; o < OUTPUT_COUNT; o++)
            if (has_output(type, o)) ports[k].out[o] = (Vector2){right, next[c] + pitch * (line++ + 0.5f)};
        ports[k].in = (Vector2){lefts[c] - 4, next[c] + pitch * 0.5f};
        ports[k].turn = (Vector2){lefts[c] - 4, next[c] + pitch * 1.5f};
        next[c] += outputs * pitch;
    }
    for (int pass = 0; pass < 2; pass++)  // those of the selected part on top
        for (int w = 0; w < wiring->count; w++) {
            Wire wire = wiring->wires[w];
            bool own = wire.from == app->selected_part || wire.to == app->selected_part;
            if (own != (pass == 1)) continue;
            float weight = (float)wire.weight / WEIGHT_ONE;
            Vector2 a = ports[wire.from].out[wire.output], b = wire.input == INPUT_TURN ? ports[wire.to].turn : ports[wire.to].in;
            Color color = signal_color(wire_source(signals, wire) * weight);
            if (!own) color.a = 110;
            bool back = b.x < a.x;  // leads to the same column or an earlier one: goes around below
            draw_wire(a, b, back ? 45 : (b.x - a.x) * 0.45f, back ? 48 : 0, 1 + 2.5f * fabsf(weight), color, (float)fmod(GetTime(), 1.0));
            if (own) {
                const char *text = TextFormat("%+.2f", weight);
                int tx = (int)(b.x - MeasureText(text, 10) - 6), ty = (int)(b.y + (a.y - b.y) * 0.12f) - 12;
                DrawRectangle(tx - 2, ty - 1, MeasureText(text, 10) + 4, 11, (Color){26, 31, 40, 220});
                DrawText(text, tx, ty, 10, color);
            }
        }
    for (int k = 0; k < g->count; k++) {
        const BodyCell *cell = &g->cells[k];
        bool connected = used >> k & 1, selected = k == app->selected_part;
        int outputs = count_outputs(cell->type);
        float left = ports[k].in.x + 4, size = fminf(12, pitch - 2);
        Rectangle area = {left - 3, ports[k].in.y - pitch / 2, ports[k].out[0].x - left + 3, outputs * pitch - 1};
        bool hover = !GuiIsLocked() && CheckCollisionPointRec(GetMousePosition(), area);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) app->selected_part = k;
        DrawRectangleRec(area, selected ? (Color){58, 72, 94, 255} : hover ? (Color){44, 54, 70, 255} : (Color){34, 41, 53, 255});
        float alpha = connected ? 1 : 0.4f;
        draw_cell((BodyLayout){left - cell->x * size, ports[k].in.y - size / 2 - cell->y * size, size}, cell, turn_of(s, sel, k));
        if (!connected) DrawRectangleRec((Rectangle){left, ports[k].in.y - size / 2, size, size}, Fade((Color){34, 41, 53, 255}, 0.6f));
        if (pitch < 11) continue;  // too many for text
        char name[24];
        TextCopy(name, cell->type == CELL_NEURON ? FUNCTIONS[cell->setting] : cell->type == CELL_MOUTH ? "Bite" : CELL_DEFS[cell->type].name);
        for (int o = 0; o < OUTPUT_COUNT; o++) {
            if (!has_output(cell->type, o)) continue;
            float y = ports[k].out[o].y - 5;
            if (outputs > 1) TextCopy(name, OUTPUTS[cell->type == CELL_EYESPOT ? 1 : cell->type == CELL_THRUSTER ? 2 : 0][o]);
            DrawText(name, (int)(left + size + 4), (int)y, 10, Fade(DIM_TEXT, alpha));
            if (wiring->count == 0) continue;  // then nothing is worked out
            Wire source = {.from = (uint8_t)k, .output = (uint8_t)o};
            const char *value = cell->type == CELL_EYE && !connected ? "-" : TextFormat("%.2f", wire_source(signals, source));  // such eyes do not look
            DrawText(value, (int)(ports[k].out[o].x - MeasureText(value, 10) - 4), (int)y, 10, Fade(RAYWHITE, alpha));
        }
    }
    DrawText(wiring->count ? "Yellow is positive, red negative. Click a cell to see its weights."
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

    Rectangle box = {(float)((PANEL_W + GetScreenWidth() - 290) / 2), (float)((GetScreenHeight() - 354) / 2), 290, 354};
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
    const char *fmt, *help;
} Setting;

static const struct { const char *name, *help; } TRAITS[TRAIT_COUNT] = {
    {"Divide at", "When to divide: 0 as soon as it can pay for a child, 1 only when its reserve is full."},
    {"Push", "How hard thrusters push that nothing is connected to."},
    {"Pace", "How fast the body gains energy, wears out and ages. 0.5 is normal, 0 slowest, 1 fastest."},
    {"Regrow", "How much of its reserve it spends on growing back a lost cell."},
    {"Sight", "How large an area each eye covers."},
    {"Grip", "How firmly grab cells hold that nothing is connected to."},
    {"Bite", "How hard mouths bite that nothing is connected to."},
    {"Child side", "To which side a child leaves: a full turn clockwise, 0 = right."},
    {"Mutates", "How often its children are changed. The slider Mut. chance multiplies it."},
    {"Impact", "How much they are changed, 1 = ten changes on average. The slider Mut. impact multiplies it."}};

static const Setting CELL_SETTINGS[] = {
    {"Upkeep", offsetof(CellStats, upkeep), 0, 1, "%.3f", "Energy per second that a cell of this type costs its creature."},
    {"To build", offsetof(CellStats, build_cost), 0, 20, "%.1f", "Energy needed to build it, released as food when it dies. Applies to new creatures; living ones keep what theirs cost."},
    {"Stores", offsetof(CellStats, storage), 0, 100, "%.1f", "How much it adds to the energy its creature can hold in reserve."},
    {"Weight", offsetof(CellStats, mass), 0.2f, 20, "%.2f", "Heavier bodies are slower to speed up and harder to push away. Above 1 they sink, below 1 they rise."},
    {"Toughness", offsetof(CellStats, toughness), 0.1f, 20, "%.1f", "How much damage it takes before it breaks."},
};

typedef struct { const char *title; Setting settings[8]; } SettingGroup;  // ends at the first one without a name
static const SettingGroup GROUPS[] = {
    {"Energy costs and neurons", {
        {"Pushing", offsetof(Params, push_upkeep), 0, 1, "%.3f", "Energy per second of a thruster at full power, on top of its upkeep."},
        {"Connection", offsetof(Params, wire_upkeep), 0, 0.2f, "%.3f", "Energy per second for each connection between cells."},
        {"New cell", offsetof(Params, divide_cost), 0, 10, "%.1f", "Energy used up per new cell, when dividing or growing back, on top of building it."},
        {"Healing", offsetof(Params, heal_cost), 0, 2, "%.2f", "Energy for healing a cell completely, as a share of what building one costs."},
        {"Seeing", offsetof(Params, sight_cost), 0, 0.5f, "%.3f", "Energy per second of an eye that covers the largest area, on top of its upkeep. Smaller areas cost less."},
        {"Biting", offsetof(Params, bite_upkeep), 0, 5, "%.2f", "Energy per second of a mouth that bites a creature at full strength."},
        {"Holding", offsetof(Params, grip_upkeep), 0, 0.5f, "%.3f", "Energy per second of a grab cell that holds at full strength, on top of its upkeep."},
        {"Neuron time", offsetof(Params, neuron_time), 0.1f, 20, "%.1f", "Seconds in which a Memory neuron follows its input, a Rhythm neuron swings once, and a Random neuron picks a new value."}}},
    {"New life and wear", {
        {"New life", offsetof(Params, new_life), 0, 1, "%.3f", "Small random creatures that arise per minute for every 1000 energy in cold water. The water pays for them."},
        {"Its size", offsetof(Params, new_life_cells), 1, 8, "%.0f", "New life has from one to this many random cells, and up to as many random connections. At 1, only single cells arise."},
        {"Heat reaches", offsetof(Params, heat_reach), 0, 600, "%.0f", "How far from the vents, or from the light of a flat world, the water is warm. New life arises more often there, see Heat helps."},
        {"Heat helps", offsetof(Params, heat_boost), 0, 500, "%.0f", "How many times more new life arises in the hottest water, on top of those that arise everywhere."},
        {"Wear", offsetof(Params, wear), 0, 0.05f, "%.4f", "Damage every cell takes per second. A normal cell breaks at 1, see Toughness."},
        {"Ageing", offsetof(Params, ageing), 0, 0.002f, "%.5f", "How much the wear grows per second of age, because the DNA gets damaged."},
        {"Healing", offsetof(Params, heal_rate), 0, 0.2f, "%.3f", "Damage healed per second and cell. Bodies grow old when their wear becomes faster than this."},
        {"Pace", offsetof(Params, pace_range), 1, 10, "%.1f", "How much faster than normal the fastest bodies gain energy and wear out, and how much slower the slowest. At 1, all are the same."}}},
    {"Eating, hurting and seeing", {
        {"Leaf uptake", offsetof(Params, leaf_rate), 0, 0.1f, "%.3f", "Share of the energy in the water around it that a leaf takes per second at light 1."},
        {"Water mixes", offsetof(Params, water_spread), 0, 0.5f, "%.2f", "How quickly energy spreads from rich water to poor water."},
        {"Digesting", offsetof(Params, digest_cost), 0, 0.9f, "%.2f", "Share of the food that digesting uses up: 0.1 = 10 %."},
        {"Digest speed", offsetof(Params, digest_rate), 0, 10, "%.1f", "Energy a mouth digests per second."},
        {"Mouth size", offsetof(Params, mouth_size), 1, 50, "%.0f", "Energy that fits in a mouth at once."},
        {"Bite", offsetof(Params, bite), 0, 5, "%.2f", "Damage per second to a cell that is bitten. A normal cell breaks at 1, see Toughness."},
        {"Spike damage", offsetof(Params, spike_damage), 0, 2, "%.2f", "Damage per second and unit of force. A thruster pushes with the force set below."},
        {"Sight", offsetof(Params, sight), 0, 40, "%.1f", "How far an eye sees that covers the largest area in all directions. A narrower view reaches farther."}}},
    {"Forces", {
        {"Thrust", offsetof(Params, thrust), 0, 40, "%.1f", "Force of a thruster at full power."},
        {"Water drag", offsetof(Params, drag), 0.1f, 10, "%.1f", "How quickly things take on the speed of the water."},
        {"Spin drag", offsetof(Params, spin_drag), 0, 10, "%.1f", "How quickly the water stops a spin."},
        {"Food sinks", offsetof(Params, food_sink), 0, 5, "%.1f", "Speed at which food falls through still water."},
        {"Bodies sink", offsetof(Params, sink), 0, 5, "%.1f", "Sinking speed of a body whose cells weigh 2 on average. At weight 1 it floats, below that it rises."},
        {"Dividing", offsetof(Params, parting), 0, 40, "%.1f", "Force per touching cell that moves a newborn off its parent. At 0 they stay together until something else parts them."},
        {"Grip", offsetof(Params, grip), 0, 40, "%.1f", "Force that holds what a grab cell touches. A stronger pull breaks it loose; compare with Thrust."}}},
};
#define COUNT(array) (int)(sizeof(array) / sizeof(array)[0])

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
    bool close = GuiButton((Rectangle){box->x + box->width - 38, *y - 2, 24, 22}, "x") || (!typing && !app->setup_open && !app->grounds_open && IsKeyPressed(KEY_ESCAPE));
    *y += 34;
    if (close) toggle_page(app, app->page);
    return !close;
}

static void draw_mechanics(App *app) {
    float x, y;
    if (!begin_page(app, "Mechanics", &x, &y)) return;
    Params *p = &app->sim->params;
    const Rectangle *box = &app->page_box;
    Vector2 mouse = GetMousePosition();
    const char *help = "Changes apply at once. Point at a setting to see what it does.";

    bool normal = GuiButton((Rectangle){box->x + box->width - 170, box->y + 12, 120, 22}, "Back to normal");

    for (int c = 0; c < COUNT(CELL_SETTINGS); c++) DrawText(CELL_SETTINGS[c].name, (int)x + 80 + 138 * c, (int)y, 10, RAYWHITE);
    y += 18;
    for (int t = 0; t < CELL_TYPE_COUNT; t++, y += 22) {
        DrawRectangle((int)x, (int)y + 4, 10, 10, cell_color(t));
        DrawText(CELL_DEFS[t].name, (int)x + 16, (int)y + 4, 10, DIM_TEXT);
        for (int c = 0; c < COUNT(CELL_SETTINGS); c++) {
            const Setting *g = &CELL_SETTINGS[c];
            float left = x + 80 + 138 * c;
            slider(app, (Rectangle){left, y, 74, 18}, (Rectangle){left + 78, y, 46, 18}, setting_value(&p->cells[t], g), g->lo, g->hi, g->fmt);
            if (CheckCollisionPointRec(mouse, (Rectangle){left, y, 126, 20})) help = g->help;
        }
    }
    y += 2;

    float top = y;
    for (int i = 0; i < COUNT(GROUPS); i++) {
        float left = x + 256 * (i % 2);
        y = top + 200 * (i / 2);
        DrawText(GROUPS[i].title, (int)left, (int)y, 10, RAYWHITE);
        if (GROUPS[i].settings[0].offset == offsetof(Params, new_life)) {
            bool on = p->newcomers;
            GuiCheckBox((Rectangle){left + 154, y - 2, 14, 14}, "", &on);
            if (on) DrawRectangleRec((Rectangle){left + 157, y + 1, 8, 8}, (Color){151, 232, 255, 255});
            DrawText("Newcomers", (int)left + 174, (int)y, 10, on ? RAYWHITE : DIM_TEXT);
            if (CheckCollisionPointRec(mouse, (Rectangle){left + 154, y - 2, 96, 16})) help = "Ticked: new life arises by itself, as often as set below. Not ticked: creatures only come from division and the random button.";
            p->newcomers = on;
        }
        y += 18;
        for (int k = 0; k < COUNT(GROUPS[i].settings) && GROUPS[i].settings[k].name; k++) {
            const Setting *g = &GROUPS[i].settings[k];
            if (CheckCollisionPointRec(mouse, (Rectangle){left, y, 250, 22})) help = g->help;
            slider_row(app, left, &y, 22, g->name, setting_value(p, g), g->lo, g->hi, g->fmt);
        }
    }
    // Traits are inherited, but can be fixed for everyone born from now on
    float right = x + 512;
    y = top;
    DrawText("Inherited traits: tick to lock a value", (int)right, (int)y, 10, RAYWHITE);
    y += 18;
    for (int t = 0; t < TRAIT_COUNT; t++, y += 22) {
        bool locked = p->locked >> t & 1, was = locked;
        GuiCheckBox((Rectangle){right, y + 2, 14, 14}, "", &locked);
        if (locked != was) p->locked ^= 1u << t;
        if (locked) DrawRectangleRec((Rectangle){right + 3, y + 5, 8, 8}, (Color){151, 232, 255, 255});
        DrawText(TRAITS[t].name, (int)right + 20, (int)y + 4, 10, locked ? RAYWHITE : DIM_TEXT);
        slider(app, (Rectangle){right + 84, y, 106, 18}, (Rectangle){right + 198, y, 50, 18}, &p->locked_traits[t], 0, 1, "%.2f");
        if (CheckCollisionPointRec(mouse, (Rectangle){right, y, 248, 22})) help = TRAITS[t].help;
    }
    y += 4;
    y += wrapped_text("Locked: everyone born from now on has this value. Unlocked: the value here has no effect, children inherit and mutate.", right, y, 244, DIM_TEXT) + 10;
    wrapped_text(help, right, y, 244, (Color){151, 232, 255, 255});

    if (normal) {  // only what this window shows
        Params usual = sim_normal_params(p->world);
        memcpy(p->cells, usual.cells, sizeof p->cells);
        memcpy(p->locked_traits, usual.locked_traits, sizeof p->locked_traits);
        p->locked = usual.locked;
        p->newcomers = usual.newcomers;
        for (int i = 0; i < COUNT(GROUPS); i++)
            for (int k = 0; k < COUNT(GROUPS[i].settings) && GROUPS[i].settings[k].name; k++)
                *setting_value(p, &GROUPS[i].settings[k]) = *setting_value(&usual, &GROUPS[i].settings[k]);
        app->editing = NULL;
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
    static const char *const FUNCTIONS[NEURON_FUNCTION_COUNT] = {"Add", "ReLU", "Cos", "Tan", "Divide", "Multiply", "Size", "Switch", "Memory", "Rhythm", "Random"};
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
    y += 218;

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
    const float gap = 20, w = (760 - gap * (TRAIT_COUNT - 1)) / TRAIT_COUNT;
    for (int t = 0; t < TRAIT_COUNT; t++) {
        bar = draw_bars((Rectangle){x + t * (w + gap), y, w, h}, TextFormat("%s, %%", TRAITS[t].name), c->by_trait[t], CENSUS_BINS, TENTHS, 0, false, " %",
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
    slider(app, (Rectangle){x + 460, y, 120, 20}, (Rectangle){x + 586, y, 50, 20}, &app->sim->params.branch_at, 0, 1, "%.2f");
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
static void draw_editor(App *app) {
    static const char *const HELP[TOOL_COUNT] = {
        [TOOL_STONE] = "Draw stone. It dissolves the creatures and food it covers; their energy goes into the water.",
        [TOOL_ERASE] = "Take stone away.",
        [TOOL_CURRENT] = "Drag to make the water flow that way. It returns on both sides and goes around stone.",
        [TOOL_CALM] = "Calm currents that were drawn. The others depend on the slider Flow.",
        [TOOL_LIGHT] = "Click to add a light, drag to move one. The numbers here multiply the sliders on the left."};
    Sim *s = app->sim;
    Rectangle box = {PANEL_W + 12, app->ground >= 0 ? app->banner.y + app->banner.height + 8 : 12, 516, 126};
    app->editor = box;
    DrawRectangleRec(box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(box, 1, (Color){70, 80, 95, 255});
    float x = box.x + 14, y = box.y + 12, right = x + 250;
    int tool = app->tool - 1;
    GuiToggleGroup((Rectangle){x, y, 84, 22}, "Stone;Erase;Current;Calm;Light", &tool);
    if (tool + 1 != app->tool) app->editing = NULL;
    app->tool = tool + 1;
    bool close = GuiButton((Rectangle){box.x + box.width - 38, y, 24, 22}, "x");
    y += 32;
    float y2 = y;
    if (app->light >= s->params.light_count) app->light = 0;
    bool lights = app->tool == TOOL_LIGHT && is_flat(s);
    if (lights) {
        slider_row(app, x, &y, 24, "Strength", &s->params.lights[app->light].strength, 0, 3, "%.2f");
        slider_row(app, right, &y2, 24, "Reach", &s->params.lights[app->light].reach, 0.05f, 2, "%.2f");
    } else if (app->tool == TOOL_LIGHT) {
        slider_row(app, x, &y, 24, "Light", &s->params.light, 0, 5, "%.2f");
        slider_row(app, right, &y2, 24, "Light depth", &s->params.light_depth, 10, 2 * s->height, "%.0f");
    } else {
        slider_row(app, x, &y, 24, "Brush size", brush_of(app), 2, 80, "%.0f");
        if (app->tool == TOOL_CURRENT) slider_row(app, right, &y2, 24, "Speed", &app->current_speed, 0.5f, 8, "%.1f");
    }
    DrawText(app->tool == TOOL_LIGHT && !is_flat(s) ? "Click or drag to set how deep the light reaches. It always comes from above." : HELP[app->tool], (int)x, (int)y + 2, 10, DIM_TEXT);
    y += 24;
    static const uint8_t NO_STONE[MAX_WATER_TILES];
    if (lights) {
        DrawText(TextFormat("Light %d of %d", app->light + 1, s->params.light_count), (int)x + 254, (int)y + 6, 10, RAYWHITE);
        if (GuiButton((Rectangle){x, y, 118, 22}, "Random lights")) terrain_new_lights(s, (uint32_t)time_seed());
        if (GuiButton((Rectangle){x + 123, y, 118, 22}, "Remove this light") && s->params.light_count > 1) {
            memmove(&s->params.lights[app->light], &s->params.lights[app->light + 1], (--s->params.light_count - app->light) * sizeof(Light));
            app->light = 0;
            app->editing = NULL;
        }
        if (close) toggle_tool(app, app->tool);
        return;
    }
    if (GuiButton((Rectangle){x, y, 118, 22}, "Random rocks")) terrain_new_rocks(s, (uint32_t)time_seed());
    if (GuiButton((Rectangle){x + 123, y, 118, 22}, "Random currents")) terrain_new_currents(s, (uint32_t)time_seed());
    if (GuiButton((Rectangle){x + 246, y, 118, 22}, "Remove all stone")) sim_set_stone(s, NO_STONE);
    if (GuiButton((Rectangle){x + 369, y, 118, 22}, "Still water")) {
        s->params.currents = 0;
        s->params.flow = 0;
        sim_clear_drawn(s);
    }
    if (close) toggle_tool(app, app->tool);
}

static void draw_ui(App *app) {
    bool setup = app->setup_open, list = app->grounds_open;  // an open window keeps clicks away from the rest
    if (setup || list) GuiLock();
    draw_panel(app);
    draw_inspector(app);
    draw_network(app);
    draw_timeline(app);
    if (app->ground >= 0) draw_ground_banner(app);
    if (app->tool != TOOL_LOOK) draw_editor(app);
    if (app->page == PAGE_MECHANICS) draw_mechanics(app);
    else if (app->page == PAGE_STATISTICS) draw_statistics(app);
    else if (app->page == PAGE_LINEAGES) draw_lineages(app);
    GuiUnlock();
    if (setup) draw_setup(app);
    else if (list) draw_grounds_list(app);
}

int main(int argc, char **argv) {
    // Development aid: --shot <seconds> [zoom] simulates, saves screenshot.png and exits.
    // A third argument "setup" opens the New world window first.
    bool shot = argc > 2 && strcmp(argv[1], "--shot") == 0;

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(1440, 820, "Life Sim");
    SetExitKey(KEY_NULL);  // Escape cancels typing, it must not close the program
    GuiSetStyle(DEFAULT, TEXT_SIZE, 10);
    GuiSetStyle(DEFAULT, TEXT_COLOR_NORMAL, 0xd0d6e0ff);
    GuiSetStyle(DEFAULT, BASE_COLOR_NORMAL, 0x2f3846ff);
    GuiSetStyle(DEFAULT, BORDER_COLOR_NORMAL, 0x4a5568ff);

    App app = {.speed = 1.0f, .drag = DRAG_NONE, .setup = {1500, 640, 400}, .ground = -1, .ancestor = -1, .stone_brush = 8, .current_brush = 24, .current_speed = 4};
    app.sim = app.world = sim_create(1, 0);
    if (!app.sim) {
        CloseWindow();
        return 1;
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
    }

    for (int frame = 0; !WindowShouldClose(); frame++) {
        if (!shot) {
            handle_input(&app);
            if (!app.paused && !app.setup_open && !app.grounds_open) advance(&app);
        }
        update_specks(&app);
        BeginDrawing();
        ClearBackground((Color){10, 13, 18, 255});
        draw_world(&app);
        draw_ui(&app);
        EndDrawing();
        if (shot && frame == 3) {
            TakeScreenshot("screenshot.png");
            break;
        }
    }
    UnloadTexture(app.water);
    quads_unload(&app.quads);
    sim_destroy(app.world);
    sim_destroy(app.grounds_sim);
    CloseWindow();
    return 0;
}
