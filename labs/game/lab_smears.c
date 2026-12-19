/* =============================================================================
 * game/lab_smears.c: the SMEARS lab: fast movers drawn as streaks of light
 *
 * What it shows: render3d/smear3d.h. Six small bright bodies go round six
 * circles, each faster than the one inside it. A body that moves no more than
 * a few of its own widths between two frames is drawn PLAIN (glow3_point: a
 * little ball of light); one that moves farther would show a row of copies,
 * so it is drawn as a SMEAR: soft points of light along the path it really
 * took since the frame before, as a camera's open shutter would show it. The
 * slow inner bodies stay plain, the fast outer ones turn into arcs. FIRE
 * speeds every orbit up four times (more of them smear); the bot presses it
 * twice.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, nothing
 * from outside the LabTick in start or update. The state holds only the lab's
 * clock (the bodies' places are worked out from it), the speed switch and a
 * count.
 *
 * THE DRAW SIDE. A Smear3 is some 270 KB and owns a GPU buffer, so it is a
 * file-scope static (never in the state), made on the first frame with a lit
 * pass and released through lab_gpu_on_release. The smear's path runs from
 * the moment the frame before showed to the moment this frame shows
 * (Smear3Clock). The state is read-only in the draw, so the clock of the
 * frames is a static too: the draw notes the moment it shows (smear3_note)
 * and reads how long the interval is (smear3_span); a frame drawn twice with
 * the same moment, or a run with no GPU (the tests), has span 0 and every body
 * is plain.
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
#include "core/math.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/glow3d.h"
#include "render3d/smear3d.h"
#include "game/labs_gpu.h"

enum { BODIES = 6, PATH_POINTS = 48 };

typedef struct LabSmears {
    float clock, prev_clock;   /* the bodies' time, seconds: runs faster with the speed-up (drawn blended between) */
    bool  boosted;             /* FIRE: every orbit four times faster */
    int   toggles;             /* how many times FIRE switched it */
} LabSmears;

/* Starts the lab: the clock at zero, the orbits at their own speed. */
static void lab_smears_start(LabSmears *s, Uint64 seed);

/* One tick: the clock runs (four times faster boosted); FIRE switches the speed-up. */
static void lab_smears_update(LabSmears *s, const LabTick *t);

/* The orbits, each body plain or smeared by how far it moved since the frame before. */
static void lab_smears_draw(const LabSmears *s, Renderer *r, float alpha, float time);

/* Presses FIRE twice: the orbits speed up for a while, then slow down. */
static void lab_smears_bot(const LabSmears *s, Input *in, Uint64 tick);

/* The lab's numbers: world units, seconds and radians. */
static const float FIRST_RADIUS = 1.0f;     /* the innermost circle's radius */
static const float RADIUS_STEP  = 0.5f;     /* each next circle this much wider */
static const float FIRST_RATE   = 0.25f;    /* the innermost body's turn, radians a second */
static const float RATE_GROWTH  = 3.0f;     /* each next body this many times faster */
static const float BOOST        = 4.0f;     /* FIRE: the clock this many times faster */
static const float BODY_RADIUS  = 0.06f;    /* every body's radius */
static const float ORBIT_LINE   = 0.008f;
static const float EYE_HEIGHT   = 7.0f;
static const float EYE_BACK     = 7.0f;
static const float VIEW_FOV     = 0.9f;
static const float HELP_Y       = 1020.0f;
static const float HELP_SIZE    = 24.0f;
static const int   ORBIT_SEGS   = 64;
static const float MAX_SPAN     = 2.0f;     /* the longest interval a smear covers, seconds (a frame drawn long after the last) */

/* Colours: art direction, so they stay in code. Light is HDR (more than 1 glows). */
static const Color LIGHT = { 3.0f, 2.4f, 1.4f, 1.0f };
static const Color ORBIT_COLOUR = { 0.25f, 0.3f, 0.45f, 1.0f };
static const Color HELP_COLOUR  = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The pure parts ----------------------------------------------------------------- */

static float body_radius_of_orbit(int i)
{
    return FIRST_RADIUS + RADIUS_STEP * (float)i;
}

/* Body i's turn, radians a second of the lab's clock. */
static float body_rate(int i)
{
    return FIRST_RATE * SDL_powf(RATE_GROWTH, (float)i);
}

/* Where body 'i' is when the clock reads 'clock'. */
static Vec3 body_at(int i, float clock)
{
    const float a = body_rate(i) * clock + 1.1f * (float)i, r = body_radius_of_orbit(i);
    return vec3(SDL_cosf(a) * r, 0.0f, SDL_sinf(a) * r);
}

/* Body i's path over the last 'span' seconds up to 'clock' into 'out' (newest first): never more than one lap. */
static int body_path(int i, float clock, float span, Vec3 *out)
{
    const float lap = 2.0f * SDL_PI_F / body_rate(i);
    span = SDL_min(SDL_min(span, lap), MAX_SPAN);
    for (int k = 0; k < PATH_POINTS; k++) out[k] = body_at(i, clock - span * (float)k / (float)(PATH_POINTS - 1));
    return PATH_POINTS;
}

/* ---- The rules ---------------------------------------------------------------------- */

static void lab_smears_start(LabSmears *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    (void)s;      /* a zeroed state is the start */
}

static void lab_smears_update(LabSmears *s, const LabTick *t)
{
    s->prev_clock = s->clock;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->boosted = !s->boosted;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->toggles, (float)GAME_WIDTH * 0.5f);
    }
    s->clock += t->dt * (s->boosted ? BOOST : 1.0f);
}

/* ---- The draw side ------------------------------------------------------------------ */

static Smear3      g_smear;       /* about 270 KB: static; owns a GPU buffer, released through lab_gpu_on_release */
static Smear3Clock g_frames;      /* the moments the last two frames showed (the state is read-only in the draw) */
static Depth3     *g_pass;        /* BORROWED: the pass the buffer was made on */
static bool        g_made;        /* the release is registered */
static int         g_smeared;     /* bodies smeared in the last frame (the HUD) */

/* lab_gpu_on_release: the buffer, then the shared meshes, then everything forgotten. */
static void release_smear(void)
{
    smear3_release(&g_smear, g_pass);
    glow3_release();
    SDL_memset(&g_smear, 0, sizeof g_smear);   /* a memset: a 270 KB compound literal would sit on the stack */
    g_frames = (Smear3Clock){ 0 };
    g_pass = NULL;
    g_made = false;
}

static void draw_orbit(Depth3 *d, float radius)
{
    for (int k = 0; k < ORBIT_SEGS; k++) {
        const float a = 2.0f * SDL_PI_F * (float)k / (float)ORBIT_SEGS, b = 2.0f * SDL_PI_F * (float)(k + 1) / (float)ORBIT_SEGS;
        glow3_line(d, vec3(SDL_cosf(a) * radius, 0.0f, SDL_sinf(a) * radius), vec3(SDL_cosf(b) * radius, 0.0f, SDL_sinf(b) * radius),
                   ORBIT_LINE, ORBIT_COLOUR);
    }
}

/* The smears of the frame: each body's path since the frame before, made and sent (before the pass). Which
 * were smeared, in 'smeared'; false: the GPU refused, draw them all plain. */
static bool make_smears(Depth3 *d, float clock, double span_seconds, bool smeared[BODIES])
{
    Vec3 path[PATH_POINTS];
    smear3_begin(&g_smear, d);
    for (int i = 0; i < BODIES; i++) {
        smeared[i] = false;
        if (span_seconds <= 0.0) continue;
        const int n = body_path(i, clock, (float)span_seconds, path);
        smeared[i] = smear3_add(&g_smear, path, n, BODY_RADIUS, LIGHT, SMEAR3_FLOOR);
    }
    return smear3_send(&g_smear, d);
}

static void draw_world(const LabSmears *s, Depth3 *d, Renderer *r, float alpha)
{
    if (!glow3_ready(d)) return;
    if (!g_made) {
        g_made = true;
        g_pass = d;
        (void)lab_gpu_on_release(release_smear);
    }
    const float clock = lerpf(s->prev_clock, s->clock, alpha);
    smear3_note(&g_frames, (double)clock);
    bool smeared[BODIES];
    const bool sent = make_smears(d, clock, smear3_span(&g_frames, (double)clock), smeared);
    if (!depth3_begin(d, r)) return;
    g_smeared = 0;
    for (int i = 0; i < BODIES; i++) {
        draw_orbit(d, body_radius_of_orbit(i));
        if (sent && smeared[i]) g_smeared++;
        else glow3_point(d, body_at(i, clock), BODY_RADIUS, LIGHT);
    }
    smear3_draw(&g_smear, d);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    depth3_look_at(&scene, vec3(0.0f, EYE_HEIGHT, -EYE_BACK), vec3(0.0f, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f));
    scene.fov_x = VIEW_FOV;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.sky_box = 400.0f;
    scene.fog_density = 0.0f;
    scene.ambient = (Color){ 0.1f, 0.11f, 0.15f, 1.0f };
    depth3_end(d, r, &scene);
}

static void lab_smears_draw(const LabSmears *s, Renderer *r, float alpha, float time)
{
    (void)time;   /* the lab's own clock is in its state */
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    char line[96];   /* snprintf never writes past 'sizeof line' bytes */
    if (d != NULL) {
        draw_world(s, d, r, alpha);
        snprintf(line, sizeof line, "%d OF %d BODIES SMEARED   SPEED X%d", g_smeared, BODIES, s->boosted ? (int)BOOST : 1);
    } else {
        snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    }
    lab_text(r, line, vec2((float)GAME_WIDTH * 0.5f, HELP_Y - 40.0f), HELP_SIZE, FONT_ALIGN_CENTER, HELP_COLOUR);
    lab_text(r, "FIRE: SPEED THE ORBITS UP OR DOWN", vec2((float)GAME_WIDTH * 0.5f, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP_COLOUR);
}

static void lab_smears_bot(const LabSmears *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick >= 100 && tick < 103) || (tick >= 400 && tick < 403);
}

/* SMEARS: the two presses; a long path gives points and a short one none; by the lab's own numbers the
 * innermost body is plain and the outermost smeared in a frame at the tick rate. */
static void lab_smears_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("smears"), 1, LAB_TEST_TICKS);
    const LabSmears *s = LAB_AS(LabSmears, &run.state);
    CHECK(s->toggles == 2 && !s->boosted && s->clock > s->prev_clock);

    Vec3 line[2] = { vec3(0.0f, 0.0f, 0.0f), vec3(0.0f, 0.0f, 0.0f) };
    static Depth3Point out[SMEAR3_BODY_POINTS];
    line[1].x = smear3_plain_arc(BODY_RADIUS) * 4.0f;   /* a long path: four times what is drawn plain */
    CHECK(smear3_points(line, 2, BODY_RADIUS, LIGHT, SMEAR3_FLOOR, out, SMEAR3_BODY_POINTS) > 0);
    line[1].x = smear3_plain_arc(BODY_RADIUS) * 0.5f;   /* a short one */
    CHECK(smear3_points(line, 2, BODY_RADIUS, LIGHT, SMEAR3_FLOOR, out, SMEAR3_BODY_POINTS) == 0);

    Vec3 path[PATH_POINTS];
    const float frame = GAME_TICK_DT;
    int n = body_path(0, 10.0f, frame, path);
    CHECK(smear3_length(path, n) < smear3_plain_arc(BODY_RADIUS));
    n = body_path(BODIES - 1, 10.0f, frame, path);
    CHECK(smear3_length(path, n) > smear3_plain_arc(BODY_RADIUS));
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(smears, LabSmears, "SMEARS", "FAST BODIES DRAWN AS STREAKS OF LIGHT, SLOW ONES PLAIN. FIRE: SPEED UP", "lit", lab_smears_check);
