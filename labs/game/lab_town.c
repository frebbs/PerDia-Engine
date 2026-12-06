/* =============================================================================
 * game/lab_town.c: the TOWN lab, a whole town drawn in the lit pass with
 * levels of detail (render3d/town3d.h), from 5 km up down to a street
 *
 * What it shows: a town of about two thousand buildings from a seed
 * (systems/cityplan.h), each lot's building made by render3d/building3d.h,
 * joined as real ones are (semi-detached pairs, terraced rows, parades of
 * shops), on its ground of gardens, yards, roads, kerbed pavements and a
 * paved square, with lamp posts and street trees. The camera flies down
 * from 5 km to the high street, then along it. Far chunks are one merged
 * mesh each; near ones open, their buildings at MID, the nearest at NEAR,
 * all built on the job queue and uploaded a few a frame. The HUD says how
 * many buildings are at each level, the chunks open, the triangles, the
 * jobs waiting, the lamps lit and the frame's time.
 *
 * ALT turns day to night and back (the windows light up, the street lamps
 * come on and light the street). FIRE starts the flight again. LOOK turns
 * the view off the flight's line; MOVE Y (W faster, S slower and back) runs
 * the flight's clock.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, only
 * the LabTick in start and update: the state is the flight's clock, the
 * view's turn and day or night. The plan, the town and the job queue are
 * the draw side's (file-scope statics, made the first time the lit pass is
 * handed over: making them is a pure function of the seed); the camera's
 * place is worked out from the flight's clock and the plan's high street.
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
#include "systems/cityplan.h"
#include "game/labs_gpu.h"

typedef struct LabTown {
    float clock, prev_clock;   /* seconds into the flight (prev_: last tick's, for smooth drawing) */
    float turn, prev_turn;     /* the view turned off the flight's line, radians */
    float tilt, prev_tilt;     /* ... and tipped */
    bool  night;
    int   flights, toggles;    /* FIRE and ALT presses (the tests read them) */
} LabTown;

/* Starts the lab: day, the flight at its start (5 km up). */
static void lab_town_start(LabTown *s, Uint64 seed);

/* One tick: the flight's clock runs; FIRE starts it again, ALT day or night, LOOK the view. */
static void lab_town_update(LabTown *s, const LabTick *t);

/* Makes the town the first time, places the camera on the flight, updates and draws the town, then the HUD. */
static void lab_town_draw(const LabTown *s, Renderer *r, float alpha, float time);

/* Lets the flight run: night at 22 s, the flight again at 30 s, day at 52 s, every minute. */
static void lab_town_bot(const LabTown *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const Uint64 TOWN_SEED   = 7;
static const int    WORKERS     = 6;         /* the job queue's threads */
static const float  TOP         = 5000.0f;   /* the flight's start, metres up */
static const float  STREET_Y    = 2.0f;      /* the eye over the street */
static const float  DESCENT     = 14.0f;     /* seconds from the top to the street */
static const float  STREET_RATE = 9.0f;      /* metres a second along it */
static const float  LEAD        = 0.75f;     /* the camera stands this many heights back from where it looks */
static const float  LOOK_AHEAD  = 60.0f;     /* coming down, the camera looks at the street this far past its start */
static const float  PITCH_STREET = 0.06f;   /* along the street: a little down */
static const float  TURN_RATE   = 0.8f, CLOCK_PUSH = 3.0f;
static const float  GROUND_HALF = 30000.0f;
static const float  FOV         = 1.25f;
static const float  HUD_X = 40.0f, HUD_Y = 960.0f, HUD_STEP = 34.0f, HUD_SIZE = 22.0f;
static const Color  HUD_TEXT = { 0.85f, 0.92f, 1.0f, 1.0f };
static const Color  HUD_DIM  = { 0.55f, 0.65f, 0.75f, 1.0f };
static const Color  FIELDS   = { 0.25f, 0.36f, 0.17f, 1 };

static void lab_town_start(LabTown *s, Uint64 seed)
{
    (void)seed;   /* the town is TOWN_SEED's: one town to fly over, the same every run */
    s->clock = s->prev_clock = 0.0f;
}

static void lab_town_update(LabTown *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_clock = s->clock;
    s->prev_turn = s->turn;
    s->prev_tilt = s->tilt;
    s->clock += t->dt * (1.0f - in->move_y * CLOCK_PUSH);   /* move_y is -1 for W: faster */
    s->clock = SDL_max(s->clock, 0.0f);
    s->turn += (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt;
    s->tilt = SDL_clamp(s->tilt + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt, -0.6f, 0.6f);
    if (input_pressed(in, ACTION_FIRE)) {
        s->clock = s->prev_clock = 0.0f;
        s->flights++;
        lab_emit(t, EVT_LAB_CHANGED, s->flights, 0.0f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->night = !s->night;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->night ? 1 : 0, 0.0f);
    }
}

/* ---- The draw side: the plan, the town, the queue ----------------------------------- */

enum { PATH_MAX = 48 };   /* points of the street the flight follows */

/* One of each for the program, zeroed before main. */
static CityPlan g_plan;          /* about 4 MB: static */
static Town3    g_town;          /* about 4 MB: static */
static Jobs     g_jobs;          /* the queue the town borrows; zeroed = not made */
static bool     g_made, g_tried;
static Vec2     g_path[PATH_MAX];   /* the high street, from near the centre on */
static int      g_path_count;
static float    g_frame_ms, g_update_ms;   /* smoothed */
static Uint64   g_last_ns;

/* lab_gpu_on_release: the town's meshes go before the pass. */
static void release_town(void)
{
    town3_release(&g_town);   /* takes its jobs out of the queue first */
    g_made = false;
    g_tried = false;
}

/* lab_on_leave: the town, then the queue it borrows. */
static void leave(void)
{
    release_town();
    jobs_shutdown(&g_jobs);
}

/* The flight's street: the longest high street (or main road) segment near
 * the centre, then on along the roads of the same street. */
static void choose_street(void)
{
    int best = -1;
    float best_len = 0.0f;
    for (int i = 0; i < g_plan.road_count; i++) {
        const CityRoad *r = &g_plan.roads[i];
        const Vec2 a = g_plan.junctions[r->a].pos, b = g_plan.junctions[r->b].pos;
        const float len = vec2_length(vec2_sub(b, a)) * (r->kind == CITYPLAN_ROAD_HIGH_STREET ? 2.0f : 1.0f);
        if (r->kind > CITYPLAN_ROAD_HIGH_STREET || vec2_length(a) > g_plan.core_radius * 2.0f || len <= best_len) continue;
        best = i;
        best_len = len;
    }
    g_path_count = 0;
    if (best < 0) {
        g_path[g_path_count++] = vec2(0.0f, 0.0f);
        g_path[g_path_count++] = vec2(0.0f, 100.0f);
        return;
    }
    int road = best, at = g_plan.roads[best].a;
    g_path[g_path_count++] = g_plan.junctions[at].pos;
    while (road >= 0 && g_path_count < PATH_MAX) {
        const CityRoad *r = &g_plan.roads[road];
        at = r->a == at ? r->b : r->a;
        g_path[g_path_count++] = g_plan.junctions[at].pos;
        int next = -1;
        for (int i = 0; i < g_plan.road_count && next < 0; i++) {   /* the same street, on from this junction */
            const CityRoad *n = &g_plan.roads[i];
            if (i != road && n->street == r->street && (n->a == at || n->b == at)) next = i;
        }
        road = next;
    }
}

/* Makes the queue, the plan and the town (once; a failure is logged and not tried again). */
static void make_town(Depth3 *d)
{
    if (g_made || g_tried) return;
    g_tried = true;
    if (!jobs_init(&g_jobs, WORKERS, "lab_town")) (void)jobs_init(&g_jobs, 0, "lab_town");
    lab_on_leave(leave);
    const CityPlanDesc pd = cityplan_desc_default(TOWN_SEED);
    if (!cityplan_generate(&pd, &g_plan)) return;
    choose_street();
    Town3Desc desc = town3_desc_default();
    desc.jobs = &g_jobs;
    if (!town3_init(&g_town, d, &g_plan, &desc)) return;
    g_made = true;
    (void)lab_gpu_on_release(release_town);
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

/* The camera at 'clock' seconds into the flight: its place and way. */
static void flight(float clock, float turn, float tilt, Vec3 *eye, Basis3 *view)
{
    Vec2 dir;
    float yaw, pitch;
    if (clock < DESCENT) {
        const float f = clock / DESCENT;   /* the height falls by the same share each second */
        const float height = TOP * SDL_powf(STREET_Y / TOP, f);
        const Vec2 start = along_street(0.0f, &dir);
        const Vec2 at = vec2_sub(start, vec2_scale(dir, height * LEAD));
        *eye = vec3(at.x, height, at.y);
        pitch = SDL_atan2f(height, height * LEAD + LOOK_AHEAD);   /* at a point on the street ahead of its start */
    } else {
        const Vec2 at = along_street((clock - DESCENT) * STREET_RATE, &dir);
        *eye = vec3(at.x, STREET_Y, at.y);
        pitch = PITCH_STREET;
    }
    yaw = SDL_atan2f(dir.x, dir.y);   /* yaw 0 looks north (+z), a quarter turn east (+x) */
    *view = basis3_from_yaw_pitch_roll(yaw + turn, SDL_clamp(pitch + tilt, -0.5f, 1.5f), 0.0f);
}

/* The scene: the flight's camera, the sun by day, a dark sky by night;
 * the shadows' reach grows with the height. */
static void make_scene(const LabTown *s, float alpha, float time, Depth3Scene *scene)
{
    const float clock = s->prev_clock + (s->clock - s->prev_clock) * alpha;
    const float turn = s->prev_turn + (s->turn - s->prev_turn) * alpha, tilt = s->prev_tilt + (s->tilt - s->prev_tilt) * alpha;
    depth3_scene_default(scene);
    flight(clock, turn, tilt, &scene->eye, &scene->view);
    const float height = scene->eye.y;
    scene->time = time;
    scene->fov_x = FOV;
    scene->near = 0.25f;
    scene->fog_density = 0.00006f;
    scene->fog_falloff = 0.0006f;
    scene->sun_dir = vec3(0.55f, 0.62f, -0.35f);
    scene->sky_cube = 128;
    scene->ambient = (Color){ 0.17f, 0.18f, 0.21f, 1 };
    scene->sky_up = (Color){ 0.12f, 0.15f, 0.2f, 1 };
    scene->shadow_range = SDL_clamp(height * 1.5f, 60.0f, 1500.0f);
    scene->shadow_far_range = scene->shadow_range * 3.0f;
    scene->shadow_depth = SDL_max(400.0f, height * 2.0f + 300.0f);
    scene->light_fade_distance = 500.0f;
    if (!s->night) return;
    scene->sun_dir = vec3(0.4f, -0.5f, 0.3f);   /* under the horizon: the windows' night glow shows */
    scene->sun = (Color){ 0.0f, 0.0f, 0.0f, 1 };
    scene->ambient = (Color){ 0.04f, 0.05f, 0.08f, 1 };
    scene->sky_up = (Color){ 0.03f, 0.04f, 0.07f, 1 };
    scene->fog = (Color){ 0.02f, 0.025f, 0.045f, 1 };
    scene->sky_zenith = (Color){ 0.004f, 0.006f, 0.016f, 1 };
    scene->shadow_map_size = 0;
}

/* The 3D: the fields round the town, the town (updated for this eye). */
static void draw_world(const LabTown *s, Depth3 *d, Renderer *r, const Depth3Scene *scene)
{
    if (!g_made) return;
    const float pixels = (float)GAME_WIDTH * 0.5f / SDL_tanf(scene->fov_x * 0.5f);
    const Uint64 t0 = SDL_GetTicksNS();
    town3_update(&g_town, d, town3_to_town(&g_town, scene->eye), scene->view.forward, pixels);
    g_update_ms += ((float)(SDL_GetTicksNS() - t0) / 1.0e6f - g_update_ms) * 0.1f;
    if (!depth3_begin(d, r)) return;
    const Vec3 fields[4] = { { -GROUND_HALF, 0.0f, -GROUND_HALF }, { GROUND_HALF, 0.0f, -GROUND_HALF },
                             { GROUND_HALF, 0.0f, GROUND_HALF }, { -GROUND_HALF, 0.0f, GROUND_HALF } };
    depth3_polygon(d, fields, 4, vec3(0.0f, 1.0f, 0.0f), FIELDS, 0.0f, DEPTH3_PATTERN_PLAIN);
    town3_draw(&g_town, d, s->night ? 1.0f : 0.0f);
    depth3_end(d, r, scene);
}

/* Two lines: the town's stats and the frame's time; the controls. */
static void draw_hud(const LabTown *s, Renderer *r, const Depth3Scene *scene, bool drawn)
{
    const Uint64 now = SDL_GetTicksNS();   /* the draw side's clock: the frame's time, shown, never in the state */
    if (g_last_ns != 0) g_frame_ms += ((float)(now - g_last_ns) / 1.0e6f - g_frame_ms) * 0.1f;
    g_last_ns = now;
    char line[256];   /* snprintf never writes past 'sizeof line' bytes */
    const Town3Stats *st = &g_town.stats;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.5f });
    snprintf(line, sizeof line, "%s   %.0f M UP   FRAME %.1f MS   TOWN UPDATE %.2f MS", s->night ? "NIGHT" : "DAY", (double)scene->eye.y,
             (double)g_frame_ms, (double)g_update_ms);
    font_draw_text(r, drawn ? line : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    snprintf(line, sizeof line, "NEAR %d  MID %d  FAR %d   CHUNKS OPEN %d/%d   TRIANGLES %.2fM   JOBS %d   LIT %d",
             st->at_level[BUILDING3_NEAR], st->at_level[BUILDING3_MID], st->at_level[BUILDING3_FAR], st->chunks_open, st->chunks,
             (double)st->triangles / 1.0e6, st->jobs_pending, st->lamps_lit);
    if (drawn) font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "ALT: DAY / NIGHT   FIRE: FLY AGAIN   LOOK: TURN   W S: FASTER, SLOWER", vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE,
                   FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_town_draw(const LabTown *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    Depth3Scene scene;
    if (d != NULL) make_town(d);   /* first: the flight follows the plan's street */
    make_scene(s, alpha, time, &scene);
    if (d != NULL) draw_world(s, d, r, &scene);
    draw_hud(s, r, &scene, d != NULL && g_made);   /* after depth3_end: the 3D picture is under it */
}

static void lab_town_bot(const LabTown *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 c = tick % 3600;   /* a minute of ticks */
    in->down[ACTION_ALT] = (c >= 1320 && c < 1323) || (c >= 3120 && c < 3123);   /* night at 22 s, day at 52 s */
    in->down[ACTION_FIRE] = c >= 1800 && c < 1803;                                 /* the flight again at 30 s */
}

/* TOWN: the bot lets the flight run (no presses in the test's ten seconds),
 * and the clock follows the ticks. The town itself is tests/test_town3d.c's. */
static void lab_town_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("town"), 1, LAB_TEST_TICKS);
    const LabTown *s = LAB_AS(LabTown, &run.state);
    CHECK(s->flights == 0 && s->toggles == 0 && !s->night && run.events_seen == 0);
    CHECK(s->clock > 0.0f && SDL_fabsf(s->turn) < 1e-6f);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(town, LabTown, "TOWN", "A WHOLE TOWN IN THE LIT PASS, 5 KM UP TO THE STREET, LEVELS OF DETAIL. ALT: NIGHT", "world", lab_town_check);
