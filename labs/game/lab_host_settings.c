/* =============================================================================
 * game/lab_host_settings.c: the HOST SETTINGS lab: a host's options screen
 * over a lit scene
 *
 * What it shows: core/host_settings.h and ui/ui_settings.h. A UiScreen
 * (ui/ui_screen.h) of three of the engine's ready-made option pages, DISPLAY,
 * GRAPHICS and ACCESS (the fourth, SOUND, is in the HOST AUDIO lab), open over a small lit scene, so what they change is
 * seen at once:
 *   QUALITY (depth3_scene_quality): the sun's shadow map (1024 a side at
 *     LOW, 4096 at ULTRA: the pillars' shadow edges), the far shadows'
 *     reach and the sky's cube map the shiny spheres mirror;
 *   BLOOM (renderer_set_bloom): the glow round the bright bar;
 *   RENDER AT MOST 1080P (renderer_set_cap_1080): the scene's pixels on a
 *     window bigger than 1080p;
 *   LARGE TEXT and REDUCE FLASHING: the interface itself (RenderStyle,
 *     ui_set_access).
 * FULLSCREEN, VSYNC and MONITOR are chosen here but are the WINDOW's: a host
 * puts them into force with host_settings_apply (core/host.h's window);
 * this lab runs inside the labs program, whose window is not its own. A
 * readout on the left says what the quality made of the scene, and that
 * the settings written as the file's text read back the same.
 * ALT shuts and opens the screen; the screen is open at the start.
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns (the
 * Ui's renderer pointer is NULL between passes), zeroed before start. The
 * interface is lab_ui_screen.c's pattern: one function of pieces called
 * from the update (the tick's pass, which acts) and from the draw (the
 * frame's pass, on a copy of the state, which draws).
 *
 * THE RENDERER'S OPTIONS are the program's, not the lab's: the draw sets
 * the bloom, the 1080p cap and the RenderStyle from the lab's settings each
 * frame, and puts back what it found when the lab is left (lab_on_leave),
 * so the next lab draws as before.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/host_settings.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "ui/ui.h"
#include "ui/ui_backdrop.h"
#include "ui/ui_screen.h"
#include "ui/ui_settings.h"
#include "game/labs_gpu.h"

typedef struct LabHostSettings {
    Ui           ui;
    UiScreen     screen;
    HostSettings settings;       /* what the pages change */
    float        turn, prev_turn;   /* the view round the scene, radians */
    int          changes;        /* ticks on which a page changed something */
    int          opens;          /* times ALT opened the screen */
    bool         round_trip;     /* the settings, written and read back, were the same after every change */
    bool         spare[3];       /* always false: no hidden padding */
} LabHostSettings;

/* Starts the lab: the engine's defaults, the screen open on DISPLAY. */
static void lab_host_settings_start(LabHostSettings *s, Uint64 seed);

/* One tick: the view turns, ALT shuts or opens the screen, the pages act. */
static void lab_host_settings_update(LabHostSettings *s, const LabTick *t);

/* The scene through the labs' lit pass at the chosen quality, then the readout and the screen. */
static void lab_host_settings_draw(const LabHostSettings *s, Renderer *r, float alpha, float time);


/* With the keys alone: GRAPHICS, QUALITY down to LOW, BLOOM off, ACCESS,
 * LARGE TEXT on; the next lap puts them back. */
static void lab_host_settings_bot(const LabHostSettings *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians and screen units. */
static const float TURN_RATE    = 0.08f;    /* radians a second the view goes round */
static const float ORBIT_DIST   = 9.0f;     /* metres from the eye to the scene's middle */
static const float EYE_PITCH    = 0.32f;    /* looking down by this much */
static const float FOV_DEG      = 75.0f;
static const float SPHERE_R     = 0.6f;
static const float SPACING      = 1.7f;     /* between the spheres' middles */
static const float PILLAR_HALF  = 0.3f;     /* a pillar's half width */
static const float PILLAR_TALL  = 3.0f;
static const float FLOOR_HALF   = 14.0f;
static const float BAR_GLOW     = 6.0f;     /* the bright bar's emissive strength: it blooms */
static const float LAMP_REACH   = 6.0f;
static const int   CUBE_SIZE    = 256;      /* the sky's cube map at HIGH */
static const float PANEL_WIDTH  = 860.0f;   /* the screen's panel */
static const float PAGE_HEIGHT  = 300.0f;
static const float VEIL         = 0.25f;    /* the dimming behind the screen: light, so the scene shows */
static const float READ_X       = 40.0f;    /* the readout, from the picture's left and bottom edges */
static const float READ_Y       = 40.0f;
static const float READ_WIDTH   = 520.0f;
enum { LON = 14, LAT = 9, SPHERES = 3, PILLARS = 4 };

/* Colours and places of light: art direction, so they stay in code. */
static const Color FLOOR_COLOR  = { 0.32f, 0.33f, 0.35f, 1.0f };
static const Color PILLAR_COLOR = { 0.62f, 0.52f, 0.42f, 1.0f };
static const Color SPHERE_COLOR = { 0.85f, 0.8f, 0.7f, 1.0f };
static const Color BAR_COLOR    = { 1.0f, 0.55f, 0.2f, 1.0f };
static const Vec3  LAMP_AT      = { -2.0f, 1.4f, -1.5f };
static const Color LAMP         = { 0.6f, 0.8f, 1.6f, 1.0f };

static const UiScreenPage PAGES[] = { { "DISPLAY", ui_settings_display_page },
                                      { "GRAPHICS", ui_settings_graphics_page },
                                      { "ACCESS", ui_settings_access_page } };
enum { PAGE_COUNT = sizeof PAGES / sizeof PAGES[0] };
static const UiKeyHelp FOOTER[] = { { "ALT", "SHUT" }, { "LEFT RIGHT", "CHANGE" }, { "ENTER", "SELECT" } };
enum { FOOTER_COUNT = sizeof FOOTER / sizeof FOOTER[0] };

/* ---- The rules ------------------------------------------------------------------ */

/* The settings written as the file's text and read back: the same? */
static bool round_trip(const LabHostSettings *s)
{
    char text[HOST_SETTINGS_TEXT_MAX];
    const size_t used = host_settings_write(&s->settings, text, sizeof text);
    HostSettings back;
    host_settings_default(&back);
    const bool same = used > 0 && host_settings_parse(&back, text) &&
                      SDL_memcmp(&back, &s->settings, sizeof back) == 0;
    return same;
}

/* What the quality makes of the lab's scene, for the readout. */
static void quality_scene(const HostSettings *settings, Depth3Scene *scene)
{
    depth3_scene_default(scene);
    scene->sky_cube = CUBE_SIZE;
    depth3_scene_quality(scene, settings->quality);
}

/* The readout: what the quality made of the scene, the window's part, the file. */
static void readout(LabHostSettings *s)
{
    Ui *ui = &s->ui;
    Depth3Scene scene;
    quality_scene(&s->settings, &scene);
    char text[48];
    ui_panel_begin(ui, HUD_BOTTOM_LEFT, READ_X, READ_Y, READ_WIDTH, "IN FORCE");
    snprintf(text, sizeof text, "%d", scene.shadow_map_size);
    ui_value(ui, "SHADOW MAP", text);
    snprintf(text, sizeof text, "%.0f M", (double)scene.shadow_far_range);
    ui_value(ui, "FAR SHADOWS", text);
    snprintf(text, sizeof text, "%d", scene.sky_cube);
    ui_value(ui, "SKY CUBE", text);
    snprintf(text, sizeof text, "%.1f KM", (double)scene.ground.reach / 1000.0);
    ui_value(ui, "GROUND DETAIL", text);
    ui_value(ui, "SETTINGS FILE", s->round_trip ? "READS BACK THE SAME" : "DIFFERS");
    ui_note(ui, "FULLSCREEN, VSYNC AND MONITOR ARE A HOST'S WINDOW'S", UI_ROLE_DIM);
    ui_panel_end(ui);
}

/* The interface, whole: the readout, then the screen over it. True on the
 * tick a page changed something. */
static bool lab_pieces(LabHostSettings *s)
{
    readout(s);
    const UiBackdrop behind = ui_backdrop_dim(VEIL, 0.0f);
    const UiScreenDesc desc = { .title = "OPTIONS", .pages = PAGES, .page_count = PAGE_COUNT, .prompts = FOOTER,
                                .prompt_count = FOOTER_COUNT, .backdrop = &behind, .width = PANEL_WIDTH,
                                .min_height = PAGE_HEIGHT };
    UiSettingsPages pages = { .settings = &s->settings, .words = NULL };   /* NULL: the English words */
    ui_screen(&s->screen, &s->ui, &desc, &pages);
    return pages.changed;   /* a host: host_settings_apply, then host_settings_save */
}

static void lab_host_settings_start(LabHostSettings *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);
    host_settings_default(&s->settings);
    ui_screen_open(&s->screen, 0);
    s->round_trip = round_trip(s);
}

static void lab_host_settings_update(LabHostSettings *s, const LabTick *t)
{
    s->prev_turn = s->turn;
    s->turn += TURN_RATE * t->dt;
    if (input_pressed(t->in, ACTION_ALT)) {
        if (ui_screen_is_open(&s->screen)) {
            ui_screen_close(&s->screen);
        } else {
            ui_screen_open(&s->screen, -1);
            s->opens++;
        }
    }
    /* The tick's pass: no renderer, so the interface's size comes from
     * ui_set_access (a host's host_settings_apply does the same). */
    ui_set_access(&s->ui, s->settings.large_text, s->settings.reduce_flashing);
    UiInput in;
    ui_input_from_actions(&in, t->in);
    ui_begin(&s->ui, NULL, &in, t->dt);
    const bool changed = lab_pieces(s);
    ui_end(&s->ui);
    if (changed) {
        s->changes++;
        s->round_trip = s->round_trip && round_trip(s);
        lab_emit(t, EVT_LAB_PING, s->changes, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The renderer's options ------------------------------------------------------ */

/* The renderer whose options the draw changed (the program's own, BORROWED)
 * and what they were before: put back when the lab is left. */
static Renderer   *g_renderer;
static bool        g_saved_bloom, g_saved_cap;
static RenderStyle g_saved_style;

/* lab_on_leave: the renderer's options as the lab found them. */
static void put_back_renderer(void)
{
    if (g_renderer == NULL) return;
    renderer_set_bloom(g_renderer, g_saved_bloom);
    renderer_set_cap_1080(g_renderer, g_saved_cap);
    g_renderer->style = g_saved_style;
    g_renderer = NULL;
}

/* The settings' part that is the renderer's, as host_settings_apply sets it. */
static void apply_renderer(const HostSettings *settings, Renderer *r)
{
    if (g_renderer != r) {   /* the first frame (or another renderer): keep what it had */
        put_back_renderer();
        g_renderer = r;
        g_saved_bloom = r->postfx.bloom_enabled;
        g_saved_cap = r->cap_1080;
        g_saved_style = r->style;
        lab_on_leave(put_back_renderer);
    }
    renderer_set_bloom(r, settings->bloom);
    renderer_set_cap_1080(r, settings->cap_1080);
    r->style.hud_large = settings->large_text;
    r->style.reduce_flashing = settings->reduce_flashing;
}

/* ---- The draw side ---------------------------------------------------------------- */

/* A box from 'low' to 'high' (its corners), six flat faces. */
static void draw_box(Depth3 *d, Vec3 low, Vec3 high, Color albedo, float emissive)
{
    const Vec3 a = low, b = high;
    const Vec3 faces[6][4] = {
        { { a.x, b.y, a.z }, { a.x, b.y, b.z }, { b.x, b.y, b.z }, { b.x, b.y, a.z } },   /* top */
        { { a.x, a.y, a.z }, { b.x, a.y, a.z }, { b.x, a.y, b.z }, { a.x, a.y, b.z } },   /* bottom */
        { { a.x, a.y, a.z }, { a.x, b.y, a.z }, { b.x, b.y, a.z }, { b.x, a.y, a.z } },   /* -z */
        { { a.x, a.y, b.z }, { b.x, a.y, b.z }, { b.x, b.y, b.z }, { a.x, b.y, b.z } },   /* +z */
        { { a.x, a.y, a.z }, { a.x, a.y, b.z }, { a.x, b.y, b.z }, { a.x, b.y, a.z } },   /* -x */
        { { b.x, a.y, a.z }, { b.x, b.y, a.z }, { b.x, b.y, b.z }, { b.x, a.y, b.z } },   /* +x */
    };
    const Vec3 normals[6] = { { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 } };
    for (int f = 0; f < 6; f++) depth3_polygon(d, faces[f], 4, normals[f], albedo, emissive, DEPTH3_PATTERN_PLAIN);
}

/* A corner of a faceted sphere: row 'i' (0 the top pole .. LAT), column 'j'. */
static Vec3 sphere_point(int i, int j, Vec3 middle)
{
    const float th = SDL_PI_F * (float)i / (float)LAT;
    const float ph = 2.0f * SDL_PI_F * (float)j / (float)LON;
    return vec3_add(middle, vec3(SDL_sinf(th) * SDL_cosf(ph) * SPHERE_R, SDL_cosf(th) * SPHERE_R,
                                 SDL_sinf(th) * SDL_sinf(ph) * SPHERE_R));
}

/* A faceted sphere, each facet with its own flat normal. */
static void draw_sphere(Depth3 *d, Vec3 middle)
{
    for (int i = 0; i < LAT; i++) {
        for (int j = 0; j < LON; j++) {
            Vec3 q[4];   /* the facet's corners round its edge (a pole's row: three) */
            int n = 0;
            q[n++] = sphere_point(i, j, middle);
            if (i > 0) q[n++] = sphere_point(i, j + 1, middle);
            q[n++] = sphere_point(i + 1, j + 1, middle);
            if (i + 1 < LAT) q[n++] = sphere_point(i + 1, j, middle);
            Vec3 normal = vec3_normalise(vec3_cross(vec3_sub(q[2], q[0]), vec3_sub(q[n - 1], q[1])), vec3(0, 1, 0));
            if (vec3_dot(normal, vec3_sub(q[0], middle)) < 0.0f) normal = vec3_scale(normal, -1.0f);
            depth3_polygon(d, q, n, normal, SPHERE_COLOR, 0.0f, DEPTH3_PATTERN_PLAIN);
        }
    }
}

/* The scene: a floor, pillars that cast long shadows, three shiny spheres,
 * a bright bar that blooms, a cool lamp; the view going round. */
static void draw_world(const LabHostSettings *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const Vec3 floor[4] = { { -FLOOR_HALF, 0, -FLOOR_HALF }, { FLOOR_HALF, 0, -FLOOR_HALF },
                            { FLOOR_HALF, 0, FLOOR_HALF }, { -FLOOR_HALF, 0, FLOOR_HALF } };
    depth3_polygon(d, floor, 4, vec3(0, 1, 0), FLOOR_COLOR, 0.0f, DEPTH3_PATTERN_GRATING);
    for (int k = 0; k < PILLARS; k++) {
        const float x = ((float)k - (float)(PILLARS - 1) * 0.5f) * 2.4f;
        draw_box(d, vec3(x - PILLAR_HALF, 0.0f, 2.2f - PILLAR_HALF), vec3(x + PILLAR_HALF, PILLAR_TALL, 2.2f + PILLAR_HALF),
                 PILLAR_COLOR, 0.0f);
    }
    draw_box(d, vec3(-2.5f, 0.15f, 3.6f), vec3(2.5f, 0.45f, 3.9f), BAR_COLOR, BAR_GLOW);
    depth3_set_shine(d, 0.85f, 0.8f);
    for (int k = 0; k < SPHERES; k++) {
        draw_sphere(d, vec3(((float)k - (float)(SPHERES - 1) * 0.5f) * SPACING, SPHERE_R, 0.0f));
    }
    depth3_set_shine(d, 0.0f, 0.0f);
    depth3_add_light(d, &(Depth3Lamp){ .light = { LAMP_AT, LAMP_REACH, LAMP } });
    Depth3Scene scene;
    quality_scene(&s->settings, &scene);   /* the defaults with reflections, then the preset */
    const float turn = s->prev_turn + (s->turn - s->prev_turn) * alpha;
    scene.view = basis3_from_yaw_pitch_roll(turn + SDL_PI_F, EYE_PITCH, 0.0f);   /* + pi: from the south, looking north */
    scene.eye = vec3_sub(vec3(0.0f, 1.0f, 1.5f), vec3_scale(scene.view.forward, ORBIT_DIST));
    scene.fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene.time = time;
    scene.sun_dir = vec3(0.7f, 0.35f, -0.45f);   /* low: long shadows across the floor */
    depth3_end(d, r, &scene);
}

static void lab_host_settings_draw(const LabHostSettings *s, Renderer *r, float alpha, float time)
{
    apply_renderer(&s->settings, r);
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    /* The frame's pass on a copy: the draw must leave the state as it was. */
    LabHostSettings now = *s;
    ui_begin(&now.ui, r, NULL, 0.0f);
    (void)lab_pieces(&now);
    ui_end(&now.ui);
}

/* ---- The bot ---------------------------------------------------------------------- */

/* A key the bot taps: held for three ticks from tick 'at' of the lap. */
static bool tap(Uint64 now, Uint64 at)
{
    return now >= at && now < at + 3;
}

static void lab_host_settings_bot(const LabHostSettings *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 at = tick % 600;   /* a lap of ten seconds */
    if ((tick / 600) % 2 == 0) {
        /* From DISPLAY's tab: GRAPHICS, into QUALITY, down twice to LOW,
         * BLOOM off, back up to the tabs, ACCESS, LARGE TEXT on. */
        in->menu_x = (tap(at, 40) || tap(at, 310)) ? 1.0f : (tap(at, 100) || tap(at, 140)) ? -1.0f : 0.0f;
        in->menu_y = (tap(at, 70) || tap(at, 180) || tap(at, 340)) ? 1.0f : (tap(at, 250) || tap(at, 280)) ? -1.0f : 0.0f;
        in->down[ACTION_FIRE] = tap(at, 210) || tap(at, 370);
    } else {
        /* From LARGE TEXT: off again, up to the tabs, GRAPHICS, QUALITY
         * back to HIGH, BLOOM on, up again, DISPLAY. */
        in->down[ACTION_FIRE] = tap(at, 40) || tap(at, 280);
        in->menu_y = (tap(at, 160) || tap(at, 250)) ? 1.0f : (tap(at, 70) || tap(at, 320) || tap(at, 350)) ? -1.0f : 0.0f;
        in->menu_x = (tap(at, 100) || tap(at, 380)) ? -1.0f : (tap(at, 190) || tap(at, 220)) ? 1.0f : 0.0f;
    }
}

/* HOST SETTINGS: in its first lap the bot, with the keys alone, takes the
 * quality down to LOW, turns bloom off and large text on: four changes, the
 * file's text reading back the same after each. The second lap puts them
 * back. The quality reaches the scene: LOW's shadow map is 1024 a side. */
static void lab_host_settings_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("host_settings"), 1, LAB_TEST_TICKS);
    const LabHostSettings *s = LAB_AS(LabHostSettings, &run.state);
    CHECK(s->settings.quality == HOST_QUALITY_LOW && !s->settings.bloom && s->settings.large_text);
    CHECK(!s->settings.fullscreen && s->settings.vsync == HOST_VSYNC_ON && s->changes == 4 && s->round_trip);
    CHECK(ui_screen_is_open(&s->screen) && s->screen.page == 2 && s->ui.large);
    Depth3Scene scene;
    quality_scene(&s->settings, &scene);
    CHECK(scene.shadow_map_size == 1024 && scene.sky_cube == 64);
    run_lab(&run, lab_find("host_settings"), 1, LAB_TEST_TICKS * 2);
    HostSettings defaults;
    host_settings_default(&defaults);
    CHECK(SDL_memcmp(&s->settings, &defaults, sizeof defaults) == 0 && s->changes == 8 && s->round_trip);
    CHECK(s->screen.page == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(host_settings, LabHostSettings, "HOST SETTINGS", "A HOST'S OPTIONS: DISPLAY - GRAPHICS - ACCESS OVER A LIT SCENE. ALT: SHUT / OPEN", "ui", lab_host_settings_check);
