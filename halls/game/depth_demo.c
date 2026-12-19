/* =============================================================================
 * game/depth_demo.c: the proving ground for the lit pass's GPU geometry
 * (see depth_demo.h)
 *
 * THE GROUND is one height function (ground_height: a few waves that
 * repeat every 512 m, all below y = 0 round the halls, rising into ridges
 * farther out). The STREAMED way samples it at every vertex of a grid round
 * the eye, every frame, with a normal from its slope and a material per
 * triangle by that slope. The GPU way samples it ONCE into a 512 x 512
 * height field (1 m texels) and lets the vertex shader do the rest.
 *
 * THE ROCKS stand one in each of 700 cells round the origin, at a place and
 * size from a hash of the cell, on the ground. The streamed way calls
 * props3_rock for each, every frame. The GPU way draws four rock shapes
 * once into a collecting pass, makes a mesh of each (depth3_mesh_init), and
 * each frame only adds an instance per rock (depth3_mesh_draw).
 * ============================================================================= */
#include "game/depth_demo.h"
#include "game/water_demo.h"   /* PERDIA_HALLS_DEPTH_DEMO=water */

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/depth3d_terrain.h"
#include "render3d/props3d.h"

enum {
    ROCK_GRID = 27,          /* 27 x 27 cells ... */
    ROCK_COUNT = 700,        /* ... of which the first 700 have a rock (PERDIA_HALLS_DEPTH_DEMO_ROCKS: more, on more cells) */
    ROCK_MAX = 8000,         /* the most PERDIA_HALLS_DEPTH_DEMO_ROCKS gives (DEPTH3_MAX_INSTANCES is 32768) */
    ROCK_SHAPES = 4,         /* meshes the GPU way instances */
    SHAPE_VERTICES = 4096,   /* room for one rock's vertices */
    FIELD = 512,             /* the height field: 512 x 512 texels ... */
    STREAM_CELLS = 128,      /* the streamed ground: 128 x 128 cells round the eye */
    STREAM_HALF = STREAM_CELLS / 2,
};
static const float ROCK_CELL = 4.0f;    /* metres a rock's cell */
static const float TEXEL = 1.0f;        /* ... of 1 m: the ground repeats every 512 m */

typedef enum DemoWay { DEMO_OFF, DEMO_STREAM, DEMO_GPU, DEMO_WATER } DemoWay;

static DemoWay       g_way;
static int           g_rings = 6;
static int           g_rock_count = ROCK_COUNT;
static int           g_rock_grid = ROCK_GRID;
static bool          g_read;
static bool          g_made;
static Depth3Mesh    g_rocks[ROCK_SHAPES];
static Depth3Terrain g_ground;
static bool          g_pulse;   /* PERDIA_HALLS_DEPTH_DEMO_PULSE: a patch of ground sent again every frame */

static DemoWay demo_way(void)
{
    if (!g_read) {
        g_read = true;
        const char *v = SDL_getenv("PERDIA_HALLS_DEPTH_DEMO");   /* borrowed: the environment's */
        g_way = v == NULL ? DEMO_OFF : SDL_strcmp(v, "gpu") == 0 ? DEMO_GPU : SDL_strcmp(v, "stream") == 0 ? DEMO_STREAM
              : SDL_strcmp(v, "water") == 0 ? DEMO_WATER : DEMO_OFF;
        g_pulse = SDL_getenv("PERDIA_HALLS_DEPTH_DEMO_PULSE") != NULL;
        if (SDL_getenv("PERDIA_HALLS_WATER_DEMO") != NULL) g_way = DEMO_WATER;   /* the same as PERDIA_HALLS_DEPTH_DEMO=water */
        const char *rings = SDL_getenv("PERDIA_HALLS_DEPTH_DEMO_RINGS");
        if (rings != NULL) g_rings = SDL_clamp(SDL_atoi(rings), 1, DEPTH3_TERRAIN_MAX_RINGS);
        /* A stress test for the culling: more rocks, on a wider square of cells (27 a side at least, so
         * the first 700 stand where they always do). */
        const char *rocks = SDL_getenv("PERDIA_HALLS_DEPTH_DEMO_ROCKS");
        if (rocks != NULL) g_rock_count = SDL_clamp(SDL_atoi(rocks), 1, ROCK_MAX);
        while (g_rock_grid * g_rock_grid < g_rock_count) g_rock_grid++;
    }
    return g_way;
}

bool depth_demo_on(void)
{
    return demo_way() != DEMO_OFF;
}

/* ---- The ground ------------------------------------------------------------------- */

/* Height at (x, z): waves that repeat every 512 m (whole waves of 2 pi / 512). */
static float ground_height(float x, float z)
{
    const float k = 2.0f * SDL_PI_F / 512.0f;
    const float roll = 1.2f * SDL_sinf(4.0f * k * x) * SDL_cosf(3.0f * k * z) + 0.5f * SDL_sinf(11.0f * k * (x + z));
    const float ridge = SDL_powf(SDL_max(-SDL_cosf(k * x) * SDL_cosf(k * z), 0.0f), 3.0f) * 26.0f;
    return roll + ridge - 2.2f;
}

static const Depth3TerrainLook *ground_look(void)
{
    static Depth3TerrainLook look;
    static bool made;
    if (!made) {
        made = true;
        depth3_terrain_look_default(&look);
        look.flat_material = (float)DEPTH3_PATTERN_SAND;
        look.steep_material = (float)DEPTH3_PATTERN_ROCK;
        look.steep_below = 0.9f;
        look.tint = (Color){ 0.47f, 0.44f, 0.40f, 1.0f };
    }
    look.rings = g_rings;
    return &look;
}

static void make_ground(Depth3 *d)
{
    static float heights[FIELD * FIELD];   /* static: 1 MB, filled once */
    for (int z = 0; z < FIELD; z++) {
        for (int x = 0; x < FIELD; x++) heights[z * FIELD + x] = ground_height((float)x * TEXEL, (float)z * TEXEL);
    }
    if (depth3_terrain_init(&g_ground, d, FIELD, TEXEL)) (void)depth3_terrain_upload(&g_ground, heights, 0, 0, FIELD, FIELD);
}

/* PERDIA_HALLS_DEPTH_DEMO_PULSE (with =gpu): a 32 x 32 m patch of ground
 * north of the halls rises and falls, sent again EVERY frame
 * (depth3_terrain_upload), the way a game changes its ground as it is dug
 * or flooded. What the benchmark's "gpu objects created a frame" and a soak
 * run check (render/gpu_ledger.h): a steady frame should make none. */
static void pulse_ground(void)
{
    enum { PATCH = 32, PATCH_X = 240, PATCH_Z = 300 };
    static float patch[PATCH * PATCH];   /* static: filled again each frame, never allocated */
    static Uint32 frame;
    const float lift = 1.5f * SDL_sinf((float)(frame++ % 360u) * (2.0f * SDL_PI_F / 360.0f));
    for (int z = 0; z < PATCH; z++) {
        for (int x = 0; x < PATCH; x++) {
            const float half = (float)PATCH * 0.5f;
            const float ex = ((float)x - half) / half, ez = ((float)z - half) / half;
            const float bell = SDL_max(1.0f - (ex * ex + ez * ez), 0.0f);
            patch[z * PATCH + x] = ground_height((float)(PATCH_X + x) * TEXEL, (float)(PATCH_Z + z) * TEXEL) + lift * bell;
        }
    }
    (void)depth3_terrain_upload(&g_ground, patch, PATCH_X, PATCH_Z, PATCH, PATCH);
}

static Depth3Vertex ground_vertex(float x, float z, const Depth3TerrainLook *look)
{
    const float e = 0.5f;   /* the slope from half a metre either side */
    const float sx = (ground_height(x + e, z) - ground_height(x - e, z)) / (2.0f * e);
    const float sz = (ground_height(x, z + e) - ground_height(x, z - e)) / (2.0f * e);
    const Vec3 n = vec3_normalise(vec3(-sx, 1.0f, -sz), vec3(0, 1, 0));
    return (Depth3Vertex){ x, ground_height(x, z), z, n.x, n.y, n.z, look->tint.r, look->tint.g, look->tint.b, 0.0f,
                           look->flat_material, 0.0f, 0.0f };
}

/* The streamed ground: a grid round the eye (snapped to two cells), every vertex worked out now. */
static void stream_ground(Depth3 *d, Vec3 eye)
{
    const Depth3TerrainLook *look = ground_look();
    const float x0 = 2.0f * SDL_floorf(eye.x / 2.0f + 0.5f) - (float)STREAM_HALF;
    const float z0 = 2.0f * SDL_floorf(eye.z / 2.0f + 0.5f) - (float)STREAM_HALF;
    for (int j = 0; j < STREAM_CELLS; j++) {
        for (int i = 0; i < STREAM_CELLS; i++) {
            const float x = x0 + (float)i, z = z0 + (float)j;
            Depth3Vertex a = ground_vertex(x, z, look), b = ground_vertex(x + 1.0f, z, look);
            Depth3Vertex c = ground_vertex(x + 1.0f, z + 1.0f, look), e = ground_vertex(x, z + 1.0f, look);
            /* steep or flat by the cell's slope: one material over each triangle */
            const float steep = (a.ny + b.ny + c.ny + e.ny) * 0.25f < look->steep_below ? look->steep_material : look->flat_material;
            a.pattern = b.pattern = c.pattern = e.pattern = steep;
            depth3_triangle(d, &a, &b, &c);
            depth3_triangle(d, &a, &c, &e);
        }
    }
}

/* ---- The rocks ------------------------------------------------------------------------ */

/* A number 0..1 from a cell and a salt. */
static float cell_hash(int x, int z, Uint32 salt)
{
    return hash_lattice01(0x5eedu, (int)salt, x, z);
}

typedef struct DemoRock {
    Vec3   base;
    float  scale;
    Uint32 shape;
} DemoRock;

static DemoRock demo_rock(int i)
{
    const int cx = i % g_rock_grid - g_rock_grid / 2, cz = i / g_rock_grid - g_rock_grid / 2;
    const float x = ((float)cx + cell_hash(cx, cz, 1u)) * ROCK_CELL, z = ((float)cz + cell_hash(cx, cz, 2u)) * ROCK_CELL;
    return (DemoRock){ vec3(x, ground_height(x, z) - 0.1f, z), 0.4f + 0.8f * cell_hash(cx, cz, 4u),
                       (Uint32)(cell_hash(cx, cz, 5u) * (float)ROCK_SHAPES) % ROCK_SHAPES };
}

static Props3View demo_view(void)
{
    Props3View v;
    SDL_memset(&v, 0, sizeof v);
    return v;
}

/* The four rock shapes, drawn once round the origin into a collecting
 * pass, made into meshes on 'd''s GPU. */
static void make_rocks(Depth3 *d)
{
    static Depth3Vertex shape[SHAPE_VERTICES];   /* static: 192 KB is too much for the stack */
    const Props3Rock look = props3_rock_default();
    const Props3View v = demo_view();
    for (Uint32 s = 0; s < ROCK_SHAPES; s++) {
        Depth3 collect;
        depth3_begin_collect(&collect, shape, SHAPE_VERTICES);
        (void)depth3_begin(&collect, NULL);
        props3_rock(&collect, &v, vec3(0.0f, 0.0f, 0.0f), &look, 11u + s * 7u);
        depth3_end(&collect, NULL, NULL);
        (void)depth3_mesh_init(&g_rocks[s], d, shape, collect.count);   /* logged if it fails: that shape is not drawn */
    }
}

static void draw_rocks(Depth3 *d, DemoWay way)
{
    const Props3Rock base_look = props3_rock_default();
    const Props3View v = demo_view();
    for (int i = 0; i < g_rock_count; i++) {
        const DemoRock r = demo_rock(i);
        if (way == DEMO_GPU) {
            const Depth3Instance at = depth3_instance(r.base, 0.0f, r.scale);   /* unturned, as props3_rock draws it */
            depth3_mesh_draw(d, &g_rocks[r.shape], &at);
        } else {
            /* The same rock built on the CPU: its shape's seed, its size. */
            Props3Rock look = base_look;
            look.size *= r.scale;
            props3_rock(d, &v, r.base, &look, 11u + r.shape * 7u);
        }
    }
}

void depth_demo_draw(Depth3 *d, Vec3 eye, double time)
{
    const DemoWay way = demo_way();
    if (way == DEMO_OFF) return;
    if (way == DEMO_WATER) {
        water_demo_draw(d, time);
        return;
    }
    if (!g_made) {
        g_made = true;
        if (way == DEMO_GPU) {
            make_rocks(d);
            make_ground(d);
        }
    }
    if (way == DEMO_GPU) {
        if (g_pulse) pulse_ground();
        depth3_terrain_draw(d, &g_ground, ground_look());
    } else {
        stream_ground(d, eye);
    }
    draw_rocks(d, way);
}

void depth_demo_view(Vec3 *eye, float *yaw, float *pitch, double time)
{
    if (demo_way() == DEMO_WATER) water_demo_view(eye, yaw, pitch, time);
}

void depth_demo_scene(Depth3Scene *s)
{
    if (demo_way() == DEMO_WATER) water_demo_scene(s);
}

void depth_demo_shutdown(void)
{
    water_demo_shutdown();
    for (int s = 0; s < ROCK_SHAPES; s++) depth3_mesh_release(&g_rocks[s]);
    depth3_terrain_release(&g_ground);
    g_made = false;
}
