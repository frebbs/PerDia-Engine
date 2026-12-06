/* =============================================================================
 * game/lab_streets.c: the STREETS lab, life on a town's streets: cars on
 * the roads and people on the pavements (systems/traffic.h, drawn by
 * render3d/traffic3d.h in a town drawn by render3d/town3d.h)
 *
 * What it shows: a town from a seed (systems/cityplan.h) at eight in the
 * morning, its rush hour: cars, vans, buses and lorries driving on the left
 * in lanes, following each other, slowing for the junctions and crossing
 * them one at a time, parked along the residential streets; people
 * leaving their homes by their doors and walking the pavements to work,
 * crossing at the junctions. The camera drifts low along the high street.
 * The HUD says how many vehicles drive and are parked, how many people
 * walk, what is drawn and at which level, and the traffic's step time.
 *
 * ALT turns day to night and back (head and tail lights glow, the nearest
 * cars light the road, the street lamps come on). FIRE starts the drift
 * again. LOOK turns the view; MOVE Y (W, S) runs the drift faster or slower.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, only
 * the LabTick in start and update: the state is the drift's clock, the
 * view's turn, day or night and the ticks played. The plan, the town, the
 * traffic and the meshes are the draw side's (file-scope statics, made the
 * first time the lit pass is handed over): the traffic is stepped there,
 * one fixed step a tick played, its eye worked out from the tick, so what
 * it shows is a pure function of the seed and the ticks.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/jobs.h"
#include "render/font.h"
#include "render3d/orient3d.h"
#include "render3d/town3d.h"
#include "render3d/traffic3d.h"
#include "systems/cityplan.h"
#include "systems/traffic.h"
#include "game/labs_gpu.h"

typedef struct LabStreets {
    float  clock, prev_clock;   /* seconds into the drift (prev_: last tick's, for smooth drawing) */
    float  turn, prev_turn;     /* the view turned off the street, radians */
    float  tilt, prev_tilt;
    Uint32 ticks;               /* ticks played: the traffic is stepped to match */
    bool   night;
    int    drifts, toggles;     /* FIRE and ALT presses (the tests read them) */
} LabStreets;

/* Starts the lab: day, the drift at its start. */
static void lab_streets_start(LabStreets *s, Uint64 seed);

/* One tick: the drift's clock runs; FIRE starts it again, ALT day or night, LOOK the view. */
static void lab_streets_update(LabStreets *s, const LabTick *t);

/* Makes the town and its traffic the first time, steps the traffic to the ticks played, draws, then the HUD. */
static void lab_streets_draw(const LabStreets *s, Renderer *r, float alpha, float time);

/* Lets the drift run: night at 5 s, day again at 25 s, every 40 s. */
static void lab_streets_bot(const LabStreets *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const Uint64 TOWN_SEED   = 7;
static const int    WORKERS     = 6;          /* the job queue's threads */
static const float  STEP        = 1.0f / 60.0f;   /* the traffic's step: one a tick */
static const int    CATCH_UP    = 240;        /* traffic steps a frame at most (the first frame after a pause) */
static const float  HEIGHT      = 7.0f;       /* the eye over the street */
static const float  BACK        = 4.0f;       /* ... and this far to the side of its middle */
static const float  DRIFT_RATE  = 4.0f;       /* metres a second along it */
static const float  PITCH       = 0.24f;      /* looking down a little */
static const float  TURN_RATE   = 0.8f, CLOCK_PUSH = 3.0f;
static const float  GROUND_HALF = 30000.0f;
static const float  FOV         = 1.25f;
static const float  HUD_X = 40.0f, HUD_Y = 960.0f, HUD_STEP = 34.0f, HUD_SIZE = 22.0f;
static const Color  HUD_TEXT = { 0.85f, 0.92f, 1.0f, 1.0f };
static const Color  HUD_DIM  = { 0.55f, 0.65f, 0.75f, 1.0f };
static const Color  FIELDS   = { 0.25f, 0.36f, 0.17f, 1 };

static void lab_streets_start(LabStreets *s, Uint64 seed)
{
    (void)seed;   /* the town is TOWN_SEED's: one town, the same every run */
    s->clock = s->prev_clock = 0.0f;
}

static void lab_streets_update(LabStreets *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_clock = s->clock;
    s->prev_turn = s->turn;
    s->prev_tilt = s->tilt;
    s->ticks++;
    s->clock = SDL_max(s->clock + t->dt * (1.0f - in->move_y * CLOCK_PUSH), 0.0f);   /* move_y is -1 for W: faster */
    s->turn += (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt;
    s->tilt = SDL_clamp(s->tilt + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt, -0.6f, 0.6f);
    if (input_pressed(in, ACTION_FIRE)) {
        s->clock = s->prev_clock = 0.0f;
        s->drifts++;
        lab_emit(t, EVT_LAB_CHANGED, s->drifts, 0.0f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->night = !s->night;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->night ? 1 : 0, 0.0f);
    }
}

/* ---- The draw side: the plan, the town, the traffic, the meshes ----------------------- */

enum { PATH_MAX = 48 };   /* points of the street the drift follows */

static CityPlan g_plan;          /* about 4 MB: static */
static Town3    g_town;          /* about 4 MB */
static Traffic  g_traffic;       /* about 3.6 MB */
static Traffic3 g_cars;          /* the vehicles' and people's meshes */
static Jobs     g_jobs;          /* the queue the town borrows */
static bool     g_made, g_tried;
static Uint32   g_stepped;       /* traffic steps taken: one a tick played */
static Vec2     g_path[PATH_MAX];
static int      g_path_count;
static float    g_frame_ms, g_step_ms;
static Uint64   g_last_ns;

/* lab_gpu_on_release: the meshes go before the pass. */
static void release_draw(void)
{
    traffic3_release(&g_cars);
    town3_release(&g_town);
    g_made = false;
    g_tried = false;
}

/* lab_on_leave: the meshes, then the queue. */
static void leave(void)
{
    release_draw();
    jobs_shutdown(&g_jobs);
}

/* The drift's street: the longest high street segment near the centre, then on along its street. */
static void choose_street(void)
{
    int best = -1;
    float best_len = 0.0f;
    for (int i = 0; i < g_plan.road_count; i++) {
        const CityRoad *rd = &g_plan.roads[i];
        const Vec2 a = g_plan.junctions[rd->a].pos, b = g_plan.junctions[rd->b].pos;
        const float len = vec2_length(vec2_sub(b, a)) * (rd->kind == CITYPLAN_ROAD_HIGH_STREET ? 2.0f : 1.0f);
        if (rd->kind > CITYPLAN_ROAD_HIGH_STREET || vec2_length(a) > g_plan.core_radius * 2.0f || len <= best_len) continue;
        best = i;
        best_len = len;
    }
    g_path_count = 0;
    g_path[g_path_count++] = best < 0 ? vec2(0.0f, 0.0f) : g_plan.junctions[g_plan.roads[best].a].pos;
    int road = best, at = best < 0 ? -1 : g_plan.roads[best].a;
    while (road >= 0 && g_path_count < PATH_MAX) {
        const CityRoad *rd = &g_plan.roads[road];
        at = rd->a == at ? rd->b : rd->a;
        g_path[g_path_count++] = g_plan.junctions[at].pos;
        int next = -1;
        for (int i = 0; i < g_plan.road_count && next < 0; i++) {
            const CityRoad *n = &g_plan.roads[i];
            if (i != road && n->street == rd->street && (n->a == at || n->b == at)) next = i;
        }
        road = next;
    }
    if (g_path_count < 2) g_path[g_path_count++] = vec2(0.0f, 100.0f);
}

/* The streets' description: the morning's rush, on the left. */
static TrafficDesc streets_desc(void)
{
    TrafficDesc td = traffic_desc_default(TOWN_SEED);
    td.drive = TRAFFIC_DRIVE_LEFT;
    td.time_of_day = 8.0f * 3600.0f;
    td.vehicles = 1100;
    td.parked = 600;
    td.people = TRAFFIC_MAX_PEOPLE;
    return td;
}

/* Makes the queue, the plan, the town, the traffic and the meshes (once). */
static void make_streets(Depth3 *d)
{
    if (g_made || g_tried) return;
    g_tried = true;
    if (!jobs_init(&g_jobs, WORKERS, "lab_streets")) (void)jobs_init(&g_jobs, 0, "lab_streets");
    lab_on_leave(leave);
    const CityPlanDesc pd = cityplan_desc_default(TOWN_SEED);
    if (!cityplan_generate(&pd, &g_plan)) return;
    choose_street();
    Town3Desc desc = town3_desc_default();
    desc.jobs = &g_jobs;
    const TrafficDesc td = streets_desc();
    const Traffic3Desc cd = traffic3_desc_default();
    if (!town3_init(&g_town, d, &g_plan, &desc) || !traffic_init(&g_traffic, &g_plan, &td) || !traffic3_init(&g_cars, d, &cd)) return;
    g_stepped = 0;
    g_made = true;
    (void)lab_gpu_on_release(release_draw);
}

/* The point 's' metres along the street, and its way there (out: 'dir'). */
static Vec2 along_street(float s, Vec2 *dir)
{
    for (int i = 0; i + 1 < g_path_count; i++) {
        const Vec2 a = g_path[i], b = g_path[i + 1];
        const float len = vec2_length(vec2_sub(b, a));
        *dir = vec2_normalise(vec2_sub(b, a), vec2(0.0f, 1.0f));
        if (s <= len || i + 2 == g_path_count) return vec2_add(a, vec2_scale(*dir, SDL_min(s, len)));
        s -= len;
    }
    *dir = vec2(0.0f, 1.0f);
    return g_path[0];
}

/* The camera at 'clock' seconds into the drift: over the street, a little to its side. */
static void drift(float clock, float turn, float tilt, Vec3 *eye, Basis3 *view)
{
    Vec2 dir;
    const Vec2 at = along_street(clock * DRIFT_RATE, &dir);
    const Vec2 side = vec2(dir.y, -dir.x);
    *eye = vec3(at.x + side.x * BACK, HEIGHT, at.y + side.y * BACK);
    const float yaw = SDL_atan2f(dir.x, dir.y) - 0.25f;   /* yaw 0 looks north (+z); a little towards the street's middle */
    *view = basis3_from_yaw_pitch_roll(yaw + turn, SDL_clamp(PITCH + tilt, -0.5f, 1.4f), 0.0f);
}

/* Steps the traffic to the ticks played, each step's eye where the drift was then. */
static void step_traffic(const LabStreets *s)
{
    const Uint64 t0 = SDL_GetTicksNS();
    int steps = 0;
    if (s->ticks < g_stepped) g_stepped = s->ticks;   /* the lab restarted: carry on from here */
    while (g_stepped < s->ticks && steps < CATCH_UP) {
        Vec3 eye;
        Basis3 view;
        drift((float)g_stepped * STEP, 0.0f, 0.0f, &eye, &view);   /* the drift's clock at that tick (unpushed) */
        traffic_step(&g_traffic, STEP, vec2(eye.x, eye.z));   /* the town is at the origin, unturned: the plan's frame */
        g_stepped++;
        steps++;
    }
    if (steps > 0) g_step_ms += ((float)(SDL_GetTicksNS() - t0) / 1.0e6f / (float)steps - g_step_ms) * 0.1f;
}

/* The scene: the drift's camera, the sun by day, a dark sky by night. */
static void make_scene(const LabStreets *s, float alpha, float time, Depth3Scene *scene)
{
    const float clock = s->prev_clock + (s->clock - s->prev_clock) * alpha;
    const float turn = s->prev_turn + (s->turn - s->prev_turn) * alpha, tilt = s->prev_tilt + (s->tilt - s->prev_tilt) * alpha;
    depth3_scene_default(scene);
    drift(clock, turn, tilt, &scene->eye, &scene->view);
    scene->time = time;
    scene->fov_x = FOV;
    scene->near = 0.25f;
    scene->fog_density = 0.0004f;
    scene->fog_falloff = 0.002f;
    scene->sun_dir = vec3(0.55f, 0.62f, -0.35f);
    scene->sky_cube = 128;
    scene->ambient = (Color){ 0.17f, 0.18f, 0.21f, 1 };
    scene->sky_up = (Color){ 0.12f, 0.15f, 0.2f, 1 };
    scene->shadow_range = 80.0f;
    scene->shadow_far_range = 300.0f;
    scene->shadow_depth = 400.0f;
    scene->light_fade_distance = 400.0f;
    if (!s->night) return;
    scene->sun_dir = vec3(0.4f, -0.5f, 0.3f);   /* under the horizon: the windows' night glow shows */
    scene->sun = (Color){ 0.0f, 0.0f, 0.0f, 1 };
    scene->ambient = (Color){ 0.035f, 0.04f, 0.07f, 1 };
    scene->sky_up = (Color){ 0.03f, 0.04f, 0.07f, 1 };
    scene->fog = (Color){ 0.02f, 0.025f, 0.045f, 1 };
    scene->sky_zenith = (Color){ 0.004f, 0.006f, 0.016f, 1 };
    scene->shadow_map_size = 0;
}

/* The 3D: the fields, the town, its traffic. */
static void draw_world(const LabStreets *s, Depth3 *d, Renderer *r, const Depth3Scene *scene)
{
    const float pixels = (float)GAME_WIDTH * 0.5f / SDL_tanf(scene->fov_x * 0.5f);
    town3_update(&g_town, d, town3_to_town(&g_town, scene->eye), scene->view.forward, pixels);
    if (!depth3_begin(d, r)) return;
    const Vec3 fields[4] = { { -GROUND_HALF, 0.0f, -GROUND_HALF }, { GROUND_HALF, 0.0f, -GROUND_HALF },
                             { GROUND_HALF, 0.0f, GROUND_HALF }, { -GROUND_HALF, 0.0f, GROUND_HALF } };
    depth3_polygon(d, fields, 4, vec3(0.0f, 1.0f, 0.0f), FIELDS, 0.0f, DEPTH3_PATTERN_PLAIN);
    town3_draw(&g_town, d, s->night ? 1.0f : 0.0f);
    traffic3_draw(&g_cars, d, &g_traffic, &g_town, scene->eye, s->night ? 1.0f : 0.0f);
    depth3_end(d, r, scene);
}

/* Three lines: the traffic, what is drawn, the controls. */
static void draw_hud(const LabStreets *s, Renderer *r, bool drawn)
{
    const Uint64 now = SDL_GetTicksNS();   /* the draw side's clock: shown, never in the state */
    if (g_last_ns != 0) g_frame_ms += ((float)(now - g_last_ns) / 1.0e6f - g_frame_ms) * 0.1f;
    g_last_ns = now;
    char line[256];   /* snprintf never writes past 'sizeof line' bytes */
    const TrafficStats *ts = &g_traffic.stats;
    const Traffic3Stats *cs = &g_cars.stats;
    const int minutes = (int)(g_traffic.day_time / 60.0f);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.5f });
    snprintf(line, sizeof line, "%s %02d:%02d  DRIVING %d OF %d  PARKED %d  WALKING %d  STEP %.2f MS  FRAME %.0f MS", s->night ? "NIGHT" : "DAY",
             minutes / 60, minutes % 60, ts->driving, ts->target, ts->parked, ts->walking, (double)g_step_ms, (double)g_frame_ms);
    font_draw_text(r, drawn ? line : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    snprintf(line, sizeof line, "DRAWN: VEHICLES %d (%d FULL)  PEOPLE %d (%d FULL)  LIGHTS %d  CROSSING %d", cs->vehicles, cs->vehicles_full,
             cs->people, cs->people_full, cs->lights, ts->claims);
    if (drawn) font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "ALT: DAY / NIGHT   FIRE: AGAIN   LOOK: TURN   W S: FASTER, SLOWER", vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE,
                   FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_streets_draw(const LabStreets *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) make_streets(d);
    Depth3Scene scene;
    if (g_made) step_traffic(s);
    if (d != NULL && g_made) {
        make_scene(s, alpha, time, &scene);
        draw_world(s, d, r, &scene);
    }
    draw_hud(s, r, d != NULL && g_made);   /* after depth3_end: the 3D picture is under it */
}

static void lab_streets_bot(const LabStreets *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 c = tick % 2400;   /* forty seconds of ticks */
    in->down[ACTION_ALT] = (c >= 300 && c < 303) || (c >= 1500 && c < 1503);   /* night at 5 s, day at 25 s */
}

/* STREETS: the bot turns night on at 5 s (one press in the test's ten
 * seconds), the clock follows the ticks; and a village's traffic, made
 * and stepped here with no GPU, has vehicles driving and people walking. */
static void lab_streets_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("streets"), 1, LAB_TEST_TICKS);
    const LabStreets *s = LAB_AS(LabStreets, &run.state);
    CHECK(s->toggles == 1 && s->night && s->drifts == 0 && s->ticks == (Uint32)LAB_TEST_TICKS);
    if (g_made) return;   /* the lit pass's statics are in use */
    CityPlanDesc pd = cityplan_desc_default(TOWN_SEED);
    pd.size = CITYPLAN_SIZE_VILLAGE;
    TrafficDesc td = streets_desc();
    td.vehicles = 150;
    td.parked = 50;
    td.people = 400;
    CHECK(cityplan_generate(&pd, &g_plan) && traffic_init(&g_traffic, &g_plan, &td));
    for (int i = 0; i < 600; i++) traffic_step(&g_traffic, STEP, vec2(0.0f, 0.0f));
    CHECK(g_traffic.stats.driving > 20 && g_traffic.stats.walking > 0);
    SDL_memset(&g_traffic, 0, sizeof g_traffic);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(streets, LabStreets, "STREETS", "CARS ON THE ROADS AND PEOPLE ON THE PAVEMENTS, BY DAY AND NIGHT. ALT: NIGHT", "world", lab_streets_check);
