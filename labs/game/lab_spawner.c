/* =============================================================================
 * game/lab_spawner.c: the SPAWNER lab, things that come and go round the
 * players by rules, by the hour and by the light
 *
 * What it shows: systems/spawn3d.h on a day clock (systems/dayclock.h) that
 * runs a day in two minutes from 19:00. A flat field of 8 m squares, seen
 * from above: open grass, squares under a ROOF (no sky light: dark by day
 * too), and squares under a LAMP (block light 0.9); a pond where nothing
 * stands. Two players: the first walks (MOVE; the bot walks it round a
 * circle), its view a pale wedge on the ground; the second stands still to
 * the north-east. Rings of posts mark each player's bands. Three rules:
 *   CRAWLERS (red)    in the dark (light 0.25 at most), out of view, 8 ..
 *                     28 m, a cap of 14 and at most 3 within 8 m, in ones
 *                     and twos; they creep towards the nearest player, burn
 *                     in the sky's light once the day comes (not under a
 *                     roof), and go when 40 m from everyone for 4 s;
 *   GRAZERS (green)   by day (daylight 0.5 and more), in herds of 2 to 4,
 *                     12 .. 32 m, out of view, a cap of 10; they wander;
 *   MOTHS (yellow)    from 19:00 to 05:00 at the lamps (light 0.8 and
 *                     more), seen or not, 4 .. 30 m, a cap of 12; a full
 *                     rule recycles its oldest.
 * The readout: the clock and the daylight; each rule's things, cap,
 * attempts, spawns, despawns and why it waits; the last notes of the
 * spawner's ring (an outcome, its rule and how often it repeated).
 *   MOVE: walk the first player (the bot walks it round a circle).
 *   FIRE: run the clock fast (sixteen times) or as set.  ALT: back to 19:00.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The spawner's
 * callbacks are handed the state itself as their 'user'.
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
#include "core/hash.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "systems/dayclock.h"
#include "systems/daylight.h"
#include "systems/daylight3d.h"
#include "systems/spawn3d.h"
#include "game/labs_gpu.h"
#include "game/labs_run.h"

enum {
    RULE_CRAWLERS, RULE_GRAZERS, RULE_MOTHS, RULE_COUNT,
    PLAYER_COUNT = 2,
    CELL_OPEN = 0, CELL_ROOF = 1, CELL_LAMP = 2,
};

/* One of the lab's things (the game's side of a spawn: the spawner's slot is its id). */
typedef struct SpawnerMark {
    bool  alive;
    int   rule;
    Vec3  pos, prev_pos;
    Uint32 random;   /* its own number from the spawner (its wander) */
} SpawnerMark;

typedef struct LabSpawner {
    DayClock     clock;
    Spawn3       spawn;
    SpawnerMark  marks[SPAWN3_MAX];
    Spawn3Player players[PLAYER_COUNT];
    Vec3         prev_walker;          /* player 0 a tick ago (drawing) */
    bool         fast;                 /* FIRE: the clock at sixteen times */
    int          made[RULE_COUNT];     /* the lab's own count of 'make' calls (the check compares) */
    int          presses;
} LabSpawner;

/* Starts at 19:00 of day 0, the spawner seeded from the lab's seed. */
static void lab_spawner_start(LabSpawner *s, Uint64 seed);

/* One tick: the clock, the players, the things' moves, the spawner. */
static void lab_spawner_update(LabSpawner *s, const LabTick *t);

/* The field, the players' bands and views, the things; the readout. */
static void lab_spawner_draw(const LabSpawner *s, Renderer *r, float alpha, float time);

/* Walks player 0 round its circle; from 80 s runs the clock fast and back, in turns. */
static void lab_spawner_bot(const LabSpawner *s, Input *in, Uint64 tick);

static const double DAY_SECONDS  = 120.0;     /* a day in two minutes: 5 s an hour */
static const double START_HOUR   = 19.0;
static const Uint32 FAST_RATE    = 16;
static const float  CELL         = 8.0f;      /* metres a square */
static const float  WORLD_HALF   = 64.0f;     /* the field's half width: nothing stands beyond */
static const Vec3   POND         = { -20.0f, 0.0f, 24.0f };
static const float  POND_RADIUS  = 8.0f;
static const float  WALK_RADIUS  = 18.0f;
static const float  WALK_SPEED   = 4.0f;      /* metres a second at a full push on MOVE */
static const float  BOT_PUSH     = 0.36f;     /* the bot's push: 1.44 m/s, a turn of its circle in 80 s */
static const Vec3   STILL_AT     = { 34.0f, 1.6f, 30.0f };
static const float  EYE_HEIGHT   = 1.6f;
static const float  CRAWL_SPEED  = 0.8f;      /* metres a second */
static const float  GRAZE_SPEED  = 0.5f;
static const Uint64 BOT_FAST     = 4800;      /* the bot leaves the clock as set for the first 80 s (19:00 to 11:00) */
static const Color  OPEN_GROUND  = { 0.28f, 0.4f, 0.2f, 1.0f };
static const Color  ROOF_GROUND  = { 0.1f, 0.1f, 0.11f, 1.0f };
static const Color  LAMP_GROUND  = { 0.42f, 0.38f, 0.24f, 1.0f };
static const Color  POND_COLOUR  = { 0.1f, 0.2f, 0.35f, 1.0f };
static const Color  RULE_COLOURS[RULE_COUNT] = { { 1.0f, 0.2f, 0.15f, 1 }, { 0.3f, 1.0f, 0.35f, 1 }, { 1.0f, 0.9f, 0.3f, 1 } };
static const char *const RULE_NAMES[RULE_COUNT] = { "CRAWLERS", "GRAZERS", "MOTHS" };
static const Color  PLAYER_COLOUR = { 0.3f, 0.7f, 1.0f, 1.0f };
static const Color  BAND_COLOUR  = { 0.5f, 0.6f, 0.9f, 1.0f };
static const Color  VIEW_COLOUR  = { 0.16f, 0.22f, 0.36f, 1.0f };
static const Color  HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color  HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color  HUD_PANEL    = { 0.0f, 0.0f, 0.0f, 0.6f };

/* The rules, as a game gives them: data. */
static Spawn3Rule rule_of(int i)
{
    Spawn3Rule r = spawn3_rule_default(i);
    if (i == RULE_CRAWLERS) {
        r.light_max = 0.25f; r.near = 8.0f; r.far = 28.0f; r.cap = 14; r.area_cap = 3; r.area_radius = 8.0f;
        r.group_max = 2; r.group_radius = 2.0f; r.rate = 2.0f; r.burn_light = 0.5f; r.despawn_far = 40.0f; r.despawn_after = 4.0f;
    } else if (i == RULE_GRAZERS) {
        r.daylight_min = 0.5f; r.near = 12.0f; r.far = 32.0f; r.cap = 10; r.group_min = 2; r.group_max = 4;
        r.group_radius = 3.0f; r.rate = 0.5f; r.despawn_far = 45.0f; r.despawn_after = 6.0f;
    } else {
        r.hour_from = 19.0f; r.hour_to = 5.0f; r.light_min = 0.8f; r.hidden = false; r.near = 4.0f; r.far = 30.0f;
        r.cap = 12; r.group_max = 3; r.group_radius = 1.5f; r.rate = 3.0f; r.recycle = true; r.despawn_far = 0.0f;
    }
    return r;
}

/* ---- The world the callbacks answer from ----------------------------------------- */

/* What square 'at' is in: a hash of the square, so the field is the same every run. */
static int cell_kind(Vec3 at)
{
    const int i = (int)SDL_floorf(at.x / CELL), j = (int)SDL_floorf(at.z / CELL);
    const float h = hash_lattice01(7, 3, i, j);
    return h < 0.2f ? CELL_LAMP : h < 0.42f ? CELL_ROOF : CELL_OPEN;
}

static bool in_pond(Vec3 at)
{
    const float dx = at.x - POND.x, dz = at.z - POND.z;
    return dx * dx + dz * dz < POND_RADIUS * POND_RADIUS;
}

static bool cb_stand(void *user, int kind, Vec3 at, Vec3 *spot)
{
    (void)user;
    (void)kind;
    if (SDL_fabsf(at.x) > WORLD_HALF || SDL_fabsf(at.z) > WORLD_HALF || in_pond(at)) return false;
    *spot = vec3(at.x, 0.0f, at.z);
    return true;
}

static Spawn3Light cb_light(void *user, Vec3 at)
{
    (void)user;
    const int k = cell_kind(at);
    return (Spawn3Light){ k == CELL_ROOF ? 0.0f : 1.0f, k == CELL_LAMP ? 0.9f : 0.0f };
}

static int cb_make(void *user, int rule, int kind, Vec3 at, int slot, Uint32 random)
{
    LabSpawner *s = user;
    (void)kind;
    SpawnerMark *m = &s->marks[slot];   /* field by field: its padding stays as the lab's start zeroed it */
    m->alive = true;
    m->rule = rule;
    m->pos = m->prev_pos = at;
    m->random = random;
    s->made[rule]++;
    return slot;   /* the lab's id is the spawner's slot */
}

static bool cb_where(void *user, int thing, Vec3 *at)
{
    const LabSpawner *s = user;
    if (!s->marks[thing].alive) return false;
    *at = s->marks[thing].pos;
    return true;
}

static void cb_remove(void *user, int thing, int reason)
{
    LabSpawner *s = user;
    (void)reason;
    s->marks[thing].alive = false;
}

/* ---- The rules ------------------------------------------------------------- */

static void lab_spawner_start(LabSpawner *s, Uint64 seed)
{
    day_clock_init(&s->clock, day_clock_ticks_for(DAY_SECONDS));
    day_clock_set(&s->clock, 0, START_HOUR);
    spawn3_init(&s->spawn, NULL, seed);
    for (int i = 0; i < RULE_COUNT; i++) {
        const Spawn3Rule r = rule_of(i);
        (void)spawn3_add_rule(&s->spawn, &r);
    }
    s->players[0] = (Spawn3Player){ vec3(WALK_RADIUS, EYE_HEIGHT, 0.0f), vec3(0, 0, 1) };
    s->players[1] = (Spawn3Player){ STILL_AT, vec3(-1.0f, 0.0f, -0.4f) };
    s->prev_walker = s->players[0].eye;
}

/* The things move: crawlers towards the nearest player, grazers wander, moths stay. */
static void move_marks(LabSpawner *s, float dt)
{
    for (int i = 0; i < SPAWN3_MAX; i++) {
        SpawnerMark *m = &s->marks[i];
        m->prev_pos = m->pos;
        if (!m->alive) continue;
        if (m->rule == RULE_CRAWLERS) {
            int who = 0;
            float best = 1.0e30f;
            for (int p = 0; p < PLAYER_COUNT; p++) {
                const Vec3 d = vec3_sub(s->players[p].eye, m->pos);
                if (vec3_dot(d, d) < best) { best = vec3_dot(d, d); who = p; }
            }
            const Vec3 to = vec3_sub(s->players[who].eye, m->pos);
            const Vec3 flat = vec3_normalise(vec3(to.x, 0.0f, to.z), vec3(0, 0, 0));
            m->pos = vec3_add(m->pos, vec3_scale(flat, CRAWL_SPEED * dt));
        } else if (m->rule == RULE_GRAZERS) {
            const float heading = (float)(m->random % 628u) * 0.01f + (float)s->spawn.tick * 0.002f;
            m->pos = vec3_add(m->pos, vec3(SDL_cosf(heading) * GRAZE_SPEED * dt, 0.0f, SDL_sinf(heading) * GRAZE_SPEED * dt));
        }
    }
}

static void lab_spawner_update(LabSpawner *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_FIRE)) { s->fast = !s->fast; s->presses++; }
    if (input_pressed(t->in, ACTION_ALT)) { day_clock_set(&s->clock, s->clock.day, START_HOUR); s->presses++; }
    s->clock.rate = s->fast ? FAST_RATE : 1u;
    day_clock_step(&s->clock, NULL);

    /* Player 0 walks by MOVE (W north, D east), looking the way it goes, kept on the field. */
    s->prev_walker = s->players[0].eye;
    const Vec3 step = vec3(t->in->move_x, 0.0f, -t->in->move_y);
    if (vec3_dot(step, step) > 1e-6f) {
        Vec3 *eye = &s->players[0].eye;
        *eye = vec3_add(*eye, vec3_scale(step, WALK_SPEED * t->dt));
        eye->x = SDL_clamp(eye->x, -WORLD_HALF, WORLD_HALF);
        eye->z = SDL_clamp(eye->z, -WORLD_HALF, WORLD_HALF);
        s->players[0].look = step;
    }

    move_marks(s, t->dt);
    DayLight light;
    day_light(NULL, NULL, &s->clock, 0.0f, &light);
    const Spawn3Game game = { .user = s, .stand = cb_stand, .light = cb_light, .make = cb_make, .where = cb_where,
                              .remove = cb_remove };
    spawn3_tick(&s->spawn, &game, s->players, PLAYER_COUNT, day_clock_hour(&s->clock), light.daylight, t->dt);
}

/* ---- The draw side ---------------------------------------------------------- */

static void flat_quad(Depth3 *d, float x0, float z0, float x1, float z1, float y, Color c, float glow)
{
    const Vec3 q[4] = { vec3(x0, y, z0), vec3(x1, y, z0), vec3(x1, y, z1), vec3(x0, y, z1) };
    depth3_polygon(d, q, 4, vec3(0, 1, 0), c, glow, DEPTH3_PATTERN_PLAIN);
}

/* A small upright marker: a box 'h' tall and 'w' wide on the ground at 'at'. */
static void marker(Depth3 *d, Vec3 at, float w, float h, Color c, float glow)
{
    static const Vec3 SIDES[4] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    for (int f = 0; f < 4; f++) {
        const Vec3 n = SIDES[f], u = vec3(n.z, 0.0f, -n.x);
        const Vec3 c0 = vec3_add(at, vec3_scale(n, w)), a = vec3_add(c0, vec3_scale(u, w)), b = vec3_sub(c0, vec3_scale(u, w));
        const Vec3 q[4] = { b, a, vec3(a.x, at.y + h, a.z), vec3(b.x, at.y + h, b.z) };
        depth3_polygon(d, q, 4, n, c, glow, DEPTH3_PATTERN_PLAIN);
    }
    flat_quad(d, at.x - w, at.z - w, at.x + w, at.z + w, at.y + h, c, glow);
}

/* The field's squares, the pond, the lamps' glow over their squares. */
static void draw_field(Depth3 *d)
{
    const int n = (int)(WORLD_HALF / CELL);
    for (int i = -n; i < n; i++) {
        for (int j = -n; j < n; j++) {
            const float x = (float)i * CELL, z = (float)j * CELL;
            const int k = cell_kind(vec3(x + 1.0f, 0.0f, z + 1.0f));
            const Color c = k == CELL_LAMP ? LAMP_GROUND : k == CELL_ROOF ? ROOF_GROUND : OPEN_GROUND;
            flat_quad(d, x, z, x + CELL, z + CELL, 0.0f, c, k == CELL_LAMP ? 0.05f : 0.0f);
            if (k == CELL_ROOF) flat_quad(d, x + 0.3f, z + 0.3f, x + CELL - 0.3f, z + CELL - 0.3f, 0.02f, ROOF_GROUND, 0.0f);
            if (k == CELL_LAMP) marker(d, vec3(x + CELL * 0.5f, 0.0f, z + CELL * 0.5f), 0.1f, 2.5f, LAMP_GROUND, 2.0f);
        }
    }
    const int sides = 24;
    Vec3 pond[24];
    for (int i = 0; i < sides; i++) {
        const float a = 2.0f * SDL_PI_F * (float)i / (float)sides;
        pond[i] = vec3(POND.x + POND_RADIUS * SDL_cosf(a), 0.03f, POND.z - POND_RADIUS * SDL_sinf(a));
    }
    depth3_polygon(d, pond, sides, vec3(0, 1, 0), POND_COLOUR, 0.0f, DEPTH3_PATTERN_PLAIN);
}

/* A player: a marker, its two bands as rings of posts (crawlers' 8 and 28 m),
 * and, for the walker, its view as a pale wedge. */
static void draw_player(Depth3 *d, const Spawn3Player *p, bool wedge)
{
    marker(d, vec3(p->eye.x, 0.0f, p->eye.z), 0.5f, 1.8f, PLAYER_COLOUR, 1.0f);
    static const float RADII[2] = { 8.0f, 28.0f };
    for (int r = 0; r < 2; r++) {
        for (int k = 0; k < 36; k++) {
            const float a = 2.0f * SDL_PI_F * (float)k / 36.0f;
            marker(d, vec3(p->eye.x + RADII[r] * SDL_cosf(a), 0.0f, p->eye.z + RADII[r] * SDL_sinf(a)), 0.12f, 0.5f,
                   BAND_COLOUR, 0.6f);
        }
    }
    if (!wedge) return;
    const Vec3 f = vec3_normalise(vec3(p->look.x, 0.0f, p->look.z), vec3(0, 0, 1));
    const Vec3 side = vec3(f.z, 0.0f, -f.x);
    const float reach = 30.0f, half = 0.866f;   /* 60 degrees either side: the spawner's view_cos of 0.5 */
    const Vec3 o = vec3(p->eye.x, 0.05f, p->eye.z);
    const Vec3 tri[3] = { o, vec3_add(o, vec3_scale(vec3_add(vec3_scale(f, 0.5f), vec3_scale(side, -half)), reach)),
                          vec3_add(o, vec3_scale(vec3_add(vec3_scale(f, 0.5f), vec3_scale(side, half)), reach)) };
    depth3_polygon(d, tri, 3, vec3(0, 1, 0), VIEW_COLOUR, 0.1f, DEPTH3_PATTERN_PLAIN);
}

static void draw_world(const LabSpawner *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    draw_field(d);
    Spawn3Player walker = s->players[0];
    walker.eye = vec3_add(s->prev_walker, vec3_scale(vec3_sub(s->players[0].eye, s->prev_walker), alpha));
    draw_player(d, &walker, true);
    draw_player(d, &s->players[1], false);
    for (int i = 0; i < SPAWN3_MAX; i++) {
        const SpawnerMark *m = &s->marks[i];
        if (!m->alive) continue;
        const Vec3 at = vec3_add(m->prev_pos, vec3_scale(vec3_sub(m->pos, m->prev_pos), alpha));
        const float h = m->rule == RULE_MOTHS ? 0.4f : 1.0f, lift = m->rule == RULE_MOTHS ? 1.5f : 0.0f;
        marker(d, vec3(at.x, lift, at.z), 0.45f, h, RULE_COLOURS[m->rule], 1.2f);
    }
    DayLight light;
    day_light(NULL, NULL, &s->clock, alpha, &light);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3(0.0f, 72.0f, -58.0f);
    scene.view = basis3_from_yaw_pitch_roll(0.0f, 0.86f, 0.0f);   /* looking north, down at the field */
    scene.time = time;
    scene.fog_density = 0.002f;
    scene.shadow_range = 60.0f;
    scene.shadow_far_range = 120.0f;
    scene.lens = (Depth3Lens){ .exposure = DEPTH3_EXPOSURE_MANUAL };
    day3_apply(&light, &scene, DAY3_LIGHT | DAY3_SKY | DAY3_EXPOSURE);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabSpawner *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, 900.0f), (float)GAME_WIDTH, 250.0f, HUD_PANEL);
    char line[200], clock[32];
    DayLight light;
    day_light(NULL, NULL, &s->clock, 0.0f, &light);
    snprintf(line, sizeof line, "%s%s  DAYLIGHT %.2f  ALIVE %d / %d  ATTEMPTS %d", day_clock_text(&s->clock, clock, sizeof clock),
             s->fast ? " (FAST)" : "", (double)light.daylight, s->spawn.alive, s->spawn.cfg.total_cap, s->spawn.attempts_last);
    lab_text(r, drawn ? line : "NO LIT PASS HERE (NO GPU)", vec2(40.0f, 790.0f), 22.0f, FONT_ALIGN_LEFT, HUD_TEXT);
    for (int i = 0; i < RULE_COUNT; i++) {
        const Spawn3Count *c = &s->spawn.counts[i];
        snprintf(line, sizeof line, "%s %d / %d  TRIED %u  MADE %u  GONE %u  %s", RULE_NAMES[i], c->alive,
                 s->spawn.rules[i].cap, (unsigned)c->attempts, (unsigned)c->spawned, (unsigned)c->despawned,
                 c->waiting == SPAWN3_SPAWNED ? "TRYING" : spawn3_reason_name(c->waiting));
        lab_text(r, line, vec2(40.0f, 826.0f + 28.0f * (float)i), 20.0f, FONT_ALIGN_LEFT, RULE_COLOURS[i]);
    }
    lab_text(r, "THE SPAWNER'S LAST NOTES", vec2(1460.0f, 790.0f), 18.0f, FONT_ALIGN_LEFT, HUD_TEXT);
    for (Uint32 age = 0; age < 6; age++) {
        const Spawn3Note *n = spawn3_recent(&s->spawn, age);
        if (n == NULL) break;
        snprintf(line, sizeof line, "%s %s X%u", RULE_NAMES[SDL_clamp(n->rule, 0, RULE_COUNT - 1)],
                 spawn3_reason_name(n->reason), (unsigned)n->repeats + 1u);
        lab_text(r, line, vec2(1460.0f, 826.0f + 26.0f * (float)age), 18.0f, FONT_ALIGN_LEFT, HUD_DIM);
    }
    lab_text(r, "MOVE: WALK   FIRE: FAST CLOCK   ALT: BACK TO 19:00", vec2(40.0f, 1000.0f), 20.0f, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_spawner_draw(const LabSpawner *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);
}

static void lab_spawner_bot(const LabSpawner *s, Input *in, Uint64 tick)
{
    /* Round a circle of WALK_RADIUS about the middle, anticlockwise seen from
     * above: along the tangent where the player is, steered back onto the
     * circle when it drifts off. */
    const Vec3 at = s->players[0].eye;
    const float a = SDL_atan2f(at.z, at.x), off = WALK_RADIUS - SDL_sqrtf(at.x * at.x + at.z * at.z);
    const float x = -SDL_sinf(a) * BOT_PUSH + SDL_cosf(a) * off * 0.05f;
    const float z = SDL_cosf(a) * BOT_PUSH + SDL_sinf(a) * off * 0.05f;
    in->axis[AXIS_MOVE_X] = SDL_clamp(x, -1.0f, 1.0f);
    in->axis[AXIS_MOVE_Y] = SDL_clamp(-z, -1.0f, 1.0f);
    in->down[ACTION_FIRE] = tick >= BOT_FAST && (tick - BOT_FAST) % 2400 < 3;   /* fast from 80 s, as set from 120 s ... */
}

/* ---- The self-check ------------------------------------------------------------- */

/* SPAWNER: from 19:00 through the night to 10:00 (75 s), every rule spawns, none passes its cap, the lab's things are
 * the spawner's, crawlers in the open burn at sunrise, and a frame draws
 * with nothing dropped. */
static void lab_spawner_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("spawner"), 1, 4500);
    const LabSpawner *s = LAB_AS(LabSpawner, &run.state);
    CHECK(!s->fast && day_clock_hour(&s->clock) > 9.9 && day_clock_hour(&s->clock) < 10.1);
    int alive[RULE_COUNT] = { 0 };
    for (int i = 0; i < SPAWN3_MAX; i++) {
        if (s->marks[i].alive) alive[s->marks[i].rule]++;
        CHECK(s->marks[i].alive == s->spawn.things[i].active);
    }
    for (int i = 0; i < RULE_COUNT; i++) {
        CHECK(alive[i] == s->spawn.counts[i].alive && alive[i] <= s->spawn.rules[i].cap);
        CHECK(s->made[i] > 0 && (Uint32)s->made[i] == s->spawn.counts[i].spawned);
    }
    CHECK(s->spawn.outcomes[SPAWN3_GONE_BURNED] > 0 && s->spawn.outcomes[SPAWN3_TOO_LIGHT] > 0);
    CHECK(s->spawn.attempts_last <= s->spawn.cfg.attempts_per_tick);
    static Vertex buffer[16384];
    static Renderer r;
    static Depth3Vertex verts[16384];
    static Depth3 d;
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    (void)renderer_begin_frame(&r);
    depth3_begin_collect(&d, verts, SDL_arraysize(verts));
    draw_world(s, &d, &r, 1.0f, 1.0f);
    draw_hud(s, &r, true);
    CHECK(d.dropped == 0 && d.count > 0);
    depth3_shutdown(&d);
    renderer_end_frame(&r);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(spawner, LabSpawner, "SPAWNER", "THINGS THAT COME AND GO BY RULES: LIGHT, HOURS, DISTANCE, CAPS. FIRE: FAST CLOCK",
           "world", lab_spawner_check);
