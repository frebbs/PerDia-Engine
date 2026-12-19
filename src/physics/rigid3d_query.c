/* =============================================================================
 * physics/rigid3d_query.c: questions to the rigid body world (physics/rigid3d.h)
 *
 * Rays (a shot finds a body), the walking body's traces (pmove3d.h asks
 * through its trace callback, and the game adds the bodies to its level's
 * brushes), poses for drawing and the velocity of a point of a body. All
 * read only.
 *
 * THE WALKING BODY AND THE BODIES. The player is not a rigid body: it moves
 * the game's way (pmove3d), and the bodies are solids to it. Two halves:
 *   - the player's traces clip against each body as a brush built on the
 *     stack from the body's planes as it stands (rigid3_trace_box), so the
 *     player is stopped by a crate and stands on one (its ground_hit names
 *     the body: rigid3_trace_body); a body the player's box ALREADY overlaps
 *     is left out of the trace, so a crate falling onto the player, or one
 *     shoved under its feet, never traps it or throws it: it walks out;
 *     its own kinematic box (below) is left out by its category;
 *   - the bodies meet the player as a KINEMATIC box (the game adds one and
 *     moves it to the player every tick: rigid3_move_kinematic) with a push
 *     limit: it shoves crates as hard as a person could, and nothing the
 *     solver does ever moves the player. Made a few centimetres wider than
 *     the walking box (a skin), it touches what the player walks against
 *     and pushes it on, though the player's own trace stopped at it.
 * ============================================================================= */

#include "physics/rigid3d_internal.h"

#include <SDL3/SDL.h>
#include "physics/collide3d.h"   /* ray3_sphere, ray3_capsule, sweep3_sphere_aabb */

bool rigid3_pose(const Rigid3World *w, int id, float alpha, Vec3 *pos, Quat *rot)
{
    const Rigid3Body *b = rigid3_body(w, id);
    if (b == NULL) return false;
    *pos = vec3_lerp(b->prev_pos, b->pos, alpha);
    *rot = quat_nlerp(b->prev_rot, b->rot, alpha);
    return true;
}

Rigid3Box rigid3_body_bounds(const Rigid3World *w, int id)
{
    const Rigid3Body *b = rigid3_body(w, id);
    if (b == NULL) return (Rigid3Box){ vec3(0, 0, 0), vec3(0, 0, 0) };
    return r3_shape_bounds(w, b);
}

Vec3 rigid3_point_velocity(const Rigid3World *w, int id, Vec3 at)
{
    const Rigid3Body *b = rigid3_body(w, id);
    if (b == NULL) return vec3(0, 0, 0);
    return vec3_add(b->vel, vec3_cross(b->spin, vec3_sub(at, b->pos)));
}

/* ---- Rays --------------------------------------------------------------------------- */

/* A ray (unit 'dir') against the solid inside planes[0 .. n - 1]: true and
 * '*t', '*normal' at the first meeting within 'max'. A start inside meets at 0,
 * the normal of the plane it is least deep under. */
static bool ray_planes(const Plane3 *planes, int n, Vec3 origin, Vec3 dir, float max, float *t, Vec3 *normal)
{
    float enter = 0.0f, leave = max;
    int enter_plane = -1, inside_plane = 0;
    float least = -1.0e30f;
    for (int f = 0; f < n; f++) {
        const float dist = vec3_dot(planes[f].normal, origin) - planes[f].dist;   /* above 0: outside this plane */
        const float rate = vec3_dot(planes[f].normal, dir);
        if (dist > least) {
            least = dist;
            inside_plane = f;
        }
        if (rate == 0.0f) {
            if (dist > 0.0f) return false;
            continue;
        }
        const float at = -dist / rate;
        if (rate < 0.0f) {   /* going in through this plane */
            if (at > enter) {
                enter = at;
                enter_plane = f;
            }
        } else if (at < leave) {
            leave = at;
        }
        if (enter > leave) return false;
    }
    *t = enter;
    *normal = planes[enter_plane >= 0 ? enter_plane : inside_plane].normal;
    return true;
}

/* A ray against one body. */
static bool ray_body(const Rigid3World *w, const Rigid3Body *b, Vec3 origin, Vec3 dir, float max, float *t, Vec3 *normal)
{
    Hit3 hit;
    if (b->shape == RIGID3_SPHERE || b->shape == RIGID3_CAPSULE) {
        bool ok;
        if (b->shape == RIGID3_SPHERE) {
            ok = ray3_sphere((Ray3){ origin, dir }, (Sphere3){ b->pos, b->size.x }, &hit);
        } else {
            const Vec3 up = quat_rotate(b->rot, vec3(0.0f, b->size.y, 0.0f));
            ok = ray3_capsule((Ray3){ origin, dir }, (Capsule3){ vec3_sub(b->pos, up), vec3_add(b->pos, up), b->size.x }, &hit);
        }
        if (!ok || hit.t > max) return false;
        *t = hit.t;
        *normal = hit.normal;
        return true;
    }
    Rigid3Hull box;
    Rigid3Poly p;
    r3_poly(&p, w, b, b->pos, b->rot, &box);
    return ray_planes(p.planes, p.face_count, origin, dir, max, t, normal);
}

Rigid3RayHit rigid3_raycast(const Rigid3World *w, Vec3 origin, Vec3 dir, float max_distance, bool statics)
{
    Rigid3RayHit out = { -1, max_distance, origin, vec3(0, 1, 0) };
    const float len = vec3_length(dir);
    if (!(len > 0.0f) || !(max_distance > 0.0f)) return out;
    const Vec3 d = vec3_scale(dir, 1.0f / len);
    const Rigid3Body *bodies = r3_cbodies(w);
    for (int i = 0; i < w->body_count; i++) {
        const Rigid3Body *b = &bodies[i];
        if (!b->used || (!statics && b->motion == RIGID3_STATIC)) continue;
        const Rigid3Box box = r3_shape_bounds(w, b);
        Hit3 cheap;
        if (!ray3_aabb((Ray3){ origin, d }, (Aabb3){ box.lo, box.hi }, &cheap) || cheap.t > out.distance) continue;
        float t;
        Vec3 n;
        if (ray_body(w, b, origin, d, out.distance, &t, &n) && (out.body < 0 || t < out.distance)) {
            out.body = i;
            out.distance = t;
            out.normal = n;
        }
    }
    out.point = vec3_add(origin, vec3_scale(d, out.distance));
    return out;
}

/* ---- The walking body ---------------------------------------------------------------- */

/* Body 'b' as a brush where it stands (a box or hull: its planes; a pill:
 * the box round it in its own axes). */
static void body_brush(const Rigid3World *w, const Rigid3Body *b, Brush3 *out)
{
    SDL_zerop(out);
    Rigid3Hull box;
    Rigid3Poly p;
    if (b->shape == RIGID3_CAPSULE) {
        Rigid3Body pill = *b;
        pill.shape = RIGID3_BOX;
        pill.size = vec3(b->size.x, b->size.y + b->size.x, b->size.x);
        r3_poly(&p, w, &pill, b->pos, b->rot, &box);
    } else {
        r3_poly(&p, w, b, b->pos, b->rot, &box);
    }
    out->plane_count = p.face_count;
    SDL_memcpy(out->planes, p.planes, (size_t)p.face_count * sizeof *p.planes);
    out->mins = out->maxs = p.corners[0];
    for (int i = 1; i < p.corner_count; i++) {
        const Vec3 c = p.corners[i];
        out->mins = vec3(SDL_min(out->mins.x, c.x), SDL_min(out->mins.y, c.y), SDL_min(out->mins.z, c.z));
        out->maxs = vec3(SDL_max(out->maxs.x, c.x), SDL_max(out->maxs.y, c.y), SDL_max(out->maxs.z, c.z));
    }
}

/* A ball against the moving box: the box swept past the still ball is the
 * ball swept the other way past the still box (sweep3_sphere_aabb). */
static void clip_ball(Trace3 *t, const Rigid3Body *b, int hit, Vec3 start, Vec3 end, Vec3 half)
{
    const Sphere3 ball = { b->pos, b->size.x };
    const Aabb3 at_start = aabb3_from_center(start, half);
    if (sphere3_overlap_aabb(ball, at_start)) return;   /* already in it: left out (see the top) */
    Hit3 h;
    if (!sweep3_sphere_aabb(ball, vec3_sub(start, end), at_start, &h) || h.t >= t->fraction) return;
    /* Stop a little short, as brush traces do. */
    const float len = vec3_length(vec3_sub(end, start));
    t->fraction = SDL_max(0.0f, h.t - (len > 0.0f ? BRUSH3_TRACE_EPSILON / len : 0.0f));
    t->normal = vec3_scale(h.normal, -1.0f);   /* found from the ball's side: out of the ball */
    t->hit = hit;
}

void rigid3_trace_box(const Rigid3World *w, Vec3 start, Vec3 end, Vec3 half, Uint32 mask, Trace3 *t, int first_hit)
{
    const Rigid3Body *bodies = r3_cbodies(w);
    for (int i = 0; i < w->body_count && !t->all_solid; i++) {
        const Rigid3Body *b = &bodies[i];
        if (!b->used || b->motion == RIGID3_STATIC || !(b->category & mask)) continue;
        const Rigid3Box box = r3_shape_bounds(w, b);
        const Vec3 lo = vec3_sub(vec3(SDL_min(start.x, end.x), SDL_min(start.y, end.y), SDL_min(start.z, end.z)), half);
        const Vec3 hi = vec3_add(vec3(SDL_max(start.x, end.x), SDL_max(start.y, end.y), SDL_max(start.z, end.z)), half);
        if (box.lo.x > hi.x || box.hi.x < lo.x || box.lo.y > hi.y || box.hi.y < lo.y || box.lo.z > hi.z || box.hi.z < lo.z) continue;
        if (b->shape == RIGID3_SPHERE) {
            clip_ball(t, b, first_hit + i, start, end, half);
            continue;
        }
        Brush3 brush;
        body_brush(w, b, &brush);
        Trace3 one;
        brush3_trace_begin(&one);
        brush3_trace_clip(&one, &brush, first_hit + i, start, end, half);
        if (one.start_solid || one.fraction >= t->fraction) continue;   /* overlapping already: left out */
        t->fraction = one.fraction;
        t->normal = one.normal;
        t->hit = one.hit;
    }
}

int rigid3_trace_body(const Rigid3World *w, int hit, int first_hit)
{
    const int k = hit - first_hit;
    return rigid3_body(w, k) != NULL ? k : -1;
}
