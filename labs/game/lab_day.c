/* =============================================================================
 * game/lab_day.c: the DAY lab, a day clock that runs a day in a minute and
 * lights the scene by the hour
 *
 * What it shows: systems/dayclock.h (the time of day as whole numbers, its
 * named hours raised once as they pass), systems/daylight.h (the sun's arc,
 * the moon and its phase, the sky's colours, the ambient light and the
 * daylight, keyed by the sun's height) and systems/daylight3d.h (all of it
 * written into the lit pass's scene in one call). A field with a house, a
 * few trees and three street lamps, seen looking east: the sun rises in
 * front at 06:00, stands to the right (south) at noon, and sets behind at
 * 18:00, lighting the house's near side orange. The street lamps come on
 * at DUSK and go off at DAWN (the clock's events, through systems/lamps3d.h),
 * and the windows glow by the daylight (1 - daylight). A waning moon rises
 * in front late in the evening, its phase drawn by the sun's direction.
 *   FIRE:   pause and run the clock.
 *   ALT:    sleep to the next named hour (dawn, noon, dusk, midnight): one
 *           step of the clock, raising every hour it passes on the way.
 *   MOVE:   left and right scrub the clock back and forward (back is a
 *           jump: nothing is raised; forward passes the hours).
 *   LOOK:   turn the view.
 * The readout gives the clock, the daylight, the sun's height, the moon's
 * phase, the exposure the hour asks for, and the last named hours raised.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "systems/dayclock.h"
#include "systems/daylight.h"
#include "systems/daylight3d.h"
#include "systems/lamps3d.h"
#include "game/labs_gpu.h"
#include "game/labs_run.h"

enum {
    DAY_LOG = 6,      /* named hours the readout lists */
    LAMP_COUNT = 3,
};

typedef struct LabDay {
    DayClock clock;
    Lamps3   lamps;
    bool     paused;                 /* FIRE */
    float    yaw, prev_yaw;          /* the view's turn from looking east, radians */
    int      raised[DAY_EVENTS_MAX]; /* how many times each named hour was raised */
    int      log_event[DAY_LOG];     /* the last ones raised, newest at [(log_total - 1) % DAY_LOG] */
    Uint64   log_day[DAY_LOG];
    Uint32   log_tick[DAY_LOG];
    int      log_total;
    int      presses;                /* FIRE and ALT presses (the check reads them) */
} LabDay;

/* Starts the lab at 00:00 of day 0, running, the lamps on (it is night). */
static void lab_day_start(LabDay *s, Uint64 seed);

/* One tick: the keys, the clock's step and what its events switch. */
static void lab_day_update(LabDay *s, const LabTick *t);

/* The field, the house, the lamps under the hour's light; the readout. */
static void lab_day_draw(const LabDay *s, Renderer *r, float alpha, float time);

/* Leaves the clock alone for the first day (the pictures' hours), then sleeps through the named hours, scrubs and pauses. */
static void lab_day_bot(const LabDay *s, Input *in, Uint64 tick);

static const double DAY_SECONDS = 60.0;      /* a day in a minute: 2.5 s an hour */
static const int    SCRUB_TICKS = 40;        /* clock ticks a tick of a full push on MOVE (40 times as fast) */
static const float  TURN_RATE   = 0.8f;      /* radians a second at a full push on LOOK */
static const float  YAW_MAX     = 1.6f;
static const float  VIEW_YAW    = 0.5f * SDL_PI_F;   /* looking east (+x) */
static const float  VIEW_PITCH  = -0.12f;    /* a little up: more sky */
static const Vec3   EYE         = { -16.0f, 2.2f, -2.0f };
static const float  FIELD_HALF  = 300.0f;
static const float  MOON_PHASE  = 0.525f;    /* just past full at 00:00 of day 0: on the next night it rises in front before midnight */
static const float  LAMP_REACH  = 10.0f;
static const float  LAMP_FADE   = 1.2f;      /* seconds the lamps take to come on */
static const Color  LAMP_LIGHT  = { 1.0f, 0.62f, 0.32f, 1.0f };
static const Color  GRASS       = { 0.26f, 0.38f, 0.17f, 1.0f };
static const Color  PATH        = { 0.55f, 0.5f, 0.42f, 1.0f };
static const Color  WALL        = { 0.82f, 0.78f, 0.7f, 1.0f };
static const Color  ROOF        = { 0.55f, 0.22f, 0.16f, 1.0f };
static const Color  WINDOW      = { 1.0f, 0.75f, 0.42f, 1.0f };
static const Color  TRUNK       = { 0.35f, 0.25f, 0.17f, 1.0f };
static const Color  LEAVES      = { 0.17f, 0.33f, 0.14f, 1.0f };
static const Color  POST        = { 0.2f, 0.21f, 0.23f, 1.0f };
static const Color  HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color  HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color  HUD_PANEL   = { 0.0f, 0.0f, 0.0f, 0.55f };
static const Vec3   LAMPS_AT[LAMP_COUNT] = { { -6.0f, 3.6f, -5.0f }, { 4.0f, 3.6f, -5.0f }, { 14.0f, 3.6f, -5.0f } };
static const Uint64 BOT_FREE    = 3720;      /* the bot touches nothing for a day and two seconds */
static const char *const EVENT_NAMES[DAY_EVENT_FIRST_GAME] = { "MIDNIGHT", "DAWN", "NOON", "DUSK" };

/* ---- The rules ------------------------------------------------------------- */

/* Every lamp on or off (they fade there). */
static void switch_lamps(LabDay *s, bool on)
{
    for (int i = 0; i < LAMP_COUNT; i++) lamps3_set(&s->lamps, i, on);
}

static void lab_day_start(LabDay *s, Uint64 seed)
{
    (void)seed;   /* no randomness: the day is the clock's */
    day_clock_init(&s->clock, day_clock_ticks_for(DAY_SECONDS));
    lamps3_init(&s->lamps);
    for (int i = 0; i < LAMP_COUNT; i++) {
        const Depth3Lamp lamp = { .light = { LAMPS_AT[i], LAMP_REACH, LAMP_LIGHT } };
        const int k = lamps3_add(&s->lamps, &lamp, true);
        if (k >= 0) s->lamps.items[k].fade = LAMP_FADE;
    }
}

/* What the clock's step raised: counted, listed, and the lamps switched. */
static void take_events(LabDay *s, const DayEvents *ev)
{
    for (int i = 0; i < ev->count; i++) {
        const int e = ev->order[i];
        s->raised[e] += (int)ev->passes[i];
        const int at = s->log_total % DAY_LOG;
        s->log_event[at] = e;
        s->log_day[at] = s->clock.day;
        s->log_tick[at] = s->clock.event_tick[e];
        s->log_total++;
        if (e == DAY_EVENT_DUSK) switch_lamps(s, true);
        if (e == DAY_EVENT_DAWN) switch_lamps(s, false);
    }
}

/* The named hour after the clock's hour, in the order dawn, noon, dusk, midnight. */
static double next_named_hour(const DayClock *c)
{
    const double hour = day_clock_hour(c);
    static const double HOURS[] = { 6.0, 12.0, 18.0, 24.0 };
    for (size_t i = 0; i < SDL_arraysize(HOURS); i++) {
        if (HOURS[i] > hour + 1e-9) return HOURS[i];
    }
    return 6.0;
}

static void lab_day_update(LabDay *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->yaw = SDL_clamp(s->yaw + in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt, -YAW_MAX, YAW_MAX);
    DayEvents ev;
    if (input_pressed(in, ACTION_FIRE)) {
        s->paused = !s->paused;
        s->presses++;
    }
    s->clock.rate = s->paused ? 0u : 1u;
    if (input_pressed(in, ACTION_ALT)) {
        s->presses++;
        (void)day_clock_skip_to(&s->clock, next_named_hour(&s->clock), false, &ev);
        take_events(s, &ev);
    }
    const int scrub = (int)SDL_roundf(in->move_x * (float)SCRUB_TICKS);
    if (scrub > 0) {
        day_clock_advance(&s->clock, (Uint64)scrub, &ev);   /* forward: the hours on the way are raised */
        take_events(s, &ev);
    } else if (scrub < 0) {
        /* Back: a jump to the earlier tick (nothing raised), never before day 0. */
        const Uint64 per = s->clock.ticks_per_day;
        Uint64 total = s->clock.day * per + s->clock.tick;
        total = total > (Uint64)-scrub ? total - (Uint64)-scrub : 0;
        s->clock.day = total / per;
        s->clock.tick = (Uint32)(total % per);
        /* A jump raises nothing: the lamps are put as the hour says. */
        switch_lamps(s, s->clock.tick < s->clock.event_tick[DAY_EVENT_DAWN] ||
                            s->clock.tick >= s->clock.event_tick[DAY_EVENT_DUSK]);
    }
    day_clock_step(&s->clock, &ev);
    take_events(s, &ev);
    lamps3_tick(&s->lamps, t->dt);
}

/* ---- The draw side ---------------------------------------------------------- */

static void quad(Depth3 *d, Vec3 a, Vec3 b, Vec3 c, Vec3 e, Vec3 n, Color albedo, float glow, Depth3Pattern pattern)
{
    const Vec3 q[4] = { a, b, c, e };
    depth3_polygon(d, q, 4, n, albedo, glow, pattern);
}

/* An upright box of half-size 'h' round 'c'. */
static void box(Depth3 *d, Vec3 c, Vec3 h, Color albedo, Depth3Pattern pattern)
{
    static const Vec3 NORMALS[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    static const float SU[4] = { -1, 1, 1, -1 }, SV[4] = { -1, -1, 1, 1 };
    for (int f = 0; f < 6; f++) {
        const Vec3 n = NORMALS[f];
        const Vec3 u = n.y != 0.0f ? vec3(1, 0, 0) : vec3(0, 1, 0);
        const Vec3 v = vec3_cross(n, u);
        Vec3 q[4];
        for (int k = 0; k < 4; k++) {
            const Vec3 o = vec3_add(n, vec3_add(vec3_scale(u, SU[k]), vec3_scale(v, SV[k])));
            q[k] = vec3_add(c, vec3(o.x * h.x, o.y * h.y, o.z * h.z));
        }
        depth3_polygon(d, q, 4, n, albedo, 0.0f, pattern);
    }
}

/* The house: walls 8 x 6 m, 3 m high, a pitched roof along x, windows that
 * glow by the night ('glow'). */
static void draw_house(Depth3 *d, float glow)
{
    const Vec3 c = { 6.0f, 0.0f, 6.0f };
    const float hx = 4.0f, hz = 3.0f, wall = 3.0f, ridge = 5.0f;
    box(d, vec3(c.x, wall * 0.5f, c.z), vec3(hx, wall * 0.5f, hz), WALL, DEPTH3_PATTERN_PLAIN);
    /* The roof: two slopes and two gables. */
    const Vec3 r0 = vec3(c.x - hx - 0.3f, wall, c.z - hz - 0.4f), r1 = vec3(c.x + hx + 0.3f, wall, c.z - hz - 0.4f);
    const Vec3 r2 = vec3(c.x + hx + 0.3f, ridge, c.z), r3 = vec3(c.x - hx - 0.3f, ridge, c.z);
    const Vec3 r4 = vec3(c.x + hx + 0.3f, wall, c.z + hz + 0.4f), r5 = vec3(c.x - hx - 0.3f, wall, c.z + hz + 0.4f);
    quad(d, r0, r1, r2, r3, vec3_normalise(vec3(0.0f, hz + 0.4f, -(ridge - wall)), vec3(0, 1, 0)), ROOF, 0.0f,
         DEPTH3_PATTERN_PANELS);
    quad(d, r4, r5, r3, r2, vec3_normalise(vec3(0.0f, hz + 0.4f, ridge - wall), vec3(0, 1, 0)), ROOF, 0.0f,
         DEPTH3_PATTERN_PANELS);
    const Vec3 g0[3] = { vec3(c.x - hx, wall, c.z - hz), vec3(c.x - hx, wall, c.z + hz), vec3(c.x - hx, ridge, c.z) };
    const Vec3 g1[3] = { vec3(c.x + hx, wall, c.z + hz), vec3(c.x + hx, wall, c.z - hz), vec3(c.x + hx, ridge, c.z) };
    depth3_polygon(d, g0, 3, vec3(-1, 0, 0), WALL, 0.0f, DEPTH3_PATTERN_PLAIN);
    depth3_polygon(d, g1, 3, vec3(1, 0, 0), WALL, 0.0f, DEPTH3_PATTERN_PLAIN);
    /* Windows: two on the west wall (towards the eye), two on the south. */
    for (int i = 0; i < 2; i++) {
        const float z = c.z - 1.4f + 2.8f * (float)i, x = c.x - hx - 0.02f;
        quad(d, vec3(x, 1.0f, z - 0.5f), vec3(x, 1.0f, z + 0.5f), vec3(x, 2.1f, z + 0.5f), vec3(x, 2.1f, z - 0.5f),
             vec3(-1, 0, 0), WINDOW, glow, DEPTH3_PATTERN_GLASS);
        const float wx = c.x - 2.0f + 4.0f * (float)i, zs = c.z - hz - 0.02f;
        quad(d, vec3(wx - 0.6f, 1.0f, zs), vec3(wx + 0.6f, 1.0f, zs), vec3(wx + 0.6f, 2.1f, zs), vec3(wx - 0.6f, 2.1f, zs),
             vec3(0, 0, -1), WINDOW, glow, DEPTH3_PATTERN_GLASS);
    }
}

/* The field, a path, the trees and the lamps' posts and heads. */
static void draw_field(const LabDay *s, Depth3 *d, float alpha)
{
    const float h = FIELD_HALF;
    quad(d, vec3(-h, 0, -h), vec3(h, 0, -h), vec3(h, 0, h), vec3(-h, 0, h), vec3(0, 1, 0), GRASS, 0.0f, DEPTH3_PATTERN_SAND);
    quad(d, vec3(-40, 0.01f, -7), vec3(60, 0.01f, -7), vec3(60, 0.01f, -3.5f), vec3(-40, 0.01f, -3.5f), vec3(0, 1, 0), PATH,
         0.0f, DEPTH3_PATTERN_GRATING);
    static const Vec3 TREES[] = { { 20, 0, 9 }, { 26, 0, -14 }, { 34, 0, 4 }, { -4, 0, 14 }, { 44, 0, -4 }, { 16, 0, -16 } };
    for (size_t i = 0; i < SDL_arraysize(TREES); i++) {
        const Vec3 t = TREES[i];
        const float k = 0.8f + 0.1f * (float)(i % 3);
        box(d, vec3(t.x, 1.2f * k, t.z), vec3(0.25f, 1.2f * k, 0.25f), TRUNK, DEPTH3_PATTERN_PLAIN);
        box(d, vec3(t.x, 3.6f * k, t.z), vec3(1.6f * k, 1.4f * k, 1.6f * k), LEAVES, DEPTH3_PATTERN_ROCK);
    }
    for (int i = 0; i < LAMP_COUNT; i++) {
        const Vec3 at = LAMPS_AT[i];
        box(d, vec3(at.x, at.y * 0.5f, at.z), vec3(0.08f, at.y * 0.5f, 0.08f), POST, DEPTH3_PATTERN_PLAIN);
        const float on = lamps3_brightness(&s->lamps, i, alpha);
        const Vec3 q[4] = { vec3(at.x - 0.25f, at.y + 0.05f, at.z - 0.25f), vec3(at.x + 0.25f, at.y + 0.05f, at.z - 0.25f),
                            vec3(at.x + 0.25f, at.y + 0.05f, at.z + 0.25f), vec3(at.x - 0.25f, at.y + 0.05f, at.z + 0.25f) };
        depth3_polygon(d, q, 4, vec3(0, -1, 0), LAMP_LIGHT, 3.0f * on, DEPTH3_PATTERN_PLAIN);
    }
}

/* The hour's light (between this tick and the next: alpha). */
static void day_now(const LabDay *s, float alpha, DayLight *out)
{
    DayArc arc = day_arc_default();
    arc.moon_phase = MOON_PHASE;
    day_light(NULL, &arc, &s->clock, alpha, out);   /* NULL: the engine's day */
}

static void draw_world(const LabDay *s, Depth3 *d, Renderer *r, float alpha, float time, const DayLight *light)
{
    if (!depth3_begin(d, r)) return;
    /* The moon is drawn as the scene's planet: no rings round it. */
    Depth3Look look;
    depth3_look_default(&look);
    look.ring_inner = look.ring_outer = 0.0f;
    depth3_set_look(d, &look);
    draw_field(s, d, alpha);
    draw_house(d, (1.0f - light->daylight) * 1.5f);
    (void)lamps3_feed(&s->lamps, d, alpha);

    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    scene.view = basis3_from_yaw_pitch_roll(VIEW_YAW + yaw, VIEW_PITCH, 0.0f);
    scene.eye = EYE;
    scene.time = time;
    scene.fog_density = 0.004f;
    scene.lens = (Depth3Lens){ .exposure = DEPTH3_EXPOSURE_MANUAL };
    day3_apply(light, &scene, DAY3_ALL);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabDay *s, Renderer *r, const DayLight *light, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, 950.0f), (float)GAME_WIDTH, 150.0f, HUD_PANEL);
    char line[160], clock[32];
    snprintf(line, sizeof line, "%s%s  DAYLIGHT %.2f  SUN %+.0f DEG  MOON %.0f%%  EXPOSURE %+.1f EV  LAMPS %s",
             day_clock_text(&s->clock, clock, sizeof clock), s->paused ? " (PAUSED)" : "", (double)light->daylight,
             (double)(SDL_asinf(SDL_clamp(light->sun_height, -1.0f, 1.0f)) * 180.0f / SDL_PI_F),
             (double)(light->moon_lit * 100.0f), (double)light->ev, s->lamps.items[0].on ? "ON" : "OFF");
    lab_text(r, drawn ? line : "NO LIT PASS HERE (NO GPU)", vec2(40.0f, 900.0f), 22.0f, FONT_ALIGN_LEFT, HUD_TEXT);
    int len = snprintf(line, sizeof line, "RAISED:");
    for (int k = 0; k < DAY_LOG && k < s->log_total && len < (int)sizeof line - 32; k++) {
        const int at = (s->log_total - 1 - k) % DAY_LOG;
        const Uint32 minutes = (Uint32)((Uint64)s->log_tick[at] * 1440u / s->clock.ticks_per_day);
        const int e = s->log_event[at];
        len += snprintf(line + len, sizeof line - (size_t)len, "  %s D%llu %02u:%02u",
                        e < DAY_EVENT_FIRST_GAME ? EVENT_NAMES[e] : "HOUR", (unsigned long long)s->log_day[at],
                        (unsigned)(minutes / 60u), (unsigned)(minutes % 60u));
    }
    lab_text(r, line, vec2(40.0f, 936.0f), 20.0f, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "FIRE: PAUSE / RUN   ALT: SLEEP TO THE NEXT NAMED HOUR   MOVE: SCRUB   LOOK: TURN",
                   vec2(40.0f, 970.0f), 20.0f, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_day_draw(const LabDay *s, Renderer *r, float alpha, float time)
{
    DayLight light;
    day_now(s, alpha, &light);
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time, &light);
    draw_hud(s, r, &light, d != NULL);
}

static void lab_day_bot(const LabDay *s, Input *in, Uint64 tick)
{
    (void)s;
    if (tick < BOT_FREE) return;   /* a whole day untouched: the pictures are taken by the hour */
    const Uint64 t = tick - BOT_FREE;
    in->down[ACTION_ALT] = t % 300 < 3;                      /* sleep to the next named hour every 5 s */
    in->axis[AXIS_MOVE_X] = (t / 600) % 3 == 1 ? 0.5f : 0.0f; /* now and then scrub forward */
    in->down[ACTION_FIRE] = t % 1500 == 1400 || t % 1500 == 1460;   /* a short pause */
    in->axis[AXIS_LOOK_X] = SDL_sinf((float)t * 0.01f) * 0.3f;
}

/* ---- The self-check ------------------------------------------------------------- */

/* DAY: a day and a bit untouched raises each named hour once, in order, the
 * lamps off by day and on by night; the bot's sleeps then raise each again;
 * drawn on a collecting pass every hour of a day with nothing dropped. */
static void lab_day_check(void)
{
    static LabRun run;
    const Uint32 per = day_clock_ticks_for(DAY_SECONDS);
    run_lab(&run, lab_find("day"), 1, (int)per + 60);
    const LabDay *s = LAB_AS(LabDay, &run.state);
    CHECK(s->clock.day == 1 && s->clock.tick == 60);
    CHECK(s->raised[DAY_EVENT_MIDNIGHT] == 1 && s->raised[DAY_EVENT_DAWN] == 1 && s->raised[DAY_EVENT_NOON] == 1 &&
          s->raised[DAY_EVENT_DUSK] == 1 && s->log_total == 4);
    CHECK(s->log_event[0] == DAY_EVENT_DAWN && s->log_event[3] == DAY_EVENT_MIDNIGHT && s->lamps.items[0].on);
    static LabRun later;
    run_lab(&later, lab_find("day"), 1, (int)BOT_FREE + 1200);
    const LabDay *b = LAB_AS(LabDay, &later.state);
    CHECK(b->presses >= 4 && b->log_total >= 8);
    static Vertex buffer[8192];
    static Renderer r;
    static Depth3Vertex verts[4096];
    static Depth3 d;
    LabDay at = *s;
    for (int hour = 0; hour < 24; hour += 3) {
        day_clock_set(&at.clock, 0, (double)hour);
        DayLight light;
        day_now(&at, 0.0f, &light);
        renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
        (void)renderer_begin_frame(&r);
        depth3_begin_collect(&d, verts, SDL_arraysize(verts));
        draw_world(&at, &d, &r, 0.0f, 0.0f, &light);
        draw_hud(&at, &r, &light, true);
        CHECK(d.dropped == 0 && d.count > 0);
        depth3_shutdown(&d);
        renderer_end_frame(&r);
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(day, LabDay, "DAY", "A DAY CLOCK: THE SUN, THE SKY AND THE LAMPS BY THE HOUR. FIRE: PAUSE  ALT: SLEEP", "lit",
           lab_day_check);
