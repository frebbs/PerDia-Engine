/* =============================================================================
 * game/lab_buildings.c: the BUILDINGS lab, a street of buildings made from
 * a lot and a use (render3d/building3d.h), by day and by night
 *
 * What it shows: one street with a building of every use on its lots.
 * North of the road: three detached houses (three seeds: three different
 * houses), a semi-detached pair, a terraced row, another house; two
 * parades of shops, a block of flats, an office block, and the same house
 * three times at NEAR, MID and FAR, side by side, labelled with the
 * vertices each costs. South of it: a hall, a school and a church (the
 * civic use's three variants), a workshop, a warehouse and heavy industry.
 * Every other building picks its level by its distance from the eye.
 *
 * FIRE moves the camera to the next group (homes, the town centre, the
 * levels, civic, industry); ALT turns day to night and back (panes light
 * up, the street lamps come on). The LOOK axes and MOVE X turn the camera
 * round its group, LOOK Y tilts it, MOVE Y and the wheel bring it nearer.
 * The bot orbits slowly, steps through the groups and turns night on and
 * off (the town centre and the civic buildings by night), so its pictures
 * show both.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, only
 * the LabTick in start and update. The meshes are the draw side's
 * (file-scope statics made the first time the lit pass is handed over);
 * they are planned from the lab's table of lots, which never changes.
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
#include "render/font.h"
#include "render3d/building3d.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

enum { LAB_BUILDINGS_GROUPS = 5 };

typedef struct LabBuildings {
    float yaw, prev_yaw;            /* the camera's turn round its group, radians */
    float pitch, prev_pitch;        /* its tilt down, radians */
    float dist, prev_dist;          /* its distance from the group's middle, metres */
    float fx, fz, prev_fx, prev_fz; /* the point it orbits, gliding to the group's */
    int   group;                    /* which group FIRE has chosen */
    bool  night;
    int   moves, toggles;           /* FIRE and ALT presses (the tests read them) */
} LabBuildings;

/* Starts the lab: the homes by day, seen from the south-west. */
static void lab_buildings_start(LabBuildings *s, Uint64 seed);

/* One tick: FIRE the next group, ALT day or night, the axes the camera. */
static void lab_buildings_update(LabBuildings *s, const LabTick *t);

/* The street through the lit pass, then the labels and the HUD. */
static void lab_buildings_draw(const LabBuildings *s, Renderer *r, float alpha, float time);

/* Orbits slowly, moves to the next group every 4 s, turns night on at 5 s and off at 7 s (and 13 s to 15 s). */
static void lab_buildings_bot(const LabBuildings *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
static const float TURN_RATE  = 0.9f;     /* the camera's turn at a full push, radians a second */
static const float DRIFT_RATE = 0.06f;    /* its turn when left alone */
static const float ZOOM_RATE  = 0.12f;    /* a wheel notch's share of the distance */
static const float KEY_ZOOM   = 0.8f;     /* a held key's share a second */
static const float GLIDE      = 2.5f;     /* how fast the camera glides to a new group (1 / seconds) */
static const float PITCH_MIN  = 0.08f, PITCH_MAX = 1.3f;
static const float DIST_MIN   = 12.0f, DIST_MAX = 600.0f;
static const float LABEL_REACH = 70.0f;   /* labels over the buildings this near the group's middle */
static const float NEAR_TO    = 160.0f;   /* a building nearer than this is drawn at NEAR */
static const float MID_TO     = 480.0f;   /* then MID; farther, FAR */
static const float ROAD_HALF  = 6.0f;     /* the road's half width; pavements 2 m more */
static const float GROUND_HALF = 2000.0f;
static const float HUD_X = 60.0f, HUD_Y = 990.0f, HUD_STEP = 34.0f, HUD_SIZE = 24.0f, LABEL_SIZE = 18.0f;
static const Color HUD_TEXT = { 0.85f, 0.92f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.65f, 0.75f, 1.0f };
static const Color GRASS    = { 0.24f, 0.34f, 0.17f, 1 };
static const Color ROAD     = { 0.18f, 0.18f, 0.19f, 1 };
static const Color KERB     = { 0.55f, 0.54f, 0.52f, 1 };
static const Color LINE     = { 0.85f, 0.85f, 0.80f, 1 };

/* One lot of the street: its use, where it is, its size, its seed; 'side'
 * +1 north of the road (frontage on its south edge), -1 south of it;
 * 'level' forced (-1: by distance); 'variant' wanted (civic; -1: any). */
typedef struct LotRow {
    Building3Use use;
    float x, width, depth;
    int   side;
    Uint64 seed;
    int   level, variant;
} LotRow;

static const LotRow LOTS[] = {
    { BUILDING3_DETACHED, -190.0f, 16.0f, 32.0f, 1, 11, -1, -1 },
    { BUILDING3_DETACHED, -174.0f, 16.0f, 32.0f, 1, 12, -1, -1 },
    { BUILDING3_DETACHED, -158.0f, 17.0f, 32.0f, 1, 13, -1, -1 },
    { BUILDING3_SEMI, -141.0f, 20.0f, 30.0f, 1, 14, -1, -1 },
    { BUILDING3_TERRACE, -121.0f, 34.0f, 24.0f, 1, 15, -1, -1 },
    { BUILDING3_DETACHED, -87.0f, 18.0f, 34.0f, 1, 16, -1, -1 },
    { BUILDING3_SHOP, -60.0f, 26.0f, 26.0f, 1, 21, -1, -1 },
    { BUILDING3_SHOP, -34.0f, 20.0f, 26.0f, 1, 22, -1, -1 },
    { BUILDING3_APARTMENTS, -12.0f, 44.0f, 40.0f, 1, 23, -1, -1 },
    { BUILDING3_OFFICE, 34.0f, 40.0f, 40.0f, 1, 24, -1, -1 },
    { BUILDING3_DETACHED, 100.0f, 18.0f, 30.0f, 1, 31, BUILDING3_NEAR, -1 },
    { BUILDING3_DETACHED, 122.0f, 18.0f, 30.0f, 1, 31, BUILDING3_MID, -1 },
    { BUILDING3_DETACHED, 144.0f, 18.0f, 30.0f, 1, 31, BUILDING3_FAR, -1 },
    { BUILDING3_CIVIC, -150.0f, 36.0f, 46.0f, -1, 41, -1, 0 },
    { BUILDING3_CIVIC, -110.0f, 52.0f, 46.0f, -1, 42, -1, 1 },
    { BUILDING3_CIVIC, -54.0f, 36.0f, 50.0f, -1, 43, -1, 2 },
    { BUILDING3_WORKSHOP, 0.0f, 30.0f, 40.0f, -1, 51, -1, -1 },
    { BUILDING3_WAREHOUSE, 34.0f, 90.0f, 80.0f, -1, 52, -1, -1 },
    { BUILDING3_HEAVY, 130.0f, 90.0f, 90.0f, -1, 53, -1, -1 },
};
enum { LOT_COUNT = sizeof LOTS / sizeof LOTS[0] };   /* bytes of the table / bytes of one row */

/* The groups FIRE steps through: a name and the point the camera orbits. */
typedef struct Group {
    const char *name;
    float x, z, dist;
} Group;

static const Group GROUPS[LAB_BUILDINGS_GROUPS] = {
    { "HOMES", -140.0f, 22.0f, 75.0f },
    { "THE TOWN CENTRE", -10.0f, 22.0f, 95.0f },
    { "THREE LEVELS OF DETAIL: NEAR - MID - FAR", 131.0f, 18.0f, 70.0f },
    { "CIVIC: A HALL, A SCHOOL, A CHURCH", -95.0f, -30.0f, 110.0f },
    { "INDUSTRY: A WORKSHOP, A WAREHOUSE, HEAVY INDUSTRY", 85.0f, -45.0f, 170.0f },
};

/* Lot i of the street as a Building3Lot with seed 'seed'. North lots face
 * south (frontage edge 0); south lots face north (their edge 2, z = -8). */
static Building3Lot lot_at(int i, Uint64 seed)
{
    const LotRow *row = &LOTS[i];
    const float kerb = ROAD_HALF + 2.0f;
    if (row->side > 0) return building3_lot_rect(row->x, kerb, row->width, row->depth, 0.0f, row->use, seed);
    Building3Lot lot = building3_lot_rect(row->x, -kerb - row->depth, row->width, row->depth, 0.0f, row->use, seed);
    lot.front_edge = 2;
    return lot;
}

/* Plans lot i into 'spec' (a civic lot asks for its variant: Building3Lot.civic). Returns its lot. */
static Building3Lot plan_lot(int i, Building3Spec *spec)
{
    Building3Lot lot = lot_at(i, LOTS[i].seed);
    if (LOTS[i].variant >= 0) lot.civic = (Uint8)(BUILDING3_CIVIC_HALL + LOTS[i].variant);
    building3_plan(&lot, spec);
    return lot;
}

static void lab_buildings_start(LabBuildings *s, Uint64 seed)
{
    (void)seed;   /* the street is the lab's table; the seed changes nothing */
    s->yaw = s->prev_yaw = 0.55f;
    s->pitch = s->prev_pitch = 0.32f;
    s->dist = s->prev_dist = GROUPS[0].dist;
    s->fx = s->prev_fx = GROUPS[0].x;
    s->fz = s->prev_fz = GROUPS[0].z;
}

static void lab_buildings_update(LabBuildings *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    s->prev_dist = s->dist;
    s->prev_fx = s->fx;
    s->prev_fz = s->fz;
    if (input_pressed(in, ACTION_FIRE)) {
        s->group = (s->group + 1) % LAB_BUILDINGS_GROUPS;
        s->dist = GROUPS[s->group].dist;
        s->moves++;
        lab_emit(t, EVT_LAB_CHANGED, s->group, 0.0f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->night = !s->night;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->night ? 1 : 0, 0.0f);
    }
    const float turn = in->axis[AXIS_LOOK_X] + in->move_x;
    s->yaw += (turn != 0.0f ? turn * TURN_RATE : DRIFT_RATE) * t->dt;
    if (s->yaw > 2.0f * SDL_PI_F) { s->yaw -= 2.0f * SDL_PI_F; s->prev_yaw -= 2.0f * SDL_PI_F; }
    if (s->yaw < 0.0f) { s->yaw += 2.0f * SDL_PI_F; s->prev_yaw += 2.0f * SDL_PI_F; }
    s->pitch = SDL_clamp(s->pitch + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt, PITCH_MIN, PITCH_MAX);
    const float zoom = 1.0f - in->wheel * ZOOM_RATE + in->move_y * KEY_ZOOM * t->dt;   /* move_y is -1 for W: nearer */
    s->dist = SDL_clamp(s->dist * zoom, DIST_MIN, DIST_MAX);
    const float k = SDL_min(1.0f, GLIDE * t->dt);
    s->fx += (GROUPS[s->group].x - s->fx) * k;
    s->fz += (GROUPS[s->group].z - s->fz) * k;
}

/* ---- The draw side: the meshes on the GPU ------------------------------------- */

/* Each lot's building at each level, made once on the labs' pass; the
 * vertex counts; the label's point. Static: drawing state, never the
 * lab's (the scratch array is far too big for the stack). */
static Depth3Mesh   g_mesh[LOT_COUNT][BUILDING3_LEVEL_COUNT];
static int          g_count[LOT_COUNT][BUILDING3_LEVEL_COUNT];
static Vec3         g_centre[LOT_COUNT], g_top[LOT_COUNT];
static bool         g_made;
static Depth3Vertex g_scratch[BUILDING3_NEAR_BUDGET];

/* The GPU release (lab_gpu_on_release): every mesh, then all forgotten. */
static void release_meshes(void)
{
    for (int i = 0; i < LOT_COUNT; i++) {
        for (int l = 0; l < BUILDING3_LEVEL_COUNT; l++) depth3_mesh_release(&g_mesh[i][l]);
    }
    SDL_memset(g_count, 0, sizeof g_count);
    g_made = false;
}

/* Plans and meshes every lot at every level on pass 'd' (BORROWED for the call). */
static void make_meshes(Depth3 *d)
{
    static Building3Spec spec;
    g_made = true;
    for (int i = 0; i < LOT_COUNT; i++) {
        (void)plan_lot(i, &spec);
        Vec3 lo, hi;
        building3_bounds(&spec, &lo, &hi);
        g_centre[i] = vec3_scale(vec3_add(lo, hi), 0.5f);
        g_top[i] = vec3(g_centre[i].x, building3_ridge_height(&spec) + 3.0f, g_centre[i].z);
        for (int l = 0; l < BUILDING3_LEVEL_COUNT; l++) {
            const int n = building3_mesh(&spec, (Building3Level)l, g_scratch, BUILDING3_NEAR_BUDGET);
            if (n >= 3 && depth3_mesh_init(&g_mesh[i][l], d, g_scratch, (Uint32)n)) g_count[i][l] = n;
        }
    }
    (void)lab_gpu_on_release(release_meshes);
}

/* The level lot i is drawn at, seen from 'eye'. */
static int level_for(int i, Vec3 eye)
{
    if (LOTS[i].level >= 0) return LOTS[i].level;
    const float dist = vec3_length(vec3_sub(g_centre[i], eye));
    return dist < NEAR_TO ? BUILDING3_NEAR : (dist < MID_TO ? BUILDING3_MID : BUILDING3_FAR);
}

/* A level quad of the ground at height y. */
static void ground_quad(Depth3 *d, float x0, float z0, float x1, float z1, float y, Color c, float glow)
{
    const Vec3 q[4] = { { x0, y, z0 }, { x1, y, z0 }, { x1, y, z1 }, { x0, y, z1 } };
    depth3_polygon(d, q, 4, vec3(0.0f, 1.0f, 0.0f), c, glow, DEPTH3_PATTERN_PLAIN);
}

/* The grass, the road with its centre line, the pavements; lamps along it. */
static void draw_street(Depth3 *d, bool night)
{
    ground_quad(d, -GROUND_HALF, -GROUND_HALF, GROUND_HALF, GROUND_HALF, 0.0f, GRASS, 0.0f);
    ground_quad(d, -400.0f, -ROAD_HALF, 400.0f, ROAD_HALF, 0.01f, ROAD, 0.0f);
    ground_quad(d, -400.0f, ROAD_HALF, 400.0f, ROAD_HALF + 2.0f, 0.02f, KERB, 0.0f);
    ground_quad(d, -400.0f, -ROAD_HALF - 2.0f, 400.0f, -ROAD_HALF, 0.02f, KERB, 0.0f);
    for (int i = 0; i < 160; i++) {   /* the centre line's dashes */
        const float x = -400.0f + 5.0f * (float)i;
        ground_quad(d, x, -0.07f, x + 2.5f, 0.07f, 0.015f, LINE, 0.0f);
    }
    for (int i = 0; i < 40; i++) {   /* lamp posts on both pavements, their heads glowing by night */
        const float x = -390.0f + 20.0f * (float)i, z = (i % 2) ? ROAD_HALF + 1.2f : -ROAD_HALF - 1.2f;
        const Vec3 post[4] = { { x - 0.08f, 0.0f, z }, { x + 0.08f, 0.0f, z }, { x + 0.08f, 6.0f, z }, { x - 0.08f, 6.0f, z } };
        depth3_polygon(d, post, 4, vec3(0.0f, 0.0f, z > 0.0f ? -1.0f : 1.0f), (Color){ 0.2f, 0.2f, 0.22f, 1 }, 0.0f, DEPTH3_PATTERN_PLAIN);
        const Vec3 head[4] = { { x - 0.3f, 5.9f, z - 0.3f }, { x + 0.3f, 5.9f, z - 0.3f }, { x + 0.3f, 5.9f, z + 0.3f }, { x - 0.3f, 5.9f, z + 0.3f } };
        depth3_polygon(d, head, 4, vec3(0.0f, -1.0f, 0.0f), (Color){ 1.0f, 0.85f, 0.6f, 1 }, night ? 4.0f : 0.0f, DEPTH3_PATTERN_PLAIN);
    }
}

/* The scene: the camera from the state, the sun by day, the lamps by night. */
static void make_scene(const LabBuildings *s, float alpha, float time, Depth3Scene *scene)
{
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha, pitch = s->prev_pitch + (s->pitch - s->prev_pitch) * alpha;
    const float dist = s->prev_dist + (s->dist - s->prev_dist) * alpha;
    const Vec3 focus = vec3(s->prev_fx + (s->fx - s->prev_fx) * alpha, 6.0f, s->prev_fz + (s->fz - s->prev_fz) * alpha);
    depth3_scene_default(scene);
    scene->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    scene->eye = vec3_sub(focus, vec3_scale(scene->view.forward, dist));
    scene->eye.y = SDL_max(scene->eye.y, 2.0f);
    scene->time = time;
    scene->fov_x = 1.25f;
    scene->near = 0.3f;
    scene->fog_density = 0.0012f;
    scene->fog_falloff = 0.004f;
    scene->sun_dir = vec3(0.55f, 0.62f, -0.35f);   /* from the south-east: the fronts north of the road in the sun */
    scene->sky_cube = 128;
    scene->ambient = (Color){ 0.17f, 0.18f, 0.21f, 1 };
    scene->sky_up = (Color){ 0.12f, 0.15f, 0.2f, 1 };
    scene->shadow_range = 70.0f;
    scene->shadow_far_range = 260.0f;
    scene->shadow_depth = 400.0f;
    scene->light_fade_distance = 260.0f;
    if (!s->night) return;
    scene->sun_dir = vec3(0.4f, -0.5f, 0.3f);   /* under the horizon: the panes' night glow shows */
    scene->sun = (Color){ 0.0f, 0.0f, 0.0f, 1 };
    scene->ambient = (Color){ 0.05f, 0.06f, 0.09f, 1 };
    scene->sky_up = (Color){ 0.03f, 0.04f, 0.07f, 1 };
    scene->fog = (Color){ 0.02f, 0.025f, 0.045f, 1 };
    scene->sky_zenith = (Color){ 0.004f, 0.006f, 0.016f, 1 };
    scene->shadow_map_size = 0;
    for (int i = 0; i < DEPTH3_MAX_LIGHTS; i++) {   /* the lamps nearest the camera's group */
        const float x = -390.0f + 20.0f * SDL_floorf((focus.x + 390.0f) / 20.0f + (float)(i - DEPTH3_MAX_LIGHTS / 2));
        const int k = (int)SDL_floorf((x + 390.0f) / 20.0f + 0.5f);
        scene->lights[i] = (Depth3Light){ vec3(x, 5.6f, (k % 2) ? ROAD_HALF + 1.2f : -ROAD_HALF - 1.2f), 22.0f, { 1.6f, 1.25f, 0.8f, 1 } };
    }
    scene->light_count = DEPTH3_MAX_LIGHTS;
}

/* The 3D: the street, every building at its level. Returns the scene drawn with. */
static void draw_world(const LabBuildings *s, Depth3 *d, Renderer *r, const Depth3Scene *scene)
{
    if (!g_made) make_meshes(d);
    if (!depth3_begin(d, r)) return;
    const Depth3Instance at = depth3_instance(vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f);   /* the meshes are made in the world */
    for (int i = 0; i < LOT_COUNT; i++) depth3_mesh_draw(d, &g_mesh[i][level_for(i, scene->eye)], &at);
    depth3_end_casters(d);
    draw_street(d, s->night);
    depth3_end(d, r, scene);
}

/* Labels over the buildings near the camera, and the HUD. */
static void draw_hud(const LabBuildings *s, Renderer *r, const Depth3Scene *scene, bool drawn)
{
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    for (int i = 0; i < LOT_COUNT && drawn; i++) {
        Vec2 at;
        const float dx = g_top[i].x - GROUPS[s->group].x, dz = g_top[i].z - GROUPS[s->group].z;
        if (dx * dx + dz * dz > LABEL_REACH * LABEL_REACH || !depth3_project(scene, g_top[i], &at, NULL)) continue;
        const int l = level_for(i, scene->eye);
        static const char *const LEVEL_NAMES[BUILDING3_LEVEL_COUNT] = { "NEAR", "MID", "FAR" };
        snprintf(line, sizeof line, "%s  %s %d", building3_use_name(LOTS[i].use), LEVEL_NAMES[l], g_count[i][l]);
        font_draw_text(r, line, at, LABEL_SIZE, FONT_ALIGN_CENTER, HUD_TEXT);
    }
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.5f), (float)GAME_WIDTH, HUD_STEP * 2.6f, (Color){ 0, 0, 0, 0.5f });
    snprintf(line, sizeof line, "%s  -  %s", GROUPS[s->group].name, s->night ? "NIGHT" : "DAY");
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, drawn ? "FIRE: NEXT GROUP   ALT: DAY / NIGHT   ARROWS: TURN   W S WHEEL: NEARER"
                            : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_buildings_draw(const LabBuildings *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    Depth3Scene scene;
    make_scene(s, alpha, time, &scene);
    if (d != NULL) draw_world(s, d, r, &scene);
    draw_hud(s, r, &scene, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_buildings_bot(const LabBuildings *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_LOOK_X] = 0.12f;                                  /* a slow orbit */
    in->down[ACTION_FIRE] = (tick % 240) >= 228 && (tick % 240) < 231;   /* the next group every 4 s */
    const Uint64 cycle = tick % 960;
    in->down[ACTION_ALT] = (cycle % 480 >= 300 && cycle % 480 < 303) || (cycle % 480 >= 420 && cycle % 480 < 423);   /* night from 5 s to 7 s, 13 s to 15 s */
}

/* BUILDINGS: the bot steps through the groups and turns night on; every
 * lot of the street plans and meshes, at every level, inside its lot. */
static void lab_buildings_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("buildings"), 1, LAB_TEST_TICKS);
    const LabBuildings *s = LAB_AS(LabBuildings, &run.state);
    CHECK(s->moves == 2 && s->group == 2 && s->toggles == 2 && !s->night && run.events_seen == 4);
    static Building3Spec spec;
    static Depth3Vertex verts[BUILDING3_NEAR_BUDGET];
    for (int i = 0; i < LOT_COUNT; i++) {
        const Building3Lot lot = plan_lot(i, &spec);
        CHECK(spec.mass_count > 0 && (LOTS[i].variant < 0 || spec.variant == LOTS[i].variant));
        const float x0 = lot.corners[0].x - 0.45f, x1 = lot.corners[2].x + 0.45f;
        const float z0 = lot.corners[0].z - 0.45f, z1 = lot.corners[2].z + 0.45f;
        for (int l = 0; l < BUILDING3_LEVEL_COUNT; l++) {
            const int n = building3_mesh(&spec, (Building3Level)l, verts, BUILDING3_NEAR_BUDGET);
            bool inside = n > 0 && n == building3_mesh_size(&spec, (Building3Level)l);
            for (int k = 0; k < n && inside; k++) {
                inside = verts[k].x >= x0 && verts[k].x <= x1 && verts[k].z >= z0 && verts[k].z <= z1 && verts[k].y >= -0.01f;
            }
            CHECK(inside);
        }
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(buildings, LabBuildings, "BUILDINGS", "HOUSES, SHOPS, FLATS, OFFICES, HALLS AND WORKS FROM A LOT AND A USE. ALT: NIGHT", "world", lab_buildings_check);
