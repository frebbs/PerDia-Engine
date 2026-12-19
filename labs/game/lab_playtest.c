/* =============================================================================
 * game/lab_playtest.c: the PLAYTEST lab: an agent with a goal crosses a
 * small world, and the report says what happened (core/playtest.h,
 * systems/seeker3d.h)
 *
 * What it shows, from above: two rooms with a door between them, a pillar
 * in the west room, and a pad in the east room: the GOAL. A SEEKER (the
 * engine's first-person agent) plays a walking body through the same Input
 * a person gives (the move axes, the mouse's turn): it finds its way on a
 * walking map, round the pillar and through the door, to the pad. A WATCH
 * beside it fills a playtest's report from what happened, never from the
 * agent: the route (the rooms entered, when), the goal met and when, and
 * where it got STUCK, with the walking map's reason.
 *   ALT  shuts or opens the door: shut, it is a barrier on the map, no way
 *        leads to the pad, the seeker waits at the nearest place it can
 *        reach, and after PLAYTEST_STUCK_SECONDS the report says why
 *        ("a barrier (a locked door) cuts the way");
 *   FIRE starts a new run (the next seed: another start).
 * A run that meets its goal starts the next by itself, a moment later.
 *
 * The state holds no pointer it owns (the report's words point at string
 * literals). The world's solids and the walking map are statics of this
 * file, built again at every start from the constants below, so a run
 * started from the same seed is the same run, byte for byte: the labs test
 * plays it twice and compares.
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
#include "core/playtest.h"
#include "core/rng.h"
#include "input/agent.h"
#include "physics/brush3d.h"
#include "physics/pmove3d.h"
#include "render/font.h"
#include "render/neon.h"
#include "systems/seeker3d.h"

/* ---- The small world -------------------------------------------------------------- */

/* Its solids as boxes (metres): the floor, four outer walls, the inner wall
 * on both sides of the doorway, the pillar; then the door (DOOR_BOX: solid
 * and a barrier only while shut). */
static const Vec3 BOXES[][2] = {
    { { -10.0f, -1.0f, -6.0f }, { 10.0f, 0.0f, 6.0f } },
    { { -10.4f, 0.0f, -6.4f }, { 10.4f, 3.0f, -6.0f } },
    { { -10.4f, 0.0f, 6.0f }, { 10.4f, 3.0f, 6.4f } },
    { { -10.4f, 0.0f, -6.0f }, { -10.0f, 3.0f, 6.0f } },
    { { 10.0f, 0.0f, -6.0f }, { 10.4f, 3.0f, 6.0f } },
    { { -0.2f, 0.0f, -6.0f }, { 0.2f, 3.0f, -1.0f } },
    { { -0.2f, 0.0f, 1.0f }, { 0.2f, 3.0f, 6.0f } },
    { { -5.0f, 0.0f, -2.0f }, { -3.0f, 3.0f, 2.0f } },
    { { -0.15f, 0.0f, -1.0f }, { 0.15f, 3.0f, 1.0f } },
};
enum { BOX_COUNT = (int)(sizeof BOXES / sizeof BOXES[0]), DOOR_BOX = BOX_COUNT - 1 };

/* The lab's numbers: metres, seconds, radians; the drawing's screen units. */
static const Vec3  GOAL = { 8.0f, 0.0f, 0.0f };
static const float GOAL_RADIUS = 0.6f;            /* standing this near the pad meets the goal */
static const float START_X = -8.0f, START_Z = 4.0f;   /* the start: x, and z anywhere in -START_Z .. START_Z */
static const float MOUSE_TURN = 0.0025f;          /* radians a unit of mouse motion turns the view */
static const float NEXT_RUN = 1.5f;               /* seconds after a goal met before the next run */
static const float MAP_X = 560.0f, MAP_Y = 520.0f, SCALE = 40.0f;   /* the map's middle on screen, units a metre */
static const float TEXT_X = 1040.0f, TEXT_Y = 250.0f, TEXT_STEP = 34.0f, TEXT_SIZE = 19.0f;
static const Color WALL = { 0.35f, 0.45f, 0.7f, 1.0f };
static const Color DOOR_SHUT = { 1.0f, 0.35f, 0.3f, 1.0f };
static const Color DOOR_OPEN = { 0.3f, 0.6f, 0.4f, 1.0f };
static const Color BODY = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color PAD = { 0.45f, 1.0f, 0.45f, 1.0f };
static const Color TEXT = { 0.6f, 0.75f, 0.9f, 1.0f };
static const Color WARN = { 1.0f, 0.75f, 0.3f, 1.0f };

typedef struct LabPlaytest {
    Uint64        seed;        /* the lab's seed; run k starts from seed + k */
    int           runs;        /* runs begun */
    int           met_runs;    /* runs that met the goal */
    bool          door_shut;
    PmoveBody     body;
    Input         in;          /* the seeker's Input, kept from tick to tick (its memory of what it held) */
    Seeker3       seeker;
    float         met_wait;    /* seconds since the goal was met (0: not met) */
    PlaytestWatch watch;       /* the report of the run */
} LabPlaytest;

static Brush3     g_brushes[BOX_COUNT];   /* the solids: built from BOXES at every start */
static Seeker3Map g_map;                  /* the walking map: built at every start, relinked as the door changes */

/* ---- The world's answers --------------------------------------------------------------- */

/* Sweeps a box through the solids; the door only while shut. 'user' is the state, only read. */
static void lab_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const LabPlaytest *s = user;
    brush3_trace_begin(out);
    for (int i = 0; i < BOX_COUNT; i++) {
        if (i != DOOR_BOX || s->door_shut) brush3_trace_clip(out, &g_brushes[i], i, start, end, half);
    }
    brush3_trace_finish(out, start, end);
}

/* The map's trace: the solids without the door, which is the map's barrier instead (as a game's doors are). */
static void nav_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    (void)user;
    Trace3 t;
    brush3_trace_begin(&t);
    for (int i = 0; i < DOOR_BOX; i++) brush3_trace_clip(&t, &g_brushes[i], i, start, end, half);
    brush3_trace_finish(&t, start, end);
    *out = (Nav3dTrace){ t.fraction, t.start_solid, t.end, t.normal };
}

static int nav_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    (void)user;
    int n = 0;
    for (int i = 0; i < DOOR_BOX && n < max; i++) {
        if (brush3_top_at(&g_brushes[i], x, z, min_normal_y, &tops[n])) n++;
    }
    return n;
}

static bool nav_barrier(void *user, int i, Vec3 *lo, Vec3 *hi)
{
    const LabPlaytest *s = user;
    if (i != 0 || !s->door_shut) return false;
    *lo = BOXES[DOOR_BOX][0];
    *hi = BOXES[DOOR_BOX][1];
    return true;
}

static Nav3dWorld nav_world(const LabPlaytest *s)
{
    return (Nav3dWorld){ .user = (void *)s, .trace = nav_trace, .floors = nav_floors, .barrier = nav_barrier, .barrier_count = 1 };
}

static const char *place_name(Vec3 p)
{
    return p.x < 0.0f ? "west room" : "east room";
}

/* The report's game: one goal (its check is the lab's own), no levels or agents. */
static const PlaytestGoal LAB_GOALS[] = { { "reach", "stand on the pad in the east room", 60.0f, NULL } };
static const PlaytestGame LAB_GAME = { .goals = LAB_GOALS, .goal_count = 1 };

/* ---- The agent ------------------------------------------------------------------------- */

/* The seeker as an Agent (input/agent.h): it sees the lab's world (the
 * observation) and gives the Input; 'self' is its Seeker3 in the state. */
static void seeker_act(void *self, const AgentView *view, Input *out)
{
    const LabPlaytest *s = view->observation;
    Seeker3Sees v;
    SDL_zero(v);
    v.active = s->met_wait <= 0.0f;
    v.feet = s->body.pos;
    v.yaw = s->body.yaw;
    v.pitch = s->body.pitch;
    v.eye = s->body.eye;
    v.ground_speed = pmove3_ground_speed(&s->body);
    v.has_goal = true;
    v.goal = GOAL;
    v.arrive = 0.2f;
    v.turn_per_mouse = MOUSE_TURN;
    v.fire = v.jump = -1;   /* nothing to shoot, and the labs have no jump: the seeker sidesteps when held up */
    seeker3_act(self, &g_map, &v, view->tick, out);
}

/* ---- The lab ------------------------------------------------------------------------------ */

static void begin_run(LabPlaytest *s)
{
    const Uint64 seed = s->seed + (Uint64)s->runs;
    Rng rng;
    rng_seed(&rng, seed, 5u);
    const PmoveTuning tuning = pmove3_default_tuning();
    pmove3_spawn(&s->body, &tuning, vec3(START_X, 0.0f, rng_float_range(&rng, -START_Z, START_Z)), rng_float_range(&rng, -SDL_PI_F, SDL_PI_F));
    SDL_zero(s->in);
    seeker3_init(&s->seeker);
    s->met_wait = 0.0f;
    playtest_watch_start(&s->watch, &LAB_GAME, 0, "two rooms", "seeker", seed);
    s->runs++;
}

static void lab_playtest_start(LabPlaytest *s, Uint64 seed)
{
    s->seed = seed;
    for (int i = 0; i < BOX_COUNT; i++) brush3_box(&g_brushes[i], BOXES[i][0], BOXES[i][1], 0);
    Nav3dConfig cfg = nav3d_config_default();
    cfg.lo_x = -10.0f;
    cfg.lo_z = -6.0f;
    cfg.hi_x = 10.0f;
    cfg.hi_z = 6.0f;
    const PmoveTuning tuning = pmove3_default_tuning();
    cfg.half = pmove3_half(&tuning, false);
    cfg.step_height = tuning.step_height;
    const Nav3dWorld nw = nav_world(s);
    seeker3_map_build(&g_map, &cfg, &nw);
    begin_run(s);
}

/* The watch's tick: the readout, the goal, the reason for a stuck. */
static void watch_tick(LabPlaytest *s, bool met)
{
    const PlaytestState st = { .playing = true, .alive = true, .at = s->body.pos, .health = 100,
                               .place = place_name(s->body.pos), .remaining = seeker3_map_walk(&g_map, s->body.pos, GOAL) };
    PlaytestState judged = st;
    if (judged.remaining >= NAV3D_FAR) judged.remaining = PLAYTEST_FAR;
    const PlaytestGoalState goal = met ? PLAYTEST_MET : PLAYTEST_GOING;
    if (playtest_watch_tick(&s->watch, &LAB_GAME, &judged, NULL, 0, &goal)) {
        char why[PLAYTEST_WHY];
        const Nav3dWorld nw = nav_world(s);
        seeker3_map_why(&g_map, &nw, s->body.pos, GOAL, why, sizeof why);
        playtest_watch_why(&s->watch, why);
    }
}

static void lab_playtest_update(LabPlaytest *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_ALT)) {
        s->door_shut = !s->door_shut;
        lab_emit(t, EVT_LAB_PING, s->door_shut ? 1 : 0, MAP_X);
    }
    if (s->met_wait > 0.0f) s->met_wait += t->dt;
    if (input_pressed(t->in, ACTION_FIRE) || s->met_wait >= NEXT_RUN) begin_run(s);
    const Nav3dWorld nw = nav_world(s);
    seeker3_map_follow(&g_map, &nw);   /* the door as it is now */
    /* The seeker gives the Input, as any agent does; the body takes it as a game's player would. */
    const Agent who = { .name = "seeker", .sees = AGENT_SEES_OBSERVATION, .act = seeker_act, .self = &s->seeker };
    const AgentView offered = { .tick = (Uint64)s->watch.report.ticks + 1, .observation = s };
    agent_act(&who, &offered, &s->in);
    const PmoveTuning tuning = pmove3_default_tuning();
    s->body.prev_pos = s->body.pos;
    s->body.prev_yaw = s->body.yaw;
    s->body.yaw = angle_delta(0.0f, s->body.yaw + s->in.mouse_dx * MOUSE_TURN);
    const PmoveCmd cmd = { .forward = -s->in.move_y, .side = s->in.move_x };
    const PmoveWorld pw = { lab_trace, s };
    pmove3_tick(&s->body, &tuning, &pw, &cmd, t->dt);
    if (s->met_wait > 0.0f) return;   /* the run is over: its report stays as it ended */
    const bool met = vec3_length(vec3(s->body.pos.x - GOAL.x, 0.0f, s->body.pos.z - GOAL.z)) < GOAL_RADIUS;
    const int stuck_before = s->watch.report.stuck_count;
    watch_tick(s, met);
    if (s->watch.report.stuck_count > stuck_before) lab_emit(t, EVT_LAB_PING, 2, MAP_X);
    if (met) {
        playtest_watch_end(&s->watch, PLAYTEST_END_MET, 0);
        s->met_runs++;
        s->met_wait = t->dt;
        lab_emit(t, EVT_LAB_BOOM, 0, MAP_X);
    }
}

/* ---- Drawing ------------------------------------------------------------------------------- */

static Vec2 to_screen(float x, float z)
{
    return vec2(MAP_X + x * SCALE, MAP_Y - z * SCALE);   /* north (+z) up */
}

static void draw_box(Renderer *r, const Vec3 *box, Color c, float fill)
{
    const Vec2 a = to_screen(box[0].x, box[0].z), b = to_screen(box[1].x, box[1].z);
    neon_panel(r, vec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), vec2(SDL_fabsf(b.x - a.x), SDL_fabsf(b.y - a.y)), c, fill);
}

static void draw_world(const LabPlaytest *s, Renderer *r, float alpha)
{
    for (int i = 1; i < DOOR_BOX; i++) draw_box(r, BOXES[i], WALL, 0.25f);
    draw_box(r, BOXES[DOOR_BOX], s->door_shut ? DOOR_SHUT : DOOR_OPEN, s->door_shut ? 0.6f : 0.05f);
    neon_ngon(r, to_screen(GOAL.x, GOAL.z), GOAL_RADIUS * SCALE, 6, 0.0f, 3.0f, PAD);
    const PlaytestReport *rep = &s->watch.report;
    for (int i = 1; i < rep->track_count; i++) {   /* the track: a point a second */
        neon_line(r, to_screen(rep->track[i - 1].x, rep->track[i - 1].z), to_screen(rep->track[i].x, rep->track[i].z), 2.0f, color_scale(BODY, 0.5f));
    }
    for (int i = 0; i < SDL_min(rep->stuck_count, PLAYTEST_STUCK_MAX); i++) neon_ngon(r, to_screen(rep->stuck[i].at.x, rep->stuck[i].at.z), 14.0f, 4, 0.0f, 3.0f, WARN);
    const Vec3 p = vec3_lerp(s->body.prev_pos, s->body.pos, alpha);
    const Vec2 at = to_screen(p.x, p.z);
    neon_ring(r, at, 0.4f * SCALE, 20, 3.0f, BODY);
    neon_line(r, at, vec2(at.x + SDL_sinf(s->body.yaw) * 0.9f * SCALE, at.y - SDL_cosf(s->body.yaw) * 0.9f * SCALE), 3.0f, BODY);
    neon_line(r, at, to_screen(s->seeker.steer.x, s->seeker.steer.z), 1.5f, color_scale(PAD, 0.6f));   /* where it walks */
}

/* One line of the readout, 'row' lines down. */
static void line(Renderer *r, int row, const char *text, Color c)
{
    font_draw_text(r, text, vec2(TEXT_X, TEXT_Y + TEXT_STEP * (float)row), TEXT_SIZE, FONT_ALIGN_LEFT, c);
}

static void draw_report(const LabPlaytest *s, Renderer *r)
{
    const PlaytestReport *rep = &s->watch.report;
    const float rate = (float)GAME_TICK_RATE;
    char text[200];
    snprintf(text, sizeof text, "RUN %d  SEED %llu  SEEKER, GOAL: REACH THE PAD", s->runs, (unsigned long long)rep->seed);
    line(r, 0, text, TEXT);
    if (rep->result == PLAYTEST_MET) snprintf(text, sizeof text, "GOAL MET AT %.2f S", (double)((float)rep->result_tick / rate));
    else snprintf(text, sizeof text, "GOING: %.2f S", (double)((float)rep->ticks / rate));
    line(r, 1, text, rep->result == PLAYTEST_MET ? PAD : TEXT);
    int row = 3;
    for (int i = 0; i < SDL_min(rep->route_count, 4); i++, row++) {
        snprintf(text, sizeof text, "ROUTE  %6.2f S  %s", (double)((float)rep->route[i].tick / rate), rep->route[i].place);
        line(r, row, text, TEXT);
    }
    snprintf(text, sizeof text, "STUCK  %d TIME%s, %.2f S IN ALL", rep->stuck_count, rep->stuck_count == 1 ? "" : "S", (double)((float)rep->stuck_ticks / rate));
    line(r, ++row, text, rep->stuck_count > 0 ? WARN : TEXT);
    if (rep->stuck_count > 0) {
        const PlaytestStuck *st = &rep->stuck[SDL_min(rep->stuck_count, PLAYTEST_STUCK_MAX) - 1];
        const char *colon = SDL_strstr(st->why, "): ");   /* the reason after the place nav3d names */
        line(r, ++row, colon != NULL ? colon + 3 : st->why, WARN);
    }
    snprintf(text, sizeof text, "RUNS MET  %d OF %d", s->met_runs, s->runs);
    line(r, row + 2, text, TEXT);
    line(r, row + 4, s->door_shut ? "ALT: OPEN THE DOOR" : "ALT: SHUT THE DOOR", s->door_shut ? DOOR_SHUT : TEXT);
    line(r, row + 5, "FIRE: A NEW RUN (THE NEXT SEED)", TEXT);
}

static void lab_playtest_draw(const LabPlaytest *s, Renderer *r, float alpha, float time)
{
    (void)time;
    draw_world(s, r, alpha);
    draw_report(s, r);
}

/* Shuts the door at once, opens it after twelve seconds (so a stuck is
 * found and then left), and shuts it again now and then. */
static void lab_playtest_bot(const LabPlaytest *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_ALT] = tick == 3 || tick % (GAME_TICK_RATE * 12) == 0;
}

/* ---- The self-check ----------------------------------------------------------------------------- */

/* Plays 'ticks' ticks of a fresh run from 'seed', the door shut or open
 * from the start and nothing pressed; the report's text into 'text'. */
static void play(LabPlaytest *s, Uint64 seed, bool shut, int ticks, char *text, size_t size)
{
    static EventQueue events;
    static Input none;
    Rng rng;
    rng_seed(&rng, seed, 1u);
    SDL_zerop(s);
    lab_playtest_start(s, seed);
    s->door_shut = shut;
    const LabTick t = { .in = &none, .dt = GAME_TICK_DT, .events = &events, .rng = &rng };
    for (int k = 0; k < ticks && s->met_wait <= 0.0f; k++) {
        events_clear(&events);
        lab_playtest_update(s, &t);
    }
    (void)playtest_report_text(&s->watch.report, text, size);
}

/* The seeker meets the goal through the open door; the same seed gives the
 * same report byte for byte and another seed another run; with the door
 * shut the report finds it stuck, and says the barrier is why. */
static void lab_playtest_check(void)
{
    static LabPlaytest a, b;
    static char ta[4096], tb[4096];
    play(&a, 9, false, GAME_TICK_RATE * 20, ta, sizeof ta);
    CHECK(a.watch.report.result == PLAYTEST_MET && a.watch.report.stuck_count == 0);
    CHECK(a.watch.report.route_count == 2 && SDL_strcmp(a.watch.report.route[1].place, "east room") == 0);
    play(&b, 9, false, GAME_TICK_RATE * 20, tb, sizeof tb);
    CHECK(ta[0] != '\0' && SDL_strcmp(ta, tb) == 0);
    play(&b, 10, false, GAME_TICK_RATE * 20, tb, sizeof tb);
    CHECK(b.watch.report.result == PLAYTEST_MET && SDL_strcmp(ta, tb) != 0);
    play(&b, 9, true, GAME_TICK_RATE * 12, tb, sizeof tb);
    REQUIRE(b.watch.report.stuck_count >= 1);
    CHECK(b.watch.report.result == PLAYTEST_GOING && SDL_strstr(b.watch.report.stuck[0].why, "barrier") != NULL);
    CHECK(b.body.pos.x < 0.0f);   /* it waited on the near side of the door */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(playtest, LabPlaytest, "PLAYTEST", "AN AGENT WITH A GOAL, AND A REPORT OF WHAT HAPPENED", "controls", lab_playtest_check);
