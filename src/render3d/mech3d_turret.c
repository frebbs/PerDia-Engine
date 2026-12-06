/* =============================================================================
 * render3d/mech3d_turret.c: the TURRET and the DRONE (see render3d/mech3d.h)
 *
 * The TURRET is three rigid parts, each turning in the one below: a BASE
 * bolted down (a stepped plate and a pedestal), a RING that yaws on it
 * carrying a yoke of two arms and an ammunition box behind, and a CRADLE
 * that pitches in the yoke about its trunnion: the gun's body, its
 * barrels side by side, a feed drum and the sensor on top. Its aim is two
 * angles, so pointing it at a target is exact (mech3_aim_angles).
 *
 * The DRONE is a pod on four ducted rotors: a big lens in its nose under a
 * brow, a gun slung under it that pitches, a fin and a nozzle behind. It
 * has no legs: its pose is a bob from the phase and a tilt into the way
 * it moves (Mech3Pose.lean_x, lean_z). Its ducts are open rings, drawn
 * face by face so the turning blades are seen through them.
 * ============================================================================= */
#include "render3d/mech3d_parts.h"

#include <SDL3/SDL.h>

/* ---- The turret --------------------------------------------------------------------- */

static const float RING_SHARE   = 0.55f;    /* the ring's height, as a share of the trunnion's */
static const float BARREL_GAP   = 0.09f;    /* between two barrels' axes */
static const float BARREL_FROM  = 0.26f;    /* where the barrels leave the cradle, ahead of the trunnion */
static const float SENSOR_UP    = 0.135f;   /* the sensor's lens above the trunnion ... */
static const float SENSOR_AHEAD = 0.2f;     /* ... and ahead of it */

Mech3Turret mech3_turret_default(void)
{
    Mech3Turret t = { .look = mech3_look_default(), .height = 0.85f, .radius = 0.36f, .barrels = 2, .barrel_length = 0.6f,
                      .pitch_min = -0.5f, .pitch_max = 1.0f, .scan = 0.9f };
    t.look.accent = (Paint){ { 0.80f, 0.12f, 0.08f, 1 }, 0 };
    return t;
}

Mech3Pose mech3_turret_idle(const Mech3Turret *t, float time)
{
    return (Mech3Pose){ .phase = time, .aim_yaw = t->scan * SDL_sinf(time * 0.6f) };
}

void mech3_turret_aim(const Frame3 *root, const Mech3Turret *t, Mech3Pose *pose, Vec3 target)
{
    const float s = mech3i_scale(&t->look) * root->s;
    const Vec3 pivot = vec3_add(root->o, vec3_scale(root->y, t->height * s));
    float yaw, pitch;
    mech3_aim_angles(root, pivot, target, &yaw, &pitch);
    pose->aim_yaw = yaw;   /* the ring turns all the way round */
    pose->aim_pitch = SDL_clamp(pitch, t->pitch_min, t->pitch_max);
}

/* How many barrels are drawn, and barrel i's place across the cradle. */
static int turret_barrels(const Mech3Turret *t)
{
    return SDL_clamp(t->barrels, 1, MECH3_MAX_MUZZLES);
}

static float barrel_x(int i, int n)
{
    return ((float)i - 0.5f * (float)(n - 1)) * BARREL_GAP;
}

/* How far barrel i has kicked back: every other one fully, the rest half (they fire in turn). */
static float barrel_kick(int i, float fire)
{
    return (i % 2 == 0 ? 0.09f : 0.045f) * fire;
}

void mech3_turret_frames(const Frame3 *root, const Mech3Turret *t, const Mech3Pose *pose, Mech3Frames *out)
{
    SDL_memset(out, 0, sizeof *out);
    Frame3 r = *root;
    r.s = root->s * mech3i_scale(&t->look);
    const float k = SDL_clamp(pose->dead, 0.0f, 1.0f), alive = 1.0f - k, fl = pose->flinch, ring_y = t->height * RING_SHARE;
    /* A dead turret's ring hangs askew and its guns droop; a hit jolts both. */
    const Frame3 ring = frame3_turn(frame3_move(r, vec3(0, ring_y, 0)), 0.0f, pose->aim_yaw + 0.12f * fl + 0.35f * k, 0.1f * k);
    const Frame3 cradle = frame3_turn(frame3_move(ring, vec3(0, t->height - ring_y, 0)), -pose->aim_pitch * alive - 0.2f * fl + 0.55f * k, 0.0f, 0.0f);
    out->f[MECH3_TURRET_BASE] = r;
    out->f[MECH3_TURRET_RING] = ring;
    out->f[MECH3_TURRET_CRADLE] = cradle;
    out->count = MECH3_TURRET_PARTS;
    const int n = turret_barrels(t);
    for (int i = 0; i < n; i++) {
        out->muzzle[i] = frame3_point(&cradle, vec3(barrel_x(i, n), 0.0f, BARREL_FROM + t->barrel_length - barrel_kick(i, pose->fire)));
    }
    out->muzzles = n;
    out->eye = frame3_point(&cradle, vec3(0, SENSOR_UP, SENSOR_AHEAD + 0.02f));
    out->aim = cradle.z;
    out->centre = cradle.o;
    out->fire = pose->fire;
    out->power = alive;
    out->spin = pose->spin;
}

static void draw_turret_base(Mech3Draw *m, const Mech3Turret *t)
{
    Depth3 *d = m->d;
    const float r = t->radius, top = t->height * RING_SHARE;
    shape_tube_in(d, m->part, vec3(0, 0, 0), vec3(0, 0.06f, 0), r, r, 8, mech3i_metal(m, 1.4f));
    shape_tube_in(d, m->part, vec3(0, 0.06f, 0), vec3(0, 0.13f, 0), r * 0.8f, r * 0.72f, 8, mech3i_armour(m, 0.9f));
    shape_tube_in(d, m->part, vec3(0, 0.13f, 0), vec3(0, top, 0), r * 0.56f, r * 0.46f, 8, mech3i_armour(m, 1.0f));
    shape_tube_in(d, m->part, vec3(0, top * 0.62f, 0), vec3(0, top * 0.7f, 0), r * 0.54f, r * 0.53f, 8, mech3i_accent(m));   /* a band */
    for (int i = 0; i < 8; i++) {   /* a bolt on each corner of the plate */
        const float a = 2.0f * SDL_PI_F * ((float)i + 0.5f) / 8.0f;
        shape_tube_in(d, m->part, vec3(SDL_cosf(a) * r * 0.82f, 0.06f, SDL_sinf(a) * r * 0.82f), vec3(SDL_cosf(a) * r * 0.82f, 0.08f, SDL_sinf(a) * r * 0.82f),
                      0.022f, 0.022f, 6, mech3i_metal(m, 2.6f));
    }
    /* A cable from the plate's edge up into the pedestal. */
    shape_tube_in(d, m->part, vec3(-r * 0.9f, 0.03f, -r * 0.3f), vec3(-r * 0.5f, 0.2f, -r * 0.2f), 0.025f, 0.025f, 5, mech3i_dark(m));
}

static void draw_turret_ring(Mech3Draw *m, const Mech3Turret *t)
{
    Depth3 *d = m->d;
    const float arm = t->height * (1.0f - RING_SHARE);   /* from the ring up to the trunnion */
    shape_tube_in(d, m->part, vec3(0, 0, 0), vec3(0, 0.07f, 0), 0.25f, 0.25f, 10, mech3i_metal(m, 1.8f));
    shape_tube_in(d, m->part, vec3(0, 0.07f, 0), vec3(0, 0.085f, 0), 0.2f, 0.2f, 10, mech3i_accent(m));
    for (int s = -1; s <= 1; s += 2) {   /* the yoke: an arm each side, wider at its foot */
        const float sx = (float)s;
        const Vec3 yoke[8] = { vec3(sx * 0.17f, 0.07f, -0.14f), vec3(sx * 0.25f, 0.07f, -0.14f), vec3(sx * 0.19f, arm + 0.09f, -0.07f), vec3(sx * 0.25f, arm + 0.09f, -0.07f),
                               vec3(sx * 0.17f, 0.07f, 0.12f),  vec3(sx * 0.25f, 0.07f, 0.12f),  vec3(sx * 0.19f, arm + 0.09f, 0.07f),  vec3(sx * 0.25f, arm + 0.09f, 0.07f) };
        shape_block_in(d, m->part, yoke, mech3i_armour(m, 1.0f));
        shape_tube_in(d, m->part, vec3(sx * 0.25f, arm, 0), vec3(sx * 0.265f, arm, 0), 0.05f, 0.05f, 8, mech3i_accent(m));   /* the trunnion's cap */
    }
    /* The ammunition box behind, with its feed up to the cradle and a vent. */
    shape_chamfer_box_in(d, m->part, vec3(0, 0.17f, -0.22f), vec3(0.16f, 0.1f, 0.09f), 0.02f, mech3i_armour(m, 0.86f));
    shape_box_in(d, m->part, vec3(0, 0.275f, -0.22f), vec3(0.1f, 0.006f, 0.06f), mech3i_accent(m));
    mech3i_vent(m, vec3(0, 0.17f, -0.31f), 0.11f, 0.055f, 3, -1.0f);
    shape_tube_in(d, m->part, vec3(0.1f, 0.26f, -0.2f), vec3(0.14f, arm - 0.04f, -0.08f), 0.03f, 0.03f, 5, mech3i_metal(m, 1.6f));
}

static void draw_turret_cradle(Mech3Draw *m, const Mech3Turret *t)
{
    Depth3 *d = m->d;
    mech3i_joint(m, vec3(0, 0, 0), 0.07f, 0.19f);   /* the trunnion, from arm to arm */
    shape_chamfer_box_in(d, m->part, vec3(0, 0.0f, 0.05f), vec3(0.135f, 0.1f, 0.22f), 0.03f, mech3i_armour(m, 1.0f));
    shape_chamfer_box_in(d, m->part, vec3(0, 0.0f, -0.22f), vec3(0.09f, 0.07f, 0.06f), 0.015f, mech3i_metal(m, 1.5f));   /* the counterweight */
    shape_box_in(d, m->part, vec3(0, 0.101f, 0.0f), vec3(0.1f, 0.004f, 0.14f), mech3i_armour(m, 0.75f));               /* a hatch on top */
    /* The sensor: a small housing on top, its lens looking where the guns do. */
    shape_chamfer_box_in(d, m->part, vec3(0, SENSOR_UP, SENSOR_AHEAD - 0.09f), vec3(0.055f, 0.035f, 0.08f), 0.012f, mech3i_armour(m, 0.82f));
    mech3i_lens(m, vec3(0, SENSOR_UP, SENSOR_AHEAD), 0.034f);
    /* The feed drum on its right side. */
    shape_tube_in(d, m->part, vec3(0.135f, -0.02f, -0.04f), vec3(0.2f, -0.02f, -0.04f), 0.085f, 0.085f, 8, mech3i_metal(m, 1.5f));
    shape_tube_in(d, m->part, vec3(0.2f, -0.02f, -0.04f), vec3(0.21f, -0.02f, -0.04f), 0.05f, 0.05f, 6, mech3i_accent(m));
    const int n = turret_barrels(t);
    for (int i = 0; i < n; i++) {
        (void)mech3i_barrel(m, vec3(barrel_x(i, n), 0.0f, BARREL_FROM - barrel_kick(i, m->fire)), t->barrel_length, 0.03f);
    }
    for (int s = -1; s <= 1; s += 2) {   /* the gun shield: a plate each side of the barrels, raked back */
        const Frame3 shield = frame3_turn(frame3_move(*m->part, vec3((float)s * (0.075f + 0.5f * BARREL_GAP * (float)n), 0.01f, BARREL_FROM + 0.02f)), -0.25f,
                                          (float)s * 0.5f, 0.0f);
        shape_chamfer_box_in(d, &shield, vec3((float)s * 0.07f, 0, 0), vec3(0.085f, 0.15f, 0.012f), 0.006f, mech3i_armour(m, 0.9f));
    }
    shape_chamfer_box_in(d, m->part, vec3(0, 0.0f, BARREL_FROM + 0.02f), vec3(0.04f + 0.5f * BARREL_GAP * (float)n, 0.045f, 0.03f), 0.008f,
                         mech3i_metal(m, 1.8f));   /* the block the barrels slide in */
}

void mech3_turret_draw(Depth3 *d, const Mech3Turret *t, const Mech3Frames *fr)
{
    Mech3Draw m = mech3i_begin(d, &t->look, fr);
    mech3i_part(&m, &fr->f[MECH3_TURRET_BASE]);
    draw_turret_base(&m, t);
    mech3i_part(&m, &fr->f[MECH3_TURRET_RING]);
    draw_turret_ring(&m, t);
    mech3i_part(&m, &fr->f[MECH3_TURRET_CRADLE]);
    draw_turret_cradle(&m, t);
    mech3i_end(&m);
}

void mech3_turret(Depth3 *d, const Frame3 *root, const Mech3Turret *t, const Mech3Pose *pose)
{
    Mech3Frames fr;
    mech3_turret_frames(root, t, pose, &fr);
    mech3_turret_draw(d, t, &fr);
}

Props3Solid mech3_turret_box(const Mech3Turret *t)
{
    const float s = mech3i_scale(&t->look), top = (t->height + SENSOR_UP + 0.04f) * s;
    return (Props3Solid){ vec3(0, top * 0.5f, 0), vec3(t->radius * s, top * 0.5f, t->radius * s) };
}

float mech3_turret_reach(const Mech3Turret *t)
{
    const int n = turret_barrels(t);
    const float out = BARREL_FROM + t->barrel_length, side = SDL_fabsf(barrel_x(0, n));   /* the outer barrels are at +-side */
    return SDL_sqrtf(out * out + side * side) * mech3i_scale(&t->look);
}

Props3Solid mech3_turret_solid(const Mech3Turret *t, float inset, float share)
{
    const float s = mech3i_scale(&t->look);
    const float half = SDL_max(t->radius * s - inset, 0.05f), height = t->height * s * SDL_clamp(share, 0.0f, 1.0f);
    return (Props3Solid){ vec3(0, height * 0.5f, 0), vec3(half, height * 0.5f, half) };
}

/* ---- The drone ---------------------------------------------------------------------- */

static const float ROTOR_SHARE = 0.19f;    /* a rotor's radius, as a share of the span */
static const float DRONE_GUN   = 0.22f;    /* the slung gun's barrel */

Mech3Drone mech3_drone_default(void)
{
    Mech3Drone dr = { .look = mech3_look_default(), .span = 0.95f, .body = 0.2f, .bob = 0.05f, .tilt = 0.4f, .aim_pitch_min = -1.0f,
                      .aim_pitch_max = 0.35f };
    dr.look.eye = (Paint){ { 0.15f, 0.85f, 1.00f, 1 }, 2.6f };
    dr.look.accent = (Paint){ { 0.10f, 0.55f, 0.75f, 1 }, 0 };
    return dr;
}

void mech3_drone_aim(const Frame3 *root, const Mech3Drone *dr, Mech3Pose *pose, Vec3 target)
{
    float yaw, pitch;
    mech3_aim_angles(root, root->o, target, &yaw, &pitch);
    pose->aim_yaw = yaw;
    pose->aim_pitch = SDL_clamp(pitch, dr->aim_pitch_min, dr->aim_pitch_max);
}

void mech3_drone_frames(const Frame3 *root, const Mech3Drone *dr, const Mech3Pose *pose, Mech3Frames *out)
{
    SDL_memset(out, 0, sizeof *out);
    Frame3 r = *root;
    r.s = root->s * mech3i_scale(&dr->look);
    const float k = SDL_clamp(pose->dead, 0.0f, 1.0f), alive = 1.0f - k, fl = pose->flinch;
    /* It bobs, noses down into the way it goes and banks to the side it slides to; a hit knocks its nose up. */
    const Frame3 body = frame3_turn(frame3_move(r, vec3(0, dr->bob * SDL_sinf(pose->phase) * alive, -0.06f * fl)),
                                    dr->tilt * pose->lean_z * alive - 0.35f * fl + 0.3f * k, 0.0f, dr->tilt * pose->lean_x * alive + 0.7f * k);
    out->f[MECH3_DRONE_BODY] = body;
    const float a = dr->span * 0.5f * 0.7071f;   /* a rotor's distance along x and z: the span runs corner to corner */
    for (int i = 0; i < 4; i++) {
        out->f[MECH3_DRONE_ROTOR_FL + i] = frame3_move(body, vec3((i % 2 ? 1.0f : -1.0f) * a, 0.035f, (i < 2 ? 1.0f : -1.0f) * a));
    }
    const Frame3 pivot = frame3_turn(frame3_move(body, vec3(0, -0.105f, 0.05f)), -pose->aim_pitch * alive + 0.6f * k, 0.0f, 0.0f);
    const Frame3 gun = frame3_move(pivot, vec3(0, 0, -0.04f * pose->fire));
    out->f[MECH3_DRONE_GUN] = gun;
    out->count = MECH3_DRONE_PARTS;
    out->muzzle[0] = frame3_point(&gun, vec3(0, -0.02f, 0.05f + DRONE_GUN));
    out->muzzles = 1;
    out->eye = frame3_point(&body, vec3(0, 0, dr->body + 0.03f));
    out->aim = gun.z;
    out->centre = body.o;
    out->fire = pose->fire;
    out->power = alive;
    out->spin = pose->spin;
    out->stride = pose->stride * alive;
}

static void draw_drone_body(Mech3Draw *m, const Mech3Drone *dr)
{
    Depth3 *d = m->d;
    const float b = dr->body, a = dr->span * 0.5f * 0.7071f;
    shape_chamfer_box_in(d, m->part, vec3(0, 0, 0), vec3(0.13f, 0.085f, b), 0.035f, mech3i_armour(m, 1.0f));
    /* A hump over its back, a brow over the lens, a fin and a nozzle behind. */
    const Vec3 hump[8] = { vec3(-0.11f, 0.07f, -b + 0.02f), vec3(0.11f, 0.07f, -b + 0.02f), vec3(-0.07f, 0.135f, -b + 0.07f), vec3(0.07f, 0.135f, -b + 0.07f),
                           vec3(-0.11f, 0.07f, b * 0.6f),   vec3(0.11f, 0.07f, b * 0.6f),   vec3(-0.07f, 0.125f, b * 0.2f),   vec3(0.07f, 0.125f, b * 0.2f) };
    shape_block_in(d, m->part, hump, mech3i_armour(m, 0.86f));
    shape_chamfer_box_in(d, m->part, vec3(0, 0.088f, b - 0.02f), vec3(0.105f, 0.014f, 0.06f), 0.006f, mech3i_armour(m, 0.78f));
    shape_box_in(d, m->part, vec3(0, 0.17f, -b + 0.03f), vec3(0.007f, 0.06f, 0.07f), mech3i_accent(m));
    shape_tube_in(d, m->part, vec3(0, 0, -b), vec3(0, 0, -b - 0.07f), 0.065f, 0.048f, 8, mech3i_metal(m, 1.8f));
    shape_tube_in(d, m->part, vec3(0, 0, -b - 0.07f), vec3(0, 0, -b - 0.072f), 0.04f, 0.04f, 8, mech3i_lit(m, m->look->eye, 0.35f));
    mech3i_lens(m, vec3(0, -0.005f, b), 0.074f);
    for (int s = -1; s <= 1; s += 2) {   /* a marker lamp each side, and the pivot the gun hangs from */
        shape_box_in(d, m->part, vec3((float)s * 0.131f, 0.01f, b * 0.3f), vec3(0.003f, 0.012f, 0.04f), mech3i_lit(m, m->look->eye, 0.4f));
    }
    shape_tube_in(d, m->part, vec3(-0.05f, -0.105f, 0.05f), vec3(0.05f, -0.105f, 0.05f), 0.03f, 0.03f, 6, mech3i_metal(m, 1.6f));
    for (int i = 0; i < 4; i++) {   /* an arm out to each rotor */
        const float sx = i % 2 ? 1.0f : -1.0f, sz = i < 2 ? 1.0f : -1.0f;
        shape_tube_in(d, m->part, vec3(sx * 0.1f, 0.02f, sz * b * 0.6f), vec3(sx * a, 0.035f, sz * a), 0.024f, 0.02f, 5, mech3i_metal(m, 1.5f));
    }
}

/* An open ring round the part's y at its origin: a dark inner wall, then the outer wall and the top and bottom
 * rims in the armour, or in the accent if 'marked'. */
static void draw_duct(Mech3Draw *m, float outer, float inner, float half, bool marked)
{
    enum { SIDES = 10 };
    const Paint in = mech3i_dark(m);
    for (int i = 0; i < SIDES; i++) {
        const float a0 = 2.0f * SDL_PI_F * (float)i / (float)SIDES, a1 = 2.0f * SDL_PI_F * (float)(i + 1) / (float)SIDES, am = 0.5f * (a0 + a1);
        const Vec3 c0 = vec3(SDL_cosf(a0), 0, SDL_sinf(a0)), c1 = vec3(SDL_cosf(a1), 0, SDL_sinf(a1));
        const Vec3 inner_wall[4] = { frame3_point(m->part, vec3(c0.x * inner, -half, c0.z * inner)), frame3_point(m->part, vec3(c1.x * inner, -half, c1.z * inner)),
                                     frame3_point(m->part, vec3(c1.x * inner, half, c1.z * inner)),  frame3_point(m->part, vec3(c0.x * inner, half, c0.z * inner)) };
        depth3_polygon(m->d, inner_wall, 4, frame3_dir(m->part, vec3(-SDL_cosf(am), 0, -SDL_sinf(am))), in.color, in.glow, DEPTH3_PATTERN_PLAIN);
    }
    const Paint wall = marked ? mech3i_accent(m) : mech3i_armour(m, 0.95f);   /* asked now: each paint sets the pass for its faces */
    for (int i = 0; i < SIDES; i++) {
        const float a0 = 2.0f * SDL_PI_F * (float)i / (float)SIDES, a1 = 2.0f * SDL_PI_F * (float)(i + 1) / (float)SIDES, am = 0.5f * (a0 + a1);
        const Vec3 c0 = vec3(SDL_cosf(a0), 0, SDL_sinf(a0)), c1 = vec3(SDL_cosf(a1), 0, SDL_sinf(a1));
        const Vec3 p[4] = { frame3_point(m->part, vec3(c0.x * outer, -half, c0.z * outer)), frame3_point(m->part, vec3(c1.x * outer, -half, c1.z * outer)),
                            frame3_point(m->part, vec3(c1.x * outer, half, c1.z * outer)),  frame3_point(m->part, vec3(c0.x * outer, half, c0.z * outer)) };
        const Vec3 q[4] = { frame3_point(m->part, vec3(c0.x * inner, -half, c0.z * inner)), frame3_point(m->part, vec3(c1.x * inner, -half, c1.z * inner)),
                            frame3_point(m->part, vec3(c1.x * inner, half, c1.z * inner)),  frame3_point(m->part, vec3(c0.x * inner, half, c0.z * inner)) };
        const Vec3 top[4] = { p[3], p[2], q[2], q[3] }, bottom[4] = { p[0], p[1], q[1], q[0] };
        depth3_polygon(m->d, p, 4, frame3_dir(m->part, vec3(SDL_cosf(am), 0, SDL_sinf(am))), wall.color, wall.glow, DEPTH3_PATTERN_PLAIN);
        depth3_polygon(m->d, top, 4, m->part->y, wall.color, wall.glow, DEPTH3_PATTERN_PLAIN);
        depth3_polygon(m->d, bottom, 4, vec3_scale(m->part->y, -1.0f), wall.color, wall.glow, DEPTH3_PATTERN_PLAIN);
    }
}

/* One rotor pod: its duct, hub and two crossed blades turned by 'spin', a blur over them while it has power. */
static void draw_rotor(Mech3Draw *m, const Mech3Drone *dr, float spin, bool marked)
{
    const float R = dr->span * ROTOR_SHARE;
    draw_duct(m, R, R * 0.88f, 0.035f, marked);
    shape_tube_in(m->d, m->part, vec3(0, -0.03f, 0), vec3(0, 0.03f, 0), R * 0.2f, R * 0.16f, 6, mech3i_metal(m, 1.6f));
    const Frame3 turning = frame3_turn(*m->part, 0.0f, spin, 0.0f);
    const Paint blade = mech3i_metal(m, 3.0f);
    shape_box_in(m->d, &turning, vec3(0, 0, 0), vec3(R * 0.84f, 0.004f, 0.022f), blade);
    shape_box_in(m->d, &turning, vec3(0, 0, 0), vec3(0.022f, 0.004f, R * 0.84f), blade);
    if (m->power > 0.3f) {
        depth3_set_see_through(m->d, 0.8f);
        shape_tube_in(m->d, m->part, vec3(0, -0.003f, 0), vec3(0, 0.003f, 0), R * 0.84f, R * 0.84f, 10, mech3i_metal(m, 4.0f));
        depth3_set_see_through(m->d, 0.0f);
    }
    shape_tube_in(m->d, m->part, vec3(0, -0.03f, 0), vec3(0, -0.034f, 0), R * 0.12f, R * 0.12f, 6, mech3i_lit(m, m->look->eye, 0.35f));
}

void mech3_drone_draw(Depth3 *d, const Mech3Drone *dr, const Mech3Frames *fr)
{
    Mech3Draw m = mech3i_begin(d, &dr->look, fr);
    mech3i_part(&m, &fr->f[MECH3_DRONE_BODY]);
    draw_drone_body(&m, dr);
    const int marked = (int)(mech3i_rand(&dr->look, 1) * 3.99f);   /* the seed paints one duct in the accent */
    for (int i = 0; i < 4; i++) {
        mech3i_part(&m, &fr->f[MECH3_DRONE_ROTOR_FL + i]);
        draw_rotor(&m, dr, (i == 0 || i == 3 ? 1.0f : -1.0f) * fr->spin, i == marked);   /* neighbours turn opposite ways */
    }
    mech3i_part(&m, &fr->f[MECH3_DRONE_GUN]);
    shape_chamfer_box_in(d, m.part, vec3(0, -0.02f, 0.0f), vec3(0.035f, 0.035f, 0.07f), 0.01f, mech3i_metal(&m, 1.6f));
    (void)mech3i_barrel(&m, vec3(0, -0.02f, 0.05f), DRONE_GUN, 0.016f);
    mech3i_end(&m);
}

void mech3_drone(Depth3 *d, const Frame3 *root, const Mech3Drone *dr, const Mech3Pose *pose)
{
    Mech3Frames fr;
    mech3_drone_frames(root, dr, pose, &fr);
    mech3_drone_draw(d, dr, &fr);
}

Props3Solid mech3_drone_box(const Mech3Drone *dr)
{
    const float s = mech3i_scale(&dr->look), half = (dr->span * 0.5f * 0.7071f + dr->span * ROTOR_SHARE) * s;
    return (Props3Solid){ vec3(0, -0.02f * s, 0), vec3(half, 0.2f * s, half) };
}
