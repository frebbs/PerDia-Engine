/* =============================================================================
 * render3d/depth3d_blend.c: the blended sub-pass's CPU side (see depth3d_blend.h)
 *
 * The frame's list of quads (copies, in the order they were added), the
 * helpers that fill one for a puff, a flame, a beam..., and the three pure
 * pieces the tests check: the order (far to near), a quad turned for the
 * eye and packed for the GPU, and the fade in front of a solid. No GPU
 * here: depth3d_blend_gpu.c draws what this file prepares, and a
 * collecting Depth3 (depth3_begin_collect) keeps the list all the same, so
 * a game's drawing can be checked headless.
 *
 * The list is allocated ONCE, by the first quad a pass is given (a game
 * with no blended quad never pays for it), and freed by depth3_shutdown.
 * ============================================================================= */
#include "render3d/depth3d_blend.h"
#include "render3d/depth3d_blend_internal.h"

#include "core/sort.h"   /* sort_array: sorted every frame without allocating */

/* ---- State ------------------------------------------------------------------- */

void depth3_set_blend(Depth3 *d, Depth3BlendMode mode)
{
    d->blend_mode = (mode == DEPTH3_BLEND_ALPHA || mode == DEPTH3_BLEND_ADD) ? (int)mode : (int)DEPTH3_BLEND_NONE;
}

void depth3_blend_set_soft(Depth3 *d, float metres)
{
    d->blend_soft = SDL_max(metres, 0.0f);
}

void depth3_blend_set_lamps(Depth3 *d, bool lamps)
{
    d->blend_lamps = lamps;
}

void depth3_blend_begin_frame(Depth3 *d)
{
    d->blend_count = 0;
    d->blend_dropped = 0;
    d->blend_mode = DEPTH3_BLEND_NONE;
    d->blend_soft = DEPTH3_BLEND_SOFT_DEFAULT;
    d->blend_lamps = false;
}

/* ---- The list ---------------------------------------------------------------- */

bool depth3_blend_quad(Depth3 *d, const Depth3BlendQuad *q)
{
    if (!d->in_frame) {
        d->blend_dropped++;
        return false;
    }
    /* Nothing to see: not an error, and not worth a place in the list. */
    const bool sized = vec3_dot(q->u, q->u) > 0.0f && vec3_dot(q->v, q->v) > 0.0f;
    if ((q->mode != DEPTH3_BLEND_ALPHA && q->mode != DEPTH3_BLEND_ADD) || !sized || !(q->color.a > 0.0f)) return true;
    if (d->blend == NULL) {
        /* The first quad of the run: the list and the sort's keys, once
         * (SDL_calloc: zeroed, so the GPU objects in it start as NULL). */
        d->blend = SDL_calloc(1, sizeof *d->blend);
        if (d->blend == NULL) {
            d->blend_dropped++;
            return false;
        }
    }
    if (d->blend_count >= DEPTH3_BLEND_MAX_QUADS) {
        d->blend_dropped++;
        return false;
    }
    d->blend->quads[d->blend_count++] = *q;   /* a copy: the caller's may go */
    return true;
}

const Depth3BlendQuad *depth3_blend_quads(const Depth3 *d)
{
    return d->blend != NULL && d->blend_count > 0 ? d->blend->quads : NULL;
}

/* ---- The helpers --------------------------------------------------------------- */

void depth3_blend_puff(Depth3 *d, Vec3 centre, float radius, Color color, float seed)
{
    const Depth3BlendQuad q = {
        .centre = centre, .u = vec3(radius, 0.0f, 0.0f), .v = vec3(0.0f, radius, 0.0f), .color = color,
        .mode = DEPTH3_BLEND_ALPHA, .profile = DEPTH3_BLEND_PUFF, .facing = DEPTH3_BLEND_FACE_EYE,
        .seed = seed, .turn = seed * 2.4f,   /* each puff turned its own way (2.4 rad: no two near seeds alike) */
        .param = 0.7f, .soft = d->blend_soft, .lamps = d->blend_lamps,
    };
    (void)depth3_blend_quad(d, &q);
}

void depth3_blend_glow(Depth3 *d, Vec3 centre, float radius, Color color)
{
    const Depth3BlendQuad q = {
        .centre = centre, .u = vec3(radius, 0.0f, 0.0f), .v = vec3(0.0f, radius, 0.0f), .color = color,
        .mode = DEPTH3_BLEND_ADD, .profile = DEPTH3_BLEND_GLOW, .facing = DEPTH3_BLEND_FACE_EYE, .soft = d->blend_soft,
    };
    (void)depth3_blend_quad(d, &q);
}

void depth3_blend_flame(Depth3 *d, Vec3 base, float half_width, float height, Color color, float seed)
{
    const float half = height * 0.5f;
    const Depth3BlendQuad q = {
        .centre = vec3(base.x, base.y + half, base.z), .u = vec3(0.0f, half, 0.0f), .v = vec3(half_width, 0.0f, 0.0f),
        .color = color, .mode = DEPTH3_BLEND_ADD, .profile = DEPTH3_BLEND_FLAME, .facing = DEPTH3_BLEND_ROUND_U,
        .seed = seed, .soft = d->blend_soft,
    };
    (void)depth3_blend_quad(d, &q);
}

void depth3_blend_beam(Depth3 *d, Vec3 a, Vec3 b, float half_a, float half_b, Color color, float fade)
{
    /* The width at a is v's length, the width at b the taper times it: an
     * end of no width is given a hair's, so the other end still has one. */
    const float wa = SDL_max(half_a, 1e-4f), wb = SDL_max(half_b, 1e-4f);
    const Depth3BlendQuad q = {
        .centre = vec3_lerp(a, b, 0.5f), .u = vec3_scale(vec3_sub(b, a), 0.5f), .v = vec3(wa, 0.0f, 0.0f),
        .color = color, .mode = DEPTH3_BLEND_ADD, .profile = DEPTH3_BLEND_BEAM, .facing = DEPTH3_BLEND_ROUND_U,
        .taper = wb / wa, .param = SDL_clamp(fade, 0.0f, 1.0f), .soft = d->blend_soft,
    };
    (void)depth3_blend_quad(d, &q);
}

void depth3_blend_flash(Depth3 *d, Vec3 centre, float radius, Color color, float seed)
{
    const Depth3BlendQuad q = {
        .centre = centre, .u = vec3(radius, 0.0f, 0.0f), .v = vec3(0.0f, radius, 0.0f), .color = color,
        .mode = DEPTH3_BLEND_ADD, .profile = DEPTH3_BLEND_FLASH, .facing = DEPTH3_BLEND_FACE_EYE,
        .seed = seed, .turn = seed * 2.4f, .soft = d->blend_soft,
    };
    (void)depth3_blend_quad(d, &q);
}

void depth3_blend_ring(Depth3 *d, Vec3 centre, Vec3 axis, float radius, float width, Color color)
{
    /* Two directions square to the axis and to each other: the ring's plane. */
    const Vec3 n = vec3_normalise(axis, vec3(0.0f, 1.0f, 0.0f));
    const Vec3 any = SDL_fabsf(n.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
    const Vec3 u = vec3_normalise(vec3_cross(any, n), vec3(1.0f, 0.0f, 0.0f));
    const Vec3 v = vec3_cross(n, u);
    const Depth3BlendQuad q = {
        .centre = centre, .u = vec3_scale(u, radius), .v = vec3_scale(v, radius), .color = color,
        .mode = DEPTH3_BLEND_ADD, .profile = DEPTH3_BLEND_RING, .facing = DEPTH3_BLEND_FIXED,
        .param = width, .soft = d->blend_soft,
    };
    (void)depth3_blend_quad(d, &q);
}

void depth3_blend_pane(Depth3 *d, Vec3 centre, Vec3 half_u, Vec3 half_v, Color color)
{
    const Depth3BlendQuad q = {
        .centre = centre, .u = half_u, .v = half_v, .color = color,
        .mode = DEPTH3_BLEND_ALPHA, .profile = DEPTH3_BLEND_FLAT, .facing = DEPTH3_BLEND_FIXED,
        .soft = 0.0f,   /* a pane is set into its frame: it must not fade where it meets it */
        .lamps = d->blend_lamps,
    };
    (void)depth3_blend_quad(d, &q);
}

/* ---- Pure: the order ------------------------------------------------------------ */

/* Far before near; the same distance: the one added first. As qsort's
 * compare: the pointers are to two Depth3BlendKey. */
static int compare_keys(const void *pa, const void *pb)
{
    const Depth3BlendKey *a = pa, *b = pb;   /* void * converts to any object pointer in C */
    if (a->distance2 != b->distance2) return a->distance2 > b->distance2 ? -1 : 1;
    return a->index < b->index ? -1 : a->index > b->index ? 1 : 0;
}

void depth3_blend_order(const Depth3BlendQuad *quads, Uint32 count, Vec3 eye, Depth3BlendKey *keys)
{
    for (Uint32 i = 0; i < count; i++) {
        const Vec3 to = vec3_sub(quads[i].centre, eye);
        keys[i] = (Depth3BlendKey){ .distance2 = vec3_dot(to, to), .index = i };
    }
    /* A heapsort is not stable by itself; the index in the key makes every
     * pair differ, so the order is the same on every machine. */
    sort_array(keys, count, sizeof *keys, compare_keys);
}

/* ---- Pure: a quad for the eye ---------------------------------------------------- */

void depth3_blend_instance(const Depth3BlendQuad *q, Vec3 eye, const Basis3 *view, Depth3BlendInstance *out)
{
    Vec3 u = q->u, v = q->v;
    const float len_u = vec3_length(q->u), len_v = vec3_length(q->v);
    if (q->facing == DEPTH3_BLEND_FACE_EYE) {
        /* Square to the line of sight to its centre (not to the camera's
         * forward: a billboard then does not swing as the camera turns),
         * level: 'right' is square to the world's up. Looking straight up
         * or down there is no such level direction: the camera's right. */
        const Vec3 ahead = vec3_normalise(vec3_sub(q->centre, eye), view->forward);
        /* Worked out in the engine's own handedness (right = up x ahead),
         * and through a MIRRORED camera (orient3d.h) turned round after:
         * there that right is the picture's left, and a quad's picture
         * would show mirrored and turn the other way. */
        const float hand = basis3_is_mirrored(view) ? -1.0f : 1.0f;
        const Vec3 level = vec3_normalise(vec3_cross(vec3(0.0f, 1.0f, 0.0f), ahead), vec3_scale(view->right, hand));
        const Vec3 up = vec3_cross(ahead, level);
        const Vec3 right = vec3_scale(level, hand);
        const float s = SDL_sinf(q->turn), c = SDL_cosf(q->turn);
        u = vec3_scale(vec3_add(vec3_scale(right, c), vec3_scale(up, s)), len_u);
        v = vec3_scale(vec3_sub(vec3_scale(up, c), vec3_scale(right, s)), len_v);
    } else if (q->facing == DEPTH3_BLEND_ROUND_U) {
        /* Across u and across the way to the eye: the strip shows its face.
         * Seen exactly end on there is no such direction: the camera's right. */
        const Vec3 across = vec3_cross(q->u, vec3_sub(eye, q->centre));
        const Vec3 other = vec3_cross(q->u, view->forward);
        const Vec3 fallback = vec3_normalise(other, view->right);
        const float tiny = 1e-6f * len_u * vec3_length(vec3_sub(eye, q->centre));
        v = vec3_scale(vec3_length(across) > tiny ? vec3_normalise(across, fallback) : fallback, len_v);
    }
    SDL_memset(out, 0, sizeof *out);
    out->centre[0] = q->centre.x; out->centre[1] = q->centre.y; out->centre[2] = q->centre.z;
    out->soft = SDL_max(q->soft, 0.0f);
    out->u[0] = u.x; out->u[1] = u.y; out->u[2] = u.z;
    out->taper = q->taper > 0.0f ? q->taper : 1.0f;
    out->v[0] = v.x; out->v[1] = v.y; out->v[2] = v.z;
    out->seed = q->seed;
    out->color[0] = q->color.r; out->color[1] = q->color.g; out->color[2] = q->color.b; out->color[3] = q->color.a;
    out->profile = (float)q->profile;
    out->flags = (q->mode == DEPTH3_BLEND_ADD ? DEPTH3_BLEND_FLAG_ADD : 0.0f) + (q->lamps ? DEPTH3_BLEND_FLAG_LAMPS : 0.0f)
               + (q->facing != DEPTH3_BLEND_FIXED ? DEPTH3_BLEND_FLAG_NEAR_FADE : 0.0f);
    out->param = q->param;
    out->glow = q->glow;
}

/* ---- Pure: the fade in front of a solid ------------------------------------------- */

float depth3_blend_fade(float scene_depth, float depth, float near, float soft)
{
    if (soft <= 0.0f) return 1.0f;
    /* Reversed depth is near / distance: turned back into metres ahead. A
     * depth of 0 is "nothing there": as far as a float goes. */
    const float scene_ahead = near / SDL_max(scene_depth, 1e-9f);
    const float ahead = near / SDL_max(depth, 1e-9f);
    const float k = SDL_clamp((scene_ahead - ahead) / soft, 0.0f, 1.0f);
    return k * k * (3.0f - 2.0f * k);   /* smoothstep: no crease where the fade starts or ends */
}
