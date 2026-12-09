/* =============================================================================
 * game/lab_vast_scale.c: the VAST SCALE lab, a box of 1e23 m down to a planet
 *
 * The lab of render3d/vast3d.h and render3d/depth3d_vast.h: one camera and
 * one lit pass from a lattice of cubes 1e22 m apart (a box about 10 million
 * light years across), into the cube that holds a CLUSTER of 40,000 stars
 * (1.2e17 m across, four parsecs), into one of its stars and its four
 * PLANETS (orbits 0.4 to 1.5 AU, about 1e11 m), down to a planet 3e7 m away:
 * fifteen powers of ten, with nothing shaking and nothing popping.
 *
 * HOW IT IS DRAWN. Every place is a Vast3Pos (an anchor and an offset in
 * doubles); the camera keeps the logarithm of its distance; the lit pass is
 * handed everything relative to the eye in units of that distance. Four
 * point sets (render3d/depth3d_points.h), each in a frame of its own:
 *   the LATTICE      dotted cube edges, in a frame round the origin in units
 *                    of 1e21 m (a buffer made once);
 *   the CLUSTER      its stars in units of 1e15 m, in 157 CHUNKS of 256
 *                    neighbours, each round its own middle, with a table
 *                    of the chunks' offsets worked in doubles each frame
 *                    (a buffer made once; depth3_points.h, CHUNKS);
 *   the ORBITS       dotted rings round the star in AU (once);
 *   the NEAR SET     a few points worked out on the CPU every frame in doubles
 *                    and written relative to the eye: the cluster seen from
 *                    afar as one glow, the star as one of the cluster's, the
 *                    star close up, the planets.
 * The camera's target is moved onto the nearest of the world's ANCHORS (the
 * origin, the cluster's middle, the star) every tick, so a zoom at the
 * pointer from the whole box down to a planet keeps every digit.
 * Three SCALE LAYERS fade them: the BOX (the lattice and the glow, 3e22 m),
 * the CLUSTER (its stars, 1e17 m: it stays, round the eye, as one goes in)
 * and the SYSTEM (the star close up, its planets and orbits, 1e11 m).
 * Numbers TUNED for the screen, not the sky: the glow radii of the stars
 * (a star's own disc would be far below a pixel), the planets' brightness,
 * and the clock (two days a second).
 *
 * CONTROLS. FIRE: fly to the next stop (the box, the cube, the cluster, the
 * star, a planet, and round again). ALT (a right click): fly into what is
 * under the pointer, one level down from the view, or out to the box if
 * nothing is. The WHEEL (or a pinch): zoom at the pointer. W / S: zoom in and
 * out. A / D and the arrows: turn round the target.
 *
 * Two parts:
 *   the RULES (start, update): the camera, the stop, the clock. Pure.
 *   the DRAW: the four sets, their buffers made by the first frame with a GPU
 *     (file-scope statics, released through lab_gpu_on_release); the near
 *     set copied to the GPU every frame (eight points).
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
#include "render3d/depth3d_vast.h"
#include "render3d/vast3d.h"
#include "game/labs_gpu.h"

enum { STOP_BOX, STOP_CUBE, STOP_CLUSTER, STOP_STAR, STOP_PLANET, STOPS };
enum { LAYER_BOX, LAYER_CLUSTER, LAYER_SYSTEM, LAYERS };
enum { PLANETS = 4, FOLLOW_NONE = -1 };

typedef struct LabVast {
    Vast3Camera cam;
    int    stop;         /* the stop FIRE flew to last */
    int    follow;       /* the planet the camera rides with, or FOLLOW_NONE */
    double days;         /* the planets' clock */
    int    flights;      /* flights begun (the tests read it) */
    double least, most;  /* the nearest and farthest the camera has been, metres (the tests) */
} LabVast;

static void lab_vast_scale_start(LabVast *s, Uint64 seed);
static void lab_vast_scale_update(LabVast *s, const LabTick *t);
static void lab_vast_scale_draw(const LabVast *s, Renderer *r, float alpha, float time);
static void lab_vast_scale_bot(const LabVast *s, Input *in, Uint64 tick);

/* ---- The world's numbers: metres, seconds, radians ------------------------------- */

#define CELL         1.0e22    /* the lattice's spacing */
#define CUBE_HALF    3.0e21    /* half a cube's edge */
#define LATTICE_UNIT 1.0e21    /* the lattice buffer's unit */
#define CLUSTER_UNIT 1.0e15    /* the cluster buffer's unit */
#define PLUMMER      20.0      /* the cluster's Plummer radius, in its units (2e16 m) */
#define CLUSTER_CUT  80.0      /* no star farther than this from its middle, in its units */
#define AU           149597870700.0
#define GM_SUN       1.32712440018e20   /* m^3 / s^2 */
#define DAY          86400.0
#define DAYS_PER_SECOND 2.0               /* TUNED: the clock runs fast enough to see the planets move */
#define ZOOM_NOTCH   0.25                 /* a wheel notch: e^0.25, 28 % nearer */
#define ZOOM_KEY     2.0                  /* W / S: e^2 a second, 7.4 times nearer */
#define TURN_RATE    1.2f                 /* radians a second */
#define LAYER_BAND   1.5                  /* decades a cross-fade spans */
#define PICK_PIXELS  70.0f                /* how near the pointer a thing must be to be picked */

enum { DOTS_PER_EDGE = 24, LATTICE_SIDE = 3, CUBES = LATTICE_SIDE * LATTICE_SIDE * LATTICE_SIDE,
       LATTICE_DOTS = CUBES * 12 * DOTS_PER_EDGE, STARS = 40000, RING_DOTS = 240, ORBIT_DOTS = PLANETS * RING_DOTS,
       NEAR_GLOW = 0, NEAR_BEACON = 1, NEAR_STAR = 2, NEAR_PLANET = 3, NEAR_MARK = 3 + PLANETS, NEAR_POINTS = 3 + 2 * PLANETS };

/* The cell with the cluster, the cluster's middle off its cell's, the star
 * in the cluster (in its units). */
static const double CLUSTER_CELL[3] = { 1.0, 0.0, 1.0 };
static const double CLUSTER_OFF[3]  = { 1.2e21, -0.8e21, 0.6e21 };
static const double STAR_AT[3]      = { 21.0, 4.0, -13.0 };

/* The planets: orbit radius (AU), radius (m), where on the orbit at day 0, colour. */
static const double PLANET_ORBIT[PLANETS]  = { 0.39, 0.72, 1.0, 1.52 };
static const double PLANET_RADIUS[PLANETS] = { 2.4e6, 6.1e6, 6.4e6, 3.4e6 };
static const double PLANET_PHASE[PLANETS]  = { 0.4, 2.5, 4.1, 5.6 };
static const Color  PLANET_LIGHT[PLANETS]  = { { 0.7f, 0.66f, 0.62f, 1.0f }, { 1.3f, 1.1f, 0.7f, 1.0f },
                                               { 0.5f, 0.8f, 1.6f, 1.0f }, { 1.4f, 0.6f, 0.4f, 1.0f } };
static const int PLANET_STOP = 2;   /* the stop's planet: the third, at 1 AU */

/* Each stop: the distance and the turn the camera arrives at. */
static const double STOP_DIST[STOPS]  = { 7.0e22, 1.6e22, 3.0e17, 4.0e11, 3.0e7 };
static const float  STOP_YAW[STOPS]   = { 0.6f, 0.9f, 1.4f, 2.0f, 2.6f };
static const float  STOP_PITCH[STOPS] = { 0.45f, 0.35f, 0.3f, 0.55f, 0.25f };
static const char  *STOP_NAME[STOPS]  = { "THE BOX", "A CUBE", "THE CLUSTER", "A STAR", "A PLANET" };

/* The layers, largest first: the cluster's stars stay round the eye as one goes in. */
static const Vast3Layer LAYER_LIST[LAYERS] = { { 3.0e22, false }, { 1.0e17, true }, { 1.0e11, false } };
static const char *LAYER_NAME[LAYERS] = { "BOX", "CLUSTER", "SYSTEM" };

/* TUNED for the screen: glow radii (metres) and light (HDR). */
#define DOT_RADIUS     0.06     /* a lattice dot, in lattice units */
#define STAR_GLOW      0.15     /* a cluster star, in cluster units (1.5e14 m) */
#define CLUSTER_GLOW   2.0e20   /* the whole cluster from afar */
#define SUN_GLOW       5.6e9    /* the star close up: eight times its own radius */
#define PLANET_GLOW    1.0      /* a planet's spot: its own radius times this */
#define PLANET_MARK    3.0e8    /* a planet's marker, seen from across its system (at most MARK_PIXELS) */
#define RING_RADIUS    0.004    /* an orbit's dot, AU */
static const Color DOT_LIGHT     = { 0.35f, 0.55f, 1.0f, 0.5f };
static const Color GLOW_LIGHT    = { 1.8f, 1.3f, 0.8f, 1.0f };
static const Color SUN_LIGHT     = { 3.0f, 2.6f, 1.9f, 1.0f };
static const Color RING_LIGHT    = { 0.4f, 0.5f, 0.6f, 0.35f };
static const float MARK_PIXELS   = 4.0f;
static const Color HUD_TEXT      = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM       = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color BAR_COLOR     = { 0.85f, 0.92f, 1.0f, 1.0f };
static const float HUD_X = 40.0f, HUD_Y = 900.0f, HUD_SIZE = 20.0f, HUD_STEP = 32.0f;

/* ---- Places (pure: the rules, the draw and the check share them) --------------- */

static DVec3 d3(const double v[3])
{
    return dvec3(v[0], v[1], v[2]);
}

/* The cluster's middle: its own anchor. */
static Vast3Pos cluster_middle(void)
{
    const DVec3 cell = dvec3_scale(d3(CLUSTER_CELL), CELL);
    return vast3_pos(dvec3_add(cell, d3(CLUSTER_OFF)), dvec3(0.0, 0.0, 0.0));
}

/* The star: anchored on itself (its planets keep every digit round it). */
static Vast3Pos star_place(void)
{
    const Vast3Pos c = cluster_middle();
    return vast3_pos(dvec3_add(c.anchor, dvec3_scale(d3(STAR_AT), CLUSTER_UNIT)), dvec3(0.0, 0.0, 0.0));
}

/* Planet 'i' on its circular orbit at 'days': Kepler's third law gives the
 * angle a second, sqrt(GM / a^3). */
static Vast3Pos planet_place(int i, double days)
{
    const double a = PLANET_ORBIT[i] * AU;
    const double angle = PLANET_PHASE[i] + SDL_sqrt(GM_SUN / (a * a * a)) * days * DAY;
    return vast3_pos_move(star_place(), dvec3(SDL_cos(angle) * a, 0.0, SDL_sin(angle) * a));
}

/* Where stop 'i' looks. */
static Vast3Pos stop_target(int i, double days)
{
    switch (i) {
    case STOP_CUBE: return vast3_pos(dvec3_scale(d3(CLUSTER_CELL), CELL), dvec3(0.0, 0.0, 0.0));
    case STOP_CLUSTER: return cluster_middle();
    case STOP_STAR: return star_place();
    case STOP_PLANET: return planet_place(PLANET_STOP, days);
    default: return vast3_pos(dvec3(0.0, 0.0, 0.0), dvec3(0.0, 0.0, 0.0));
    }
}

/* ---- The rules ---------------------------------------------------------------- */

static void lab_vast_scale_start(LabVast *s, Uint64 seed)
{
    (void)seed;   /* nothing random: the stars come from their numbers */
    SDL_memset(s, 0, sizeof *s);
    vast3_camera_init(&s->cam, stop_target(STOP_BOX, 0.0), STOP_DIST[STOP_BOX], STOP_YAW[STOP_BOX], STOP_PITCH[STOP_BOX]);
    s->stop = STOP_BOX;
    s->follow = FOLLOW_NONE;
    s->least = s->most = STOP_DIST[STOP_BOX];
}

static void fly(LabVast *s, const LabTick *t, Vast3Pos target, double dist, float yaw, float pitch, int follow)
{
    (void)vast3_camera_fly_to(&s->cam, target, dist, yaw, pitch, 0.0);
    s->follow = follow;
    s->flights++;
    lab_emit(t, EVT_LAB_PING, s->flights % 4, (float)GAME_WIDTH * 0.5f);
}

/* What ALT picks: of the things near the pointer on the screen, the biggest
 * one whose stop is at least three times nearer than the view now (one
 * level down); none: back out to the box. */
static void pick(LabVast *s, const LabTick *t, Vec2 pointer)
{
    const Vast3View v = vast3_camera_view(&s->cam, 1.0f);
    const double now = v.dist;
    double best = 0.0;
    Vast3Pos target = stop_target(STOP_BOX, s->days);
    int kind = STOP_BOX, which = FOLLOW_NONE;
    for (int i = 0; i < CUBES + 2 + PLANETS; i++) {
        int k = STOP_PLANET, planet = i - CUBES - 2;
        Vast3Pos p;
        if (i < CUBES) {
            k = STOP_CUBE;
            p = vast3_pos(dvec3(CELL * (i % 3 - 1), CELL * (i / 3 % 3 - 1), CELL * (i / 9 - 1)), dvec3(0.0, 0.0, 0.0));
        } else if (i == CUBES) {
            k = STOP_CLUSTER;
            p = cluster_middle();
        } else if (i == CUBES + 1) {
            k = STOP_STAR;
            p = star_place();
        } else {
            p = planet_place(planet, s->days);
        }
        Vec2 at;
        if (!vast3_view_project(&v, p, &at) || STOP_DIST[k] * 3.0 > now || STOP_DIST[k] <= best) continue;
        if (SDL_fabsf(at.x - pointer.x) > PICK_PIXELS || SDL_fabsf(at.y - pointer.y) > PICK_PIXELS) continue;
        best = STOP_DIST[k];
        target = p;
        kind = k;
        which = k == STOP_PLANET ? planet : FOLLOW_NONE;
    }
    s->stop = kind;
    fly(s, t, target, STOP_DIST[kind], s->cam.yaw, STOP_PITCH[kind], which);
}

/* The wheel, a pinch and W / S zoom; A / D and the arrows turn. */
static void steer(LabVast *s, const LabTick *t)
{
    const Input *in = t->in;
    const double notches = (double)in->wheel * ZOOM_NOTCH + (double)in->pinch;
    if (notches != 0.0) {
        const Vast3View v = vast3_camera_view(&s->cam, 1.0f);
        const Vec2 pointer = in->mouse_seen ? vec2(in->mouse_x, in->mouse_y) : vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f);
        if (s->follow != FOLLOW_NONE) vast3_camera_zoom(&s->cam, notches);   /* riding a planet: zoom about it */
        else vast3_camera_zoom_at(&s->cam, notches, vast3_view_pointer_point(&v, pointer));
    }
    const float key = in->axis[AXIS_MOVE_Y];   /* W is -1: in */
    if (key != 0.0f) vast3_camera_zoom(&s->cam, -(double)key * ZOOM_KEY * (double)t->dt);
    const float yaw = in->axis[AXIS_MOVE_X] + in->axis[AXIS_LOOK_X], pitch = in->axis[AXIS_LOOK_Y];
    vast3_camera_turn(&s->cam, yaw * TURN_RATE * t->dt, pitch * TURN_RATE * t->dt);
}

static void lab_vast_scale_update(LabVast *s, const LabTick *t)
{
    const Input *in = t->in;
    /* What is picked and flown to is where the camera saw it last tick; the
     * clock moves on after. */
    if (input_pressed(in, ACTION_FIRE)) {
        s->stop = (s->stop + 1) % STOPS;
        fly(s, t, stop_target(s->stop, s->days), STOP_DIST[s->stop], STOP_YAW[s->stop], STOP_PITCH[s->stop],
            s->stop == STOP_PLANET ? PLANET_STOP : FOLLOW_NONE);
    } else if (input_pressed(in, ACTION_ALT)) {
        pick(s, t, in->mouse_seen ? vec2(in->mouse_x, in->mouse_y) : vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f));
    }
    const bool was_flying = vast3_camera_flying(&s->cam);
    steer(s, t);
    /* A flight a zoom or a turn stopped on the way did not reach its planet:
     * no ride (it would pull the target there in one tick). */
    if (was_flying && !vast3_camera_flying(&s->cam)) s->follow = FOLLOW_NONE;
    s->days += DAYS_PER_SECOND * (double)t->dt;
    const bool riding = s->follow != FOLLOW_NONE;
    if (riding && vast3_camera_flying(&s->cam)) vast3_camera_fly_follow(&s->cam, planet_place(s->follow, s->days));
    vast3_camera_tick(&s->cam, t->dt);
    /* After the tick: the target is the planet now, the last tick's where it was. */
    if (riding && !vast3_camera_flying(&s->cam)) vast3_camera_follow(&s->cam, planet_place(s->follow, s->days));
    /* The target onto the nearest of the world's anchors (render3d/vast3d.h, ANCHORS). */
    const DVec3 anchors[3] = { dvec3(0.0, 0.0, 0.0), cluster_middle().anchor, star_place().anchor };
    (void)vast3_camera_rebase_nearest(&s->cam, anchors, 3);
    const double d = vast3_camera_dist(&s->cam);
    s->least = SDL_min(s->least, d);
    s->most = SDL_max(s->most, d);
}

/* ---- The points (pure: the self-check reads them too) ------------------------------ */

/* A number from 0 to 1 made from 'i' and 'salt' (a hash: the same every run). */
static double hash01(Uint32 i, Uint32 salt)
{
    Uint32 h = i * 747796405u + salt * 2891336453u + 1u;
    h = ((h >> ((h >> 28) + 4u)) ^ h) * 277803737u;
    h ^= h >> 22;
    return (double)(h >> 8) / 16777216.0;
}

static Depth3Point point_of(Vec3 at, float radius, Color light)
{
    return (Depth3Point){ at.x, at.y, at.z, radius, light.r, light.g, light.b, light.a };
}

/* Dot 'i' of the lattice, in lattice units round the origin: cube i / (12
 * edges x dots), edge and place along it from the rest. */
static Depth3Point lattice_dot(Uint32 i)
{
    const int cube = (int)(i / (12u * DOTS_PER_EDGE)), edge = (int)(i / DOTS_PER_EDGE % 12u);
    const double along = ((double)(i % DOTS_PER_EDGE) + 0.5) / (double)DOTS_PER_EDGE * 2.0 - 1.0;   /* -1 .. 1 */
    const double c[3] = { CELL * (cube % 3 - 1), CELL * (cube / 3 % 3 - 1), CELL * (cube / 9 - 1) };
    /* Edge e runs along axis e / 4, at the corners (+-1, +-1) of the other two. */
    const int axis = edge / 4, a = (edge & 1) ? 1 : -1, b = (edge & 2) ? 1 : -1;
    double p[3];
    p[axis] = along;
    p[(axis + 1) % 3] = a;
    p[(axis + 2) % 3] = b;
    const float k = (float)(CUBE_HALF / LATTICE_UNIT);
    const Vec3 at = vec3((float)(c[0] / LATTICE_UNIT) + (float)p[0] * k, (float)(c[1] / LATTICE_UNIT) + (float)p[1] * k,
                         (float)(c[2] / LATTICE_UNIT) + (float)p[2] * k);
    return point_of(at, (float)DOT_RADIUS, DOT_LIGHT);
}

/* Star 'i' of the cluster, in cluster units round its middle: a Plummer
 * sphere, whose share of the mass within r is m(r) = r^3 / (r^2 + a^2)^(3/2),
 * so the radius holding the share u is r = a / sqrt(u^(-2/3) - 1); u is
 * drawn evenly up to m(CLUSTER_CUT), so no star lies beyond the cut (and
 * none piles up on it). A direction even over the sphere; warm, with a few
 * blue giants. */
static Depth3Point cluster_star(Uint32 i)
{
    const double cut = CLUSTER_CUT * CLUSTER_CUT * CLUSTER_CUT / SDL_pow(CLUSTER_CUT * CLUSTER_CUT + PLUMMER * PLUMMER, 1.5);
    const double u = cut * (0.0005 + 0.999 * hash01(i, 1));
    const double r = PLUMMER / SDL_sqrt(SDL_pow(u, -2.0 / 3.0) - 1.0);
    const double z = hash01(i, 2) * 2.0 - 1.0, phi = hash01(i, 3) * 2.0 * SDL_PI_D, ring = SDL_sqrt(1.0 - z * z);
    const Vec3 at = vec3((float)(r * ring * SDL_cos(phi)), (float)(r * z), (float)(r * ring * SDL_sin(phi)));
    const double lum = 0.08 + 0.9 * hash01(i, 4) * hash01(i, 5) * hash01(i, 6);
    const bool giant = hash01(i, 7) < 0.02;
    const Color c = giant ? (Color){ 0.6f, 0.8f, 1.8f, (float)(lum * 3.0) } : (Color){ 1.5f, 1.15f, 0.75f, (float)lum };
    return point_of(at, (float)STAR_GLOW, c);
}

/* THE CLUSTER IN CHUNKS (render3d/depth3d_points.h, CHUNKS): its stars put
 * in the order of a curve through space (a Morton order of a 32 x 32 x 32
 * grid over the cluster: the three cell numbers' bits interleaved), so each
 * run of CHUNK_POINTS is a compact clump; each run kept round its own middle
 * (the mean of its stars, in doubles), so the stars are as exact seen from
 * the star in it as from afar. Worked out once, on first use (the draw and
 * the self-check share it): plain arithmetic on the stars' numbers. */
enum { CHUNK_POINTS = 256, CHUNKS = (STARS + CHUNK_POINTS - 1) / CHUNK_POINTS, MORTON_CELLS = 32 };

typedef struct ClusterLayout {
    Uint32 order[STARS];     /* the star (cluster_star's number) at each place of the buffer */
    Uint32 key[STARS];       /* each star's place on the curve */
    DVec3  middle[CHUNKS];   /* each chunk's middle, metres from the cluster's */
    bool   made;
} ClusterLayout;

static ClusterLayout g_layout;   /* OWNED by this file; 0.5 MB, so not on the stack */

/* The bits of a cell number 0..31 spread to every third place. */
static Uint32 spread_bits(Uint32 v)
{
    Uint32 out = 0;
    for (int b = 0; b < 5; b++) out |= ((v >> b) & 1u) << (3 * b);
    return out;
}

static int by_key(const void *a, const void *b)
{
    const Uint32 i = *(const Uint32 *)a, j = *(const Uint32 *)b;
    if (g_layout.key[i] != g_layout.key[j]) return g_layout.key[i] < g_layout.key[j] ? -1 : 1;
    return i < j ? -1 : (i > j ? 1 : 0);   /* equal keys by number: the same order every run */
}

static const ClusterLayout *cluster_layout(void)
{
    ClusterLayout *l = &g_layout;
    if (l->made) return l;
    for (Uint32 i = 0; i < STARS; i++) {
        const Depth3Point p = cluster_star(i);
        Uint32 cell[3];
        const float xyz[3] = { p.x, p.y, p.z };
        for (int a = 0; a < 3; a++) {
            const double u = ((double)xyz[a] / CLUSTER_CUT * 0.5 + 0.5) * (double)MORTON_CELLS;
            cell[a] = (Uint32)SDL_clamp(u, 0.0, (double)(MORTON_CELLS - 1));
        }
        l->key[i] = spread_bits(cell[0]) | (spread_bits(cell[1]) << 1) | (spread_bits(cell[2]) << 2);
        l->order[i] = i;
    }
    SDL_qsort(l->order, STARS, sizeof l->order[0], by_key);
    for (Uint32 c = 0; c < CHUNKS; c++) {
        DVec3 sum = dvec3(0.0, 0.0, 0.0);
        const Uint32 first = c * CHUNK_POINTS, last = SDL_min(first + CHUNK_POINTS, (Uint32)STARS);
        for (Uint32 k = first; k < last; k++) {
            const Depth3Point p = cluster_star(l->order[k]);
            sum = dvec3_add(sum, dvec3((double)p.x, (double)p.y, (double)p.z));
        }
        l->middle[c] = dvec3_scale(sum, CLUSTER_UNIT / (double)(last - first));
    }
    l->made = true;
    return l;
}

/* Point k of the chunked buffer: its star, round its chunk's middle. */
static Depth3Point chunked_star(Uint32 k)
{
    const ClusterLayout *l = cluster_layout();
    Depth3Point p = cluster_star(l->order[k]);
    const DVec3 m = dvec3_scale(l->middle[k / CHUNK_POINTS], 1.0 / CLUSTER_UNIT);
    p.x = (float)((double)p.x - m.x);
    p.y = (float)((double)p.y - m.y);
    p.z = (float)((double)p.z - m.z);
    return p;
}

/* Dot 'i' of the orbits, in AU round the star. */
static Depth3Point orbit_dot(Uint32 i)
{
    const double a = PLANET_ORBIT[i / RING_DOTS], angle = (double)(i % RING_DOTS) / (double)RING_DOTS * 2.0 * SDL_PI_D;
    return point_of(vec3((float)(SDL_cos(angle) * a), 0.0f, (float)(SDL_sin(angle) * a)), (float)RING_RADIUS, RING_LIGHT);
}

/* The near set, relative to the eye in units of the view (worked in
 * doubles: exact however far out it is), its light times its layer's weight. */
static void near_points(const LabVast *s, const Vast3View *v, const float w[LAYERS], float alpha, Depth3Point out[NEAR_POINTS])
{
    const double days = s->days - DAYS_PER_SECOND * (double)GAME_TICK_DT * (1.0 - (double)alpha);
    const Color glow = { GLOW_LIGHT.r, GLOW_LIGHT.g, GLOW_LIGHT.b, w[LAYER_BOX] };
    out[NEAR_GLOW] = point_of(vast3_view_place(v, cluster_middle()), vast3_view_length(v, CLUSTER_GLOW), glow);
    const Color beacon = { SUN_LIGHT.r, SUN_LIGHT.g, SUN_LIGHT.b, 0.6f * w[LAYER_CLUSTER] * (1.0f - w[LAYER_SYSTEM]) };
    out[NEAR_BEACON] = point_of(vast3_view_place(v, star_place()), vast3_view_length(v, STAR_GLOW * CLUSTER_UNIT), beacon);
    const Color sun = { SUN_LIGHT.r, SUN_LIGHT.g, SUN_LIGHT.b, w[LAYER_SYSTEM] };
    out[NEAR_STAR] = point_of(vast3_view_place(v, star_place()), vast3_view_length(v, SUN_GLOW), sun);
    for (int i = 0; i < PLANETS; i++) {
        const Color c = { PLANET_LIGHT[i].r, PLANET_LIGHT[i].g, PLANET_LIGHT[i].b, w[LAYER_SYSTEM] };
        const Vec3 at = vast3_view_place(v, planet_place(i, days));
        out[NEAR_PLANET + i] = point_of(at, vast3_view_length(v, PLANET_RADIUS[i] * PLANET_GLOW), c);
        out[NEAR_MARK + i] = point_of(at, vast3_view_length(v, PLANET_MARK), (Color){ c.r, c.g, c.b, 0.6f * c.a });
    }
}

/* ---- The draw side: the buffers ----------------------------------------------------- */

static SDL_GPUBuffer *g_lattice, *g_stars, *g_orbits, *g_near;   /* OWNED by this file */
static Depth3        *g_pass;   /* BORROWED: the pass they were made on */
static bool           g_made;   /* tried already */

static void release_buffers(void)
{
    depth3_points_buffer_release(g_pass, g_lattice);
    depth3_points_buffer_release(g_pass, g_stars);
    depth3_points_buffer_release(g_pass, g_orbits);
    depth3_points_buffer_release(g_pass, g_near);
    g_lattice = g_stars = g_orbits = g_near = NULL;
    g_pass = NULL;
    g_made = false;
}

/* One buffer of 'count' points from 'make', filled once through a block
 * allocated for the copy and freed after it. */
static SDL_GPUBuffer *make_buffer(Depth3 *d, Uint32 count, Depth3Point (*make)(Uint32))
{
    SDL_GPUBuffer *b = depth3_points_buffer_create(d, count);
    Depth3Point *points = SDL_malloc((size_t)count * sizeof *points);
    if (b != NULL && points != NULL) {
        for (Uint32 i = 0; i < count; i++) points[i] = make(i);
        if (!depth3_points_upload(d, b, count, points)) SDL_Log("lab vast scale: a point buffer could not be copied");
    }
    SDL_free(points);
    return b;
}

static void make_buffers(Depth3 *d)
{
    g_made = true;
    g_pass = d;
    (void)lab_gpu_on_release(release_buffers);
    g_lattice = make_buffer(d, LATTICE_DOTS, lattice_dot);
    g_stars = make_buffer(d, STARS, chunked_star);
    g_orbits = make_buffer(d, ORBIT_DOTS, orbit_dot);
    g_near = depth3_points_buffer_create(d, NEAR_POINTS);
}

/* ---- The draw side: the world ------------------------------------------------------- */

/* A set of 'count' points of 'buffer' from 'first', its weight, least and
 * most pixels; placed by the caller. */
static Depth3Points set_of(SDL_GPUBuffer *buffer, Uint32 first, Uint32 count, float weight, float least, float most)
{
    return (Depth3Points){ .buffer = buffer, .first = first, .count = count, .brightness = weight, .scale = 1.0f,
                           .min_pixels = least, .max_pixels = most };
}

/* The sets, between depth3_begin and depth3_end (on the labs' pass, or a
 * collecting one in the self-check). */
static void draw_world(const LabVast *s, Depth3 *d, Renderer *r, float alpha)
{
    if (!depth3_begin(d, r)) return;
    const Vast3View v = vast3_camera_view(&s->cam, alpha);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    vast3_scene(&v, &scene);
    scene.sky_box = 0.0f;   /* no sky: the box is the universe here */
    scene.fog_density = 0.0f;
    scene.fog = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    scene.shadow_map_size = 0;
    float w[LAYERS];
    (void)vast3_layer_weights(LAYER_LIST, LAYERS, v.dist, LAYER_BAND, w);
    if (w[LAYER_BOX] > VAST3_LAYER_HIDDEN) {
        Depth3Points lattice = set_of(g_lattice, 0, LATTICE_DOTS, w[LAYER_BOX], 0.75f, 4.0f);
        vast3_points_frame(&v, vast3_pos(dvec3(0.0, 0.0, 0.0), dvec3(0.0, 0.0, 0.0)), LATTICE_UNIT, &lattice);
        (void)depth3_points(d, &lattice);
    }
    if (w[LAYER_CLUSTER] > VAST3_LAYER_HIDDEN) {
        Depth3Points stars = set_of(g_stars, 0, STARS, w[LAYER_CLUSTER], 0.75f, 8.0f);
        Vec3 offsets[CHUNKS];   /* copied by depth3_points */
        vast3_points_chunks(&v, cluster_middle(), cluster_layout()->middle, CHUNKS, CHUNK_POINTS, CLUSTER_UNIT, offsets, &stars);
        (void)depth3_points(d, &stars);
    }
    if (w[LAYER_SYSTEM] > VAST3_LAYER_HIDDEN) {
        Depth3Points orbits = set_of(g_orbits, 0, ORBIT_DOTS, w[LAYER_SYSTEM], 0.75f, 3.0f);
        vast3_points_frame(&v, star_place(), AU, &orbits);
        (void)depth3_points(d, &orbits);
    }
    Depth3Point near[NEAR_POINTS];
    near_points(s, &v, w, alpha, near);
    if (g_near != NULL) (void)depth3_points_upload(d, g_near, NEAR_POINTS, near);
    const Depth3Points glow = set_of(g_near, NEAR_GLOW, 1, 1.0f, 0.75f, 40.0f);
    const Depth3Points beacon = set_of(g_near, NEAR_BEACON, 1, 1.0f, 0.75f, 8.0f);
    const Depth3Points system = set_of(g_near, NEAR_STAR, 1 + PLANETS, 1.0f, 1.0f, 600.0f);
    const Depth3Points marks = set_of(g_near, NEAR_MARK, PLANETS, 1.0f, 0.75f, MARK_PIXELS);
    (void)depth3_points(d, &marks);
    (void)depth3_points(d, &glow);
    (void)depth3_points(d, &beacon);
    (void)depth3_points(d, &system);
    depth3_end(d, r, &scene);
}

/* The scale bar, bottom right: a round length and its words. */
static void draw_scale_bar(const LabVast *s, Renderer *r, float alpha)
{
    const Vast3View v = vast3_camera_view(&s->cam, alpha);
    const Vast3ScaleBar bar = vast3_scale_bar(vast3_view_metres_per_pixel(&v, (float)GAME_WIDTH), 320.0f, VAST3_UNITS_LIGHT_YEARS);
    const float right = (float)GAME_WIDTH - HUD_X, y = HUD_Y - 40.0f;
    renderer_rect(r, vec2(right - bar.pixels * 0.5f, y), bar.pixels, 3.0f, BAR_COLOR);
    renderer_rect(r, vec2(right - bar.pixels, y), 3.0f, 16.0f, BAR_COLOR);
    renderer_rect(r, vec2(right, y), 3.0f, 16.0f, BAR_COLOR);
    font_draw_text(r, bar.text, vec2(right - bar.pixels * 0.5f, y - 34.0f), HUD_SIZE, FONT_ALIGN_CENTER, HUD_TEXT);
}

static void draw_hud(const LabVast *s, Renderer *r, const Depth3 *d, float alpha)
{
    const Vast3View v = vast3_camera_view(&s->cam, alpha);
    float w[LAYERS];
    (void)vast3_layer_weights(LAYER_LIST, LAYERS, v.dist, LAYER_BAND, w);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.55f });
    char dist[32], from[32], line[200];
    vast3_format_length(v.dist, VAST3_UNITS_LIGHT_YEARS, dist, (int)sizeof dist);
    vast3_format_length(dvec3_length(vast3_pos_world(v.eye)), VAST3_UNITS_LIGHT_YEARS, from, (int)sizeof from);
    if (d == NULL) SDL_snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    else SDL_snprintf(line, sizeof line, "%s%s   %s FROM THE TARGET   THE EYE %s FROM THE ORIGIN", vast3_camera_flying(&s->cam) ? "FLYING TO " : "AT ",
                      STOP_NAME[s->stop], dist, from);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    SDL_snprintf(line, sizeof line, "LAYERS  %s %.2f   %s %.2f   %s %.2f", LAYER_NAME[0], (double)w[0], LAYER_NAME[1], (double)w[1],
                 LAYER_NAME[2], (double)w[2]);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "FIRE: NEXT STOP   ALT: INTO WHAT IS UNDER THE POINTER   WHEEL: ZOOM AT THE POINTER   W/S: ZOOM   A/D, ARROWS: TURN",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    draw_scale_bar(s, r, alpha);
}

static void lab_vast_scale_draw(const LabVast *s, Renderer *r, float alpha, float time)
{
    (void)time;
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        if (!g_made) make_buffers(d);
        draw_world(s, d, r, alpha);
    }
    draw_hud(s, r, d, alpha);
}

/* The tour by FIRE every eight seconds down to a planet, a turn round it,
 * a zoom out by the wheel, ALT into the planet in the middle again, ALT
 * with nothing smaller under the pointer: out to the box (60 s). */
static void lab_vast_scale_bot(const LabVast *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 3600;
    in->mouse_x = (float)GAME_WIDTH * 0.5f;
    in->mouse_y = (float)GAME_HEIGHT * 0.5f;
    in->mouse_seen = true;
    in->down[ACTION_FIRE] = t % 480 >= 60 && t % 480 < 63 && t < 1980;   /* the cube, the cluster, the star, a planet */
    in->wheel = (t >= 2520 && t < 2640 && t % 10 == 0) ? -1.0f : 0.0f;   /* twelve notches out */
    in->down[ACTION_ALT] = (t >= 2760 && t < 2763) || (t >= 3060 && t < 3063);
    in->axis[AXIS_MOVE_X] = (t >= 2200 && t < 2380) ? 0.5f : 0.0f;
}

/* ---- The self-check ---------------------------------------------------------------- */

/* PRECISION: a point 1 m from the eye at 1e20 m from the origin reaches the
 * lit pass within a millionth of a metre, and stays steady as the eye moves
 * a millimetre at a time. */
static void check_precision(void)
{
    Vast3Camera cam;
    vast3_camera_init(&cam, vast3_pos(dvec3(1.0e20, 2.0e19, -4.0e19), dvec3(0.0, 0.0, 0.0)), 3.0, 0.4f, 0.3f);
    const DVec3 off = dvec3(0.0, 0.6, 0.8);   /* 1 m */
    double worst = 0.0;
    for (int i = 0; i < 100; i++) {
        const Vast3View v = vast3_camera_view(&cam, 1.0f);
        const Vast3Pos p = vast3_pos_move(vast3_camera_view(&cam, 1.0f).eye, off);
        const DVec3 drawn = dvec3_scale(dvec3_from_vec3(vast3_view_place(&v, p)), v.unit);
        worst = SDL_max(worst, dvec3_length(dvec3_sub(drawn, off)));
        vast3_camera_follow(&cam, vast3_pos_move(cam.target, dvec3(0.001, 0.0, 0.0)));
    }
    CHECK(worst < 1e-6);
}

/* THE LAYERS: each in full at its own scale, coming in in the list's order
 * as the view falls, never more than a small step from one hundredth of a
 * decade to the next; without the cluster's staying the weights sum to 1. */
static void check_layers(void)
{
    Vast3Layer plain[LAYERS];
    for (int i = 0; i < LAYERS; i++) plain[i] = (Vast3Layer){ LAYER_LIST[i].scale, false };
    float w[LAYERS], p[LAYERS], prev[LAYERS] = { 1.0f, 0.0f, 0.0f };
    int came[LAYERS] = { 0, -1, -1 };   /* the step at which each first passed a half */
    double worst_sum = 0.0, worst_jump = 0.0;
    for (int step = 0; step <= 2000; step++) {
        const double view = SDL_pow(10.0, 25.0 - step * 0.01);
        CHECK(vast3_layer_weights(LAYER_LIST, LAYERS, view, LAYER_BAND, w) && vast3_layer_weights(plain, LAYERS, view, LAYER_BAND, p));
        worst_sum = SDL_max(worst_sum, SDL_fabs((double)p[0] + p[1] + p[2] - 1.0));
        for (int i = 0; i < LAYERS; i++) {
            worst_jump = SDL_max(worst_jump, SDL_fabs((double)(w[i] - prev[i])));
            prev[i] = w[i];
            if (came[i] < 0 && w[i] > 0.5f) came[i] = step;
        }
        if (view < LAYER_LIST[LAYER_CLUSTER].scale) CHECK(w[LAYER_CLUSTER] == 1.0f);   /* it stays */
    }
    CHECK(worst_sum < 1e-6 && worst_jump < 0.02);
    CHECK(came[0] == 0 && came[1] > came[0] && came[2] > came[1]);
    for (int i = 0; i < LAYERS; i++) CHECK(vast3_layer_weights(LAYER_LIST, LAYERS, LAYER_LIST[i].scale, LAYER_BAND, w) && w[i] == 1.0f);
}

/* THE ZOOM: W held for a second, through the lab's own controls, multiplies
 * the distance by e^(-ZOOM_KEY) once it has eased to rest, from the box and
 * from beside a planet alike: linear in the logarithm. */
static double held_zoom(double start)
{
    LabVast s;
    lab_vast_scale_start(&s, 1);
    vast3_camera_init(&s.cam, stop_target(STOP_STAR, 0.0), start, 0.5f, 0.4f);
    Input in;
    SDL_memset(&in, 0, sizeof in);
    const LabTick t = { .in = &in, .dt = GAME_TICK_DT };
    for (int i = 0; i < 240; i++) {
        in.axis[AXIS_MOVE_Y] = i < 60 ? -1.0f : 0.0f;
        lab_vast_scale_update(&s, &t);
    }
    return s.cam.log_dist - SDL_log(start);
}

static void check_zoom(void)
{
    const double want = -ZOOM_KEY * 60.0 * (double)GAME_TICK_DT;
    CHECK(SDL_fabs(held_zoom(7.0e22) - want) < 1e-9);
    CHECK(SDL_fabs(held_zoom(3.0e7) - want) < 1e-9);
}

/* THE CHUNKS, seen from the star in the cluster (the shader's float sums
 * done here): every star of the buffer where it is to a thousandth of a 4K
 * pixel, and no worse than the cluster drawn in one frame; the chunks clumps
 * (a run along the curve may cross a jump of it: most stars, not all, lie
 * near their chunk's middle). */
static void check_chunks(void)
{
    Vast3Camera cam;
    vast3_camera_init(&cam, star_place(), STOP_DIST[STOP_STAR], 1.0f, 0.4f);
    const Vast3View v = vast3_camera_view(&cam, 1.0f);
    const double px = 3840.0 * 0.5 / SDL_tan((double)v.fov_x * 0.5);   /* pixels a radian at 4K */
    const ClusterLayout *l = cluster_layout();
    Vec3 offsets[CHUNKS];
    Depth3Points chunked, one;
    SDL_memset(&chunked, 0, sizeof chunked);
    SDL_memset(&one, 0, sizeof one);
    vast3_points_chunks(&v, cluster_middle(), l->middle, CHUNKS, CHUNK_POINTS, CLUSTER_UNIT, offsets, &chunked);
    vast3_points_frame(&v, cluster_middle(), CLUSTER_UNIT, &one);
    double worst_chunked = 0.0, worst_one = 0.0;
    int far = 0, seen = 0;
    for (Uint32 k = 0; k < STARS; k += 7) {
        const Depth3Point s = cluster_star(l->order[k]), c = chunked_star(k);
        const DVec3 at = dvec3((double)s.x * CLUSTER_UNIT, (double)s.y * CLUSTER_UNIT, (double)s.z * CLUSTER_UNIT);
        const DVec3 exact = dvec3_scale(vast3_pos_sub(vast3_pos_move(cluster_middle(), at), v.eye), 1.0 / v.unit);
        const Vec3 d1 = vec3_add(offsets[k / CHUNK_POINTS], vec3_scale(vec3(c.x, c.y, c.z), chunked.scale));
        const Vec3 d2 = vec3_add(one.offset, vec3_scale(vec3(s.x, s.y, s.z), one.scale));
        const double len = dvec3_length(exact);
        worst_chunked = SDL_max(worst_chunked, dvec3_length(dvec3_sub(dvec3_from_vec3(d1), exact)) / len * px);
        worst_one = SDL_max(worst_one, dvec3_length(dvec3_sub(dvec3_from_vec3(d2), exact)) / len * px);
        far += SDL_sqrt((double)c.x * c.x + (double)c.y * c.y + (double)c.z * c.z) > 0.25 * CLUSTER_CUT ? 1 : 0;
        seen++;
    }
    CHECK(worst_chunked < 1e-3 && worst_chunked <= worst_one);
    CHECK(far * 5 < seen);   /* clumps: four stars in five within a quarter of the cut of their chunk's middle */
}

/* VAST SCALE: precision, layers and the zoom (above); the bot's minute
 * (down to a planet, out to the box); and a frame at the cluster on a
 * collecting pass: its stars' set placed by the camera, the near set. */
static void lab_vast_scale_check(void)
{
    check_precision();
    check_layers();
    check_zoom();
    static LabRun run;
    run_lab(&run, lab_find("vast_scale"), 1, 3600);
    const LabVast *s = LAB_AS(LabVast, &run.state);
    CHECK(s->flights >= 6 && s->least < 5.0e7 && s->most >= 0.99 * STOP_DIST[STOP_BOX]);
    CHECK(s->stop == STOP_BOX && !vast3_camera_flying(&s->cam));
    CHECK(SDL_fabs(vast3_camera_dist(&s->cam) / STOP_DIST[STOP_BOX] - 1.0) < 1e-9);
    LabVast at;
    lab_vast_scale_start(&at, 1);
    vast3_camera_init(&at.cam, cluster_middle(), STOP_DIST[STOP_CLUSTER], 1.0f, 0.3f);
    static Depth3Vertex verts[1024];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 1024);
    draw_world(&at, &d, NULL, 1.0f);
    const Depth3Points *list = depth3_point_sets(&d);
    CHECK(list != NULL && d.points_count == 5);   /* the stars, the marks, the glow, the beacon, the system */
    if (list != NULL) {
        const Vast3View v = vast3_camera_view(&at.cam, 1.0f);
        const Vec3 o = vast3_view_place(&v, vast3_pos_move(cluster_middle(), cluster_layout()->middle[CHUNKS - 1]));
        CHECK(list[0].count == STARS && list[0].chunk_count == CHUNKS && list[0].chunk_points == CHUNK_POINTS);
        CHECK(list[0].chunks != NULL && vec3_length(vec3_sub(list[0].chunks[CHUNKS - 1], o)) < 1e-6f);
        CHECK(SDL_fabsf(list[0].scale - (float)(CLUSTER_UNIT / STOP_DIST[STOP_CLUSTER])) < 1e-9f);
    }
    depth3_shutdown(&d);
    check_chunks();
    const Depth3Point star = cluster_star(17), dot = lattice_dot(LATTICE_DOTS - 1);
    CHECK(SDL_sqrt((double)star.x * star.x + (double)star.y * star.y + (double)star.z * star.z) <= CLUSTER_CUT + 1e-3);
    CHECK(SDL_fabsf(dot.x) <= (float)((CELL + CUBE_HALF) / LATTICE_UNIT) + 1e-3f);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(vast_scale, LabVast, "VAST SCALE", "FROM A BOX OF 1E23 M TO A PLANET: FIRE FLIES ON, THE WHEEL ZOOMS", "lit", lab_vast_scale_check);
