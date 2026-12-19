/* =============================================================================
 * game/lab_kepler_cloud.c: the KEPLER CLOUD lab, 200,000 small bodies on their
 * orbits placed on the GPU, and the planets' orbits as lines
 *
 * The lab of render3d/kepler_cloud3d.h and render3d/kepler_lines3d.h (and so
 * of the LINES of render3d/depth3d_points.h). A made belt between the
 * fourth and fifth orbits (three bands by distance, each its own colour),
 * two swarms sharing the fifth orbit 120 degrees apart, and a few comets too eccentric for float (e = 0.995): those are
 * REFUSED by the cloud, never drawn, and counted on the screen. The orbits
 * go to the GPU once; every tick the date moves, one compute dispatch
 * places every body again; when the date stands nothing runs. Six orbits
 * are drawn as closed lines of constant width on the screen, sent once.
 * The first frame with a GPU also reads the GPU's places back and compares
 * them with the engine's double-precision reference (kepler_cloud3_check):
 * the HUD shows the worst error found.
 *
 * FIRE: the next pace of time (stopped, 20, 200, 2,000 days a second).
 * ALT: the light law's slope (0.2: the small ones shown more; 0.4: the true
 * law of reflected light). MOVE left and right: circle; up and down: nearer
 * and farther.
 *
 * Two parts:
 *   the RULES (start, update): the date, the pace, the slope, the camera.
 *     Pure.
 *   the DRAW: the cloud and the orbits, made by the first frame with a GPU
 *     (file-scope statics, released through lab_gpu_on_release); the
 *     bodies come from body_of, plain arithmetic on the body's number,
 *     which the self-check reads too.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/kepler_cloud3d.h"
#include "render3d/kepler_lines3d.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabKeplerCloud {
    double days, prev_days;    /* the date, days after J2000 (prev_: last tick's, for a smooth draw) */
    float  angle, prev_angle;  /* the camera's place round the star, radians */
    float  dist, prev_dist;    /* its distance from the star, metres */
    int    pace;               /* which of PACES */
    int    slope;              /* which of SLOPES */
    int    switches;           /* how many times FIRE or ALT changed a level (the tests read it) */
} LabKeplerCloud;

static void lab_kepler_cloud_start(LabKeplerCloud *s, Uint64 seed);
static void lab_kepler_cloud_update(LabKeplerCloud *s, const LabTick *t);
static void lab_kepler_cloud_draw(const LabKeplerCloud *s, Renderer *r, float alpha, float time);
static void lab_kepler_cloud_bot(const LabKeplerCloud *s, Input *in, Uint64 tick);

/* The lab's numbers: AU, days, metres, radians. */
enum { BODIES = 200000, TROJANS = 30000, COMETS = 40, PLANETS = 6, ORBIT_SEGMENTS = 1024, KINDS = 4 };
static const double DATE_START  = 9496.5;      /* 2026-Jan-01 */
static const float  SCALE       = 1.6f;        /* metres an AU */
static const Vec3   STAR_AT     = { 0.0f, 3.0f, 0.0f };
static const float  STAR_HALF   = 0.12f;
static const float  BODY_RADIUS = 0.004f;      /* AU: every body is drawn at the least size */
static const float  LEAST_PIXELS = 0.8f;
static const float  LINE_ANGLE  = 0.0012f;     /* radians across an orbit's line */
static const float  EYE_LIFT    = 0.55f;
static const float  DIST_START  = 22.0f;
static const float  DIST_MIN    = 4.0f;
static const float  DIST_MAX    = 40.0f;
static const float  DIST_RATE   = 8.0f;
static const float  ORBIT_RATE  = 0.06f;
static const float  TURN_RATE   = 0.9f;
#define PACE_LEVELS 4
static const double PACES[PACE_LEVELS] = { 0.0, 20.0, 200.0, 2000.0 };   /* days a second */
#define SLOPE_LEVELS 2
static const float  SLOPES[SLOPE_LEVELS] = { 0.2f, 0.4f };
static const int    PACE_START = 1;
static const float  SKY_HALF   = 900.0f;
static const float  HUD_X = 40.0f, HUD_Y = 930.0f, HUD_SIZE = 20.0f, HUD_STEP = 34.0f;

/* The planets' orbits: a (AU), e, incl, node, peri (degrees). Made, near the Sun's own. */
static const double PLANET[PLANETS][5] = {
    { 0.39, 0.21, 7.0, 48.3, 29.1 },  { 0.72, 0.01, 3.4, 76.7, 54.9 },  { 1.00, 0.02, 0.0, 0.0, 102.9 },
    { 1.52, 0.09, 1.9, 49.6, 286.5 }, { 5.20, 0.05, 1.3, 100.5, 273.9 }, { 9.54, 0.06, 2.5, 113.7, 339.4 },
};

/* Colours: art direction, so they stay in code. */
static const float BAND[KINDS][3] = { { 1.0f, 0.55f, 0.4f }, { 0.8f, 0.75f, 0.65f }, { 0.55f, 0.7f, 1.0f }, { 0.5f, 1.0f, 0.55f } };
static const Color ORBIT_LINE = { 0.25f, 0.45f, 0.9f, 1.0f };
static const Color STAR_COLOR = { 1.0f, 0.85f, 0.5f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* Astronomy's axes (z the pole) into the lab's (y up): x, z, -y. A rotation. */
static const double TO_LAB[3][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } };

/* ---- The rules ------------------------------------------------------------- */

static void lab_kepler_cloud_start(LabKeplerCloud *s, Uint64 seed)
{
    (void)seed;   /* no randomness: the bodies come from their numbers */
    s->days = s->prev_days = DATE_START;
    s->dist = s->prev_dist = DIST_START;
    s->pace = PACE_START;
}

static void lab_kepler_cloud_update(LabKeplerCloud *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_days = s->days;
    s->prev_angle = s->angle;
    s->prev_dist = s->dist;
    s->days += PACES[s->pace] * (double)t->dt;
    s->angle += (ORBIT_RATE + in->axis[AXIS_MOVE_X] * TURN_RATE) * t->dt;
    s->dist = SDL_clamp(s->dist + in->axis[AXIS_MOVE_Y] * DIST_RATE * t->dt, DIST_MIN, DIST_MAX);
    if (input_pressed(in, ACTION_FIRE)) {
        s->pace = (s->pace + 1) % PACE_LEVELS;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->pace, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->slope = (s->slope + 1) % SLOPE_LEVELS;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->slope + PACE_LEVELS, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The bodies (pure: the self-check reads them too) ------------------------- */

/* A number from 0 to 1 made from 'i' and 'salt' (a hash: the same every run). */
static double hash01(Uint32 i, Uint32 salt)
{
    Uint32 h = i * 747796405u + salt * 2891336453u + 1u;
    h = ((h >> ((h >> 28) + 4u)) ^ h) * 277803737u;
    h ^= h >> 22;
    return (double)(h >> 8) / 16777216.0;
}

/* Body 'i': the first TROJANS near the fifth orbit, in two swarms 120
 * degrees apart (60 ahead of and behind a point of it), the last COMETS too eccentric to place, the rest the belt (its
 * kind by distance: three bands). Mean motion from Kepler's third law in
 * the Sun's units: n = 0.9856 / a^1.5 degrees a day. */
static KeplerBody3 body_of(Uint32 i)
{
    const double deg = SDL_PI_D / 180.0;
    double a, e, incl, node, peri, mean;
    int kind;
    if (i < TROJANS) {
        const double *j = PLANET[4];
        a = j[0] * (0.98 + 0.04 * hash01(i, 1));
        e = 0.12 * hash01(i, 2);
        incl = 20.0 * hash01(i, 3) * hash01(i, 4);
        node = 360.0 * hash01(i, 5);
        peri = 360.0 * hash01(i, 6);
        /* its mean longitude the planet's (0 at day 0) plus or minus 60, spread */
        const double lead = (i & 1u) != 0 ? 60.0 : -60.0;
        mean = j[3] + j[4] + lead + 25.0 * (hash01(i, 7) - 0.5) - node - peri;
        kind = 3;
    } else if (i >= BODIES - COMETS) {
        a = 8.0 + 20.0 * hash01(i, 1);
        e = 0.995;   /* refused: float cannot place it */
        incl = 180.0 * hash01(i, 3);
        node = 360.0 * hash01(i, 5);
        peri = 360.0 * hash01(i, 6);
        mean = 360.0 * hash01(i, 7);
        kind = 0;
    } else {
        a = 2.1 + 1.2 * hash01(i, 1);
        e = 0.25 * hash01(i, 2) * hash01(i, 8);
        incl = 30.0 * hash01(i, 3) * hash01(i, 4);
        node = 360.0 * hash01(i, 5);
        peri = 360.0 * hash01(i, 6);
        mean = 360.0 * hash01(i, 7);
        kind = a < 2.5 ? 0 : a < 2.82 ? 1 : 2;
    }
    KeplerAxes ax;
    (void)kepler_axes_from_elements(a, e, incl * deg, node * deg, peri * deg, TO_LAB, &ax);
    KeplerBody3 b;
    kepler_cloud3_pack(&ax, mean * deg, 0.0, 0.9856076686 / (a * SDL_sqrt(a)) * deg, (float)(10.0 + 8.0 * hash01(i, 9)),
                       kind, &b);
    return b;
}

/* The cloud's look for a slope level: a band's colour by kind, H 14 shining the gain. */
static void make_look(int slope, KeplerCloud3Look *look)
{
    SDL_memset(look, 0, sizeof *look);
    for (int k = 0; k < KINDS; k++)
        for (int c = 0; c < 3; c++) look->palette[k][c] = BAND[k][c];
    look->kinds = KINDS;
    look->other[0] = look->other[1] = look->other[2] = 1.0f;
    look->radius = BODY_RADIUS;
    look->gain = 0.5f;
    look->slope = SLOPES[slope];
    look->h_zero = 14.0f;
    look->least = 0.1f;
    look->most = 6.0f;
}

/* Planet 'i''s orbit: its axes in the lab's axes. */
static KeplerAxes planet_axes(int i)
{
    const double deg = SDL_PI_D / 180.0;
    KeplerAxes ax;
    (void)kepler_axes_from_elements(PLANET[i][0], PLANET[i][1], PLANET[i][2] * deg, PLANET[i][3] * deg,
                                    PLANET[i][4] * deg, TO_LAB, &ax);
    return ax;
}

/* ---- The draw side: the GPU objects ---------------------------------------------- */

static KeplerCloud3      g_cloud;     /* OWNED by this file: made by the first frame with a GPU */
static KeplerLines3      g_lines;
static KeplerCloud3Check g_check;     /* what the read-back found */
static bool              g_checked;   /* ... and that it ran */
static Depth3           *g_pass;      /* BORROWED: the pass they were made on */
static bool              g_made;

static void release_gpu(void)
{
    kepler_cloud3_release(&g_cloud, g_pass);
    kepler_lines3_release(&g_lines, g_pass);
    g_pass = NULL;
    g_made = g_checked = false;
}

/* Makes the cloud and the lines, sends the bodies (a block for the copy,
 * freed after it and the check), the orbits once. */
static void make_gpu(Depth3 *d, int slope)
{
    g_made = true;
    g_pass = d;
    (void)lab_gpu_on_release(release_gpu);
    const bool cloud = kepler_cloud3_init(&g_cloud, d, BODIES);
    if (kepler_lines3_init(&g_lines, d, PLANETS, ORBIT_SEGMENTS)) {
        for (int i = 0; i < PLANETS; i++) {
            const KeplerAxes ax = planet_axes(i);
            (void)kepler_lines3_set(&g_lines, (Uint32)i, &ax, ORBIT_LINE);
        }
        (void)kepler_lines3_upload(&g_lines, d);
    }
    KeplerBody3 *bodies = SDL_malloc((size_t)BODIES * sizeof *bodies);   /* 9.6 MB: too big for the stack */
    if (cloud && bodies != NULL) {
        for (Uint32 i = 0; i < BODIES; i++) bodies[i] = body_of(i);
        KeplerCloud3Look look;
        make_look(slope, &look);
        kepler_cloud3_set_look(&g_cloud, &look);
        if (kepler_cloud3_upload(&g_cloud, d, bodies, BODIES))
            g_checked = kepler_cloud3_check(&g_cloud, d->gpu, bodies, DATE_START, &g_check);
        SDL_Log("lab kepler_cloud: %s %u bodies on the GPU against double: places within %.2g of a, light %.2g, %u wrong refusals",
                g_checked ? "checked" : "could not check", (unsigned)g_check.compared, g_check.place_error,
                g_check.light_error, (unsigned)g_check.wrong_refusals);
    }
    SDL_free(bodies);
}

/* ---- The draw side: the world -------------------------------------------------- */

/* The star, the cloud's set and the lines of 'orbits', between depth3_begin
 * and depth3_end (on the labs' pass, or a collecting one in the self-check). */
static void draw_world(const LabKeplerCloud *s, Depth3 *d, Renderer *r, const KeplerLines3 *orbits, float alpha,
                       float time)
{
    if (!depth3_begin(d, r)) return;
    const float angle = s->prev_angle + (s->angle - s->prev_angle) * alpha;
    const float dist = s->prev_dist + (s->dist - s->prev_dist) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const Vec3 eye = vec3(STAR_AT.x + SDL_sinf(angle) * dist, STAR_AT.y + dist * EYE_LIFT, STAR_AT.z - SDL_cosf(angle) * dist);
    depth3_look_at(&scene, eye, STAR_AT, vec3(0, 1, 0));
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.fog_density = 0.0f;
    scene.ambient = (Color){ 0.1f, 0.1f, 0.12f, 1.0f };
    shape_box(d, STAR_AT, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(STAR_HALF, STAR_HALF, STAR_HALF),
              (Paint){ STAR_COLOR, 1.0f });
    Depth3Points cloud = kepler_cloud3_points(&g_cloud);
    cloud.count = g_cloud.count > 0 ? g_cloud.count : BODIES;   /* (headless: the set as it would be) */
    cloud.offset = STAR_AT;
    cloud.scale = SCALE;
    cloud.min_pixels = LEAST_PIXELS;
    (void)depth3_points(d, &cloud);
    Depth3Points lines = kepler_lines3_points(orbits);
    lines.offset = STAR_AT;
    lines.scale = SCALE;
    lines.min_pixels = kepler_lines3_half_pixels(LINE_ANGLE, GAME_WIDTH, scene.fov_x);
    (void)depth3_points(d, &lines);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabKeplerCloud *s, Renderer *r, const Depth3 *d)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char first[200];   /* a small buffer on the stack; SDL_snprintf never writes past its size */
    if (d == NULL) {
        SDL_snprintf(first, sizeof first, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else {
        SDL_snprintf(first, sizeof first, "DAY %.0f  %u BODIES, %u REFUSED (E >= %.2f)  SLOPE %.1f  GPU/DOUBLE %s %.1e A", s->days,
                     (unsigned)g_cloud.count, (unsigned)g_cloud.rejected, (double)KEPLER_CLOUD3_MAX_E,
                     (double)SLOPES[s->slope], g_checked ? "WITHIN" : "UNCHECKED", g_check.place_error);
    }
    lab_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "FIRE: PACE OF TIME   ALT: LIGHT LAW   LEFT/RIGHT: CIRCLE   UP/DOWN: NEARER / FARTHER",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_kepler_cloud_draw(const LabKeplerCloud *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        if (!g_made) make_gpu(d, s->slope);
        KeplerCloud3Look look;
        make_look(s->slope, &look);
        kepler_cloud3_set_look(&g_cloud, &look);   /* (the same look: nothing to do) */
        const double days = s->prev_days + (s->days - s->prev_days) * (double)alpha;
        /* Before depth3_begin: the dispatch, only when the date (or the look) moved. */
        (void)kepler_cloud3_place(&g_cloud, renderer_frame_commands(r), days);
        draw_world(s, d, r, &g_lines, alpha, time);
    }
    draw_hud(s, r, d);
}

static void lab_kepler_cloud_bot(const LabKeplerCloud *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1800;   /* every 30 s: */
    in->axis[AXIS_MOVE_Y] = (t >= 240 && t < 360) ? -1.0f : (t >= 900 && t < 1020) ? 1.0f : 0.0f;
    in->axis[AXIS_MOVE_X] = (t >= 540 && t < 780) ? 0.5f : 0.0f;
    in->down[ACTION_FIRE] = (t >= 120 && t < 123) || (t >= 1200 && t < 1203);   /* 200, then 2,000 days a second */
    in->down[ACTION_ALT] = (t >= 1320 && t < 1323);                              /* the true law */
}

/* KEPLER CLOUD: the levels and the date after the bot's thirty seconds; the
 * bodies (the belt between the bands' distances, the swarms on the fifth
 * orbit, the comets refused, and every one placed where the double
 * reference puts it); and a frame on a collecting pass holding the two sets
 * (the cloud's spots, the orbits' lines), as built. */
static void lab_kepler_cloud_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("kepler_cloud"), 1, 1800);
    const LabKeplerCloud *s = LAB_AS(LabKeplerCloud, &run.state);
    CHECK(s->switches == 3 && s->pace == 3 && s->slope == 1);
    /* 2 s at 20 days a second, 18 s at 200, 10 s at 2,000: to a tick (33 days at the last pace). */
    CHECK(SDL_fabs(s->days - (DATE_START + 40.0 + 3600.0 + 20000.0)) < 40.0);
    Uint32 refused = 0;
    for (Uint32 i = 0; i < BODIES; i += 101) {
        const KeplerBody3 b = body_of(i);
        refused += kepler_cloud3_body_ok(&b) ? 0u : 1u;
        const DVec3 at = kepler_cloud3_place_cpu(&b, DATE_START);
        const double r = dvec3_length(at);
        if (i < TROJANS) CHECK(r > 4.0 && r < 6.5);
        else if (i < BODIES - COMETS) CHECK(r > 1.5 && r < 4.5);
    }
    CHECK(refused == 1);   /* of every 101st body, one (199,980) is among the last COMETS */
    for (Uint32 i = BODIES - COMETS; i < BODIES; i++) {
        const KeplerBody3 comet = body_of(i);
        CHECK(!kepler_cloud3_body_ok(&comet));
    }
    static Depth3Vertex verts[4096];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 4096);
    static KeplerLines3 lines;
    REQUIRE(kepler_lines3_init(&lines, &d, PLANETS, ORBIT_SEGMENTS));
    for (int i = 0; i < PLANETS; i++) {
        const KeplerAxes ax = planet_axes(i);
        CHECK(kepler_lines3_set(&lines, (Uint32)i, &ax, ORBIT_LINE));
    }
    (void)kepler_lines3_upload(&lines, &d);
    CHECK(lines.count == PLANETS && lines.buffer == NULL);
    draw_world(s, &d, NULL, &lines, 1.0f, 0.0f);
    const Depth3Points *list = depth3_point_sets(&d);
    CHECK(d.points_count == 2 && list != NULL);
    CHECK(list != NULL && list[0].count == BODIES && list[0].strip == 0);
    CHECK(list != NULL && list[1].strip == ORBIT_SEGMENTS && list[1].closed && list[1].count == PLANETS * ORBIT_SEGMENTS);
    kepler_lines3_release(&lines, &d);
    depth3_shutdown(&d);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(kepler_cloud, LabKeplerCloud, "KEPLER CLOUD",
           "200,000 BODIES PLACED ON THEIR ORBITS BY THE GPU. FIRE: PACE  ALT: LIGHT LAW", "lit", lab_kepler_cloud_check);
