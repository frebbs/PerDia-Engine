/* =============================================================================
 * game/lights_demo.c: the proving ground for many lights (see lights_demo.h)
 *
 * Light i has a fixed home, colour, radius and circling speed from a hash
 * of its number (the same every run, so snapshots and benchmarks repeat),
 * and moves round its home each frame. All of them are handed to the pass
 * with depth3_add_light: the pass culls those out of view, keeps the most
 * important if there are too many, and sorts the rest into the clusters
 * of the view.
 * ============================================================================= */
#include "game/lights_demo.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/shape3d.h"

enum { SPOT_EVERY = 6, VEILED_EVERY = 4, MARKER_VERTICES = 64 };
/* Where the lights live: the rooms and the courtyard (game/level.c's map). */
static const float AREA_X0 = -22.0f, AREA_X1 = 22.0f, AREA_Z0 = -27.0f, AREA_Z1 = 27.0f;
static const float MARKER_SIZE = 0.08f;   /* metres: half a marker's side */

static int        g_count = -1;   /* -1: not read yet; 0: off */
static float      g_fade = 80.0f;
static bool       g_markers = true;
static bool       g_made;
static Depth3Mesh g_marker;

bool lights_demo_on(void)
{
    if (g_count < 0) {
        const char *v = SDL_getenv("PERDIA_HALLS_LIGHTS");   /* borrowed: the environment's */
        g_count = v != NULL ? SDL_clamp(SDL_atoi(v), 0, DEPTH3_MAX_FRAME_LIGHTS) : 0;
        const char *fade = SDL_getenv("PERDIA_HALLS_LIGHTS_FADE");
        if (fade != NULL) g_fade = SDL_max((float)SDL_atof(fade), 0.0f);
        const char *markers = SDL_getenv("PERDIA_HALLS_LIGHTS_MARKERS");
        g_markers = markers == NULL || SDL_atoi(markers) != 0;
    }
    return g_count > 0;
}

void lights_demo_scene(Depth3Scene *s)
{
    s->sun = (Color){ 0, 0, 0, 1 };
    s->ambient = (Color){ 0.012f, 0.014f, 0.02f, 1 };
    s->sky_up = (Color){ 0.008f, 0.01f, 0.018f, 1 };
    s->fog = (Color){ 0.008f, 0.01f, 0.018f, 1 };
    s->sky_zenith = (Color){ 0.002f, 0.003f, 0.01f, 1 };
    s->planet_color = (Color){ 0.25f, 0.22f, 0.2f, 1 };
    s->sun_scatter = 0.0f;
    s->cloud_cover = 0.2f;
    s->light_fade_distance = g_fade;
}

/* A number 0..1 for light i and a salt: the same every run. */
static float pick(int i, int salt)
{
    return hash_lattice01(0x11a37u, salt, i, 7);
}

/* A bright, saturated colour round the hue wheel. */
static Color hue_color(float h, float strength)
{
    const float r = SDL_clamp(SDL_fabsf(h * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
    const float g = SDL_clamp(2.0f - SDL_fabsf(h * 6.0f - 2.0f), 0.0f, 1.0f);
    const float b = SDL_clamp(2.0f - SDL_fabsf(h * 6.0f - 4.0f), 0.0f, 1.0f);
    return (Color){ (0.25f + r) * strength, (0.25f + g) * strength, (0.25f + b) * strength, 1.0f };
}

/* Light i at 'time': where it is and what it is. */
static Depth3Lamp demo_lamp(int i, float time)
{
    const Vec3 home = vec3(AREA_X0 + (AREA_X1 - AREA_X0) * pick(i, 1), 0.4f + 3.2f * pick(i, 2),
                           AREA_Z0 + (AREA_Z1 - AREA_Z0) * pick(i, 3));
    const float turn = time * (0.3f + 0.9f * pick(i, 4)) * (pick(i, 5) < 0.5f ? -1.0f : 1.0f) + 6.28f * pick(i, 6);
    const float circle = 0.5f + 2.0f * pick(i, 7);
    const Vec3 pos = vec3_add(home, vec3(SDL_cosf(turn) * circle, 0.0f, SDL_sinf(turn) * circle));
    const Color c = hue_color(pick(i, 8), 0.7f + 0.9f * pick(i, 9));
    if (i % SPOT_EVERY == 0) {   /* a headlight: low, sweeping round, reaching far in a narrow cone */
        const Vec3 ahead = vec3(-SDL_sinf(turn), -0.12f, SDL_cosf(turn));
        return depth3_spot(vec3(pos.x, 0.7f, pos.z), ahead, 16.0f, (Color){ c.r * 2.0f, c.g * 2.0f, c.b * 2.0f, 1 }, 0.25f, 0.45f);
    }
    return (Depth3Lamp){ .light = { pos, 2.0f + 2.5f * pick(i, 10), c } };
}

/* The marker: a small cube, glowing (its emissive 1: the look gives the colour). */
static void make_marker(Depth3 *d)
{
    static Depth3Vertex shape[MARKER_VERTICES];
    Depth3 collect;
    depth3_begin_collect(&collect, shape, MARKER_VERTICES);
    (void)depth3_begin(&collect, NULL);
    const Paint glowing = { { 0.2f, 0.2f, 0.2f, 1.0f }, 1.0f };
    shape_box(&collect, vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(1, 1, 1), glowing);
    depth3_end(&collect, NULL, NULL);
    (void)depth3_mesh_init(&g_marker, d, shape, collect.count);   /* logged if it fails: no markers */
}

void lights_demo_draw(Depth3 *d, float time)
{
    if (!lights_demo_on()) return;
    if (!g_made) {
        g_made = true;
        make_marker(d);
    }
    for (int i = 0; i < g_count; i++) {
        const Depth3Lamp lamp = demo_lamp(i, time);
        depth3_add_light(d, &lamp);
        if (!g_markers) continue;
        const Color c = lamp.light.color;
        const float strength = 1.0f / SDL_max(SDL_max(c.r, SDL_max(c.g, c.b)), 0.01f);
        const Depth3InstanceLook look = { { c.r * strength * 3.0f, c.g * strength * 3.0f, c.b * strength * 3.0f, 1.0f },
                                          i % VEILED_EVERY == 0 ? 0.5f : 0.0f };
        const Depth3Instance at = depth3_instance(lamp.light.pos, time, MARKER_SIZE);
        depth3_mesh_draw_look(d, &g_marker, &at, &look);
    }
}

void lights_demo_shutdown(void)
{
    depth3_mesh_release(&g_marker);
    g_made = false;
}
