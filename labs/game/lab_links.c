/* =============================================================================
 * game/lab_links.c: the LINKS lab, a room whose pieces act on each other
 *
 * The lab of systems/links3d.h and the pieces it drives: switches
 * (switches3d.h), areas (areas3d.h), lamps that live (lamps3d.h), lifts
 * (lifts3d.h) and doors held by a link (doors3d.h), all read from a level
 * TEXT (systems/links3d_level.h: the LEVEL string below). Every kind of
 * source and of target is in the room once:
 *   a LEVER on the wall opens the GATE half a second later (and shuts it
 *     the next time: 'toggles'); the gate is locked at the level's START;
 *   walking onto the PAD lights its two lamps; leaving it puts them out;
 *   the gate OPENING wakes the SLEEPER, a walker held behind it;
 *   the sleeper KILLED sends the LIFT up;
 *   the CELL taken sounds an ALARM (a target of the lab's own: an event)
 *     and, a second later, fires the pad's link again (a CHAIN);
 *   a TIMER every second toggles the red BEACON.
 *
 * MOVE: walk (the marker faces the way it goes). ALT: use the switch ahead.
 * FIRE: strike a walker within reach.
 *
 * Three parts:
 *   the RULES (start, update): the engine's systems, ticked in a game's
 *     order (lifts, the marker's move, the switches, pickups, doors,
 *     walkers, areas, lamps, then the links that read their events);
 *   the BOT: walks to the lever, the pad, the cell, and strikes the
 *     sleeper when it comes;
 *   the DRAW: the room through the labs' lit pass, seen from above, and a
 *     line for each link's state.
 * The state holds the engine's pools themselves (about 290 KB: the doors'
 * and walkers' pools are the engine's full size), so LAB_STATE_BYTES
 * (game/lab.h) is sized for it.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "physics/brush3d.h"
#include "physics/pmove3d.h"
#include "render/renderer.h"
#include "systems/links3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/props3d_controls.h"
#include "systems/level3d_text.h"
#include "systems/links3d_level.h"
#include "game/labs_gpu.h"

enum { LAB_LINKS_BRUSHES = 8 };

typedef struct LabLinks {
    Brush3     brushes[LAB_LINKS_BRUSHES];   /* the floor and the wall (copied from the level text) */
    int        brush_count;
    Doors3     doors;
    Walkers3   walkers;
    Lifts3     lifts;
    Lamps3     lamps;
    Switches3  switches;
    Areas3     areas;
    Pickups3   pickups;
    Links3     links;
    PmoveBody  body;                         /* the marker: a walking body */
    Vec3       carry;                        /* the lift's move under it this tick */
    int        alarms;                       /* the lab's own target: events heard */
    int        kills, uses;
    int        lamps_lit_max;                /* the most lamps lit at once (the tests read it) */
    int        beacon_flips;                 /* the timer's toggles */
    bool       loaded;                       /* the level text read */
} LabLinks;

/* Starts the lab: reads the level text into the pools. */
static void lab_links_start(LabLinks *s, Uint64 seed);

/* One tick: every system in a game's order, then the links. */
static void lab_links_update(LabLinks *s, const LabTick *t);

/* The room from above through the labs' lit pass, then the links' lines. */
static void lab_links_draw(const LabLinks *s, Renderer *r, float alpha, float time);

/* Walks to the lever, the pad and the cell, and strikes the sleeper. */
static void lab_links_bot(const LabLinks *s, Input *in, Uint64 tick);

/* The lab's numbers: metres and seconds. */
static const float STRIKE_REACH = 2.5f;     /* FIRE hurts a walker this near */
static const int   STRIKE       = 1000;     /* enough to kill */
static const float EYE          = 1.5f;     /* the marker's eye over its feet, for ALT */
static const float HUD_X = 40.0f, HUD_Y = 860.0f, HUD_SIZE = 20.0f, HUD_STEP = 30.0f;
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f }, HUD_DIM = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The level, as text ----------------------------------------------------- */

static const char LEVEL[] =
    "box -12 -1 -12  12 0 12  mat plain\n"
    "wall -12 0 4  12 3 4  thick 0.2  mat plain\n"
    "  gap 0 2 3\n"
    "door   0 0 4      size 2 3 0.12  name gate\n"
    "switch -3 1.2 3.8 yaw 180  name lever\n"
    "walker 0 0 9      name sleeper\n"
    "pickup 6 0 -6     name cell\n"
    "lift   8 -0.25 -1 size 2 0.3 2  rise 2  name lift_a\n"
    "area   pad  -8 0 -8  -5 2 -5\n"
    "light -7.5 2.5 -6.5  radius 5  color 0.4 0.9 1  strength 1.6  group pad_lamps  off  fade 0.3\n"
    "light -5.5 2.5 -6.5  radius 5  color 0.4 0.9 1  strength 1.6  group pad_lamps  off  fade 0.3  pattern flicker rate 6 depth 0.4\n"
    "light  8 3 3         radius 6  color 1 0.3 0.2  strength 2.0  name beacon  off\n"
    "light  0 6 -2        radius 22 color 1 0.92 0.8 strength 0.6  pattern pulse rate 0.2 depth 0.3\n"
    "link level   start   gate       lock\n"
    "link level   start   sleeper    hold\n"
    "link lever   used    gate       open     toggles  delay 0.5\n"
    "link pad     entered pad_lamps  on       repeat   name pad_link\n"
    "link pad     left    pad_lamps  off      repeat\n"
    "link gate    opened  sleeper    wake\n"
    "link sleeper killed  lift_a     go\n"
    "link cell    taken   alarm      on\n"
    "link cell    taken   pad_link   fire     delay 1\n"
    "link level   every   beacon     toggle   every 1  repeat\n"
    "spawn 0 0 -9\n";

enum { KIND_DOOR, KIND_SWITCH, KIND_WALKER, KIND_PICKUP, KIND_LIFT };
enum { KEY_SIZE, KEY_RISE };
enum { REC_LINK };
static const Level3Word MATERIALS[] = { { "plain", 0 } };
static const Level3Key SIZE_KEYS[] = { LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 3, 3), LEVEL3_KEY_NUMBERS("rise", KEY_RISE, 1, 1) };
static const Level3Kind KINDS[] = {
    { "door", KIND_DOOR, SIZE_KEYS, 1 }, { "switch", KIND_SWITCH, NULL, 0 }, { "walker", KIND_WALKER, NULL, 0 },
    { "pickup", KIND_PICKUP, NULL, 0 },  { "lift", KIND_LIFT, SIZE_KEYS, 2 },
};
static const Level3Key LIGHT_KEYS[] = { LAMPS3_LEVEL_LIGHT_KEYS };
static const Level3RecordKind RECORDS[] = { LINKS3_LEVEL_RECORD("link", REC_LINK) };
static const Level3Words WORDS = {
    .materials = MATERIALS, .material_count = 1, .kinds = KINDS, .kind_count = (int)SDL_arraysize(KINDS),
    .light_keys = LIGHT_KEYS, .light_key_count = (int)SDL_arraysize(LIGHT_KEYS), .records = RECORDS, .record_count = 1,
};

/* The reader's arrays: only read while the lab starts (the state keeps what it needs). */
enum { MAX_BRUSHES = LAB_LINKS_BRUSHES, MAX_THINGS = 16, MAX_LIGHTS = 8, MAX_AREAS = 4, MAX_RECORDS = 16 };
static Brush3       g_brushes[MAX_BRUSHES];
static Level3Thing  g_things[MAX_THINGS];
static Level3Light  g_lights[MAX_LIGHTS];
static Level3Area   g_areas[MAX_AREAS];
static Level3Record g_records[MAX_RECORDS];
static Level3       g_level;
static int          g_made[MAX_THINGS];   /* what each thing became in its system, -1 none */

/* The names the engine does not know: the things, by their kind; "alarm", the lab's own target 0. */
static bool find_name(void *user, const char *name, Link3Thing *thing, Link3Set *set)
{
    (void)user;
    if (SDL_strcmp(name, "alarm") == 0) {
        *thing = LINK3_THING_GAME;
        link3_set_add(set, 0);
        return true;
    }
    static const Link3Thing OF_KIND[] = { [KIND_DOOR] = LINK3_THING_DOOR, [KIND_SWITCH] = LINK3_THING_SWITCH,
                                          [KIND_WALKER] = LINK3_THING_WALKER, [KIND_PICKUP] = LINK3_THING_PICKUP,
                                          [KIND_LIFT] = LINK3_THING_LIFT };
    const int i = level3_find_thing(&g_level, name, 0);
    if (i < 0 || g_made[i] < 0) return false;
    *thing = OF_KIND[g_things[i].kind];
    link3_set_add(set, g_made[i]);
    return true;
}

/* One thing of the text into its system; returns its index there. */
static int make_thing(LabLinks *s, const Level3Thing *t, Uint64 seed)
{
    const Vec3 size = vec3(level3_thing_number(t, KEY_SIZE, 0, 2.0f), level3_thing_number(t, KEY_SIZE, 1, 0.3f),
                           level3_thing_number(t, KEY_SIZE, 2, 2.0f));
    const Vec3 lo = vec3(t->pos.x - size.x * 0.5f, t->pos.y, t->pos.z - size.z * 0.5f);
    switch (t->kind) {
    case KIND_DOOR:   return doors3_add(&s->doors, lo, vec3_add(lo, size), vec3(0, size.y - 0.1f, 0), 0, 0);
    case KIND_SWITCH: return switches3_add(&s->switches, t->pos, t->yaw, SWITCH3_LEVER);
    case KIND_WALKER: return walkers3_spawn(&s->walkers, 0, t->pos, t->yaw, seed, NULL);
    case KIND_PICKUP: return pickups3_add(&s->pickups, 0, 1, t->pos, 0.0f);
    case KIND_LIFT: {
        const int k = lifts3_add(&s->lifts, lo, vec3_add(lo, size), 0);
        (void)lifts3_add_stop(&s->lifts, k, vec3(0, level3_thing_number(t, KEY_RISE, 0, 2.0f), 0));
        return k;
    }
    default: return -1;
    }
}

static void lab_links_start(LabLinks *s, Uint64 seed)
{
    g_level = (Level3){ .brushes = g_brushes, .brush_max = MAX_BRUSHES, .things = g_things, .thing_max = MAX_THINGS,
                        .lights = g_lights, .light_max = MAX_LIGHTS, .areas = g_areas, .area_max = MAX_AREAS,
                        .records = g_records, .record_max = MAX_RECORDS };
    doors3_init(&s->doors, NULL);
    walkers3_init(&s->walkers, NULL);
    lifts3_init(&s->lifts);
    lamps3_init(&s->lamps);
    switches3_init(&s->switches, NULL);
    areas3_init(&s->areas);
    pickups3_init(&s->pickups, NULL);
    links3_init(&s->links);
    if (!level3_parse(&g_level, LEVEL, &WORDS, NULL)) return;   /* the lab's own text: its check says if it reads */
    s->brush_count = g_level.brush_count;
    SDL_memcpy(s->brushes, g_brushes, sizeof(Brush3) * (size_t)g_level.brush_count);
    for (int i = 0; i < g_level.thing_count; i++) g_made[i] = make_thing(s, &g_things[i], seed + (Uint64)i);
    for (int i = 0; i < g_level.light_count; i++) (void)lamps3_add_level(&s->lamps, &g_lights[i]);
    for (int i = 0; i < g_level.area_count; i++) (void)areas3_add(&s->areas, g_areas[i].lo, g_areas[i].hi, 0);
    s->loaded = links3_from_level(&s->links, &g_level, REC_LINK, find_name, NULL, NULL) >= 0;
    const PmoveTuning tuning = pmove3_default_tuning();
    pmove3_spawn(&s->body, &tuning, g_level.spawn, 0.0f);
}

/* ---- The rules ------------------------------------------------------------- */

/* The bodies' trace: the brushes, the doors (hit 100 + k), the lifts (200 + k). */
static void room_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const LabLinks *s = user;
    brush3_trace_begin(out);
    for (int i = 0; i < s->brush_count; i++) {
        if (brush3_trace_may_touch(&s->brushes[i], start, end, half)) brush3_trace_clip(out, &s->brushes[i], i, start, end, half);
    }
    doors3_trace(&s->doors, out, 100, start, end, half);
    lifts3_trace(&s->lifts, out, 200, start, end, half);
    brush3_trace_finish(out, start, end);
}

static Walker3World walker_world(LabLinks *s)
{
    return (Walker3World){ .move = { room_trace, s } };
}

static bool take_any(void *user, int body, int pickup, int kind, int amount)
{
    (void)user, (void)body, (void)pickup, (void)kind, (void)amount;
    return true;
}

/* The lifts, carrying the marker and the walkers. */
static void tick_lifts(LabLinks *s, float dt)
{
    Lift3Body bodies[1 + WALKERS3_MAX];
    const PmoveTuning tuning = pmove3_default_tuning();
    const Vec3 c = pmove3_centre(&tuning, s->body.pos, false), h = pmove3_half(&tuning, false);
    int n = 0;
    bodies[n++] = (Lift3Body){ .lo = vec3_sub(c, h), .hi = vec3_add(c, h), .grounded = s->body.on_ground, .id = -1 };
    const Walker3World ww = walker_world(s);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (!walker3_alive(&s->walkers.items[i])) continue;
        walkers3_box(&s->walkers, &ww, i, &bodies[n].lo, &bodies[n].hi);
        bodies[n].grounded = s->walkers.items[i].body.on_ground;
        bodies[n++].id = i;
    }
    lifts3_tick(&s->lifts, bodies, n, &ww.move, dt);
    s->carry = bodies[0].carry;
    for (int k = 1; k < n; k++) s->walkers.items[bodies[k].id].body.pos = vec3_add(s->walkers.items[bodies[k].id].body.pos, bodies[k].carry);
}

/* The marker walks where MOVE points, facing that way; ALT uses the switch ahead. */
static void tick_marker(LabLinks *s, const LabTick *t)
{
    PmoveBody *b = &s->body;
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->pos = vec3_add(b->pos, s->carry);
    const float mx = t->in->move_x, mz = -t->in->move_y;   /* MOVE_Y -1 is forward: north */
    if (mx * mx + mz * mz > 0.0001f) b->yaw = SDL_atan2f(mx, mz);
    const float push = SDL_min(1.0f, SDL_sqrtf(mx * mx + mz * mz));
    const PmoveTuning tuning = pmove3_default_tuning();
    const PmoveCmd cmd = { .forward = push };
    const PmoveWorld pw = { room_trace, s };
    pmove3_tick(b, &tuning, &pw, &cmd, t->dt);
    switches3_tick(&s->switches, t->dt);
    if (input_pressed(t->in, ACTION_ALT)) {
        const Vec3 eye = vec3_add(b->pos, vec3(0, EYE, 0)), dir = vec3(SDL_sinf(b->yaw), 0, SDL_cosf(b->yaw));
        if (switches3_use(&s->switches, eye, dir, s->switches.cfg.reach, 0) >= 0) s->uses++;
    }
}

/* FIRE strikes the nearest living walker within reach. */
static void strike(LabLinks *s, const LabTick *t)
{
    if (!input_pressed(t->in, ACTION_FIRE)) return;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &s->walkers.items[i];
        if (!walker3_alive(m) || vec3_length(vec3_sub(m->body.pos, s->body.pos)) > STRIKE_REACH) continue;
        if (walkers3_hurt(&s->walkers, i, STRIKE, vec3(0, 0, 1))) s->kills++;
        return;
    }
}

/* The links' events this tick: the lab's own target, the beacon, sounds. */
static void read_links(LabLinks *s, const LabTick *t)
{
    for (int e = 0; e < s->links.event_count; e++) {
        const Link3Event *ev = &s->links.events[e];
        if (ev->to == LINK3_TO_GAME) {
            s->alarms++;
            lab_emit_at(t, EVT_LAB_BOOM, ev->index, s->body.pos);
        } else {
            if (ev->to == LINK3_TO_LAMP && ev->act == LINK3_TOGGLE) s->beacon_flips++;
            lab_emit_at(t, EVT_LAB_PING, ev->link, s->body.pos);
        }
    }
    int lit = 0;
    for (int k = 0; k < s->lamps.count; k++) lit += s->lamps.items[k].on ? 1 : 0;
    s->lamps_lit_max = SDL_max(s->lamps_lit_max, lit);
}

static void lab_links_update(LabLinks *s, const LabTick *t)
{
    if (!s->loaded) return;
    tick_lifts(s, t->dt);
    tick_marker(s, t);
    strike(s, t);
    const PmoveTuning tuning = pmove3_default_tuning();
    const Vec3 c = pmove3_centre(&tuning, s->body.pos, false), h = pmove3_half(&tuning, false);
    pickups3_tick(&s->pickups, t->dt);
    (void)pickups3_collect(&s->pickups, 0, c, h, take_any, s);
    Door3Body bodies[1 + WALKERS3_MAX];
    int n = 0;
    bodies[n++] = (Door3Body){ vec3_sub(c, h), vec3_add(c, h), 0, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, -1 };
    const Walker3World ww = walker_world(s);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (!s->walkers.items[i].active) continue;
        walkers3_box(&s->walkers, &ww, i, &bodies[n].lo, &bodies[n].hi);
        bodies[n].keys = 0;
        bodies[n].flags = walker3_alive(&s->walkers.items[i]) ? DOOR3_BODY_OPENS : 0;
        bodies[n++].id = i;
    }
    doors3_tick(&s->doors, bodies, n, t->dt);
    walkers3_tick(&s->walkers, &ww, s->body.pos, true, t->dt);
    const Area3Body me = { s->body.pos, 1, 0 };
    areas3_tick(&s->areas, &me, 1);
    lamps3_tick(&s->lamps, t->dt);
    const Links3World lw = { .doors = &s->doors, .lifts = &s->lifts, .lamps = &s->lamps, .switches = &s->switches,
                             .walkers = &s->walkers, .areas = &s->areas, .pickups = &s->pickups };
    links3_tick(&s->links, &lw, t->dt);
    read_links(s, t);
}

/* ---- The draw side ----------------------------------------------------------- */

static void draw_brushes(Depth3 *d, const LabLinks *s)
{
    for (int i = 0; i < s->brush_count; i++) {
        const Brush3 *b = &s->brushes[i];
        for (int p = 0; p < b->plane_count; p++) {
            Vec3 pts[BRUSH3_MAX_FACE_POINTS];
            const int n = brush3_face(b, p, pts);
            const Color c = i == 0 ? (Color){ 0.30f, 0.31f, 0.34f, 1 } : (Color){ 0.42f, 0.44f, 0.48f, 1 };
            if (n >= 3) depth3_polygon(d, pts, n, b->planes[p].normal, c, 0.0f, i == 0 ? DEPTH3_PATTERN_GRATING : DEPTH3_PATTERN_PANELS);
        }
    }
}

static void draw_things(Depth3 *d, const LabLinks *s, float alpha)
{
    for (int k = 0; k < s->doors.count; k++) {
        const Door3 *door = &s->doors.doors[k];
        const Vec3 off = mover3_slide_offset(door->slide, doors3_open_between(&s->doors, k, alpha));
        Vec3 h;
        const Frame3 f = props3_door_frame(door->mover.shape.mins, door->mover.shape.maxs, off, &h);
        const bool shut = door->held == DOOR3_HELD_SHUT;
        Props3Door look = props3_door_default(shut ? (Color){ 1, 0.1f, 0.05f, 1 } : (Color){ 0.3f, 0.9f, 0.95f, 1 }, shut);
        props3_door(d, &f, h, &look);
    }
    const Props3Switch lever = props3_switch_default();
    for (int k = 0; k < s->switches.count; k++) {
        const Frame3 f = frame3_yaw(s->switches.items[k].pos, s->switches.items[k].yaw);
        props3_switch(d, &f, &lever, switches3_lever(&s->switches, k, alpha));
    }
    const Props3Platform deck = props3_platform_default();
    for (int k = 0; k < s->lifts.count; k++) {
        const Lift3 *l = &s->lifts.items[k];
        const Vec3 off = lifts3_offset_between(&s->lifts, k, alpha);
        props3_platform(d, vec3_add(l->mover.shape.mins, off), vec3_add(l->mover.shape.maxs, off), &deck, l->at < 0 ? 1.0f : 0.0f);
    }
    for (int i = 0; i < s->pickups.count; i++) {
        if (!pickups3_present(&s->pickups, i)) continue;
        const Frame3 f = frame3_yaw(vec3_add(s->pickups.items[i].pos, vec3(0, 0.3f, 0)), 0.0f);
        shape_box_in(d, &f, vec3(0, 0, 0), vec3(0.2f, 0.2f, 0.2f), (Paint){ { 0.3f, 1.0f, 0.5f, 1 }, 1.5f });
    }
    for (int i = 0; i < WALKERS3_MAX; i++) {   /* a walker: a box, grey asleep, orange awake, dark when down */
        const Walker3 *m = &s->walkers.items[i];
        if (!m->active) continue;
        const Vec3 at = vec3_lerp(m->body.prev_pos, m->body.pos, alpha);
        const Color c = !walker3_alive(m) ? (Color){ 0.15f, 0.15f, 0.15f, 1 } : m->held ? (Color){ 0.5f, 0.5f, 0.55f, 1 } : (Color){ 1, 0.5f, 0.15f, 1 };
        const Frame3 f = frame3_yaw(at, m->body.yaw);
        shape_box_in(d, &f, vec3(0, walker3_alive(m) ? 0.9f : 0.2f, 0), vec3(0.35f, walker3_alive(m) ? 0.9f : 0.2f, 0.3f), (Paint){ c, 0.2f });
    }
    for (int k = 0; k < s->lamps.count; k++) {   /* each lamp's bulb, as bright as its light */
        const Frame3 f = frame3_yaw(s->lamps.items[k].lamp.light.pos, 0.0f);
        const Color c = s->lamps.items[k].lamp.light.color;
        shape_box_in(d, &f, vec3(0, 0, 0), vec3(0.12f, 0.06f, 0.12f), (Paint){ c, 0.2f + 3.0f * lamps3_brightness(&s->lamps, k, alpha) });
    }
    const Vec3 me = vec3_lerp(s->body.prev_pos, s->body.pos, alpha);
    const Frame3 f = frame3_yaw(me, s->body.yaw);
    shape_box_in(d, &f, vec3(0, 0.9f, 0), vec3(0.3f, 0.9f, 0.3f), (Paint){ { 0.4f, 1.0f, 0.5f, 1 }, 0.6f });
    shape_box_in(d, &f, vec3(0, 1.5f, 0.35f), vec3(0.08f, 0.08f, 0.1f), (Paint){ { 1, 1, 1, 1 }, 1.0f });   /* its nose: the way it faces */
}

static void draw_world(const LabLinks *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.time = time;
    scene.sun_dir = vec3(0.2f, 0.25f, 0.1f);
    scene.fov_x = 1.1f;
    depth3_look_at(&scene, vec3(0.0f, 20.0f, -19.0f), vec3(0.0f, 0.0f, 0.5f), vec3(0, 1, 0));
    draw_brushes(d, s);
    draw_things(d, s, alpha);
    (void)lamps3_feed(&s->lamps, d, alpha);   /* the living lamps into this frame */
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabLinks *s, Renderer *r)
{
    char line[160];
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 2.0f), (float)GAME_WIDTH, HUD_STEP * 5.0f, (Color){ 0, 0, 0, 0.55f });
    snprintf(line, sizeof line, "LINKS %d   FIRED %d %d %d %d %d %d %d %d   ALARMS %d   KILLS %d   BEACON %d",
             s->links.count, s->links.links[2].fired, s->links.links[3].fired, s->links.links[4].fired, s->links.links[5].fired,
             s->links.links[6].fired, s->links.links[7].fired, s->links.links[8].fired, s->links.links[9].fired,
             s->alarms, s->kills, s->beacon_flips);
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "LEVER: THE GATE   PAD: ITS LAMPS   GATE: WAKES THE SLEEPER   KILLED: THE LIFT", vec2(HUD_X, HUD_Y + HUD_STEP),
                   HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "CELL: AN ALARM, THEN THE PAD'S LINK   EVERY SECOND: THE BEACON", vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f),
                   HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, s->loaded ? "MOVE: WALK   ALT: USE THE SWITCH AHEAD   FIRE: STRIKE" : "THE LAB'S LEVEL TEXT DID NOT READ",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 3.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
}

static void lab_links_draw(const LabLinks *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r);
}

/* ---- The bot ------------------------------------------------------------------- */

/* Pushes MOVE towards (x, z); true once within 'near' metres. */
static bool walk_to(const LabLinks *s, Input *in, float x, float z, float near)
{
    const float dx = x - s->body.pos.x, dz = z - s->body.pos.z, d = SDL_sqrtf(dx * dx + dz * dz);
    if (d <= near) return true;
    const float k = SDL_min(1.0f, d) / d;
    in->axis[AXIS_MOVE_X] = dx * k;
    in->axis[AXIS_MOVE_Y] = -dz * k;
    return false;
}

static void lab_links_bot(const LabLinks *s, Input *in, Uint64 tick)
{
    if (s->switches.count == 0 || s->pickups.count == 0) return;
    for (int i = 0; i < WALKERS3_MAX; i++) {   /* the sleeper, come near: strike it */
        const Walker3 *m = &s->walkers.items[i];
        if (walker3_alive(m) && !m->held && vec3_length(vec3_sub(m->body.pos, s->body.pos)) < STRIKE_REACH - 0.3f) {
            in->down[ACTION_FIRE] = (tick % 20) == 0;
        }
    }
    if (s->uses == 0) {   /* to the lever, then face it (north) and use it */
        if (walk_to(s, in, -3.0f, 2.4f, 0.25f)) {
            in->axis[AXIS_MOVE_Y] = -0.02f;
            in->down[ACTION_ALT] = (tick % 30) == 0;
        }
    } else if (s->links.links[3].fired == 0) {   /* to the pad */
        (void)walk_to(s, in, -6.5f, -6.5f, 0.3f);
    } else if (pickups3_present(&s->pickups, 0)) {   /* to the cell */
        (void)walk_to(s, in, 6.0f, -6.0f, 0.2f);
    } else {
        (void)walk_to(s, in, 0.0f, -2.0f, 0.5f);   /* waits in the middle for the sleeper */
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
/* LINKS: in forty seconds of the bot's play every link has fired: the lever opened the gate, the pad lit its
 * lamps, the gate woke the sleeper, the bot killed it and the lift went up, the cell sounded the alarm and its
 * chain lit the pad again, and the timer flipped the beacon. */
static void lab_links_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("links"), 1, GAME_TICK_RATE * 40);
    const LabLinks *s = LAB_AS(LabLinks, &run.state);
    const Links3 *l = &s->links;
    CHECK(s->loaded && l->count == 10 && l->dropped == 0);
    CHECK(s->uses == 1 && s->doors.doors[0].held == DOOR3_HELD_OPEN && s->doors.doors[0].open >= 1.0f);
    CHECK(l->links[3].fired >= 2 && l->links[4].fired >= 1 && s->lamps_lit_max >= 2);   /* the pad, once by foot and once by the chain */
    CHECK(l->links[5].fired == 1 && s->kills == 1 && l->links[6].fired == 1 && lifts3_target(&s->lifts, 0) == 1);
    CHECK(s->alarms == 1 && l->links[8].fired == 1 && s->beacon_flips >= 30);
}

LAB_DEFINE(links, LabLinks, "LINKS", "A ROOM THAT RESPONDS: ITS SOURCES DRIVE A DOOR, LAMPS AND A LIFT", "world", lab_links_check);
