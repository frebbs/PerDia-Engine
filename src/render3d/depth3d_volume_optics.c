/* =============================================================================
 * render3d/depth3d_volume_optics.c: the volumes' optics on the CPU (see depth3d_volume.h)
 *
 * The laws a volume is drawn by, as plain arithmetic the tests can check
 * against closed forms with no GPU: the Henyey-Greenstein phase function,
 * the colour ramp, the light's shadow through a medium and the whole march
 * along one ray (depth3_volume_reference). The shaders do the same sums
 * (assets/shaders/engine_volume3d_march.glsl, engine_volume3d_light.comp):
 * change one, change the other.
 *
 * THE LAWS. Along a ray through stuff that takes light out of it at a rate
 * sigma_t per unit of length (the EXTINCTION), what is left after a length
 * L is T = exp(-integral of sigma_t over L), Beer-Lambert's law. The light
 * reaching the eye from the ray is the sum, over every bit dx of it, of the
 * light that bit sends towards the eye, J(x) dx, dimmed by T from the eye
 * to x:   L = integral of T(eye, x) J(x) dx.
 *   GLOW:   J = the texel's rgb (light given off per unit of length).
 *   MEDIUM: J = sigma_s S, sigma_s = albedo sigma_t the share scattered, S
 *           the light arriving at x from each light times the phase
 *           function (how much of it turns towards the eye), plus the
 *           ambient light (a sky the same every way scatters sigma_s x
 *           ambient whatever the phase, the phase's integral being 1).
 * Each step of length len is taken as even stuff: T_step = exp(-sigma_t
 * len) and its own light J (1 - T_step) / sigma_t (J len as sigma_t -> 0),
 * the exact integral over the step. So a box of even stuff gives the exact
 * answer in any number of steps; uneven stuff converges as the steps
 * shrink (the midpoint rule: the error falls as the square of the step).
 *
 * UNITS. The engine's colours of light are what a white face square to the
 * light shows (render3d/depth3d.h); a white Lambert face shows E / PI for
 * an irradiance E, so a light of colour c has the irradiance PI c. A medium
 * is lit by that irradiance: no number here is tuned.
 * ============================================================================= */
#include "render3d/depth3d_volume.h"
#include "render3d/depth3d_volume_internal.h"

float depth3_volume_phase(float cos_theta, float g)
{
    g = SDL_clamp(g, -0.95f, 0.95f);
    const float mu = SDL_clamp(cos_theta, -1.0f, 1.0f);
    const float denom = 1.0f + g * g - 2.0f * g * mu;   /* > 0: (1 - |g|)^2 at the least */
    return (1.0f - g * g) / (4.0f * SDL_PI_F * denom * SDL_sqrtf(denom));
}

void depth3_volume_ramp_at(const Depth3VolumeRamp *ramp, float value, float out[4])
{
    const int n = SDL_min(ramp->count, DEPTH3_VOLUME_RAMP_STOPS);
    if (n < 2) {
        out[0] = out[1] = out[2] = out[3] = value;
        return;
    }
    int i = 0;   /* the stop at or below 'value' (the first when it is below them all) */
    while (i < n - 2 && value >= ramp->at[i + 1]) i++;
    const float lo = ramp->at[i], hi = ramp->at[i + 1];
    const float f = hi > lo ? SDL_clamp((value - lo) / (hi - lo), 0.0f, 1.0f) : (value >= hi ? 1.0f : 0.0f);
    const Color a = ramp->color[i], b = ramp->color[i + 1];
    out[0] = a.r + (b.r - a.r) * f;
    out[1] = a.g + (b.g - a.g) * f;
    out[2] = a.b + (b.b - a.b) * f;
    out[3] = a.a + (b.a - a.a) * f;
}

/* The texel the kind reads at the cube point 'at': the texture's, through the ramp when there is one. */
static void texel_at(const Depth3Volume *v, Depth3VolumeTexelFn texel, void *user, Vec3 at, float out[4])
{
    texel(at, user, out);
    if (v->ramp.count >= 2) depth3_volume_ramp_at(&v->ramp, out[0], out);
}

/* How far, in world units, the cube direction 's' goes from the cube point 'o' before it leaves the cube. */
static float cube_exit(Vec3 o, Vec3 s)
{
    const float p[3] = { o.x, o.y, o.z }, w[3] = { s.x, s.y, s.z };
    float t = 1e30f;
    for (int k = 0; k < 3; k++) {
        if (w[k] > 1e-12f) t = SDL_min(t, (1.0f - p[k]) / w[k]);
        else if (w[k] < -1e-12f) t = SDL_min(t, (-1.0f - p[k]) / w[k]);
    }
    return SDL_max(t, 0.0f);
}

float depth3_volume_light_through(const Depth3Volume *v, Depth3VolumeTexelFn texel, void *user, Vec3 from, Vec3 way,
                                  float reach, int steps)
{
    const float len = SDL_min(cube_exit(from, way), SDL_max(reach, 0.0f));
    if (!(len > 0.0f) || steps <= 0) return 1.0f;
    const float dt = len / (float)steps;
    const float density = SDL_max(v->density, 0.0f);
    float depth = 0.0f;   /* the optical depth: the integral of sigma_t */
    for (int k = 0; k < steps; k++) {
        float t[4];
        texel_at(v, texel, user, vec3_add(from, vec3_scale(way, ((float)k + 0.5f) * dt)), t);
        depth += SDL_max(t[3], 0.0f) * density * dt;
    }
    return SDL_expf(-depth);
}

/* The world direction 'w' (length 1) in the cube's units per world unit, as depth3_volume_hit's sums. */
static Vec3 to_cube_way(const Depth3VolumeUniforms *u, Vec3 w)
{
    return vec3(vec3_dot(w, vec3(u->axis_x[0], u->axis_x[1], u->axis_x[2])) / u->axis_x[3],
                vec3_dot(w, vec3(u->axis_y[0], u->axis_y[1], u->axis_y[2])) / u->axis_y[3],
                vec3_dot(w, vec3(u->axis_z[0], u->axis_z[1], u->axis_z[2])) / u->axis_z[3]);
}

/* A medium's S at the cube point 'at' (world point 'x'), seen along 'dir': every light times the phase
 * and what is left of it after the medium, plus the ambient light. */
static Vec3 in_scatter(const Depth3Volume *v, const Depth3VolumeUniforms *u, Depth3VolumeTexelFn texel, void *user,
                       const Depth3VolumeSky *sky, Vec3 at, Vec3 x, Vec3 dir)
{
    const float g = u->kind[2];
    Vec3 s = vec3(sky->ambient.r * u->lighting[1], sky->ambient.g * u->lighting[1], sky->ambient.b * u->lighting[1]);
    if (u->lighting[0] > 0.0f) {
        const Vec3 sun = vec3_normalise(sky->sun_dir, vec3(0.0f, 1.0f, 0.0f));
        const float t = depth3_volume_light_through(v, texel, user, at, to_cube_way(u, sun), 1e30f, DEPTH3_VOLUME_LIGHT_STEPS);
        const float k = SDL_PI_F * u->lighting[0] * depth3_volume_phase(vec3_dot(sun, dir), g) * t;
        s = vec3_add(s, vec3(sky->sun.r * k, sky->sun.g * k, sky->sun.b * k));
    }
    for (int i = 0; i < (int)u->lighting[3]; i++) {
        const Vec3 to = vec3_sub(vec3(u->lamp_at[i][0], u->lamp_at[i][1], u->lamp_at[i][2]), x);
        const float r = SDL_max(vec3_length(to), 1e-6f);
        const Vec3 way = vec3_scale(to, 1.0f / r);
        const float near = SDL_max(r, u->lamp_at[i][3]);
        const float t = depth3_volume_light_through(v, texel, user, at, to_cube_way(u, way), r, DEPTH3_VOLUME_LIGHT_STEPS);
        const float k = SDL_PI_F / (near * near) * depth3_volume_phase(vec3_dot(way, dir), g) * t;
        s = vec3_add(s, vec3(u->lamp_color[i][0] * k, u->lamp_color[i][1] * k, u->lamp_color[i][2] * k));
    }
    return s;
}

Depth3VolumeSeen depth3_volume_reference(const Depth3Volume *v, Depth3VolumeTexelFn texel, void *user,
                                         const Depth3VolumeSky *sky, Vec3 eye, Vec3 dir, float jitter)
{
    Depth3VolumeSeen seen = { vec3(0.0f, 0.0f, 0.0f), 1.0f };
    if (v->surface > 0.0f) return (Depth3VolumeSeen){ vec3(0.0f, 0.0f, 0.0f), 0.0f };
    dir = vec3_normalise(dir, vec3(0.0f, 0.0f, 1.0f));   /* so t is a distance in the world */
    float t0 = 0.0f, t1 = 0.0f;
    if (!depth3_volume_hit(v, eye, dir, &t0, &t1)) return seen;
    Depth3VolumeUniforms u;
    depth3_volume_pack(v, &u);
    const Vec3 c = vec3(u.centre[0], u.centre[1], u.centre[2]);
    const Vec3 o = to_cube_way(&u, vec3_sub(eye, c));   /* the eye in the cube's units (the same sums as a way) */
    const Vec3 s = to_cube_way(&u, dir);
    const bool medium = u.kind[0] > 0.5f;
    jitter = SDL_clamp(jitter, 0.0f, 1.0f);
    for (int i = 0; i < (int)u.march[3]; i++) {
        const float a = t0 + (float)i * u.march[2];
        if (a >= t1) break;
        const float len = SDL_min(u.march[2], t1 - a);   /* the last step may be a part one */
        const float at_t = a + jitter * len;
        const Vec3 at = vec3_add(o, vec3_scale(s, at_t));
        float texel4[4];
        texel_at(v, texel, user, at, texel4);
        const float sigma = SDL_max(texel4[3], 0.0f) * u.march[1];
        const float pass = SDL_expf(-sigma * len);
        const float w = sigma > 1e-5f ? (1.0f - pass) / sigma : len;   /* the step's own light, exactly */
        Vec3 j = vec3(SDL_max(texel4[0], 0.0f), SDL_max(texel4[1], 0.0f), SDL_max(texel4[2], 0.0f));
        if (medium) {
            const Vec3 sc = in_scatter(v, &u, texel, user, sky, at, vec3_add(eye, vec3_scale(dir, at_t)), dir);
            j = vec3(SDL_min(j.x, 1.0f) * sigma * sc.x, SDL_min(j.y, 1.0f) * sigma * sc.y, SDL_min(j.z, 1.0f) * sigma * sc.z);
        }
        seen.light = vec3_add(seen.light, vec3_scale(j, seen.through * u.march[0] * w));
        seen.through *= pass;
        if (seen.through < 0.004f) {   /* as the shader: nothing behind could still show */
            seen.through = 0.0f;
            break;
        }
    }
    return seen;
}
