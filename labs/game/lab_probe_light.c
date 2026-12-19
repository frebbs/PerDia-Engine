/* =============================================================================
 * game/lab_probe_light.c: the PROBE LIGHT lab: the lit pass lit by baked
 * irradiance probes (render3d/depth3d_probes.h)
 *
 * What it shows: the PROBES lab's two rooms, at night, seen from inside,
 * drawn by the lit pass itself. The west room has one warm lamp (it casts
 * shadows, so its own light stays in its room) and a red wall; a doorway
 * leads into the east room, which has only a skylight onto a moonlit sky. A
 * ball (a textured model) walks from the lamp's room through the doorway
 * into the dark one and back. With the probes BOUND, every face, the ball
 * included, takes its light from all round from the bake: the lamp's light
 * bounced off the walls (no black corners), the red wall's tint on the
 * floor beside it, a little of the lamp's light through the doorway, the
 * sky's under the skylight. Without them it is the pass's flat ambient
 * colour everywhere, as before probes.
 *
 * Controls: ALT: the probes bound or not ("bounce"); FIRE: the lamp on and
 * off (it fades: the bounced light follows it at once, the bake's layers
 * mixed on the GPU, nothing baked again); MOVE UP: the lamp flickers or
 * not; MOVE DOWN: shut or open a door in the doorway (the level changes:
 * baked again, on the GPU, and bound again); MOVE left and right: turn.
 *
 * The lamp lives in a Lamps3 pool (systems/lamps3d.h) in the state; the
 * draw hands it to the pass (lamps3_feed) and its brightness to the probes'
 * layer (lamps3_probes_feed, systems/lamps3d_probes.h). The bakes and the
 * ball are drawing state (file-scope statics, made in the first draw with
 * a GPU, released through lab_gpu_on_release); the block is unbound from
 * the labs' shared pass when the lab is left (lab_on_leave).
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
#include "physics/brush3d.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_model.h"
#include "render3d/depth3d_probes.h"
#include "render3d/orient3d.h"   /* basis3_orthonormalise */
#include "render3d/probe3d.h"
#include "render3d/probe3d_gpu.h"
#include "systems/lamps3d.h"
#include "systems/lamps3d_probes.h"
#include "game/labs_gpu.h"

typedef struct LabProbeLight {
    bool   bounce;             /* the probes bound (else the flat ambient, as before probes) */
    bool   flicker;
    bool   door_shut;
    float  yaw, prev_yaw;      /* the view's turn from its start, radians */
    float  walk, prev_walk;    /* the ball's place on its path: 0 .. 2, there and back */
    Lamps3 lamps;              /* the one lamp */
    int    toggles;            /* switches thrown (the check reads it) */
} LabProbeLight;

static void lab_probe_light_start(LabProbeLight *s, Uint64 seed);
static void lab_probe_light_update(LabProbeLight *s, const LabTick *t);
static void lab_probe_light_draw(const LabProbeLight *s, Renderer *r, float alpha, float time);
static void lab_probe_light_bot(const LabProbeLight *s, Input *in, Uint64 tick);

/* ---- The level: the PROBES lab's two rooms --------------------------------------------- */

enum { MAT_FLOOR, MAT_WALL, MAT_RED, MAT_CEILING, MAT_COUNT };
enum { LAB_BRUSHES = 16 };

static const Probe3Material MATERIALS[MAT_COUNT] = {
    [MAT_FLOOR] = { .albedo = { 0.55f, 0.52f, 0.48f, 1 } },
    [MAT_WALL] = { .albedo = { 0.62f, 0.62f, 0.60f, 1 } },
    [MAT_RED] = { .albedo = { 0.70f, 0.08f, 0.06f, 1 } },
    [MAT_CEILING] = { .albedo = { 0.60f, 0.60f, 0.60f, 1 } },
};
static const Vec3  ROOM_A_LO = { -6.0f, 0.0f, -3.0f }, ROOM_A_HI = { 0.0f, 3.0f, 3.0f };      /* the lamp's room */
static const Vec3  ROOM_B_LO = { 0.25f, 0.0f, -3.0f }, ROOM_B_HI = { 6.25f, 3.0f, 3.0f };    /* the dark room */
static const float THICK = 0.25f;
static const float DOOR_HALF = 1.1f, DOOR_TOP = 2.3f;   /* a wide doorway: the dark room seen through it */
static const Vec3  SKY_LO = { 2.75f, 3.0f, -1.0f }, SKY_HI = { 4.75f, 3.25f, 1.0f };   /* the skylight's hole */
static const Vec3  LAMP_POS = { -4.2f, 2.5f, 1.0f };
static const float LAMP_RADIUS = 9.0f;
static const Color LAMP_COLOR = { 1.2f, 1.0f, 0.72f, 1 };
static const Color NIGHT_AMBIENT = { 0.03f, 0.04f, 0.07f, 1 };     /* the scene's, and the bake's sky: a moonlit night */
static const Color NIGHT_SKY_UP = { 0.3f, 0.4f, 0.75f, 1 };
static const float PROBE_SPACING = 0.75f;
static const int   BOUNCES = 3;
static const int   RAY_SETS = 4;
static const float FLICKER_RATE = 9.0f, FLICKER_DEPTH = 0.8f, LAMP_FADE = 0.25f;

/* The view, the ball and the HUD. */
static const Vec3  EYE = { -5.7f, 1.9f, -1.6f };
static const Vec3  LOOK_AT = { 2.0f, 0.6f, 0.9f };
static const float VIEW_FOV = 1.45f;
static const float TURN_RATE = 0.8f;
static const Vec3  PATH[3] = { { -3.4f, 0.45f, -1.6f }, { 0.12f, 0.45f, 0.0f }, { 3.4f, 0.45f, 1.4f } };
static const float WALK_RATE = 0.16f;       /* path lengths a second: lamp room to dark room in 6.25 s */
static const float BALL_RADIUS = 0.45f;
static const float HUD_X = 40.0f, HUD_Y = 900.0f, HUD_STEP = 34.0f, HUD_SIZE = 20.0f;
static const Color HUD_TEXT = { 0.85f, 0.92f, 1.0f, 1 }, HUD_DIM = { 0.55f, 0.65f, 0.75f, 1 };

/* The bot's times: bounce off until 3 s, on at 3 s, the lamp off at 7 s and on at 9 s, flicker 11 to 14 s, the
 * door shut at 15 s and open at 19 s. */
enum { BOT_BOUNCE = GAME_TICK_RATE * 3, BOT_LAMP_OFF = GAME_TICK_RATE * 7, BOT_LAMP_ON = GAME_TICK_RATE * 9,
       BOT_FLICKER = GAME_TICK_RATE * 11, BOT_STEADY = GAME_TICK_RATE * 14, BOT_DOOR = GAME_TICK_RATE * 15,
       BOT_DOOR_OPEN = GAME_TICK_RATE * 19 };

static int g_brush_count;
static Brush3 g_brushes[LAB_BRUSHES];

static void add_box(Vec3 lo, Vec3 hi, int material)
{
    if (g_brush_count < LAB_BRUSHES) brush3_box(&g_brushes[g_brush_count++], lo, hi, material);
}

/* The rooms' brushes (the PROBES lab's, a smaller skylight). */
static void build_level(bool door_shut)
{
    const float x0 = ROOM_A_LO.x - THICK, x1 = ROOM_B_HI.x + THICK, z0 = ROOM_A_LO.z - THICK, z1 = ROOM_A_HI.z + THICK;
    const float top = ROOM_A_HI.y, wall = ROOM_A_HI.x;
    g_brush_count = 0;
    add_box(vec3(x0, -THICK, z0), vec3(x1, 0.0f, z1), MAT_FLOOR);
    add_box(vec3(x0, top, z0), vec3(SKY_LO.x, top + THICK, z1), MAT_CEILING);
    add_box(vec3(SKY_HI.x, top, z0), vec3(x1, top + THICK, z1), MAT_CEILING);
    add_box(vec3(SKY_LO.x, top, z0), vec3(SKY_HI.x, top + THICK, SKY_LO.z), MAT_CEILING);
    add_box(vec3(SKY_LO.x, top, SKY_HI.z), vec3(SKY_HI.x, top + THICK, z1), MAT_CEILING);
    add_box(vec3(x0, 0.0f, z0), vec3(ROOM_A_LO.x, top, z1), MAT_WALL);                       /* west */
    add_box(vec3(ROOM_B_HI.x, 0.0f, z0), vec3(x1, top, z1), MAT_WALL);                       /* east */
    add_box(vec3(ROOM_A_LO.x, 0.0f, z0), vec3(ROOM_B_HI.x, top, ROOM_A_LO.z), MAT_WALL);     /* south */
    add_box(vec3(ROOM_A_LO.x, 0.0f, ROOM_A_HI.z), vec3(wall, top, z1), MAT_RED);             /* north of the lamp's room */
    add_box(vec3(wall, 0.0f, ROOM_A_HI.z), vec3(ROOM_B_HI.x, top, z1), MAT_WALL);
    add_box(vec3(wall, 0.0f, ROOM_A_LO.z), vec3(ROOM_B_LO.x, top, -DOOR_HALF), MAT_WALL);    /* the doorway's sides */
    add_box(vec3(wall, 0.0f, DOOR_HALF), vec3(ROOM_B_LO.x, top, ROOM_A_HI.z), MAT_WALL);
    add_box(vec3(wall, DOOR_TOP, -DOOR_HALF), vec3(ROOM_B_LO.x, top, DOOR_HALF), MAT_WALL);  /* its lintel */
    if (door_shut) add_box(vec3(wall, 0.0f, -DOOR_HALF), vec3(ROOM_B_LO.x, DOOR_TOP, DOOR_HALF), MAT_WALL);
}

/* The lamp as the state's pool holds it at full strength. */
static Depth3Lamp lab_lamp(void)
{
    return (Depth3Lamp){ .light = { .pos = LAMP_POS, .radius = LAMP_RADIUS, .color = LAMP_COLOR }, .shadow = true };
}

/* The level the bake reads, its lamps from the pool by the pool's layers ('lamps': room for LAMPS3_MAX). */
static Probe3Level lab_level(const Lamps3 *pool, Lamps3Probes *map, Probe3Lamp *lamps)
{
    lamps3_probe_layers(pool, NULL, map);   /* no level text: the lamp its own layer */
    const int n = lamps3_probe_lamps(pool, map, lamps, LAMPS3_MAX);
    return (Probe3Level){ .brushes = g_brushes, .brush_count = g_brush_count, .materials = MATERIALS, .material_count = MAT_COUNT,
                          .lamps = lamps, .lamp_count = n, .sun_dir = { 0, 1, 0 }, .sky_ambient = NIGHT_AMBIENT,
                          .sky_up = NIGHT_SKY_UP };
}

static Probe3Settings lab_settings(void)
{
    Probe3Settings set;
    probe3_settings_default(&set);
    set.spacing = PROBE_SPACING;
    set.ray_sets = RAY_SETS;
    set.bounces = BOUNCES;
    return set;
}

/* ---- The rules ------------------------------------------------------------------------ */

static void lab_probe_light_start(LabProbeLight *s, Uint64 seed)
{
    (void)seed;   /* nothing random: the bake is a function of the level */
    lamps3_init(&s->lamps);
    const Depth3Lamp lamp = lab_lamp();
    const int k = lamps3_add(&s->lamps, &lamp, true);
    if (k >= 0) {
        s->lamps.items[k].fade = LAMP_FADE;
        s->lamps.items[k].rate = FLICKER_RATE;
        s->lamps.items[k].depth = FLICKER_DEPTH;
    }
}

static void lab_probe_light_update(LabProbeLight *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_walk = s->walk;
    if (input_pressed(in, ACTION_ALT)) { s->bounce = !s->bounce; s->toggles++; }
    if (input_pressed(in, ACTION_FIRE)) { lamps3_set(&s->lamps, 0, !s->lamps.items[0].on); s->toggles++; }
    if (input_pressed(in, ACTION_MOVE_UP)) {
        s->flicker = !s->flicker;
        lamps3_set_pattern(&s->lamps, 0, s->flicker ? LAMP3_FLICKER : LAMP3_STEADY);
        s->toggles++;
    }
    if (input_pressed(in, ACTION_MOVE_DOWN)) { s->door_shut = !s->door_shut; s->toggles++; }
    s->yaw += in->move_x * TURN_RATE * t->dt;
    s->walk += WALK_RATE * t->dt;
    if (s->walk >= 2.0f) { s->walk -= 2.0f; s->prev_walk -= 2.0f; }
    lamps3_tick(&s->lamps, t->dt);
}

/* ---- The draw side: the bake, bound to the pass ----------------------------------------- */

enum { BALL_RINGS = 12, BALL_SEGMENTS = 24, BALL_VERTICES = (BALL_RINGS + 1) * (BALL_SEGMENTS + 1),
       BALL_INDICES = BALL_RINGS * BALL_SEGMENTS * 6, BALL_PICTURE = 4 };

static struct {
    bool              tried, gpu_ok;      /* the bake's pipelines asked for, and made */
    Probe3Gpu         gpu;                /* OWNED: the GPU bake's pipelines */
    SDL_GPUDevice    *device;             /* BORROWED: the device they were made on */
    Depth3           *pass;               /* BORROWED: the pass the block is bound to (NULL: none) */
    bool              door_shut;          /* the level the bound block is of */
    bool              bind_failed;        /* the last bake or bind of that level failed: not tried again until the door moves */
    float             bake_ms;            /* the last bake's time, milliseconds */
    bool              baked_on_gpu;
    Lamps3Probes      map;
    bool              ball_made;
    Depth3Model       ball;               /* OWNED */
    Depth3Material    plaster;            /* OWNED */
    Depth3ModelVertex vertices[BALL_VERTICES];
    Uint32            indices[BALL_INDICES];
    Uint8             colour[BALL_PICTURE * BALL_PICTURE * 4];
} g_draw;

/* lab_on_leave: the labs' shared pass is lit by its ambient again. */
static void unbind_probes(void)
{
    if (g_draw.pass != NULL) depth3_probes_unbind(g_draw.pass);
    g_draw.pass = NULL;
}

/* lab_gpu_on_release: the bake's pipelines and the ball go before the device. */
static void release_gpu(void)
{
    unbind_probes();
    if (g_draw.device != NULL) probe3_gpu_release(&g_draw.gpu, g_draw.device);
    depth3_material_release(&g_draw.plaster);
    depth3_model_release(&g_draw.ball);
    g_draw.tried = g_draw.gpu_ok = g_draw.ball_made = false;
}

/* The level as 'door_shut' says baked (on the GPU when its pipelines are there, else the CPU) and bound to 'd'. */
static void bake_and_bind(const LabProbeLight *s, Depth3 *d, SDL_GPUDevice *gpu)
{
    build_level(s->door_shut);
    static Probe3Lamp lamps[LAMPS3_MAX];
    const Probe3Level level = lab_level(&s->lamps, &g_draw.map, lamps);
    const Probe3Settings set = lab_settings();
    Probe3Block block;
    const Uint64 t0 = SDL_GetPerformanceCounter();
    const bool ok = g_draw.gpu_ok ? probe3_bake_gpu(&g_draw.gpu, gpu, &level, &set, &block, NULL)
                                  : probe3_bake(&level, &set, NULL, &block, NULL);
    g_draw.bake_ms = (float)((double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency());
    g_draw.baked_on_gpu = g_draw.gpu_ok;
    g_draw.door_shut = s->door_shut;
    g_draw.bind_failed = !(ok && depth3_probes_bind(d, &block, &level));
    if (!g_draw.bind_failed) {
        g_draw.pass = d;
        lab_on_leave(unbind_probes);
    }
    probe3_free(&block);   /* the pass keeps its own GPU copy */
}

/* The ball as a textured model (matt plaster) on 'd'. */
static void make_ball(Depth3 *d)
{
    g_draw.ball_made = true;
    for (int r = 0; r <= BALL_RINGS; r++) {
        const float lat = SDL_PI_F * (float)r / (float)BALL_RINGS;
        for (int k = 0; k <= BALL_SEGMENTS; k++) {
            const float lon = 2.0f * SDL_PI_F * (float)k / (float)BALL_SEGMENTS;
            const Vec3 n = vec3(SDL_sinf(lat) * SDL_cosf(lon), SDL_cosf(lat), SDL_sinf(lat) * SDL_sinf(lon));
            Depth3ModelVertex *v = &g_draw.vertices[r * (BALL_SEGMENTS + 1) + k];
            SDL_memset(v, 0, sizeof *v);   /* the tangent: depth3_model_tangents fills it */
            v->x = n.x * BALL_RADIUS; v->y = n.y * BALL_RADIUS; v->z = n.z * BALL_RADIUS;
            v->nx = n.x; v->ny = n.y; v->nz = n.z;
            v->u = (float)k / (float)BALL_SEGMENTS;
            v->v = (float)r / (float)BALL_RINGS;
        }
    }
    int n = 0;
    for (int r = 0; r < BALL_RINGS; r++) {
        for (int k = 0; k < BALL_SEGMENTS; k++) {
            const Uint32 a = (Uint32)(r * (BALL_SEGMENTS + 1) + k), b = a + BALL_SEGMENTS + 1;
            const Uint32 quad[6] = { a, a + 1, b, a + 1, b + 1, b };
            for (int i = 0; i < 6; i++) g_draw.indices[n++] = quad[i];
        }
    }
    depth3_model_tangents(g_draw.vertices, BALL_VERTICES, g_draw.indices, BALL_INDICES);
    (void)depth3_model_init(&g_draw.ball, d, g_draw.vertices, BALL_VERTICES, g_draw.indices, BALL_INDICES);
    for (int i = 0; i < BALL_PICTURE * BALL_PICTURE; i++) {
        g_draw.colour[i * 4 + 0] = 205; g_draw.colour[i * 4 + 1] = 200; g_draw.colour[i * 4 + 2] = 192; g_draw.colour[i * 4 + 3] = 255;
    }
    const Depth3ModelPictures px = { .size = BALL_PICTURE, .colour = g_draw.colour };
    (void)depth3_material_init(&g_draw.plaster, d, &px);
}

/* In the draw: the pipelines and the ball made once, the block baked and bound as the state asks. */
static void refresh(const LabProbeLight *s, Depth3 *d, Renderer *r)
{
    SDL_GPUDevice *gpu = renderer_gpu(r);
    if (!g_draw.tried) {
        g_draw.tried = true;
        g_draw.device = gpu;
        g_draw.gpu_ok = probe3_gpu_load(&g_draw.gpu, gpu);
        (void)lab_gpu_on_release(release_gpu);
    }
    if (!g_draw.ball_made) make_ball(d);
    if (!s->bounce) {
        unbind_probes();
        return;
    }
    const bool moved = g_draw.door_shut != s->door_shut;
    if (moved || (!g_draw.bind_failed && (g_draw.pass != d || !depth3_probes_bound(d)))) bake_and_bind(s, d, gpu);
}

/* The ball's place on its path at 'walk' (0 .. 2: there along PATH, then back). */
static Vec3 ball_at(float walk)
{
    const float t = walk <= 1.0f ? walk : 2.0f - walk;
    const float leg = t * 2.0f;
    const int i = leg < 1.0f ? 0 : 1;
    const float k = leg - (float)i;
    return vec3_add(PATH[i], vec3_scale(vec3_sub(PATH[i + 1], PATH[i]), SDL_clamp(k, 0.0f, 1.0f)));
}

/* Every face of every brush, each in its material's colour (faces inside walls are hidden by the depth test). */
static void draw_brushes(Depth3 *d)
{
    for (int i = 0; i < g_brush_count; i++) {
        const Brush3 *b = &g_brushes[i];
        const Color c = MATERIALS[b->material].albedo;
        for (int p = 0; p < b->plane_count; p++) {
            Vec3 pts[BRUSH3_MAX_FACE_POINTS];
            const int n = brush3_face(b, p, pts);
            if (n >= 3) depth3_polygon(d, pts, n, b->planes[p].normal, c, 0.0f, DEPTH3_PATTERN_PLAIN);
        }
    }
}

static void draw_world(const LabProbeLight *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    if (g_draw.pass == NULL || g_draw.door_shut != s->door_shut) build_level(s->door_shut);   /* the drawn level is the state's */
    draw_brushes(d);
    const float walk = s->prev_walk + (s->walk - s->prev_walk) * alpha;
    const Depth3Instance ball = depth3_instance(ball_at(walk < 0.0f ? walk + 2.0f : walk), walk * 2.0f, 1.0f);
    depth3_model_draw(d, &g_draw.ball, &g_draw.plaster, &ball);
    (void)lamps3_feed(&s->lamps, d, alpha);                      /* the lamp's own light, shadowed */
    lamps3_probes_feed(&s->lamps, &g_draw.map, d, alpha);        /* ... and its bounce: its layer's weight */
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    /* Looking at LOOK_AT, turned 'yaw' about the up axis (towards the right as it grows). */
    const Vec3 ahead = vec3_sub(LOOK_AT, EYE);
    const float c = SDL_cosf(yaw), sn = SDL_sinf(yaw);
    const Basis3 view = { .forward = vec3_normalise(vec3(ahead.x * c - ahead.z * sn, ahead.y, ahead.x * sn + ahead.z * c), vec3(1, 0, 0)),
                          .up = vec3(0, 1, 0) };
    scene.view = basis3_orthonormalise(&view);
    scene.eye = EYE;
    scene.fov_x = VIEW_FOV;
    scene.time = time;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.sun = (Color){ 0, 0, 0, 1 };   /* night: the moonlit sky's light alone through the skylight */
    scene.ambient = NIGHT_AMBIENT;
    scene.sky_up = NIGHT_SKY_UP;
    scene.fog_density = 0.0f;
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabProbeLight *s, Renderer *r, const Depth3 *d)
{
    char line[192];
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    if (d == NULL) {
        snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else {
        const Depth3ProbeStats st = depth3_probes_stats(d);
        snprintf(line, sizeof line, "%s   PROBES %d, %d LAYERS, %.1f MB ON THE GPU, MIXED %u TIMES   LAST BAKE %.0f MS ON THE %s",
                 st.bound ? "BOUNCE ON" : "BOUNCE OFF: THE FLAT AMBIENT", st.probes, st.layers, (double)st.gpu_bytes / 1048576.0,
                 (unsigned)st.mixes, (double)g_draw.bake_ms, g_draw.baked_on_gpu ? "GPU" : "CPU");
    }
    lab_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    snprintf(line, sizeof line, "LAMP %s%s%s", s->lamps.items[0].on ? "ON" : "OFF", s->flicker ? ", FLICKERING" : "",
             s->door_shut ? "   DOOR SHUT" : "   DOOR OPEN");
    lab_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    lab_text(r, "ALT: BOUNCE   FIRE: THE LAMP   MOVE UP: FLICKER   MOVE DOWN: THE DOOR   MOVE LEFT / RIGHT: TURN",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_probe_light_draw(const LabProbeLight *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        refresh(s, d, r);
        draw_world(s, d, r, alpha, time);
    }
    draw_hud(s, r, d);
}

static bool pulse(Uint64 tick, Uint64 at)
{
    return tick >= at && tick < at + 3;
}

static void lab_probe_light_bot(const LabProbeLight *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_ALT] = pulse(tick, BOT_BOUNCE);
    in->down[ACTION_FIRE] = pulse(tick, BOT_LAMP_OFF) || pulse(tick, BOT_LAMP_ON);
    in->down[ACTION_MOVE_UP] = pulse(tick, BOT_FLICKER) || pulse(tick, BOT_STEADY);
    in->down[ACTION_MOVE_DOWN] = pulse(tick, BOT_DOOR) || pulse(tick, BOT_DOOR_OPEN);
}

/* ---- The lab's own checks ------------------------------------------------------------------ */

/* What the lit pass's read gives a face here from the lamp's layer alone (the fallback black). */
static Color lamp_bounce(const Probe3Block *b, Vec3 at, Vec3 n)
{
    const float *layer = b->light + (size_t)PROBE3_LAYER_LAMPS * probe3_mix_floats(b);
    return probe3_lit_at(b, layer, at, n, (Color){ 0, 0, 0, 1 }, 1.0f, NULL);
}

/* The bot's switches; the lamp's layer from the pool; no black corner in the lamp's room, the red wall's tint
 * on the floor beside it, the bounce through the doorway into the dark room, none with the door shut; the
 * lamp's weight following the pool. */
static void lab_probe_light_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("probe_light"), 1, GAME_TICK_RATE * 20);
    const LabProbeLight *s = LAB_AS(LabProbeLight, &run.state);
    CHECK(s->bounce && s->lamps.items[0].on && !s->flicker && !s->door_shut && s->toggles == 7);
    static LabProbeLight fresh;
    lab_probe_light_start(&fresh, 1);
    static Probe3Lamp lamps[LAMPS3_MAX];
    Lamps3Probes map;
    Probe3Settings set = lab_settings();
    set.bounces = 1;
    set.ray_sets = 1;
    Probe3Block open, shut;
    build_level(false);
    Probe3Level level = lab_level(&fresh.lamps, &map, lamps);
    CHECK(map.layer[0] == PROBE3_LAYER_LAMPS && map.layer_count == PROBE3_LAYER_LAMPS + 1 && level.lamp_count == 1);
    REQUIRE(probe3_bake(&level, &set, NULL, &open, NULL));
    build_level(true);
    level = lab_level(&fresh.lamps, &map, lamps);
    REQUIRE(probe3_bake(&level, &set, NULL, &shut, NULL));
    const Vec3 up = vec3(0, 1, 0);
    const Color corner = lamp_bounce(&open, vec3(-5.8f, 0.0f, -2.8f), up);        /* the lamp's room, its far corner */
    CHECK(corner.r > 0.02f && corner.g > 0.02f);
    const Color by_red = lamp_bounce(&open, vec3(-3.0f, 0.0f, 2.7f), up), by_south = lamp_bounce(&open, vec3(-3.0f, 0.0f, -2.7f), up);
    CHECK(by_red.r / SDL_max(by_red.g, 1e-6f) > 1.1f * by_south.r / SDL_max(by_south.g, 1e-6f));
    const Vec3 dark = vec3(2.0f, 0.0f, 0.4f);                                     /* the dark room, past the doorway */
    CHECK(lamp_bounce(&open, dark, up).r > 0.0f);
    const Color walled = lamp_bounce(&shut, dark, up);
    CHECK(walled.r == 0.0f && walled.g == 0.0f && walled.b == 0.0f);
    probe3_free(&open);
    probe3_free(&shut);
    /* The lamp's weight: 1 on, 0 once faded off. */
    Color w[PROBE3_MAX_LAYERS];
    lamps3_probe_weights(&fresh.lamps, &map, 1.0f, w);
    CHECK(w[PROBE3_LAYER_LAMPS].r == 1.0f);
    lamps3_set(&fresh.lamps, 0, false);
    for (int t = 0; t < GAME_TICK_RATE; t++) lamps3_tick(&fresh.lamps, GAME_TICK_DT);
    lamps3_probe_weights(&fresh.lamps, &map, 1.0f, w);
    CHECK(w[PROBE3_LAYER_LAMPS].r == 0.0f);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(probe_light, LabProbeLight, "PROBE LIGHT", "THE LIT PASS LIT BY BAKED PROBES. ALT: BOUNCE  FIRE: LAMP  S: DOOR", "lit",
           lab_probe_light_check);
