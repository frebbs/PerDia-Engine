/* =============================================================================
 * render3d/orient3d.c: quaternions, bases and the rolling camera (see
 * orient3d.h for what they are and which way each angle turns)
 *
 * The camera's part is view3d.c's with one change: where that file works a
 * point's right, up and ahead out of a yaw and a pitch, this one takes the
 * dot product with the three directions of the basis. A dot product with a
 * direction of length 1 is "how far along that direction": exactly what
 * right, up and ahead mean.
 * ============================================================================= */

#include "render3d/orient3d.h"

#include <SDL3/SDL.h>

/* ---- Basis3 ---------------------------------------------------------------- */

Basis3 basis3_identity(void)
{
    return (Basis3){ .right = { 1.0f, 0.0f, 0.0f }, .up = { 0.0f, 1.0f, 0.0f }, .forward = { 0.0f, 0.0f, 1.0f } };
}

/* The basis of a yaw and a pitch given as sines and cosines: the three
 * directions view3d.c uses without naming them (its "right", its tipped
 * "up" and its tipped "ahead"). */
static Basis3 basis_of_yaw_pitch(float sy, float cy, float sp, float cp)
{
    return (Basis3){
        .right   = { cy, 0.0f, -sy },
        .up      = { sy * sp, cp, cy * sp },
        .forward = { sy * cp, -sp, cy * cp },
    };
}

/* 'b' rolled about its own forward: banking right, the right wing goes
 * DOWN (towards minus up) and the top goes to the right. */
static Basis3 basis_rolled(Basis3 b, float roll)
{
    const float sr = SDL_sinf(roll), cr = SDL_cosf(roll);
    const Vec3 right = vec3_sub(vec3_scale(b.right, cr), vec3_scale(b.up, sr));
    const Vec3 up = vec3_add(vec3_scale(b.up, cr), vec3_scale(b.right, sr));
    b.right = right;
    b.up = up;
    return b;
}

Basis3 basis3_from_yaw_pitch_roll(float yaw, float pitch, float roll)
{
    return basis_rolled(basis_of_yaw_pitch(SDL_sinf(yaw), SDL_cosf(yaw), SDL_sinf(pitch), SDL_cosf(pitch)), roll);
}

Basis3 basis3_orthonormalise(const Basis3 *b)
{
    Basis3 out;
    out.forward = vec3_normalise(b->forward, vec3(0.0f, 0.0f, 1.0f));
    /* right = cross(up, forward) is at right angles to forward whatever
     * 'up' was. If up lies along forward the cross product has no length:
     * try the world's up, then (facing straight up or down) north. */
    Vec3 right = vec3_cross(b->up, out.forward);
    if (vec3_length(right) < 0.0001f) right = vec3_cross(vec3(0.0f, 1.0f, 0.0f), out.forward);
    if (vec3_length(right) < 0.0001f) right = vec3_cross(vec3(0.0f, 0.0f, 1.0f), out.forward);
    out.right = vec3_normalise(right, vec3(1.0f, 0.0f, 0.0f));
    /* Two directions of length 1 at right angles: their cross product is
     * the third, already of length 1. */
    out.up = vec3_cross(out.forward, out.right);
    return out;
}

Basis3 basis3_mirrored(const Basis3 *b)
{
    Basis3 out = *b;   /* a copy: the caller's basis is only read */
    out.right = vec3_scale(b->right, -1.0f);
    return out;
}

bool basis3_is_mirrored(const Basis3 *b)
{
    /* The triple product right . (up x forward): the signed volume of the
     * box the three directions span, +1 for the engine's own handedness
     * and -1 for the mirror image. Its sign is all that is read, so a basis
     * a little off orthonormal is still told right. */
    return vec3_dot(b->right, vec3_cross(b->up, b->forward)) < 0.0f;
}

Vec3 basis3_to_world(const Basis3 *b, Vec3 local)
{
    return vec3_add(vec3_add(vec3_scale(b->right, local.x), vec3_scale(b->up, local.y)), vec3_scale(b->forward, local.z));
}

Vec3 basis3_to_local(const Basis3 *b, Vec3 world)
{
    return vec3(vec3_dot(world, b->right), vec3_dot(world, b->up), vec3_dot(world, b->forward));
}

/* ---- Quat ------------------------------------------------------------------ */

Quat quat_identity(void)
{
    return (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
}

Quat quat_from_axis_angle(Vec3 axis, float angle)
{
    const float len = vec3_length(axis);
    if (len < 0.000001f) return quat_identity();
    const float s = SDL_sinf(angle * 0.5f) / len;   /* dividing by the length makes the axis length 1 */
    return (Quat){ axis.x * s, axis.y * s, axis.z * s, SDL_cosf(angle * 0.5f) };
}

Quat quat_from_yaw_pitch_roll(float yaw, float pitch, float roll)
{
    /* Each later turn is about the axes the earlier ones have turned, so
     * it goes on the RIGHT of the product (see quat_mul). Roll is positive
     * banking right, which is a negative turn about forward. */
    const Quat qy = quat_from_axis_angle(vec3(0.0f, 1.0f, 0.0f), yaw);
    const Quat qp = quat_from_axis_angle(vec3(1.0f, 0.0f, 0.0f), pitch);
    const Quat qr = quat_from_axis_angle(vec3(0.0f, 0.0f, 1.0f), -roll);
    return quat_mul(quat_mul(qy, qp), qr);
}

Quat quat_mul(Quat a, Quat b)
{
    return (Quat){
        .x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        .y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        .z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        .w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

Quat quat_conjugate(Quat q)
{
    return (Quat){ -q.x, -q.y, -q.z, q.w };   /* the same angle about the opposite axis */
}

Quat quat_normalise(Quat q)
{
    const float len = SDL_sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (len < 0.000001f) return quat_identity();
    const float k = 1.0f / len;
    return (Quat){ q.x * k, q.y * k, q.z * k, q.w * k };
}

Vec3 quat_rotate(Quat q, Vec3 v)
{
    /* The short form of q * v * conjugate(q): with u the quaternion's
     * (x, y, z), v + 2 w (u x v) + 2 u x (u x v). */
    const Vec3 u = vec3(q.x, q.y, q.z);
    const Vec3 t = vec3_scale(vec3_cross(u, v), 2.0f);
    return vec3_add(vec3_add(v, vec3_scale(t, q.w)), vec3_cross(u, t));
}

Basis3 quat_to_basis(Quat q)
{
    return (Basis3){
        .right   = quat_rotate(q, vec3(1.0f, 0.0f, 0.0f)),
        .up      = quat_rotate(q, vec3(0.0f, 1.0f, 0.0f)),
        .forward = quat_rotate(q, vec3(0.0f, 0.0f, 1.0f)),
    };
}

Quat quat_from_basis(const Basis3 *b)
{
    /* The basis is a rotation matrix whose COLUMNS are right, up and
     * forward. Its diagonal (right.x, up.y, forward.z) gives the squares of
     * the quaternion's four parts; the largest is taken as known (so the
     * division is never by a number near zero) and the others follow from
     * the matrix's off-diagonal sums and differences. */
    const float xx = b->right.x, yy = b->up.y, zz = b->forward.z;
    Quat q;
    if (xx + yy + zz > 0.0f) {
        const float s = SDL_sqrtf(xx + yy + zz + 1.0f) * 2.0f;   /* 4 w */
        q = (Quat){ (b->up.z - b->forward.y) / s, (b->forward.x - b->right.z) / s, (b->right.y - b->up.x) / s, 0.25f * s };
    } else if (xx > yy && xx > zz) {
        const float s = SDL_sqrtf(1.0f + xx - yy - zz) * 2.0f;   /* 4 x */
        q = (Quat){ 0.25f * s, (b->up.x + b->right.y) / s, (b->forward.x + b->right.z) / s, (b->up.z - b->forward.y) / s };
    } else if (yy > zz) {
        const float s = SDL_sqrtf(1.0f + yy - xx - zz) * 2.0f;   /* 4 y */
        q = (Quat){ (b->up.x + b->right.y) / s, 0.25f * s, (b->forward.y + b->up.z) / s, (b->forward.x - b->right.z) / s };
    } else {
        const float s = SDL_sqrtf(1.0f + zz - xx - yy) * 2.0f;   /* 4 z */
        q = (Quat){ (b->forward.x + b->right.z) / s, (b->forward.y + b->up.z) / s, 0.25f * s, (b->right.y - b->up.x) / s };
    }
    return quat_normalise(q);
}

static float quat_dot(Quat a, Quat b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

/* a * ka + b * kb, number by number. */
static Quat quat_mix(Quat a, float ka, Quat b, float kb)
{
    return (Quat){ a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb, a.w * ka + b.w * kb };
}

Quat quat_nlerp(Quat a, Quat b, float t)
{
    /* q and -q are the same orientation; blending towards the one on a's
     * side goes the short way round. */
    const float side = quat_dot(a, b) < 0.0f ? -1.0f : 1.0f;
    return quat_normalise(quat_mix(a, 1.0f - t, b, t * side));
}

Quat quat_slerp(Quat a, Quat b, float t)
{
    float d = quat_dot(a, b);
    float side = 1.0f;
    if (d < 0.0f) {
        d = -d;
        side = -1.0f;
    }
    /* Nearly the same orientation: the even-speed formula would divide by
     * a sine close to zero, and the plain blend is as good. */
    if (d > 0.9995f) return quat_nlerp(a, b, t);
    const float angle = SDL_acosf(d);   /* half the angle between the two orientations */
    const float s = SDL_sinf(angle);
    return quat_normalise(quat_mix(a, SDL_sinf((1.0f - t) * angle) / s, b, side * SDL_sinf(t * angle) / s));
}

/* ---- The camera that can roll ----------------------------------------------- */

void view3r_init(View3R *v, Vec3 eye, const Basis3 *basis, float fov, Vec2 screen, Vec2 centre, float near)
{
    /* The yaw and pitch of the facing, for 'base': forward is
     * (sin yaw cos pitch, -sin pitch, cos yaw cos pitch). */
    const Vec3 f = basis->forward;
    const float yaw = SDL_atan2f(f.x, f.z);
    const float pitch = SDL_asinf(clampf(-f.y, -1.0f, 1.0f));
    view3_init(&v->base, eye, yaw, pitch, fov, screen, centre, near);
    v->basis = *basis;   /* a struct assignment copies all three directions */
}

void view3r_from_view3(View3R *v, const View3 *from)
{
    v->base = *from;
    v->basis = basis_of_yaw_pitch(from->sin_yaw, from->cos_yaw, from->sin_pitch, from->cos_pitch);
}

void view3r_init_angles(View3R *v, Vec3 eye, float yaw, float pitch, float roll, float fov, Vec2 screen, Vec2 centre, float near)
{
    View3 flat;
    view3_init(&flat, eye, yaw, pitch, fov, screen, centre, near);
    view3r_from_view3(v, &flat);
    v->basis = basis_rolled(v->basis, roll);
}

View3Point view3r_from_camera(const View3R *v, Vec3 p)
{
    const Vec3 d = vec3_sub(p, v->base.eye);
    return (View3Point){
        .right = vec3_dot(d, v->basis.right),
        .up    = vec3_dot(d, v->basis.up),
        .ahead = vec3_dot(d, v->basis.forward),
    };
}

float view3r_depth(const View3R *v, Vec3 p)
{
    return vec3_dot(vec3_sub(p, v->base.eye), v->basis.forward);
}

bool view3r_project(const View3R *v, Vec3 p, Vec2 *screen, float *depth)
{
    const View3Point c = view3r_from_camera(v, p);
    if (c.ahead < v->base.near) return false;
    const float k = view3_scale(&v->base, c.ahead);
    /* The screen's y grows DOWNWARDS, so "up" is subtracted. */
    screen->x = v->base.centre.x + c.right * k;
    screen->y = v->base.centre.y - c.up * k;
    if (depth != NULL) *depth = c.ahead;
    return true;
}

bool view3r_sphere_visible(const View3R *v, Vec3 centre, float radius, float far)
{
    /* As view3_sphere_visible: the test is made in the camera's own right,
     * up and ahead, so a roll changes nothing about it. */
    const View3 *b = &v->base;
    const View3Point c = view3r_from_camera(v, centre);
    if (c.ahead + radius < b->near || c.ahead - radius > far) return false;
    const float k = b->ortho > 0.0f ? 1.0f / b->ortho : SDL_max(c.ahead + radius, b->near) / b->focal;   /* as view3_sphere_visible */
    const float left = b->centre.x * k, right = (b->screen.x - b->centre.x) * k;
    const float top = b->centre.y * k, bottom = (b->screen.y - b->centre.y) * k;
    return c.right + radius >= -left && c.right - radius <= right
        && c.up - radius <= top && c.up + radius >= -bottom;
}
