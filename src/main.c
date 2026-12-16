// Window, camera and UI. All simulation logic lives in sim.c.
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "raylib.h"
#include "rlgl.h"
#define RAYGUI_IMPLEMENTATION
#include "raygui.h"

#include "sim.h"

#define PANEL_W 270
#define HISTORY 240
#define SPECKS 700   // drifting particles that make the flow visible; decoration only
#define BUBBLES 120
#define START_CREATURES_MAX 50000

enum { DRAG_LIGHT = -2, DRAG_NONE = -1 };

static const Color DIM_TEXT = {150, 160, 175, 255};

// Choices for a new world; floats because the sliders need them
typedef struct { float creatures, width, height; } WorldSetup;

typedef struct { float x, y, age, life; } Speck;

typedef struct {
    Sim *sim;
    Camera2D camera;
    bool paused;
    bool turbo;         // as fast as possible, ignores speed
    float speed;        // 1 = real time
    float real_speed;   // what it reaches, smoothed
    float pending_steps;

    WorldSetup setup;  // of the running world
    WorldSetup draft;  // being edited in the New world window
    bool setup_open;   // the simulation waits and the panel is locked meanwhile

    // Number field being typed into, NULL if none
    float *editing;
    char edit_text[12];
    bool edit_fresh;  // the first key replaces the old number

    uint32_t selected_id;
    int selected_part;    // index into the body plan of the selected creature
    Rectangle inspector;  // area it covers, empty when closed
    SimStats stats;  // refreshed a few times per second, not every frame
    double next_stats;
    int history[HISTORY];
    int history_count;
    double next_sample;
    float step_ms;  // smoothed
    int drag;  // DRAG_NONE, DRAG_LIGHT or the number of a vent
    Speck specks[SPECKS], bubbles[BUBBLES];
    double specks_time;
    Texture2D water;  // one pixel per water tile
    float fit_zoom;
} App;

static Color cell_color(int type) {
    const CellDef *d = &CELL_DEFS[type];
    return (Color){d->r, d->g, d->b, 255};
}

static void fit_camera(App *app) {
    float w = (float)GetScreenWidth() - PANEL_W, h = (float)GetScreenHeight();
    app->fit_zoom = fminf(w / (app->sim->width + 8), h / (app->sim->height + 8));
    app->camera.zoom = app->fit_zoom;
    app->camera.offset = (Vector2){PANEL_W + w / 2, h / 2};
    app->camera.target = (Vector2){app->sim->width / 2, app->sim->height / 2};
}

static void restart(App *app, uint64_t seed) {
    Sim *s = app->sim;
    float old_w = s->width, old_h = s->height;
    sim_reset(s, seed, (int)(app->setup.width + 0.5f), (int)(app->setup.height + 0.5f),
              (int)(app->setup.creatures + 0.5f));
    app->setup.width = s->width;  // the size really used
    app->setup.height = s->height;
    if (app->water.id == 0 || s->width != old_w || s->height != old_h) {
        if (app->water.id) UnloadTexture(app->water);
        Image blank = GenImageColor(s->water_w, s->water_h, BLACK);
        app->water = LoadTextureFromImage(blank);
        UnloadImage(blank);
        SetTextureFilter(app->water, TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(app->water, TEXTURE_WRAP_REPEAT);
        fit_camera(app);
    }
    app->selected_id = 0;
    app->history_count = 0;
    app->next_sample = 0;
    app->next_stats = 0;
}

static int find_selected(App *app) {
    if (app->selected_id)
        for (int i = 0; i < app->sim->creature_count; i++)
            if (app->sim->bodies[i].id == app->selected_id) {
                int cells = app->sim->bodies[i].cell_count;  // it may have lost some
                if (app->selected_part >= cells) app->selected_part = cells - 1;
                return i;
            }
    return -1;
}

static void pick_creature(App *app, Vector2 p) {
    const Sim *s = app->sim;
    p.x -= floorf(p.x / s->width) * s->width;
    float best = 4.0f;  // squared pick distance
    app->selected_id = 0;
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        float px = wrap_delta(p.x - b->x, s->width), py = p.y - b->y;
        if (fabsf(px) > b->radius + 2 || fabsf(py) > b->radius + 2) continue;
        for (int k = 0; k < b->cell_count; k++) {
            float x, y;
            body_cell_position(b, &s->plans[i].cells[k], &x, &y);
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

static void open_setup(App *app) {
    app->draft = app->setup;
    app->setup_open = true;
}

// Handles in the world: one for the depth of the light, one below each vent
static Vector2 light_handle(const Sim *s) { return (Vector2){s->width / 2, s->params.light_depth}; }
static Vector2 vent_handle(const Sim *s, int vent) { return (Vector2){s->params.vent_x[vent], s->height + 5}; }

// Returns whether a handle uses the mouse, so that the click does not select a creature
static bool drag_handles(App *app, Vector2 mouse) {
    Sim *s = app->sim;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        for (int i = DRAG_LIGHT; i < VENTS; i++) {
            if (i == DRAG_NONE) continue;
            Vector2 handle = i == DRAG_LIGHT ? light_handle(s) : vent_handle(s, i);
            float reach = fmaxf(12 / app->camera.zoom, i == DRAG_LIGHT ? 0 : 5);
            if (hypotf(wrap_delta(mouse.x - handle.x, s->width), mouse.y - handle.y) < reach) app->drag = i;
        }
    }
    if (app->drag == DRAG_NONE) return false;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        app->drag = DRAG_NONE;
        return false;
    }
    Vector2 d = GetMouseDelta();
    if (app->drag == DRAG_LIGHT)
        s->params.light_depth = fminf(fmaxf(s->params.light_depth + d.y / app->camera.zoom, 10), 2 * s->height);
    else
        s->params.vent_x[app->drag] = wrap_position(s->params.vent_x[app->drag] + d.x / app->camera.zoom, s->width);
    return true;
}

static bool mouse_over_ui(const App *app) {
    Vector2 mouse = GetMousePosition();
    return mouse.x < PANEL_W || CheckCollisionPointRec(mouse, app->inspector);
}

static void toggle_turbo(App *app) {
    app->turbo = !app->turbo;
    if (app->turbo) app->paused = false;
}

static void handle_input(App *app) {
    if (IsWindowResized()) fit_camera(app);
    if (app->setup_open) return;
    if (!app->editing) {
        if (IsKeyPressed(KEY_SPACE)) app->paused = !app->paused;
        if (IsKeyPressed(KEY_T)) toggle_turbo(app);
        if (IsKeyPressed(KEY_R)) open_setup(app);
        if (IsKeyPressed(KEY_F)) fit_camera(app);
    }

    Vector2 mouse = GetMousePosition();
    if (app->drag == DRAG_NONE && mouse_over_ui(app)) return;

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
    if (!drag_handles(app, world) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pick_creature(app, world);
}

static void step_once(App *app) {
    sim_step(app->sim);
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
    while ((app->turbo || done < steps) && GetTime() - start < 0.030) {
        step_once(app);
        done++;
    }
    if (done) app->step_ms += 0.05f * ((float)((GetTime() - start) * 1000.0 / done) - app->step_ms);
    if (GetFrameTime() > 0) app->real_speed += 0.05f * (done * SIM_DT / GetFrameTime() - app->real_speed);
}

// --- Drawing --------------------------------------------------------------
// Square with half-axes (ux, uy) and (-uy, ux). Must be inside rlBegin(RL_QUADS).
static void quad(float x, float y, float ux, float uy) {
    rlVertex2f(x - ux + uy, y - uy - ux);
    rlVertex2f(x - ux - uy, y - uy + ux);
    rlVertex2f(x + ux - uy, y + uy + ux);
    rlVertex2f(x + ux + uy, y + uy - ux);
}

static void update_water_texture(const App *app) {
    static Color pixels[MAX_WATER_TILES];
    const Sim *s = app->sim;
    for (int y = 0, i = 0; y < s->water_h; y++) {
        float depth = (y + 0.5f) / s->water_h;
        float l = fminf(sim_light(s, (y + 0.5f) * WATER_TILE) / 1.5f, 1.3f);
        for (int x = 0; x < s->water_w; x++, i++) {
            float rich = fminf(energy_value(s->water[i]) / 64.0f, 1.0f);  // dissolved energy looks greenish
            pixels[i] = (Color){(unsigned char)(5 + 14 * l + 10 * rich), (unsigned char)(16 - 8 * depth + 62 * l + 34 * rich),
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

static void draw_scenery(const App *app, float ox) {
    const Sim *s = app->sim;
    float px = 1 / app->camera.zoom, h = s->height;
    for (int i = 0; i < BUBBLES; i++) {
        const Speck *p = &app->bubbles[i];
        if (p->age < 0 || p->life == 0) continue;
        float r = fmaxf(0.35f + 0.08f * (i % 5), 1.2f * px);
        DrawCircleLinesV((Vector2){p->x + ox, p->y}, r, (Color){190, 230, 240, 150});
    }
    for (int i = 0; i < VENTS; i++) {
        Vector2 at = vent_handle(s, i);
        at.x += ox;
        Color rock = app->drag == i ? (Color){150, 110, 85, 255} : (Color){88, 70, 62, 255};
        DrawTriangle((Vector2){at.x - 3, h - 2}, (Vector2){at.x - 9, h + 1}, (Vector2){at.x + 9, h + 1}, rock);
        DrawTriangle((Vector2){at.x - 3, h - 2}, (Vector2){at.x + 9, h + 1}, (Vector2){at.x + 3, h - 2}, rock);
        DrawRectangleRec((Rectangle){at.x - 2.2f, h - 2, 4.4f, 1.2f}, (Color){225, 120, 60, 255});
        DrawCircleV(at, fmaxf(1.6f, 5 * px), (Color){235, 175, 110, 255});
    }
}

// Draws one copy of the world moved sideways by ox; lo and hi are the visible area
static void draw_objects(App *app, float ox, Vector2 lo, Vector2 hi) {
    const Sim *s = app->sim;
    bool details = app->camera.zoom > 5.0f;

    rlSetTexture(rlGetTextureIdDefault());  // plain colours, not the water texture
    rlBegin(RL_QUADS);
    for (int i = 0; i < s->food_count; i++) {
        const Food *f = &s->food[i];
        float x = f->x + ox, y = f->y;
        if (f->energy <= 0 || x < lo.x || y < lo.y || x > hi.x || y > hi.y) continue;
        float rich = 0.5f + 0.1f * fminf(energy_value(f->energy), 5.0f);  // rotten food is darker
        rlColor4ub((unsigned char)(165 * rich), (unsigned char)(130 * rich), (unsigned char)(105 * rich), 255);
        quad(x, y, FOOD_RADIUS * 0.9f, 0);
    }
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        float r = b->radius, bx = b->x + ox, by = b->y;
        if (bx + r < lo.x || by + r < lo.y || bx - r > hi.x || by - r > hi.y) continue;
        // Creatures darken as they run out of energy
        float life = 0.45f + 0.55f * fminf(1.0f, (float)b->energy / (0.3f * (float)b->max_energy + 1));
        for (int k = 0; k < b->cell_count; k++) {
            const BodyCell *g = &s->plans[i].cells[k];
            const CellDef *d = &CELL_DEFS[g->type];
            float x, y;
            body_cell_position(b, g, &x, &y);
            x += ox;
            rlColor4ub((unsigned char)(d->r * life), (unsigned char)(d->g * life), (unsigned char)(d->b * life), 255);
            quad(x, y, 0.5f * b->co, 0.5f * b->si);
            if (details && g->type == CELL_THRUSTER) {  // dark nozzle opposite to the push
                static const float DX[4] = {1, 0, -1, 0}, DY[4] = {0, 1, 0, -1};
                float px = DX[g->setting] * b->co - DY[g->setting] * b->si, py = DX[g->setting] * b->si + DY[g->setting] * b->co;
                rlColor4ub(15, 40, 70, 255);
                quad(x - px * 0.3f, y - py * 0.3f, 0.2f * b->co, 0.2f * b->si);
            }
        }
    }
    rlEnd();

    int sel = find_selected(app);
    if (sel >= 0) {
        const Body *b = &s->bodies[sel];
        float w = fmaxf(0.25f, 2.0f / app->camera.zoom);
        DrawRing((Vector2){b->x + ox, b->y}, b->radius + 0.5f, b->radius + 0.5f + w, 0, 360, 48, RAYWHITE);
        float x, y;
        body_cell_position(b, &s->plans[sel].cells[app->selected_part], &x, &y);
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

    // Sky, waves and sand
    if (lo.y < 0) DrawRectangleGradientV((int)floorf(lo.x), (int)floorf(lo.y), (int)view_w + 2, (int)ceilf(-lo.y), (Color){44, 78, 104, 255}, (Color){128, 176, 196, 255});
    int waves = (int)roundf(w / 40);  // whole waves, so they continue across the edge
    Vector2 before = {0};
    for (int i = 0; i <= 200; i++) {
        float x = lo.x + view_w * i / 200, t = (float)s->time;
        Vector2 at = {x, 0.6f * sinf(x / w * waves * 2 * PI + t) + 0.4f * sinf(x / w * waves * 3 * 2 * PI - 1.7f * t)};
        if (i) DrawLineEx(before, at, fmaxf(1.2f, 2 * px), (Color){205, 235, 240, 255});
        before = at;
    }
    if (hi.y > h) DrawRectangleGradientV((int)floorf(lo.x), (int)h, (int)view_w + 2, (int)ceilf(hi.y - h) + 1, (Color){104, 88, 66, 255}, (Color){48, 40, 32, 255});

    Color light = {255, 225, 140, 255};
    float depth = s->params.light_depth;
    if (depth < h) DrawLineEx((Vector2){lo.x, depth}, (Vector2){hi.x, depth}, px, Fade(light, 0.3f));
    for (int c = first; c <= last; c++) {
        draw_scenery(app, c * w);
        DrawCircleV((Vector2){light_handle(s).x + c * w, depth}, 6 * px, light);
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

static void slider_row(App *app, float x, float *y, const char *label, float *value, float lo, float hi, const char *fmt) {
    DrawText(label, (int)x, (int)*y + 4, 10, DIM_TEXT);
    // The number field goes first: a click on a slider must confirm the edit before it moves the value
    number_field(app, (Rectangle){x + 188, *y, 50, 18}, value, lo, hi, fmt);
    GuiSlider((Rectangle){x + 76, *y, 104, 18}, NULL, NULL, value, lo, hi);
    *y += 24;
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
    slider_row(app, 16, &y, "Speed", &app->speed, 0.25f, 30.0f, "%.2f");
    if (app->speed != speed) app->turbo = false;  // choosing a speed ends turbo
    slider_row(app, 16, &y, "Light", &s->params.light, 0.0f, 5.0f, "%.2f");
    slider_row(app, 16, &y, "Light depth", &s->params.light_depth, 10, 2 * s->height, "%.0f");
    slider_row(app, 16, &y, "Flow", &s->params.flow, 0.0f, 8.0f, "%.2f");
    slider_row(app, 16, &y, "Upkeep", &s->params.upkeep, 0.2f, 3.0f, "%.2f");
    slider_row(app, 16, &y, "Mutation", &s->params.mutation_rate, 0.0f, 4.0f, "%.2f");
    slider_row(app, 16, &y, "Food lasts", &s->params.food_half_life, 10.0f, 1200.0f, "%.0f");
    y += 10;

    text_row(&y, "Time", TextFormat("%d s", (int)s->time));
    text_row(&y, "Creatures", TextFormat("%d", st->creatures));
    text_row(&y, "  live on light", TextFormat("%d", st->leaf_only));
    text_row(&y, "  live on food", TextFormat("%d", st->mouth_only));
    text_row(&y, "  live on both", TextFormat("%d", st->mixed));
    text_row(&y, "With thruster", TextFormat("%d", st->movers));
    text_row(&y, "With connections", TextFormat("%d", st->wired));
    text_row(&y, "Average size", TextFormat("%.1f cells", st->avg_cells));
    text_row(&y, "Average DNA", TextFormat("%.0f bits", st->avg_dna));
    text_row(&y, "Newest generation", TextFormat("%d", st->max_generation));
    text_row(&y, "Food pieces", TextFormat("%d", st->food));
    double total = st->energy_living + st->energy_food + st->energy_water;
    text_row(&y, "Cells lost in fights", TextFormat("%ld", s->cells_lost));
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
    draw_graph(app, (Rectangle){16, y, PANEL_W - 32, 80});
    y += 94;

    DrawText("Click a creature to inspect it. Drag the yellow\ndot to change the light, the vents to move them.", 16, (int)y, 10, DIM_TEXT);
    DrawText("Wheel zoom, right-drag pan, F fit", 16, GetScreenHeight() - 36, 10, DIM_TEXT);
    DrawText("Space pause, T turbo, R restart", 16, GetScreenHeight() - 20, 10, DIM_TEXT);
}

// --- Inspector ------------------------------------------------------------
#define INSPECTOR_W 290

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

// The whole body, not rotated. Clicking a part selects it.
static void draw_body(App *app, const BodyPlan *g, const Wiring *wiring, const Signals *signals, Rectangle area) {
    int x0 = g->cells[0].x, x1 = x0, y0 = g->cells[0].y, y1 = y0;
    for (int i = 1; i < g->count; i++) {
        if (g->cells[i].x < x0) x0 = g->cells[i].x;
        if (g->cells[i].x > x1) x1 = g->cells[i].x;
        if (g->cells[i].y < y0) y0 = g->cells[i].y;
        if (g->cells[i].y > y1) y1 = g->cells[i].y;
    }
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    float size = floorf(fminf(40, fminf((area.width - 16) / w, (area.height - 16) / h)));
    float left = floorf(area.x + (area.width - w * size) / 2), top = floorf(area.y + (area.height - h * size) / 2);

    DrawRectangleRec(area, (Color){16, 22, 30, 255});
    for (int i = 0; i < g->count; i++) {
        Rectangle r = {left + (g->cells[i].x - x0) * size, top + (g->cells[i].y - y0) * size, size - 1, size - 1};
        bool hover = !GuiIsLocked() && CheckCollisionPointRec(GetMousePosition(), r);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) app->selected_part = i;
        DrawRectangleRec(r, cell_color(g->cells[i].type));
        if (g->cells[i].type == CELL_THRUSTER)
            DrawRectanglePro((Rectangle){r.x + r.width / 2, r.y + r.height / 2, size * 0.4f, size * 0.4f},
                             (Vector2){size * 0.5f, size * 0.2f}, g->cells[i].setting * 90.0f, (Color){15, 40, 70, 255});
        if (i == app->selected_part) DrawRectangleLinesEx(r, 3, RAYWHITE);
        else if (hover) DrawRectangleLinesEx(r, 1, RAYWHITE);
    }
    // Dots run along each wire towards its end. Wires of other parts than the selected one are faint.
    for (int i = 0; i < wiring->count; i++) {
        Wire w = wiring->wires[i];
        const BodyCell *from = &g->cells[w.from], *to = &g->cells[w.to];
        Vector2 a = {left + (from->x - x0 + 0.5f) * size, top + (from->y - y0 + 0.5f) * size};
        Vector2 b = {left + (to->x - x0 + 0.5f) * size, top + (to->y - y0 + 0.5f) * size};
        float value = signals->of[w.from] * w.weight / WEIGHT_ONE;
        Color color = value > 0.01f ? (Color){255, 240, 90, 255} : value < -0.01f ? (Color){255, 80, 80, 255} : (Color){170, 180, 195, 255};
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
        "add: passes on the sum", "ReLU: negative becomes 0", "cosine", "tangent", "first input / all others"};
    const Sim *s = app->sim;
    const BodyPlan *g = &s->plans[creature];
    const Wiring *wiring = &s->wirings[creature];
    const BodyCell *part = &g->cells[app->selected_part];
    const CellDef *def = &CELL_DEFS[part->type];

    DrawText(TextFormat("Selected part: %s", def->name), (int)x, (int)*y, 10, RAYWHITE);
    *y += 18;
    *y += wrapped_text(def->description, x, *y, INSPECTOR_W - 32, DIM_TEXT) + 4;
    info_row(x, y, "Health", TextFormat("%.0f %%", 100 * (1 - s->damage[creature].of[app->selected_part] / def->toughness)));
    info_row(x, y, "Weight", TextFormat("%.0f", def->mass));
    info_row(x, y, "Stores", TextFormat("%.0f energy", def->storage));
    if (part->type == CELL_LEAF) {
        float px, py;
        body_cell_position(&s->bodies[creature], part, &px, &py);
        info_row(x, y, "Light here", TextFormat("%.2f", sim_light(s, py)));
        info_row(x, y, "Offers now", TextFormat("%.2f energy/s", sim_leaf_income(s, px, py)));
    } else if (part->type == CELL_MOUTH) {
        info_row(x, y, "Digesting", TextFormat("%.1f of %.0f energy", energy_value(s->contents[creature].of[app->selected_part]), MOUTH_SIZE));
        info_row(x, y, "Open sides", TextFormat("%d of 4", open_sides(g, app->selected_part)));
    } else if (part->type == CELL_THRUSTER) {
        bool connected = wiring->connected >> app->selected_part & 1;
        float push = connected ? sim_input(s, creature, app->selected_part) : s->bodies[creature].push;
        info_row(x, y, "Pushes", TextFormat("%s, at %.0f %%%s", DIRECTIONS[push < 0 ? (part->setting + 2) % 4 : part->setting],
                                            100 * fabsf(push), connected ? "" : " (default)"));
    } else if (part->type == CELL_NEURON) {
        info_row(x, y, "Function", FUNCTIONS[part->setting]);
    }
    int in = 0, out = 0;
    for (int i = 0; i < wiring->count; i++) {
        in += wiring->wires[i].to == app->selected_part;
        out += wiring->wires[i].from == app->selected_part;
    }
    info_row(x, y, "Connections", takes_input(part->type) ? TextFormat("%d in, %d out", in, out) : TextFormat("%d out, takes none", out));
    if (in) info_row(x, y, "Receives", TextFormat("%+.2f", sim_input(s, creature, app->selected_part)));
    if (out) info_row(x, y, "Sends", TextFormat("%+.2f", s->signals[creature].of[app->selected_part]));
}

static void draw_inspector(App *app) {
    const Sim *s = app->sim;
    int sel = find_selected(app);
    if (sel < 0) {
        app->inspector = (Rectangle){0};
        return;
    }
    const Body *b = &s->bodies[sel];
    const BodyPlan *g = &s->plans[sel];
    // The height depends on the content, so the background uses the one from the last frame
    Rectangle box = {(float)(GetScreenWidth() - INSPECTOR_W - 12), 12, INSPECTOR_W, app->inspector.height};
    float x = box.x + 16, y = box.y + 14;
    int width = INSPECTOR_W - 32;
    DrawRectangleRec(box, (Color){26, 31, 40, 245});
    DrawRectangleLinesEx(box, 1, (Color){70, 80, 95, 255});

    DrawText(TextFormat("Creature #%u", b->id), (int)x, (int)y, 20, RAYWHITE);
    bool close = GuiButton((Rectangle){box.x + box.width - 38, y - 2, 24, 22}, "x");
    y += 32;
    info_row(x, &y, "Generation", TextFormat("%d", b->generation));
    info_row(x, &y, "Energy", TextFormat("%.1f of %.1f", energy_value(b->energy), energy_value(b->max_energy)));
    info_row(x, &y, "Divides at", TextFormat("%.1f energy", energy_value(b->divide_at)));
    info_row(x, &y, "Costs in total", TextFormat("%.2f energy/s", (b->upkeep + b->effort) * s->params.upkeep));
    info_row(x, &y, "Weight", TextFormat("%.0f", 1 / b->inv_mass));
    info_row(x, &y, "DNA", TextFormat("%d bits, %d connections", s->dna[sel].length, s->wirings[sel].count));
    info_row(x, &y, "Age", TextFormat("%.0f of %.0f s", b->age, b->max_age));
    y += 6;

    draw_body(app, g, &s->wirings[sel], &s->signals[sel], (Rectangle){x, y, (float)width, 170});
    y += 182;
    draw_part_details(app, sel, x, &y);
    y += 8;

    DrawLine((int)x, (int)y, (int)x + width, (int)y, (Color){60, 70, 86, 255});
    y += 12;
    for (int t = 0; t < CELL_TYPE_COUNT; t++) {
        int count = 0;
        for (int k = 0; k < g->count; k++) count += g->cells[k].type == t;
        if (count == 0) continue;
        DrawRectangle((int)x, (int)y, 10, 10, cell_color(t));
        DrawText(TextFormat("%s x %d", CELL_DEFS[t].name, count), (int)x + 18, (int)y, 10, RAYWHITE);
        y += 16;
    }
    box.height = y - box.y + 6;
    app->inspector = box;
    if (close || (!app->editing && !app->setup_open && IsKeyPressed(KEY_ESCAPE))) {
        app->selected_id = 0;
        app->inspector = (Rectangle){0};
    }
}

static void draw_setup(App *app) {
    // Enter and Escape first belong to a number being typed
    bool typing = app->editing != NULL;
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), (Color){5, 7, 10, 150});

    Rectangle box = {(float)((PANEL_W + GetScreenWidth() - 290) / 2), (float)((GetScreenHeight() - 190) / 2), 290, 190};
    DrawRectangleRec(box, (Color){26, 31, 40, 255});
    DrawRectangleLinesEx(box, 1, (Color){90, 102, 122, 255});

    float x = box.x + 26, y = box.y + 20;
    DrawText("New world", (int)x, (int)y, 20, RAYWHITE);
    y += 36;
    slider_row(app, x, &y, "Creatures", &app->draft.creatures, 10, START_CREATURES_MAX, "%.0f");
    slider_row(app, x, &y, "Width", &app->draft.width, WORLD_MIN, WORLD_MAX_W, "%.0f");
    slider_row(app, x, &y, "Height", &app->draft.height, WORLD_MIN, WORLD_MAX_H, "%.0f");
    y += 14;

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

    App app = {.speed = 1.0f, .drag = DRAG_NONE, .setup = {1500, 640, 400}};
    app.sim = sim_create(1, 0);
    if (!app.sim) {
        CloseWindow();
        return 1;
    }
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
            if (!app.paused && !app.setup_open) advance(&app);
        }
        update_specks(&app);
        BeginDrawing();
        ClearBackground((Color){10, 13, 18, 255});
        draw_world(&app);
        if (app.setup_open) GuiLock();
        draw_panel(&app);
        draw_inspector(&app);
        GuiUnlock();
        if (app.setup_open) draw_setup(&app);
        EndDrawing();
        if (shot && frame == 3) {
            TakeScreenshot("screenshot.png");
            break;
        }
    }
    UnloadTexture(app.water);
    sim_destroy(app.sim);
    CloseWindow();
    return 0;
}
