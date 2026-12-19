/* =============================================================================
 * systems/gltf_pose.c: poses from a glTF model's clips (see gltf_pose.h)
 *
 * THE KEYS. A channel's times rise; the key interval holding 'time' is
 * found by halving (a binary search: about log2(keys) steps), and 'u', how
 * far through it 'time' is, 0..1. The value then follows the channel's
 * interpolation (gltf_pose.h lists the rules).
 *
 * SLERP (gltf_quat_slerp). Between two unit quaternions a and b at an angle theta (cos theta
 * = a . b), the point a share u of the way along the great circle is
 *     (sin((1 - u) theta) a + sin(u theta) b) / sin theta.
 * When the two are nearly the same turn, sin theta is nearly 0 and the
 * division loses its digits: there a straight blend, made unit, is used
 * instead (the two curves differ by far less than a float's rounding).
 *
 * THE CUBIC SPLINE (glTF's appendix C): with the keys' values p0, p1, the
 * first key's out-tangent b0, the second's in-tangent a1 and the time
 * between them dt,
 *     p(u) = (2u^3 - 3u^2 + 1) p0 + (u^3 - 2u^2 + u) dt b0
 *          + (-2u^3 + 3u^2) p1 + (u^3 - u^2) dt a1.
 * ============================================================================= */

#include "systems/gltf_pose.h"

#include <SDL3/SDL.h>

/* ---- Quaternions ------------------------------------------------------------------ */

static void quat_normalise(float *q)
{
    const float len = SDL_sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (len < 1e-20f) {
        q[0] = q[1] = q[2] = 0.0f;
        q[3] = 1.0f;   /* no turn */
        return;
    }
    for (int k = 0; k < 4; k++) q[k] /= len;
}

void gltf_quat_slerp(const float *a, const float *b, float u, float *out)
{
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float far[4] = { b[0], b[1], b[2], b[3] };
    if (d < 0.0f) {   /* more than half a turn apart: -b is the same turn, the nearer way */
        d = -d;
        for (int k = 0; k < 4; k++) far[k] = -far[k];
    }
    float wa = 1.0f - u, wb = u;
    if (d < 0.9995f) {
        const float theta = SDL_acosf(d), s = SDL_sinf(theta);
        wa = SDL_sinf((1.0f - u) * theta) / s;
        wb = SDL_sinf(u * theta) / s;
    }
    for (int k = 0; k < 4; k++) out[k] = wa * a[k] + wb * far[k];
    quat_normalise(out);
}

void gltf_quat_mul(const float *a, const float *b, float *out)
{
    const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    out[0] = x; out[1] = y; out[2] = z; out[3] = w;   /* (all four read before any is written: 'out' may be 'a' or 'b') */
}

void gltf_quat_between(Vec3 from, Vec3 to, float *out)
{
    const Vec3 zero = vec3(0.0f, 0.0f, 0.0f);
    const Vec3 a = vec3_normalise(from, zero), b = vec3_normalise(to, zero);
    const float d = vec3_dot(a, b);
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    if (vec3_length(a) < 0.5f || vec3_length(b) < 0.5f) return;   /* a zero direction: no turn */
    if (d < -0.999999f) {   /* opposite: half a turn about an axis square to 'a' */
        const Vec3 axis = vec3_normalise(vec3_cross(a, SDL_fabsf(a.x) < 0.9f ? vec3(1, 0, 0) : vec3(0, 1, 0)), vec3(0, 0, 1));
        out[0] = axis.x; out[1] = axis.y; out[2] = axis.z; out[3] = 0.0f;
        return;
    }
    /* The half-angle form: (a x b, 1 + a . b), made unit, is the turn by the angle between them. */
    const Vec3 c = vec3_cross(a, b);
    out[0] = c.x; out[1] = c.y; out[2] = c.z; out[3] = 1.0f + d;
    quat_normalise(out);
}

void gltf_quat_of_matrix(const GltfMatrix *m, float *out)
{
    float r[3][3];   /* r[column][row], each column made unit */
    for (int c = 0; c < 3; c++) {
        const Vec3 col = vec3_normalise(vec3(m->m[c * 4], m->m[c * 4 + 1], m->m[c * 4 + 2]), vec3(c == 0 ? 1.0f : 0.0f, c == 1 ? 1.0f : 0.0f, c == 2 ? 1.0f : 0.0f));
        r[c][0] = col.x; r[c][1] = col.y; r[c][2] = col.z;
    }
    /* Shepperd's way: start from the largest of w, x, y, z so the square root is never of a small number. */
    const float trace = r[0][0] + r[1][1] + r[2][2];
    if (trace > 0.0f) {
        const float s = SDL_sqrtf(trace + 1.0f) * 2.0f;   /* 4 w */
        out[3] = 0.25f * s;
        out[0] = (r[1][2] - r[2][1]) / s;
        out[1] = (r[2][0] - r[0][2]) / s;
        out[2] = (r[0][1] - r[1][0]) / s;
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        const float s = SDL_sqrtf(1.0f + r[0][0] - r[1][1] - r[2][2]) * 2.0f;   /* 4 x */
        out[3] = (r[1][2] - r[2][1]) / s;
        out[0] = 0.25f * s;
        out[1] = (r[1][0] + r[0][1]) / s;
        out[2] = (r[2][0] + r[0][2]) / s;
    } else if (r[1][1] > r[2][2]) {
        const float s = SDL_sqrtf(1.0f + r[1][1] - r[0][0] - r[2][2]) * 2.0f;   /* 4 y */
        out[3] = (r[2][0] - r[0][2]) / s;
        out[0] = (r[1][0] + r[0][1]) / s;
        out[1] = 0.25f * s;
        out[2] = (r[2][1] + r[1][2]) / s;
    } else {
        const float s = SDL_sqrtf(1.0f + r[2][2] - r[0][0] - r[1][1]) * 2.0f;   /* 4 z */
        out[3] = (r[0][1] - r[1][0]) / s;
        out[0] = (r[2][0] + r[0][2]) / s;
        out[1] = (r[2][1] + r[1][2]) / s;
        out[2] = 0.25f * s;
    }
    quat_normalise(out);
}

Vec3 gltf_quat_rotate(const float *q, Vec3 v)
{
    /* v + 2 w (u x v) + 2 u x (u x v), u the quaternion's x, y, z: the turn without building a matrix. */
    const Vec3 u = vec3(q[0], q[1], q[2]);
    const Vec3 t = vec3_scale(vec3_cross(u, v), 2.0f);
    return vec3_add(vec3_add(v, vec3_scale(t, q[3])), vec3_cross(u, t));
}

/* ---- Sampling ---------------------------------------------------------------------- */

/* The key interval holding 'time' (k: its first key) and how far through it 'u'. */
static Uint32 find_key(const GltfModelChannel *c, float time, float *u)
{
    if (c->keys < 2 || time <= c->times[0]) {
        *u = 0.0f;
        return 0;
    }
    if (time >= c->times[c->keys - 1]) {
        *u = 1.0f;
        return c->keys - 2;
    }
    Uint32 lo = 0, hi = c->keys - 1;   /* times[lo] <= time < times[hi] */
    while (hi - lo > 1) {
        const Uint32 mid = lo + (hi - lo) / 2;
        if (c->times[mid] <= time) lo = mid;
        else hi = mid;
    }
    const float dt = c->times[hi] - c->times[lo];
    *u = dt > 0.0f ? (time - c->times[lo]) / dt : 0.0f;
    return lo;
}

void gltf_pose_sample(const GltfModelChannel *c, float time, float *out)
{
    const bool turn = c->target == GLTF_TARGET_ROTATION;
    const int n = c->target == GLTF_TARGET_WEIGHTS ? (int)c->width : turn ? 4 : 3;
    const bool cubic = c->interpolation == GLTF_INTERP_CUBIC;
    const int stride = cubic ? 3 * n : n;   /* numbers a key */
    const int at = cubic ? n : 0;           /* where its value is in them (after the in-tangent) */
    float u;
    const Uint32 k = find_key(c, time, &u);
    const float *v0 = &c->values[(size_t)k * (size_t)stride + (size_t)at];
    if (c->keys < 2 || c->interpolation == GLTF_INTERP_STEP) {
        const float *held = (c->keys >= 2 && u >= 1.0f) ? v0 + stride : v0;   /* past the last key: the last */
        for (int i = 0; i < n; i++) out[i] = held[i];
    } else if (!cubic) {
        const float *v1 = v0 + stride;
        if (turn) {
            gltf_quat_slerp(v0, v1, u, out);
        } else {
            for (int i = 0; i < n; i++) out[i] = v0[i] + (v1[i] - v0[i]) * u;
        }
    } else {
        const float dt = c->times[k + 1] - c->times[k];
        const float *p1 = v0 + stride, *b0 = v0 + n, *a1 = p1 - n;   /* out-tangent after p0, in-tangent before p1 */
        const float u2 = u * u, u3 = u2 * u;
        const float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f, h10 = u3 - 2.0f * u2 + u, h01 = -2.0f * u3 + 3.0f * u2, h11 = u3 - u2;
        for (int i = 0; i < n; i++) out[i] = h00 * v0[i] + h10 * dt * b0[i] + h01 * p1[i] + h11 * dt * a1[i];
    }
    if (turn) quat_normalise(out);
}

/* ---- Poses ------------------------------------------------------------------------- */

void gltf_pose_rest(GltfPose *out, const GltfModel *m)
{
    out->count = SDL_min(m->joint_count, GLTF_MODEL_MAX_JOINTS);
    for (int j = 0; j < out->count; j++) {
        SDL_memcpy(out->translation[j], m->joints[j].translation, sizeof out->translation[j]);
        SDL_memcpy(out->rotation[j], m->joints[j].rotation, sizeof out->rotation[j]);
        SDL_memcpy(out->scale[j], m->joints[j].scale, sizeof out->scale[j]);
    }
    out->weight_count = SDL_clamp(m->target_count, 0, GLTF_MODEL_MAX_TARGETS);
    for (int t = 0; t < out->weight_count; t++) out->weights[t] = m->target_weights[t];
    out->weights_set = 0;
}

void gltf_pose_clip(GltfPose *out, const GltfModel *m, int clip, float time, bool loop)
{
    gltf_pose_rest(out, m);
    if (clip < 0 || clip >= m->clip_count) return;
    const GltfModelClip *c = &m->clips[clip];
    if (loop && c->duration > 0.0f) {
        time = SDL_fmodf(time, c->duration);
        if (time < 0.0f) time += c->duration;   /* fmod keeps the sign: a time before 0 wraps from the end */
    }
    for (int i = 0; i < c->channel_count; i++) {
        const GltfModelChannel *ch = &m->channels[c->first_channel + i];
        if (ch->target == GLTF_TARGET_WEIGHTS) {
            if (ch->width != (Uint32)out->weight_count || out->weight_count < 1) continue;   /* not this model's weights */
            gltf_pose_sample(ch, time, out->weights);
            out->weights_set = out->weight_count >= 64 ? ~(Uint64)0 : (((Uint64)1 << out->weight_count) - 1u);
            continue;
        }
        if (ch->joint < 0 || ch->joint >= out->count) continue;
        float *to = ch->target == GLTF_TARGET_ROTATION ? out->rotation[ch->joint]
                  : ch->target == GLTF_TARGET_SCALE    ? out->scale[ch->joint]
                                                       : out->translation[ch->joint];
        gltf_pose_sample(ch, time, to);
    }
}

void gltf_pose_blend(const GltfPose *a, const GltfPose *b, float t, GltfPose *out)
{
    const float u = SDL_clamp(t, 0.0f, 1.0f);
    const int n = SDL_min(a->count, b->count);
    for (int j = 0; j < n; j++) {
        for (int k = 0; k < 3; k++) {
            out->translation[j][k] = a->translation[j][k] + (b->translation[j][k] - a->translation[j][k]) * u;
            out->scale[j][k] = a->scale[j][k] + (b->scale[j][k] - a->scale[j][k]) * u;
        }
        float q[4];
        gltf_quat_slerp(a->rotation[j], b->rotation[j], u, q);   /* (a copy first: 'out' may be 'a' or 'b') */
        SDL_memcpy(out->rotation[j], q, sizeof q);
    }
    out->count = n;
    const int w = SDL_min(a->weight_count, b->weight_count);
    for (int k = 0; k < w; k++) out->weights[k] = a->weights[k] + (b->weights[k] - a->weights[k]) * u;
    out->weight_count = w;
    out->weights_set = a->weights_set | b->weights_set;
}

void gltf_pose_crossfade(GltfPose *out, const GltfModel *m, int from, float from_time, int to, float to_time, float fade)
{
    GltfPose other;   /* about 5 KB of stack: no static, so any thread may pose */
    gltf_pose_clip(out, m, from, from_time, true);
    gltf_pose_clip(&other, m, to, to_time, true);
    gltf_pose_blend(out, &other, fade, out);
}

/* ---- Matrices ---------------------------------------------------------------------- */

/* c = a * b ('c' may not be 'a' or 'b'). */
static void mul4(const GltfMatrix *a, const GltfMatrix *b, GltfMatrix *c)
{
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) sum += a->m[k * 4 + row] * b->m[col * 4 + k];
            c->m[col * 4 + row] = sum;
        }
    }
}

/* T R S as one matrix: the rotation's columns, each times its scale, then the move. */
static void compose(const float *t, const float *q, const float *s, GltfMatrix *out)
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float r[9] = {   /* column after column */
        1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y + z * w),        2.0f * (x * z - y * w),
        2.0f * (x * y - z * w),        1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z + x * w),
        2.0f * (x * z + y * w),        2.0f * (y * z - x * w),        1.0f - 2.0f * (x * x + y * y),
    };
    for (int c = 0; c < 3; c++) {
        for (int k = 0; k < 3; k++) out->m[c * 4 + k] = r[c * 3 + k] * s[c];
        out->m[c * 4 + 3] = 0.0f;
    }
    out->m[12] = t[0]; out->m[13] = t[1]; out->m[14] = t[2]; out->m[15] = 1.0f;
}

int gltf_pose_world(const GltfModel *m, const GltfPose *pose, GltfMatrix *out, int room)
{
    const int n = m->joint_count;
    if (n < 1 || room < n || pose->count != n) return 0;
    for (int j = 0; j < n; j++) {
        const GltfModelJoint *joint = &m->joints[j];
        GltfMatrix local, above, placed;
        compose(pose->translation[j], pose->rotation[j], pose->scale[j], &local);
        SDL_memcpy(above.m, joint->above, sizeof above.m);
        mul4(&above, &local, &placed);
        if (joint->parent >= 0 && joint->parent < j) mul4(&out[joint->parent], &placed, &out[j]);   /* the parent is done */
        else out[j] = placed;
    }
    return n;
}

int gltf_pose_skin(const GltfModel *m, const GltfMatrix *world, GltfSkinMatrix *out, int room)
{
    const int n = m->joint_count;
    if (n < 1 || room < n) return 0;
    for (int j = 0; j < n; j++) {
        GltfMatrix bind, skin;
        SDL_memcpy(bind.m, m->joints[j].inverse_bind, sizeof bind.m);
        mul4(&world[j], &bind, &skin);
        for (int row = 0; row < 3; row++) {
            for (int col = 0; col < 4; col++) out[j].m[row * 4 + col] = skin.m[col * 4 + row];
        }
    }
    return n;
}

Vec3 gltf_matrix_point(const GltfMatrix *m, Vec3 p)
{
    const float *a = m->m;
    return vec3(a[0] * p.x + a[4] * p.y + a[8] * p.z + a[12], a[1] * p.x + a[5] * p.y + a[9] * p.z + a[13],
                a[2] * p.x + a[6] * p.y + a[10] * p.z + a[14]);
}

Vec3 gltf_matrix_dir(const GltfMatrix *m, Vec3 v)
{
    const float *a = m->m;
    return vec3(a[0] * v.x + a[4] * v.y + a[8] * v.z, a[1] * v.x + a[5] * v.y + a[9] * v.z, a[2] * v.x + a[6] * v.y + a[10] * v.z);
}
