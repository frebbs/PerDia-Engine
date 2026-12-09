/* =============================================================================
 * game/lab_points.c: the POINTS lab, a galaxy of 400,000 stars drawn from one GPU buffer
 *
 * The lab of render3d/depth3d_points.h: POINT SETS. Four hundred thousand
 * points (a bulge, a disc with two spiral arms, a halo) are worked out once
 * on the CPU, copied into one buffer on the GPU, and drawn every frame with
 * ONE call that lists nothing: the vertex shader reads each point from the
 * buffer by its number. A retained mesh's copies stop at 32,768 a frame;
 * this is twelve times that and costs the CPU nothing per frame.
 *
 * A dark BLOCK stands in the disc: the points behind it are hidden (they are
 * depth-tested) and those in front are added over it. The camera circles by
 * itself.
 *
 * FIRE: the next brightness (x 0.5, 1, 2, 4). ALT: the least size a point
 * is drawn at (0.5, 0.75, 1.5, 3 pixels): larger makes the far stars soft
 * discs of the same light, smaller makes them sharp. MOVE left and right:
 * circle faster either way. MOVE up and down: nearer and farther, down to
 * inside the disc.
 *
 * Two parts:
 *   the RULES (start, update): the camera's angle and distance, the two
 *     levels. Pure.
 *   the DRAW: the block as lit faces, then the set (depth3_points), its
 *     buffer made and filled by the first frame with a GPU (a file-scope
 *     static, released by the labs' GPU shutdown through
 *     lab_gpu_on_release). The points come from star_point, plain
 *     arithmetic on the point's number, which the self-check reads too.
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
#include "render3d/depth3d_points.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabPoints {
    float angle, prev_angle;   /* the camera's place round the galaxy, radians (prev_: last tick's, for a smooth draw) */
    float dist, prev_dist;     /* its distance from the middle, metres */
    int   bright;              /* which of LEVELS the brightness is */
    int   least;               /* which of LEVELS the least size is */
    float least_dist;          /* the nearest the camera has been (the tests read it) */
    int   switches;            /* how many times FIRE or ALT changed a level (the tests read it) */
} LabPoints;

/* Starts the lab: the camera at its usual distance, both levels at their second. */
static void lab_points_start(LabPoints *s, Uint64 seed);

/* One tick: the camera circles and moves in or out; FIRE and ALT step the levels. */
static void lab_points_update(LabPoints *s, const LabTick *t);

/* The block and the stars through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_points_draw(const LabPoints *s, Renderer *r, float alpha, float time);

/* Taps FIRE and ALT now and then, and flies into the disc and out again. */
static void lab_points_bot(const LabPoints *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
enum { STARS = 400000, BULGE = 60000, HALO = 20000 };   /* the first BULGE points, then the disc, the last HALO the halo */
static const Vec3  GALAXY_AT   = { 0.0f, 3.0f, 0.0f };
static const float DISC_RADIUS = 9.0f;      /* where the disc's stars thin out */
static const float DISC_THICK  = 0.18f;
static const float BULGE_SIZE  = 0.9f;
static const float HALO_SIZE   = 14.0f;
static const float ARM_TWIST   = 2.6f;      /* radians an arm winds from the middle to the rim */
static const float STAR_RADIUS = 0.014f;    /* a star's own radius, metres (most are drawn at the least size) */
static const Vec3  BALL_AT     = { 3.2f, 3.0f, 1.2f };
static const float BALL_RADIUS = 0.7f;
static const float EYE_LIFT    = 0.42f;     /* the eye's height above the disc, as a share of its distance */
static const float DIST_START  = 17.0f;
static const float DIST_MIN    = 1.5f;      /* inside the disc */
static const float DIST_MAX    = 30.0f;
static const float DIST_RATE   = 6.0f;      /* metres a second at a full push */
static const float ORBIT_RATE  = 0.12f;     /* radians a second by itself ... */
static const float TURN_RATE   = 0.9f;      /* ... and added at a full push */
#define LEVELS 4
static const float BRIGHT[LEVELS] = { 0.5f, 1.0f, 2.0f, 4.0f };
static const float LEAST[LEVELS]  = { 0.5f, 0.75f, 1.5f, 3.0f };
static const int   LEVEL_START = 1;
static const float MOST_PIXELS = 24.0f;     /* the largest a star is drawn: flying through the disc stays a field of stars */
static const float SKY_HALF    = 900.0f;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;

/* Colours: art direction, so they stay in code. */
static const Color OLD_STAR   = { 1.6f, 1.15f, 0.65f, 1.0f };   /* the bulge and the halo: old, warm */
static const Color YOUNG_STAR = { 0.55f, 0.8f, 1.9f, 1.0f };    /* the arms: young, blue */
static const Color KNOT_STAR  = { 2.4f, 0.5f, 0.9f, 1.0f };     /* glowing gas where stars are born: pink */
static const Color BALL_COLOR = { 0.20f, 0.21f, 0.24f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_points_start(LabPoints *s, Uint64 seed)
{
    (void)seed;   /* no randomness here: the stars come from their numbers */
    s->angle = s->prev_angle = 0.0f;
    s->dist = s->prev_dist = s->least_dist = DIST_START;
    s->bright = s->least = LEVEL_START;
}

static void lab_points_update(LabPoints *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_angle = s->angle;
    s->prev_dist = s->dist;
    s->angle += (ORBIT_RATE + in->axis[AXIS_MOVE_X] * TURN_RATE) * t->dt;
    /* MOVE up (negative) brings the camera nearer. */
    s->dist = SDL_clamp(s->dist + in->axis[AXIS_MOVE_Y] * DIST_RATE * t->dt, DIST_MIN, DIST_MAX);
    s->least_dist = SDL_min(s->least_dist, s->dist);
    if (input_pressed(in, ACTION_FIRE)) {
        s->bright = (s->bright + 1) % LEVELS;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->bright, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->least = (s->least + 1) % LEVELS;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->least + LEVELS, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The stars (pure: the self-check reads them too) --------------------------- */

/* A number from 0 to 1 made from 'i' and 'salt' (a hash: the same every run,
 * no state; multiply, shift and fold until the bits are well mixed). */
static float hash01(Uint32 i, Uint32 salt)
{
    Uint32 h = i * 747796405u + salt * 2891336453u + 1u;
    h = ((h >> ((h >> 28) + 4u)) ^ h) * 277803737u;
    h ^= h >> 22;
    return (float)(h >> 8) / 16777216.0f;
}

/* About normal (mean 0, deviation 1): four even numbers added and scaled. */
static float hash_normal(Uint32 i, Uint32 salt)
{
    const float sum = hash01(i, salt) + hash01(i, salt + 1u) + hash01(i, salt + 2u) + hash01(i, salt + 3u);
    return (sum - 2.0f) * 1.7320508f;   /* four of variance 1/12: times sqrt(3) */
}

/* Star 'i' of the galaxy, round the origin: the bulge (a warm ball), the
 * disc (thin, its stars gathered along two arms that wind outward, blue
 * with pink knots) or the halo (sparse, warm, all round). */
static Depth3Point star_point(Uint32 i)
{
    Depth3Point p;
    Color c = OLD_STAR;
    float size = STAR_RADIUS;
    if (i < BULGE) {
        p.x = hash_normal(i, 10) * BULGE_SIZE;
        p.y = hash_normal(i, 20) * BULGE_SIZE * 0.7f;
        p.z = hash_normal(i, 30) * BULGE_SIZE;
    } else if (i >= STARS - HALO) {
        p.x = hash_normal(i, 10) * HALO_SIZE * 0.5f;
        p.y = hash_normal(i, 20) * HALO_SIZE * 0.5f;
        p.z = hash_normal(i, 30) * HALO_SIZE * 0.5f;
    } else {
        /* An exponential disc: -ln(u) is a radius drawn from e^(-r). */
        const float rad = SDL_min(-SDL_logf(1.0f - 0.98f * hash01(i, 40)) * DISC_RADIUS * 0.3f, DISC_RADIUS * 1.4f);
        const float arm = (i & 1u) != 0 ? SDL_PI_F : 0.0f;                       /* which of the two arms */
        const float spread = hash_normal(i, 50) * (0.35f + 0.25f * hash01(i, 60));  /* how far off its arm, radians */
        const float a = arm + ARM_TWIST * rad / DISC_RADIUS * 2.0f + spread;
        p.x = SDL_cosf(a) * rad;
        p.y = hash_normal(i, 70) * DISC_THICK;
        p.z = SDL_sinf(a) * rad;
        const float on_arm = SDL_expf(-spread * spread * 6.0f);   /* 1 on the arm's middle, 0 between arms */
        c = (Color){ OLD_STAR.r + (YOUNG_STAR.r - OLD_STAR.r) * on_arm, OLD_STAR.g + (YOUNG_STAR.g - OLD_STAR.g) * on_arm,
                     OLD_STAR.b + (YOUNG_STAR.b - OLD_STAR.b) * on_arm, 1.0f };
        if (on_arm > 0.8f && hash01(i, 80) < 0.03f) {   /* a knot of glowing gas: bigger, pink */
            c = KNOT_STAR;
            size *= 3.0f;
        }
    }
    /* Many faint, a few bright; the bulge's stars are crowded, so each is fainter. */
    const float lum = (0.06f + 0.9f * hash01(i, 90) * hash01(i, 91) * hash01(i, 92)) * (i < BULGE ? 0.35f : 1.0f);
    p.radius = size * (0.7f + 0.6f * hash01(i, 95));
    p.r = c.r;
    p.g = c.g;
    p.b = c.b;
    p.a = lum;
    return p;
}

/* ---- The draw side: the buffer --------------------------------------------------- */

static SDL_GPUBuffer *g_stars;   /* OWNED by this file: made by the first frame with a GPU */
static Depth3        *g_pass;    /* BORROWED: the pass it was made on (to release it on) */
static bool           g_made;    /* tried already (a failure is not tried again every frame) */

/* The GPU release (lab_gpu_on_release): the buffer, then everything forgotten. */
static void release_stars(void)
{
    depth3_points_buffer_release(g_pass, g_stars);
    g_stars = NULL;
    g_pass = NULL;
    g_made = false;
}

/* Makes and fills the buffer once: STARS points worked out into a block
 * allocated for the copy (12.8 MB: too big for the stack) and freed after it. */
static void make_stars(Depth3 *d)
{
    g_made = true;
    g_pass = d;
    (void)lab_gpu_on_release(release_stars);
    g_stars = depth3_points_buffer_create(d, STARS);
    Depth3Point *points = SDL_malloc((size_t)STARS * sizeof *points);
    if (g_stars != NULL && points != NULL) {
        for (Uint32 i = 0; i < STARS; i++) points[i] = star_point(i);
        if (!depth3_points_upload(d, g_stars, STARS, points)) SDL_Log("lab points: the stars could not be copied");
    }
    SDL_free(points);
}

/* ---- The draw side: the world -------------------------------------------------- */

/* The set this frame: every star, placed at the galaxy's middle (the buffer
 * is NULL on a pass with no GPU: a collecting pass keeps the set all the same). */
static Depth3Points star_set(const LabPoints *s)
{
    return (Depth3Points){ .buffer = g_stars, .count = STARS, .offset = GALAXY_AT, .brightness = BRIGHT[s->bright],
                           .min_pixels = LEAST[s->least], .max_pixels = MOST_PIXELS };
}

/* The block and the stars, between depth3_begin and depth3_end (on the labs'
 * pass, or a collecting one in the self-check). */
static void draw_world(const LabPoints *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const float angle = s->prev_angle + (s->angle - s->prev_angle) * alpha;
    const float dist = s->prev_dist + (s->dist - s->prev_dist) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const Vec3 eye = vec3(GALAXY_AT.x + SDL_sinf(angle) * dist, GALAXY_AT.y + dist * EYE_LIFT, GALAXY_AT.z - SDL_cosf(angle) * dist);
    depth3_look_at(&scene, eye, GALAXY_AT, vec3(0, 1, 0));
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.fog_density = 0.0f;
    scene.sun = (Color){ 0.5f, 0.48f, 0.45f, 1.0f };
    scene.ambient = (Color){ 0.10f, 0.11f, 0.14f, 1.0f };
    /* A solid: it hides the stars behind it. */
    shape_box(d, BALL_AT, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(BALL_RADIUS, BALL_RADIUS, BALL_RADIUS), (Paint){ BALL_COLOR, 0.0f });
    const Depth3Points set = star_set(s);
    (void)depth3_points(d, &set);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabPoints *s, Renderer *r, const Depth3 *d)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char first[160];   /* a small buffer on the stack; SDL_snprintf never writes past its size */
    if (d == NULL) {
        SDL_snprintf(first, sizeof first, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else {
        SDL_snprintf(first, sizeof first, "%d POINTS FROM ONE GPU BUFFER, ONE DRAW CALL. BRIGHTNESS X%.1f  LEAST SIZE %.2f PIXELS", STARS,
                     (double)BRIGHT[s->bright], (double)LEAST[s->least]);
    }
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "FIRE: BRIGHTNESS   ALT: LEAST SIZE   LEFT/RIGHT: CIRCLE   UP/DOWN: NEARER / FARTHER",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_points_draw(const LabPoints *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        if (!g_made) make_stars(d);
        draw_world(s, d, r, alpha, time);
    }
    draw_hud(s, r, d);           /* after depth3_end: the 3D picture is under it */
}

static void lab_points_bot(const LabPoints *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1800;   /* every 30 s: */
    /* In from 17 m to inside the disc (2.5 s at 6 m/s from 4 s on), a look round, out again as far (from 14 s). */
    in->axis[AXIS_MOVE_Y] = (t >= 240 && t < 390) ? -1.0f : (t >= 840 && t < 990) ? 1.0f : 0.0f;
    in->axis[AXIS_MOVE_X] = (t >= 540 && t < 780) ? 0.5f : 0.0f;
    in->down[ACTION_FIRE] = (t >= 120 && t < 123) || (t >= 1200 && t < 1203);   /* x2, then x4 */
    in->down[ACTION_ALT] = (t >= 1320 && t < 1323);                              /* least size 1.5 */
}

/* POINTS: the levels and the camera from the start and after the bot's
 * thirty seconds; the stars (the bulge near the middle, the disc thin, a
 * light and a radius for every one); and a frame drawn on a collecting
 * pass holding the one set, as built. */
static void lab_points_check(void)
{
    LabPoints fresh;
    SDL_memset(&fresh, 0, sizeof fresh);
    lab_points_start(&fresh, 1);
    CHECK(fresh.bright == LEVEL_START && fresh.least == LEVEL_START && fresh.dist == DIST_START);
    static LabRun run;
    run_lab(&run, lab_find("points"), 1, 1800);
    const LabPoints *s = LAB_AS(LabPoints, &run.state);
    CHECK(s->switches == 3 && s->bright == 3 && s->least == 2);
    CHECK(s->least_dist < DISC_RADIUS && SDL_fabsf(s->dist - DIST_START) < 0.1f);   /* it went inside and came back */
    double bulge_r = 0.0, disc_y = 0.0, disc_r = 0.0;
    bool all_lit = true;
    for (Uint32 i = 0; i < STARS; i += 97) {
        const Depth3Point p = star_point(i);
        const double rad = SDL_sqrt((double)p.x * p.x + (double)p.z * p.z);
        all_lit = all_lit && p.radius > 0.0f && p.a > 0.0f && p.r > 0.0f;
        if (i < BULGE) bulge_r = SDL_max(bulge_r, rad);
        else if (i < STARS - HALO) {
            disc_y = SDL_max(disc_y, (double)SDL_fabsf(p.y));
            disc_r = SDL_max(disc_r, rad);
        }
    }
    CHECK(all_lit);
    CHECK(bulge_r < 6.0 * (double)BULGE_SIZE);                           /* the bulge: a ball in the middle */
    CHECK(disc_y < 6.0 * (double)DISC_THICK && disc_r > (double)DISC_RADIUS && disc_r <= 1.4 * (double)DISC_RADIUS + 1e-3);
    static Depth3Vertex verts[4096];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 4096);
    draw_world(s, &d, NULL, 1.0f, 0.0f);
    const Depth3Points *list = depth3_point_sets(&d);
    CHECK(d.points_count == 1 && list != NULL && d.count > 0);   /* the set, and the block's faces */
    CHECK(list != NULL && list[0].count == STARS && list[0].brightness == BRIGHT[3] && list[0].min_pixels == LEAST[2]);
    depth3_shutdown(&d);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(points, LabPoints, "POINTS", "400,000 STARS DRAWN FROM ONE GPU BUFFER. FIRE: BRIGHTER  ALT: LEAST SIZE", "lit", lab_points_check);
