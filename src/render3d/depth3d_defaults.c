/* =============================================================================
 * render3d/depth3d_defaults.c: what a scene, a look and the sky's objects start from
 *
 * The lit pass's "default" functions (declared in depth3d.h), apart from
 * the pass itself (depth3d.c): each fills a struct the caller owns with
 * the engine's values, every byte written (SDL_memset first, so a member
 * added later starts at 0), and depth3_look_at aims a scene's camera. Pure:
 * no GPU, no state kept; the tests read them (tests/test_defaults.c).
 * ============================================================================= */
#include "render3d/depth3d.h"
#include "core/host_settings.h"   /* HostQuality: the presets' order */

void depth3_black_hole_default(Depth3BlackHole *h)
{
    SDL_memset(h, 0, sizeof *h);
    h->dir = vec3_normalise(vec3(0.68f, 0.27f, -0.68f), vec3(0.0f, 0.0f, 1.0f));
    h->radius = 0.05f;
    /* The disc's axis: the sky's up made square to the way to the hole, then
     * tipped 15 degrees towards the eye (whose side of it is -dir), so its
     * near side is seen from a little above. */
    const Vec3 up = vec3_normalise(vec3_sub(vec3(0.0f, 1.0f, 0.0f), vec3_scale(h->dir, h->dir.y)), vec3(0.0f, 1.0f, 0.0f));
    const float tip = 15.0f * SDL_PI_F / 180.0f;
    h->disc_normal = vec3_sub(vec3_scale(up, SDL_cosf(tip)), vec3_scale(h->dir, SDL_sinf(tip)));
    h->disc_outer = 25.0f;
    h->brightness = 0.8f;
    h->temperature = 9000.0f;
    h->mass = 1.0e9f;
}

void depth3_wormhole_default(Depth3Wormhole *w)
{
    SDL_memset(w, 0, sizeof *w);
    w->dir = vec3_normalise(vec3(0.55f, 0.3f, 0.78f), vec3(0.0f, 0.0f, 1.0f));
    w->radius = 0.12f;
    w->lens = 0.08f;
    w->glow = (Color){ 0.10f, 0.12f, 0.16f, 1.0f };
    w->far_galaxy = (Color){ 0.30f, 0.20f, 0.12f, 1.0f };
    w->far_width = 0.22f;
    w->far_stars = 1.3f;
    w->far_nebula = (Color){ 0.35f, 0.12f, 0.45f, 0.5f };
}

void depth3_scene_default(Depth3Scene *s)
{
    SDL_memset(s, 0, sizeof *s);   /* sizeof *s: the whole struct, its lights array too */
    s->fov_x = 96.0f * SDL_PI_F / 180.0f;
    s->reflect_strength = 1.0f;   /* reflections as bright as the sky, once a game asks for them (sky_cube) */
    s->view = basis3_identity();   /* looking north, level: a zeroed basis would look nowhere */
    s->near = 0.05f;
    s->fog = (Color){ 0.46f, 0.52f, 0.62f, 1 };
    s->fog_density = 0.012f;
    s->sun_dir = vec3(0.45f, 0.72f, 0.40f);
    s->sun = (Color){ 1.25f, 1.08f, 0.88f, 1 };
    s->ambient = (Color){ 0.10f, 0.11f, 0.13f, 1 };
    s->sky_up = (Color){ 0.10f, 0.13f, 0.18f, 1 };
    s->sky = DEPTH3_SKY_ATMOSPHERE;
    s->sky_box = 1.0e7f;   /* 10,000 km: beyond anything a game draws, and still exact enough as a float */
    s->sky_zenith = (Color){ 0.20f, 0.36f, 0.68f, 1 };
    s->planet_dir = vec3(-0.45f, 0.32f, 0.83f);
    s->planet_radius = 0.10f;
    s->planet_color = (Color){ 0.80f, 0.66f, 0.56f, 1 };
    s->shadow_map_size = 2048;
    s->shadow_range = 30.0f;
    s->shadow_far_range = 90.0f;
    s->shadow_depth = 150.0f;
    s->shadow_normal_bias = 0.03f;
    s->shadow_slope_bias = 1.5f;
    s->shadow_strength = 0.85f;
    s->cloud_speed = 6.0f;
    s->cloud_cover = 0.4f;
    s->fog_falloff = 0.04f;
    s->sun_scatter = 0.7f;
    s->detail_strength = 1.0f;
    s->detail_bump = 0.4f;
    s->specular_aa = 1.0f;   /* highlights widened where the normal changes within a pixel */
    s->ambient_occlusion = 0.0f;          /* none until a game asks */
    s->ambient_occlusion_radius = 0.5f;   /* metres */
    s->highlight_max = 6.0f; /* a highlight at most six times its light: a small disc, not a flash */
    for (int i = 0; i < DEPTH3_MAX_DETAILS; i++) s->detail_tile[i] = 2.0f;
    depth3_ground_default(&s->ground);   /* natural ground's close-up detail (depth3d_ground.c) */
}

/* The presets' limits (depth3d.h, depth3_scene_quality). In the order of
 * HostQuality: LOW, MEDIUM, HIGH, ULTRA; 0 is "no limit". */
static const int   QUALITY_SHADOW_MAX[HOST_QUALITY_COUNT] = { 1024, 1536, 0, 0 };      /* texels a side, at most */
static const int   QUALITY_SHADOW_MIN[HOST_QUALITY_COUNT] = { 0, 0, 0, 4096 };         /* ... at least */
static const int   QUALITY_CUBE_MAX[4]   = { 64, 128, 0, 0 };         /* the sky's cube map, at most */
static const int   QUALITY_CUBE_MIN[4]   = { 0, 0, 0, 512 };          /* ... at least */
static const float QUALITY_GROUND_MAX[HOST_QUALITY_COUNT] = { 1500.0f, 2500.0f, 0, 0 };   /* metres of ground detail, at most */
static const float LOW_FAR_SHADOW = 2.0f;   /* LOW: the far shadow map reaches at most this many times the near one */

/* 'value' kept between the preset's 'least' and 'most' (0: no such bound). */
static int quality_bound(int value, int least, int most)
{
    if (most > 0 && value > most) value = most;
    if (least > 0 && value < least) value = least;
    return value;
}

void depth3_scene_quality(Depth3Scene *s, int quality)
{
    if (quality < 0 || quality >= HOST_QUALITY_COUNT) quality = HOST_QUALITY_HIGH;   /* nothing changes */
    if (s->shadow_map_size > 0) {   /* shadows off stay off */
        s->shadow_map_size = quality_bound(s->shadow_map_size, QUALITY_SHADOW_MIN[quality], QUALITY_SHADOW_MAX[quality]);
    }
    if (quality == HOST_QUALITY_LOW) s->ambient_occlusion = 0.0f;   /* two passes over the screen saved */
    if (quality == HOST_QUALITY_LOW) s->shadow_far_range = SDL_min(s->shadow_far_range, s->shadow_range * LOW_FAR_SHADOW);
    if (s->sky_cube > 0) {   /* reflections off stay off */
        s->sky_cube = quality_bound(s->sky_cube, QUALITY_CUBE_MIN[quality], QUALITY_CUBE_MAX[quality]);
    }
    if (QUALITY_GROUND_MAX[quality] > 0.0f) s->ground.reach = SDL_min(s->ground.reach, QUALITY_GROUND_MAX[quality]);
}

void depth3_look_at(Depth3Scene *s, Vec3 eye, Vec3 target, Vec3 up)
{
    /* basis3_orthonormalise keeps 'forward' as it is (made length 1) and
     * bends 'up' to a right angle with it; 'right' is made from the two. */
    const Basis3 want = { .up = up, .forward = vec3_sub(target, eye) };   /* .right: made by it, so left zero */
    s->eye = eye;
    s->view = basis3_orthonormalise(&want);
}

void depth3_look_default(Depth3Look *k)
{
    SDL_memset(k, 0, sizeof *k);
    k->panel_width = 2.0f;
    k->panel_height = 1.0f;
    k->rib_width = 0.5f;
    k->rib_height = 4.0f;
    k->plate_size = 1.0f;
    k->grating_size = 0.125f;
    k->hull_width = 3.0f;
    k->hull_height = 1.5f;
    k->hull_band_low = 0.85f;
    k->hull_band_high = 1.2f;
    k->hull_band = (Color){ 0.85f, 0.38f, 0.10f, 1.0f };
    k->stripe_repeat = 1.25f;
    k->stripe_dark = (Color){ 0.06f, 0.06f, 0.07f, 1.0f };
    k->glass_frame = 1.0f;
    k->space = (Color){ 0.002f, 0.003f, 0.007f, 1.0f };
    k->stars = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    k->star_share = 0.25f;
    k->star_brightness = 6.0f;
    k->star_colour = 0.8f;
    k->galaxy = (Color){ 0.42f, 0.38f, 0.44f, 1.0f };
    k->galaxy_axis = vec3(0.38f, 0.82f, -0.43f);
    k->galaxy_core = vec3(-0.55f, 0.1f, -0.83f);
    k->galaxy_width = 0.16f;
    k->galaxy_dust = 0.8f;
    k->nebula = (Color){ 0.55f, 0.12f, 0.32f, 1.0f };
    k->nebula2 = (Color){ 0.1f, 0.22f, 0.55f, 1.0f };
    k->nebula_amount = 0.5f;
    k->sun_radius = 0.0047f;
    k->sun_disc = 40.0f;
    k->sun_glare = 1.2f;
    k->ring_axis = vec3(0.28f, 1.0f, -0.22f);
    k->ring_inner = 1.35f;
    k->ring_outer = 2.35f;
    k->ring_gap = 1.85f;
    k->cloud_height = 600.0f;
    k->cloud_scale = 0.0035f;
    k->wind_x = 1.0f;
    k->wind_z = 0.35f;
    k->cloud_shadow = 0.55f;
    k->veil_soft_edge = 0.55f;
    k->veil_near_fade = 1.5f;
    k->veil_near = 0.05f;
}
