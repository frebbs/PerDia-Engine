/* =============================================================================
 * render3d/depth3d_cull.c: leaving out what cannot be seen (see
 * depth3d_cull.h)
 *
 * Two halves. The PURE tests (planes from a matrix; a sphere, a box and a
 * swept sphere against them; a placed sphere; the size on screen) are
 * plain arithmetic the tests call directly. The PASS's half
 * (depth3_cull_prepare and the questions after it) works out, once a frame
 * in depth3_end, the camera's frustum, each shadow map's sides and the way
 * shadows fall, and then answers for each mesh copy and each block of the
 * ground: in which passes may it be drawn? (A bit each: bit 0 the main
 * pass, bit 1 + c shadow map c.)
 *
 * WHICH CASTERS A SHADOW MAP NEEDS. A caster matters to shadow map c when
 * it lies inside the map's square (its four sides: the map has no near or
 * far, depth clipping is off) AND its shadow can land on something the
 * camera sees: the caster swept away from the sun must meet the camera's
 * frustum. That second test leaves out, for example, a house behind the
 * eye with the sun ahead: its shadow falls even farther behind. The sweep
 * is widened by a few of the map's texels (the shader filters nine samples
 * round each point, and moves the point out along its normal first), so a
 * shadow just at the edge of the picture is never cut.
 *
 * OWNERSHIP: nothing allocated; the results live in the Depth3 (d->cull).
 * ============================================================================= */
#include "render3d/depth3d_cull.h"
#include "render3d/depth3d_internal.h"

#include <float.h>           /* FLT_MAX */
#include "core/config.h"     /* GAME_WIDTH: the size on screen is in game pixels */

_Static_assert(DEPTH3_CULL_PASSES == 1 + DEPTH3_SHADOW_CASCADES, "a cull pass for the main pass and each shadow map");

/* ---- The pure tests ------------------------------------------------------------ */

/* Row 'i' of a matrix stored column by column (element [column * 4 + row]). */
static void matrix_row(const float m[16], int i, float out[4])
{
    for (int col = 0; col < 4; col++) out[col] = m[col * 4 + i];
}

/* out = w + sign * row, made length 1 in its first three numbers. */
static void plane_from(const float w[4], const float row[4], float sign, float out[4])
{
    for (int k = 0; k < 4; k++) out[k] = w[k] + sign * row[k];
    const float len = SDL_sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (len < 1e-12f) {   /* no plane (a degenerate matrix): everything is inside it */
        out[0] = out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        return;
    }
    for (int k = 0; k < 4; k++) out[k] /= len;
}

void depth3_frustum_from_matrix(const float m[16], bool near, Depth3Frustum *out)
{
    SDL_memset(out, 0, sizeof *out);
    float x[4], y[4], z[4], w[4];
    matrix_row(m, 0, x);
    matrix_row(m, 1, y);
    matrix_row(m, 2, z);
    matrix_row(m, 3, w);
    /* Inside: -w <= x <= w, -w <= y <= w, so w + x >= 0, w - x >= 0 ... */
    plane_from(w, x, 1.0f, out->plane[0]);
    plane_from(w, x, -1.0f, out->plane[1]);
    plane_from(w, y, 1.0f, out->plane[2]);
    plane_from(w, y, -1.0f, out->plane[3]);
    out->count = 4;
    if (near) {
        plane_from(w, z, -1.0f, out->plane[4]);   /* z <= w: not nearer than the near plane (reversed depth) */
        out->count = 5;
    }
}

/* A point's signed distance from plane 'p' (positive: inside). */
static float distance(const float p[4], Vec3 v)
{
    return p[0] * v.x + p[1] * v.y + p[2] * v.z + p[3];
}

bool depth3_sphere_visible(const Depth3Frustum *f, Vec3 centre, float radius)
{
    for (int i = 0; i < f->count; i++) {
        if (distance(f->plane[i], centre) < -radius) return false;
    }
    return true;
}

bool depth3_box_visible(const Depth3Frustum *f, Vec3 lo, Vec3 hi)
{
    for (int i = 0; i < f->count; i++) {
        const float *p = f->plane[i];
        /* The box's corner farthest along the plane's normal: if even it is behind, all are. */
        const Vec3 far = vec3(p[0] >= 0.0f ? hi.x : lo.x, p[1] >= 0.0f ? hi.y : lo.y, p[2] >= 0.0f ? hi.z : lo.z);
        if (distance(p, far) < 0.0f) return false;
    }
    return true;
}

bool depth3_sweep_visible(const Depth3Frustum *f, Vec3 centre, float radius, Vec3 dir)
{
    for (int i = 0; i < f->count; i++) {
        const float *p = f->plane[i];
        /* Behind the plane, and moving along 'dir' does not bring it closer. */
        const float towards = p[0] * dir.x + p[1] * dir.y + p[2] * dir.z;
        if (distance(p, centre) < -radius && towards <= 0.0f) return false;
    }
    return true;
}

float depth3_sphere_placed(Vec3 centre, float radius, Vec3 pos, Vec3 x, Vec3 y, Vec3 z, Vec3 *out_centre)
{
    *out_centre = vec3_add(pos, vec3_add(vec3_add(vec3_scale(x, centre.x), vec3_scale(y, centre.y)), vec3_scale(z, centre.z)));
    /* How much can the basis B = [x y z] lengthen a vector? At most the
     * square root of the largest eigenvalue of B^T B, whose entries are the
     * axes' dot products; each row's sum of absolute values bounds it
     * (Gershgorin). Axes at right angles: the longest axis, exactly. */
    const float xy = SDL_fabsf(vec3_dot(x, y)), yz = SDL_fabsf(vec3_dot(y, z)), zx = SDL_fabsf(vec3_dot(z, x));
    const float a = vec3_dot(x, x) + xy + zx, b = vec3_dot(y, y) + xy + yz, c = vec3_dot(z, z) + zx + yz;
    return radius * SDL_sqrtf(SDL_max(a, SDL_max(b, c)));
}

float depth3_projected_radius(Vec3 eye, float fov_x, Vec3 centre, float radius)
{
    const float dist = vec3_length(vec3_sub(centre, eye));
    if (dist <= radius) return FLT_MAX;
    const float pixels = (float)GAME_WIDTH * 0.5f / SDL_tanf(SDL_max(fov_x, 1e-3f) * 0.5f);
    return radius / dist * pixels;
}

/* ---- The pass's culling ------------------------------------------------------------ */

void depth3_set_culling(struct Depth3 *d, bool on)
{
    d->cull.off = !on;
}

void depth3_cull_prepare(Depth3 *d, const Renderer *r, const Depth3Scene *scene, const float *sun_matrices)
{
    Depth3Cull *c = &d->cull;
    c->skip = r != NULL ? r->timing.skip : 0u;
    SDL_zero(c->counts);
    SDL_zero(c->pass_first);
    float m[16];
    const float aspect = d->height > 0 ? (float)d->width / (float)d->height : (float)GAME_WIDTH / (float)GAME_HEIGHT;
    depth3_view_projection(scene, aspect, m);   /* exactly the main pass's */
    depth3_frustum_from_matrix(m, true, &c->view);
    const Uint32 texels = depth3_shadow_texels(scene);
    const Uint32 size = texels > 0u ? texels : 1024u;   /* as depth3_shadow_matrix */
    const float near_range = SDL_max(scene->shadow_range, 1.0f);
    for (int k = 0; k < DEPTH3_SHADOW_CASCADES; k++) {
        depth3_frustum_from_matrix(sun_matrices + 16 * k, false, &c->sun[k]);
        /* The map's texel and the normal bias as depth3_end gives them (a far map's grow with its range). */
        const float range = k > 0 ? SDL_max(scene->shadow_far_range, near_range) : near_range;
        const float bias = scene->shadow_normal_bias * SDL_max(range / near_range, 1.0f);
        c->margin[k] = 3.0f * (2.0f * range / (float)size) + SDL_fabsf(bias);
    }
    c->away = vec3_scale(vec3_normalise(scene->sun_dir, vec3(0.0f, 1.0f, 0.0f)), -1.0f);
    c->eye = scene->eye;
    c->pixels = (float)GAME_WIDTH * 0.5f / SDL_tanf(SDL_max(scene->fov_x, 1e-3f) * 0.5f);
}

/* All the passes something may be drawn in: the main one, and the shadow maps if it casts. */
static Uint32 all_passes(bool casts)
{
    return casts ? (1u << DEPTH3_CULL_PASSES) - 1u : 1u;
}

/* DEPTH3_CULL_LAMP_BIT when the sphere meets a casting lamp's (any one: each lamp's tiles leave out the rest). */
static Uint32 lamp_bit(const Depth3Cull *c, Vec3 centre, float radius)
{
    for (int k = 0; k < c->lamp_count; k++) {
        const float *s = c->lamp[k];
        const float dx = centre.x - s[0], dy = centre.y - s[1], dz = centre.z - s[2], reach = radius + s[3];
        if (dx * dx + dy * dy + dz * dz <= reach * reach) return DEPTH3_CULL_LAMP_BIT;
    }
    return 0u;
}

Uint32 depth3_cull_sphere(const Depth3Cull *c, Vec3 centre, float radius, bool casts)
{
    const Uint32 lamps = casts ? lamp_bit(c, centre, radius) : 0u;   /* not left out by turning the culling off */
    if (c->off || (c->skip & RENDERER_SKIP_CULL) != 0) return all_passes(casts) | lamps;
    Uint32 passes = lamps | (depth3_sphere_visible(&c->view, centre, radius) ? 1u : 0u);
    for (int k = 0; casts && k < DEPTH3_SHADOW_CASCADES; k++) {
        if (depth3_sphere_visible(&c->sun[k], centre, radius) &&
            depth3_sweep_visible(&c->view, centre, radius + c->margin[k], c->away)) {
            passes |= 2u << k;
        }
    }
    return passes;
}

Uint32 depth3_cull_box(const Depth3Cull *c, Vec3 lo, Vec3 hi, bool casts)
{
    if (c->off || (c->skip & RENDERER_SKIP_CULL) != 0) return all_passes(casts);
    Uint32 passes = depth3_box_visible(&c->view, lo, hi) ? 1u : 0u;
    /* The sweep with the sphere round the box: simpler, and only a little wider. */
    const Vec3 mid = vec3_scale(vec3_add(lo, hi), 0.5f);
    const float radius = 0.5f * vec3_length(vec3_sub(hi, lo));
    for (int k = 0; casts && k < DEPTH3_SHADOW_CASCADES; k++) {
        if (depth3_box_visible(&c->sun[k], lo, hi) && depth3_sweep_visible(&c->view, mid, radius + c->margin[k], c->away)) {
            passes |= 2u << k;
        }
    }
    return passes;
}

bool depth3_cull_reach(const Depth3Cull *c, Vec3 centre, float radius, float max_distance, float min_pixels)
{
    if (max_distance <= 0.0f && min_pixels <= 0.0f) return true;
    const Vec3 to = vec3_sub(centre, c->eye);
    const float dist2 = vec3_dot(to, to);
    if (max_distance > 0.0f && dist2 > max_distance * max_distance) return false;
    /* radius / dist * pixels < min_pixels, without the square root: */
    if (min_pixels > 0.0f && dist2 > radius * radius) {
        const float px = radius * c->pixels;
        if (px * px < min_pixels * min_pixels * dist2) return false;
    }
    return true;
}
