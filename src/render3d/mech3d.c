/* =============================================================================
 * render3d/mech3d.c: what the machine rigs share (see render3d/mech3d.h):
 * the look, the poses, two-bone IK, the gait, the burst into pieces, and
 * the paints and pieces every rig is drawn with (render3d/mech3d_parts.h)
 *
 * The first half is pure arithmetic, checked by tests/test_mech3d.c. The
 * second half (mech3i_) draws: each paint function sets the pass for one
 * kind of face. A SKINNED machine's armour wears a textured surface whose
 * pictures are laid in each part's own frame: the pattern space
 * (render3d/depth3d_space.h) is set once a part, the first time one of its
 * faces needs it; faces in flat colours do not care which space is set, so
 * they never end a run. No allocation; no state between calls.
 * ============================================================================= */
#include "render3d/mech3d_parts.h"
#include "render3d/depth3d_surface.h"

#include <SDL3/SDL.h>

static float smooth(float t)
{
    t = SDL_clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* An angle brought into -pi..pi. */
static float wrap_pi(float a)
{
    return a - 2.0f * SDL_PI_F * SDL_floorf((a + SDL_PI_F) / (2.0f * SDL_PI_F));
}

Mech3Look mech3_look_default(void)
{
    return (Mech3Look){ .scale = 1.0f, .seed = 1u,
                        .armour = { { 0.60f, 0.61f, 0.58f, 1 }, 0 }, .metal = { { 0.12f, 0.13f, 0.15f, 1 }, 0 },
                        .accent = { { 0.95f, 0.45f, 0.08f, 1 }, 0 }, .eye = { { 1.00f, 0.16f, 0.08f, 1 }, 2.5f },
                        .glow = 0.04f, .hurt = 0.0f, .shine = 0.2f, .gloss = 0.45f,
                        .surface = 0, .surface_metal = 0, .surface_size = 1.0f,
                        .tint = { 0, 0, 0, 0 }, .tint_metal = { 0, 0, 0, 0 }, .wear = 0.0f, .surface_worn = 0, .tint_worn = { 0, 0, 0, 0 } };
}

/* ---- Poses ----------------------------------------------------------------------- */

Mech3Pose mech3_pose_walk(float phase, float stride)
{
    return (Mech3Pose){ .phase = phase, .stride = SDL_clamp(stride, 0.0f, 1.0f) };
}

Mech3Pose mech3_pose_hover(float time, float right, float ahead)
{
    return (Mech3Pose){ .phase = time * 2.1f, .spin = time * 38.0f, .lean_x = SDL_clamp(right, -1.0f, 1.0f),
                        .lean_z = SDL_clamp(ahead, -1.0f, 1.0f), .stride = SDL_clamp(SDL_sqrtf(right * right + ahead * ahead), 0.0f, 1.0f) };
}

Mech3Pose mech3_pose_fire(Mech3Pose base, float t)
{
    base.fire = (t < 0.0f || t > 1.0f) ? 0.0f : (1.0f - t) * (1.0f - t);
    return base;
}

Mech3Pose mech3_pose_hurt(Mech3Pose base, float t)
{
    base.flinch = SDL_sinf(SDL_PI_F * SDL_clamp(t, 0.0f, 1.0f));
    return base;
}

Mech3Pose mech3_pose_strike(Mech3Pose base, float t)
{
    base.strike = SDL_sinf(SDL_PI_F * SDL_clamp(t, 0.0f, 1.0f));
    return base;
}

Mech3Pose mech3_pose_dead(Mech3Pose base, float t)
{
    base.dead = smooth(t);
    base.strike = 0.0f;
    base.stride *= 1.0f - base.dead;
    base.fire = 0.0f;
    return base;
}

Mech3Pose mech3_pose_mix(const Mech3Pose *a, const Mech3Pose *b, float k)
{
    k = SDL_clamp(k, 0.0f, 1.0f);
    Mech3Pose p;
    p.phase = a->phase + wrap_pi(b->phase - a->phase) * k;   /* the short way round */
    p.aim_yaw = a->aim_yaw + wrap_pi(b->aim_yaw - a->aim_yaw) * k;
    p.aim_pitch = a->aim_pitch + (b->aim_pitch - a->aim_pitch) * k;
    p.stride = a->stride + (b->stride - a->stride) * k;
    p.fire = a->fire + (b->fire - a->fire) * k;
    p.flinch = a->flinch + (b->flinch - a->flinch) * k;
    p.strike = a->strike + (b->strike - a->strike) * k;
    p.dead = a->dead + (b->dead - a->dead) * k;
    p.lean_x = a->lean_x + (b->lean_x - a->lean_x) * k;
    p.lean_z = a->lean_z + (b->lean_z - a->lean_z) * k;
    p.spin = a->spin + (b->spin - a->spin) * k;
    return p;
}

void mech3_aim_angles(const Frame3 *root, Vec3 pivot, Vec3 target, float *yaw, float *pitch)
{
    const Vec3 to = vec3_sub(target, pivot);
    const float x = vec3_dot(to, root->x), y = vec3_dot(to, root->y), z = vec3_dot(to, root->z);
    const float flat = SDL_sqrtf(x * x + z * z);
    *yaw = flat > 1e-6f ? SDL_atan2f(x, z) : 0.0f;
    *pitch = (flat > 1e-6f || SDL_fabsf(y) > 1e-6f) ? SDL_atan2f(y, flat) : 0.0f;
}

/* ---- Legs ------------------------------------------------------------------------ */

Mech3Leg mech3_ik2(Vec3 hip, Vec3 foot, float upper, float lower, Vec3 bend)
{
    const float margin = 1e-4f * (upper + lower);
    const float longest = upper + lower - margin, shortest = SDL_fabsf(upper - lower) + margin;
    const Vec3 to = vec3_sub(foot, hip);
    const float want = vec3_length(to);
    const Vec3 dir = vec3_normalise(to, vec3(0, -1, 0));   /* a foot on the hip: the leg hangs down */
    const float dist = SDL_clamp(want, shortest, longest);
    Mech3Leg leg = { .reached = SDL_fabsf(dist - want) <= margin };
    leg.foot = leg.reached ? foot : vec3_add(hip, vec3_scale(dir, dist));
    /* The knee lies on a circle round the line from hip to foot: 'along' the
     * line from the hip to that circle's middle, 'out' its radius (the two
     * bones and the line make a triangle: the law of cosines). */
    const float along = (upper * upper - lower * lower + dist * dist) / (2.0f * dist);
    const float out = SDL_sqrtf(SDL_max(upper * upper - along * along, 0.0f));
    /* The side it bends to: 'bend' with its part along the leg taken off. */
    Vec3 side = vec3_sub(bend, vec3_scale(dir, vec3_dot(bend, dir)));
    if (vec3_length(side) < 1e-5f) side = vec3_cross(dir, SDL_fabsf(dir.x) < 0.9f ? vec3(1, 0, 0) : vec3(0, 0, 1));
    side = vec3_normalise(side, vec3(0, 0, 1));
    leg.knee = vec3_add(hip, vec3_add(vec3_scale(dir, along), vec3_scale(side, out)));
    return leg;
}

Mech3Step mech3_gait_step(float phase, float offset, float duty)
{
    duty = SDL_clamp(duty, 0.1f, 0.9f);
    const float turns = (phase + offset) / (2.0f * SDL_PI_F);
    const float u = turns - SDL_floorf(turns);   /* 0..1 through this foot's cycle */
    if (u < duty) return (Mech3Step){ .along = 0.5f - u / duty, .lift = 0.0f, .planted = true };
    const float s = (u - duty) / (1.0f - duty);  /* 0..1 through the swing */
    return (Mech3Step){ .along = -0.5f + smooth(s), .lift = SDL_sinf(SDL_PI_F * s), .planted = false };
}

/* ---- Pieces ---------------------------------------------------------------------- */

Vec3 mech3i_rotate(Vec3 v, Vec3 axis, float angle)
{
    /* Rodrigues' formula: the part along the axis stays, the rest turns round it. */
    const float c = SDL_cosf(angle), s = SDL_sinf(angle);
    return vec3_add(vec3_add(vec3_scale(v, c), vec3_scale(vec3_cross(axis, v), s)), vec3_scale(axis, vec3_dot(axis, v) * (1.0f - c)));
}

float mech3_floor_flat(Vec3 at, const void *user)
{
    (void)at;   /* "(void)x": unused on purpose (a flat floor is the same everywhere) */
    return *(const float *)user;   /* the void pointer read back as the float it points to */
}

static const float GRAVITY = 9.8f;   /* metres a second squared */

/* How long a piece launched upward at 'vy' from height 'y' takes to fall to 'lowest' (0 if it starts under it). */
static float burst_land(float y, float vy, float lowest)
{
    const float drop = SDL_max(y - lowest, 0.0f);
    return (vy + SDL_sqrtf(vy * vy + 2.0f * GRAVITY * drop)) / GRAVITY;
}

/* The height piece 'f' lies at, once it has landed, flying with 'vel': the floor is asked under where it started, then
 * under where that fall ends (the floor may be a ledge away), and the fall is worked out again for that one. */
static float burst_rest(const Frame3 *f, Vec3 vel, Mech3Floor floor_at, const void *user)
{
    const float REST = 0.12f;   /* how high a piece's origin lies when it has landed (times its scale) */
    float lowest = REST * f->s;
    if (floor_at == NULL) return lowest;
    lowest += floor_at(f->o, user);
    const float land = burst_land(f->o.y, vel.y, lowest);
    const Vec3 down = vec3(f->o.x + vel.x * land, f->o.y, f->o.z + vel.z * land);
    return REST * f->s + floor_at(down, user);
}

void mech3_burst(const Mech3Frames *at, Mech3Frames *out, Vec3 centre, Uint32 seed, float t, float force, Mech3Floor floor_at, const void *user)
{
    *out = *at;   /* the struct is copied whole: the points, the counts */
    if (t <= 0.0f) return;
    out->power = 0.0f;
    out->fire = 0.0f;
    for (int i = 0; i < at->count && i < MECH3_MAX_PARTS; i++) {
        const Uint32 k = (Uint32)i * 7u;
        const Frame3 *f = &at->f[i];
        /* Away from the centre, with a way of its own and always some lift. */
        const Vec3 wild = vec3(props3_hash01(seed, k + 1u) - 0.5f, props3_hash01(seed, k + 2u) * 0.9f + 0.35f, props3_hash01(seed, k + 3u) - 0.5f);
        const Vec3 away = vec3_normalise(vec3_add(vec3_normalise(vec3_sub(f->o, centre), vec3(0, 1, 0)), wild), vec3(0, 1, 0));
        const Vec3 vel = vec3_scale(away, force * (0.5f + 0.9f * props3_hash01(seed, k + 4u)));
        /* When it lands: the root of floor = y + vy t - g t^2 / 2 that lies ahead. */
        const float lowest = burst_rest(f, vel, floor_at, user);
        const float land = burst_land(f->o.y, vel.y, lowest);
        const float fly = SDL_min(t, land);
        Frame3 g = *f;
        g.o = vec3_add(f->o, vec3(vel.x * fly, vel.y * fly - 0.5f * GRAVITY * fly * fly, vel.z * fly));
        if (t >= land) g.o.y = lowest;
        const Vec3 axis = vec3_normalise(vec3(props3_hash01(seed, k + 5u) - 0.5f, props3_hash01(seed, k + 6u) - 0.5f, props3_hash01(seed, k + 7u) - 0.5f),
                                         vec3(1, 0, 0));
        const float turn = fly * (3.0f + 7.0f * props3_hash01(seed, k + 8u));
        g.x = mech3i_rotate(f->x, axis, turn);
        g.y = mech3i_rotate(f->y, axis, turn);
        g.z = mech3i_rotate(f->z, axis, turn);
        out->f[i] = g;
    }
}

/* ---- The drawing every rig shares ------------------------------------------------ */

float mech3i_scale(const Mech3Look *look)
{
    return look->scale > 0.0f ? look->scale : 1.0f;
}

float mech3i_rand(const Mech3Look *look, Uint32 k)
{
    return props3_hash01(look->seed, k);
}

Frame3 mech3i_bone(Vec3 a, Vec3 b, Vec3 right, float s)
{
    const Vec3 y = vec3_normalise(vec3_sub(a, b), vec3(0, 1, 0));
    const Vec3 z = vec3_normalise(vec3_cross(right, y), vec3(0, 0, 1));
    return (Frame3){ a, vec3_cross(y, z), y, z, s };
}

Mech3Draw mech3i_begin(Depth3 *d, const Mech3Look *look, const Mech3Frames *fr)
{
    Mech3Draw m = { .d = d, .look = look, .frames = fr, .fire = SDL_clamp(fr->fire, 0.0f, 1.0f), .power = SDL_clamp(fr->power, 0.0f, 1.0f) };
    m.had = depth3_space_now(d, &m.prev);
    return m;
}

void mech3i_end(Mech3Draw *m)
{
    depth3_set_surface(m->d, 0);
    depth3_set_shine(m->d, 0.0f, 0.0f);
    if (m->spaced_any) depth3_set_space(m->d, m->had ? &m->prev : NULL);
}

void mech3i_part(Mech3Draw *m, const Frame3 *f)
{
    m->part = f;
    m->spaced = false;
    /* A part's number: where its frame is in the rig's (a frame of the caller's own, a shield say, counts as part 0). */
    m->index = (m->frames != NULL && f >= m->frames->f && f < m->frames->f + MECH3_MAX_PARTS) ? (int)(f - m->frames->f) : 0;
}

/* True when the part being drawn is WORN: wear 0..1 is the share of the parts that are, chosen by the look's seed and the part's
 * number, so a machine is worn in the same places every frame (and in the pieces of its burst). */
static bool part_is_worn(const Mech3Draw *m)
{
    return m->look->wear > 0.0f && props3_hash01(m->look->seed, 0x5EA1u + (Uint32)m->index * 5u) < m->look->wear;
}

/* Sets the pass for faces of colour 'p' shaded 'k': 'surface' (0: none, or one that is not loaded) laid in the part's own
 * space and tinted 'tint' (alpha 0: 'p' as it is), or the shine given; the flash of a hit over it all. Returns the paint
 * to draw with. */
static Paint mech_paint(Mech3Draw *m, Paint p, float k, int surface, Color tint, float shine, float gloss)
{
    if (!depth3_surface_usable(m->d, surface)) surface = 0;   /* no pictures: the unskinned look, in the paint's own colour */
    if (surface > 0 && !m->spaced) {
        const float size = (m->look->surface_size > 0.0f ? m->look->surface_size : 1.0f) * m->part->s;
        const Depth3Space space = depth3_space(m->part->o, m->part->x, m->part->y, m->part->z, size);
        depth3_set_space(m->d, &space);
        m->spaced = true;
        m->spaced_any = true;
    }
    depth3_set_surface(m->d, surface);
    depth3_set_shine(m->d, surface > 0 ? 0.0f : shine, gloss);
    const Color base = (surface > 0 && tint.a > 0.0f) ? tint : p.color;
    const Color c = { base.r * k, base.g * k, base.b * k, 1.0f };
    return props3_hurt_paint(m->look->hurt, c, p.glow + m->look->glow);
}

/* The armour's paint on the part being drawn: its own surface, or the worn one with the worn tint. */
static Paint armour_paint(Mech3Draw *m, Paint p, float k)
{
    const Mech3Look *l = m->look;
    if (part_is_worn(m)) {
        return mech_paint(m, p, k, l->surface_worn > 0 ? l->surface_worn : l->surface, l->tint_worn.a > 0.0f ? l->tint_worn : l->tint,
                          l->shine, l->gloss);
    }
    return mech_paint(m, p, k, l->surface, l->tint, l->shine, l->gloss);
}

Paint mech3i_armour(Mech3Draw *m, float k)
{
    return armour_paint(m, m->look->armour, k);
}

Paint mech3i_accent(Mech3Draw *m)
{
    return armour_paint(m, m->look->accent, 1.0f);
}

Paint mech3i_metal(Mech3Draw *m, float k)
{
    return mech_paint(m, m->look->metal, k, m->look->surface_metal, m->look->tint_metal, 0.5f, 0.6f);
}

Paint mech3i_dark(Mech3Draw *m)
{
    return mech_paint(m, (Paint){ { 0.02f, 0.02f, 0.025f, 1 }, 0 }, 1.0f, 0, (Color){ 0, 0, 0, 0 }, 0.0f, 0.0f);
}

Paint mech3i_lit(Mech3Draw *m, Paint p, float k)
{
    depth3_set_surface(m->d, 0);
    depth3_set_shine(m->d, 0.0f, 0.0f);
    return (Paint){ p.color, p.glow * k * m->power };
}

void mech3i_joint(Mech3Draw *m, Vec3 c, float radius, float half)
{
    shape_tube_in(m->d, m->part, vec3(c.x - half, c.y, c.z), vec3(c.x + half, c.y, c.z), radius, radius, 8, mech3i_metal(m, 1.0f));
    const Paint cap = mech3i_accent(m);
    for (int s = -1; s <= 1; s += 2) {
        const float x = c.x + (float)s * half;
        shape_tube_in(m->d, m->part, vec3(x, c.y, c.z), vec3(x + (float)s * 0.012f, c.y, c.z), radius * 0.62f, radius * 0.62f, 6, cap);
    }
}

void mech3i_piston(Mech3Draw *m, Vec3 a, Vec3 b, float radius)
{
    const Vec3 mid = vec3_lerp(a, b, 0.52f);
    shape_tube_in(m->d, m->part, a, mid, radius, radius, 6, mech3i_metal(m, 1.6f));
    shape_tube_in(m->d, m->part, mid, b, radius * 0.55f, radius * 0.55f, 6, mech3i_metal(m, 4.2f));   /* the polished rod */
}

Vec3 mech3i_barrel(Mech3Draw *m, Vec3 base, float len, float radius)
{
    const Vec3 tip = vec3(base.x, base.y, base.z + len);
    shape_tube_in(m->d, m->part, base, vec3(base.x, base.y, base.z + len * 0.42f), radius * 1.5f, radius * 1.5f, 8, mech3i_metal(m, 1.5f));
    shape_tube_in(m->d, m->part, base, vec3(base.x, base.y, base.z + len * 0.92f), radius, radius, 8, mech3i_metal(m, 1.0f));
    shape_tube_in(m->d, m->part, vec3(base.x, base.y, base.z + len * 0.86f), tip, radius * 1.4f, radius * 1.4f, 8, mech3i_metal(m, 2.2f));
    shape_tube_in(m->d, m->part, vec3(base.x, base.y, tip.z - 0.004f), vec3(base.x, base.y, tip.z + 0.002f), radius * 0.8f, radius * 0.8f, 6, mech3i_dark(m));
    if (m->fire > 0.35f) {   /* the flash: a short cone of light out of the muzzle */
        const Paint flash = { m->look->eye.color, m->look->eye.glow * 1.2f * m->fire };
        depth3_set_surface(m->d, 0);
        depth3_set_shine(m->d, 0.0f, 0.0f);
        shape_tube_in(m->d, m->part, tip, vec3(tip.x, tip.y, tip.z + radius * 6.0f * m->fire), radius * 1.6f, 0.0f, 6, flash);
    }
    return tip;
}

void mech3i_lens(Mech3Draw *m, Vec3 c, float radius)
{
    shape_tube_in(m->d, m->part, vec3(c.x, c.y, c.z - radius * 0.9f), vec3(c.x, c.y, c.z + radius * 0.25f), radius * 1.35f, radius * 1.35f, 8, mech3i_metal(m, 1.4f));
    shape_tube_in(m->d, m->part, vec3(c.x, c.y, c.z + radius * 0.25f), vec3(c.x, c.y, c.z + radius * 0.28f), radius * 1.12f, radius * 1.12f, 8, mech3i_dark(m));
    shape_tube_in(m->d, m->part, vec3(c.x, c.y, c.z + radius * 0.28f), vec3(c.x, c.y, c.z + radius * 0.34f), radius, radius, 8,
                  mech3i_lit(m, m->look->eye, 0.3f));
    shape_tube_in(m->d, m->part, vec3(c.x, c.y, c.z + radius * 0.34f), vec3(c.x, c.y, c.z + radius * 0.4f), radius * 0.45f, radius * 0.45f, 6,
                  mech3i_lit(m, m->look->eye, 1.0f));
}

void mech3i_vent(Mech3Draw *m, Vec3 c, float half_x, float half_y, int slats, float facing)
{
    shape_box_in(m->d, m->part, vec3(c.x, c.y, c.z + facing * 0.003f), vec3(half_x, half_y, 0.003f), mech3i_dark(m));
    const Paint bar = mech3i_metal(m, 1.8f);
    for (int i = 0; i < slats; i++) {
        const float y = c.y - half_y + 2.0f * half_y * ((float)i + 0.5f) / (float)slats;
        shape_box_in(m->d, m->part, vec3(c.x, y, c.z + facing * 0.009f), vec3(half_x, half_y * 0.3f / (float)slats, 0.006f), bar);
    }
}
