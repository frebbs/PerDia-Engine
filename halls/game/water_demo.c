/* =============================================================================
 * game/water_demo.c: the proving ground for the water (see water_demo.h)
 *
 * THE BEACH is one height function (beach_height): land round z = 0 falling
 * gently into the sea from about z = 75 m, its shore wandering a little
 * along x, deepest (11 m) at z = 256; it repeats every 512 m (a whole wave
 * of cos), so it fills a wrapping 512 x 512 height field of 1 m texels.
 * THE SEA is a Depth3Water at y = 0 over that beach (its shore: foam and
 * clear shallows where the ground comes near the surface).
 * THE BOAT is drawn where the RULES put it: depth3_water_height_at under
 * its middle, tilted by depth3_water_normal_at, so it rides the drawn waves.
 * So do the FLOATS: a line of buoys moored off the beach and a few crates
 * adrift, each placed by the same two calls (a game's flotsam would be).
 * ============================================================================= */
#include "game/water_demo.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "render3d/depth3d_terrain.h"
#include "render3d/depth3d_water.h"
#include "render3d/shape3d.h"

enum {
    FIELD = 512,     /* the beach's height field: 512 x 512 texels of 1 m */
    LAMPS = 6,       /* lamps along the shore at night */
    BUOYS = 7,       /* moored in a line off the beach */
    CRATES = 5,      /* adrift */
};
static const float SEA_LEVEL = 0.0f;

typedef enum WaterLight { LIGHT_DAY, LIGHT_DUSK, LIGHT_STORM, LIGHT_NIGHT } WaterLight;

static Depth3Terrain g_beach;
static Depth3Water   g_sea;
static bool          g_made;
static bool          g_read;
static float         g_storm = 0.5f;
static WaterLight    g_light = LIGHT_DAY;
static double        g_last_wake = -1.0, g_last_splash = -1.0;

static void read_settings(void)
{
    if (g_read) return;
    g_read = true;
    const char *sea = SDL_getenv("PERDIA_HALLS_WATER_SEA");   /* borrowed: the environment's */
    if (sea != NULL) {
        g_storm = SDL_strcmp(sea, "calm") == 0 ? 0.1f : SDL_strcmp(sea, "storm") == 0 ? 1.0f : SDL_strcmp(sea, "none") == 0 ? -1.0f : 0.5f;
    }
    const char *light = SDL_getenv("PERDIA_HALLS_WATER_LIGHT");
    if (light != NULL) {
        g_light = SDL_strcmp(light, "dusk") == 0 ? LIGHT_DUSK : SDL_strcmp(light, "storm") == 0 ? LIGHT_STORM
                : SDL_strcmp(light, "night") == 0 ? LIGHT_NIGHT : LIGHT_DAY;
    }
}

/* ---- The beach ---------------------------------------------------------------------- */

static float beach_height(float x, float z)
{
    const float k = 2.0f * SDL_PI_F / 512.0f;   /* whole waves of 512 m: the field wraps */
    const float shore = 7.0f * SDL_cosf(k * z) - 4.0f;
    const float wander = 1.6f * SDL_sinf(2.0f * k * x) + 0.7f * SDL_sinf(5.0f * k * x + 1.3f);
    const float dunes = 0.35f * SDL_sinf(13.0f * k * x) * SDL_cosf(9.0f * k * z) * SDL_max(shore, 0.0f) / 3.0f;
    return shore + wander * SDL_cosf(k * z) * 0.6f + dunes;
}

static void make_beach(Depth3 *d)
{
    static float heights[FIELD * FIELD];   /* static: 1 MB, filled once */
    for (int z = 0; z < FIELD; z++) {
        for (int x = 0; x < FIELD; x++) heights[z * FIELD + x] = beach_height((float)x, (float)z);
    }
    if (depth3_terrain_init(&g_beach, d, FIELD, 1.0f)) (void)depth3_terrain_upload(&g_beach, heights, 0, 0, FIELD, FIELD);
}

static const Depth3TerrainLook *beach_look(void)
{
    static Depth3TerrainLook look;
    static bool made;
    if (!made) {
        made = true;
        depth3_terrain_look_default(&look);
        look.flat_material = (float)DEPTH3_PATTERN_SAND;
        look.steep_material = (float)DEPTH3_PATTERN_ROCK;
        look.steep_below = 0.85f;
        look.tint = (Color){ 0.78f, 0.70f, 0.55f, 1.0f };
        look.rings = 8;
    }
    return &look;
}

static void make_sea(void)
{
    depth3_water_default(&g_sea);
    g_sea.level = SEA_LEVEL;
    depth3_water_sea(&g_sea, SDL_max(g_storm, 0.0f), 0.6f);   /* waves from the north-east, towards the beach */
    for (int i = 0; i < g_sea.wave_count; i++) g_sea.waves[i].angle += SDL_PI_F;   /* ... travelling south, onto it */
    g_sea.shore = g_beach.levels != NULL ? &g_beach : NULL;
}

/* ---- The boat ------------------------------------------------------------------------ */

/* Where the boat is at 'time': sailing slowly to and fro along the coast. */
static Vec3 boat_place(double time)
{
    return vec3(12.0f * SDL_sinf((float)SDL_fmod(time * 0.05, 2.0 * SDL_PI_D)), 0.0f, 104.0f);
}

static void draw_boat(Depth3 *d, double time)
{
    Vec3 at = boat_place(time);
    at.y = depth3_water_height_at(&g_sea, at.x, at.z, time) + 0.15f;   /* the rules' height: it floats */
    const Vec3 up = depth3_water_normal_at(&g_sea, at.x, at.z, time);
    const Vec3 fwd = vec3_normalise(vec3_sub(vec3(1.0f, 0.0f, 0.0f), vec3_scale(up, up.x)), vec3(1.0f, 0.0f, 0.0f));
    const Vec3 right = vec3_cross(up, fwd);
    const Frame3 f = frame3_axes(at, right, up, fwd);
    shape_box_in(d, &f, vec3(0, 0.1f, 0), vec3(1.2f, 0.45f, 3.6f), (Paint){ { 0.55f, 0.16f, 0.10f, 1 }, 0.0f });   /* the hull */
    shape_box_in(d, &f, vec3(0, 0.62f, 0), vec3(1.15f, 0.08f, 3.5f), (Paint){ { 0.62f, 0.52f, 0.38f, 1 }, 0.0f });  /* the deck */
    shape_box_in(d, &f, vec3(0, 1.3f, -0.8f), vec3(0.8f, 0.6f, 1.1f), (Paint){ { 0.85f, 0.85f, 0.80f, 1 }, 0.0f }); /* the cabin */
    shape_box_in(d, &f, vec3(0, 2.6f, 1.0f), vec3(0.06f, 2.0f, 0.06f), (Paint){ { 0.3f, 0.25f, 0.2f, 1 }, 0.0f });   /* the mast */
    shape_box_in(d, &f, vec3(0, 4.7f, 1.0f), vec3(0.12f, 0.12f, 0.12f), (Paint){ { 1.0f, 0.75f, 0.4f, 1 }, 3.0f });  /* its lamp */
    /* Its wake: a small ripple at the bow every 0.6 s; a cannon ball's splash every 3 s. */
    if (time - g_last_wake >= 0.6 || time < g_last_wake) {
        g_last_wake = time;
        const Vec3 bow = frame3_point(&f, vec3(0, 0, 3.6f));
        depth3_water_ripple(&g_sea, bow.x, bow.z, time, 0.35f);
    }
    if (time - g_last_splash >= 3.0 || time < g_last_splash) {
        g_last_splash = time;
        const int n = (int)(time / 3.0);
        const float sx = at.x - 25.0f + 50.0f * hash_lattice01(0x5eau, 1, n, 0), sz = at.z - 30.0f + 25.0f * hash_lattice01(0x5eau, 2, n, 0);
        depth3_water_ripple(&g_sea, sx, sz, time, 1.0f);
    }
}

/* ---- The floats --------------------------------------------------------------------------- */

/* A frame on the water at (x, z): lifted to the rules' height plus 'lift',
 * turned 'yaw' about the water's normal there (its up). */
static Frame3 float_frame(float x, float z, float lift, float yaw, double time)
{
    const Vec3 at = vec3(x, depth3_water_height_at(&g_sea, x, z, time) + lift, z);
    const Vec3 up = depth3_water_normal_at(&g_sea, x, z, time);
    const Vec3 ahead = vec3(SDL_sinf(yaw), 0.0f, SDL_cosf(yaw));
    const Vec3 fwd = vec3_normalise(vec3_sub(ahead, vec3_scale(up, vec3_dot(ahead, up))), vec3(0.0f, 0.0f, 1.0f));
    return frame3_axes(at, vec3_cross(up, fwd), up, fwd);
}

/* The buoys (red and white, a lamp on top) and the crates (drifting slowly
 * along the coast, each turning), all riding the waves the rules see. */
static void draw_floats(Depth3 *d, double time)
{
    for (int i = 0; i < BUOYS; i++) {
        const float x = -27.0f + 9.0f * (float)i, z = 86.0f + 3.0f * SDL_sinf((float)i * 1.7f);
        const Frame3 f = float_frame(x, z, 0.0f, (float)i, time);
        const Paint red = { { 0.75f, 0.10f, 0.08f, 1 }, 0.0f }, white = { { 0.88f, 0.88f, 0.84f, 1 }, 0.0f };
        shape_prism_in(d, &f, vec3(0, 0.15f, 0), 0.45f, 0.35f, 8, red);   /* the float, half under */
        shape_prism_in(d, &f, vec3(0, 0.9f, 0), 0.12f, 0.45f, 6, white);
        shape_box_in(d, &f, vec3(0, 1.45f, 0), vec3(0.1f, 0.1f, 0.1f), (Paint){ { 1.0f, 0.3f, 0.2f, 1 }, 2.0f });
    }
    for (int i = 0; i < CRATES; i++) {
        const float drift = (float)SDL_fmod(time * 0.3 + (double)i * 13.0, 60.0) - 30.0f;   /* metres along the coast */
        const float x = drift + 4.0f * (float)i - 8.0f, z = 76.0f + 5.5f * (float)i;
        const Frame3 f = float_frame(x, z, 0.1f, (float)i * 0.9f + (float)SDL_fmod(time * 0.1, 2.0 * SDL_PI_D), time);
        shape_box_in(d, &f, vec3(0, 0, 0), vec3(0.45f, 0.35f, 0.45f), (Paint){ { 0.50f, 0.36f, 0.20f, 1 }, 0.0f });
    }
}

/* ---- The frame ----------------------------------------------------------------------------- */

/* The lamps stand on posts in the water along a pier, 4 m over the sea. */
static Vec3 lamp_place(int i)
{
    return vec3(-30.0f + 12.0f * (float)i, SEA_LEVEL + 4.0f, 92.0f);
}

void water_demo_draw(Depth3 *d, double time)
{
    read_settings();
    if (!g_made) {
        g_made = true;
        make_beach(d);
        make_sea();
        (void)depth3_water_init(d);   /* logged if it fails: no water is drawn */
    }
    depth3_terrain_draw(d, &g_beach, beach_look());
    draw_boat(d, time);
    draw_floats(d, time);
    if (g_light == LIGHT_NIGHT) {
        for (int i = 0; i < LAMPS; i++) {
            const Vec3 p = lamp_place(i);
            const Frame3 f = frame3_axes(p, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1));
            shape_box_in(d, &f, vec3(0, -3.0f, 0), vec3(0.08f, 3.0f, 0.08f), (Paint){ { 0.2f, 0.2f, 0.22f, 1 }, 0.0f });
            shape_box_in(d, &f, vec3(0, 0.1f, 0), vec3(0.18f, 0.12f, 0.18f), (Paint){ { 1.0f, 0.8f, 0.5f, 1 }, 6.0f });
        }
    }
    if (g_storm >= 0.0f) depth3_water_draw(d, &g_sea, time);   /* "none": the same scene without it, to measure */
}

void water_demo_view(Vec3 *eye, float *yaw, float *pitch, double time)
{
    const float x = 0.0f, z = 62.0f;
    *eye = vec3(x, beach_height(x, z) + 2.5f, z);
    *yaw = 0.45f * SDL_sinf((float)SDL_fmod(time * 0.04, 2.0 * SDL_PI_D));   /* looking out to sea, turning slowly */
    *pitch = 0.10f;
}

void water_demo_scene(Depth3Scene *s)
{
    read_settings();
    s->fog_density *= 0.3f;   /* a clear day over the sea: the halls' haze is for rooms */
    switch (g_light) {
    case LIGHT_DUSK:
        s->sun_dir = vec3(-0.25f, 0.10f, 0.96f);   /* low, ahead over the sea */
        s->sun = (Color){ 1.7f, 0.85f, 0.45f, 1 };
        s->fog = (Color){ 0.62f, 0.46f, 0.40f, 1 };
        s->sky_zenith = (Color){ 0.16f, 0.20f, 0.42f, 1 };
        s->ambient = (Color){ 0.07f, 0.06f, 0.08f, 1 };
        s->sky_up = (Color){ 0.08f, 0.08f, 0.14f, 1 };
        break;
    case LIGHT_STORM:
        s->sun = (Color){ 0.30f, 0.31f, 0.33f, 1 };
        s->fog = (Color){ 0.30f, 0.33f, 0.36f, 1 };
        s->fog_density *= 4.0f;
        s->sky_zenith = (Color){ 0.22f, 0.25f, 0.29f, 1 };
        s->ambient = (Color){ 0.12f, 0.13f, 0.14f, 1 };
        s->cloud_cover = 0.95f;
        s->shadow_strength = 0.3f;
        break;
    case LIGHT_NIGHT:
        s->sun_dir = vec3(0.3f, 0.5f, 0.8f);   /* the moon */
        s->sun = (Color){ 0.05f, 0.06f, 0.09f, 1 };
        s->fog = (Color){ 0.012f, 0.016f, 0.03f, 1 };
        s->sky_zenith = (Color){ 0.004f, 0.006f, 0.016f, 1 };
        s->ambient = (Color){ 0.012f, 0.014f, 0.02f, 1 };
        s->sky_up = (Color){ 0.01f, 0.012f, 0.02f, 1 };
        s->light_count = 0;
        for (int i = 0; i < LAMPS && s->light_count < DEPTH3_MAX_LIGHTS; i++) {
            s->lights[s->light_count++] = (Depth3Light){ lamp_place(i), 16.0f, { 2.4f, 1.6f, 0.8f, 1 } };
        }
        break;
    case LIGHT_DAY:
    default:
        s->sun_dir = vec3(0.30f, 0.55f, 0.78f);   /* ahead: its glitter on the sea */
        break;
    }
}

void water_demo_shutdown(void)
{
    depth3_terrain_release(&g_beach);
    g_sea.shore = NULL;
    g_made = false;
}
