/* =============================================================================
 * render3d/mech3d_walker.c: the two-legged WALKER (see render3d/mech3d.h)
 *
 * A torso pod hunched forward under a heavy brow, one large eye in a dark
 * faceplate, a gun on each shoulder, a short tail boom, and two
 * digitigrade legs: the thigh runs forward and down to a knee, the shin
 * back and down to an ankle, the tarsus forward and down to the toes (a
 * bird's leg: a Z seen from the side). Each leg is solved from its foot
 * UP: the gait says where the toes are, the tarsus leans back from them to
 * the ankle, and ik2_solve (systems/ik2.h) puts the knee between hip and
 * ankle, bent forward.
 *
 * Two halves: mech3_walker_frames works every part's frame out (pure: no
 * pass needed); mech3_walker_draw draws each part in its frame, in metres
 * of the part's own coordinates (the frames carry the scale). The numbers
 * in the drawing are the shape itself; what a game may want to change is
 * in Mech3Walker.
 * ============================================================================= */
#include "render3d/mech3d_parts.h"

#include <SDL3/SDL.h>

/* Where things sit on the rig, in metres at scale 1 (the frames and the drawing agree on them). */
static const float STRIKE_LUNGE = 0.15f;    /* a blow throws the hips this far forward, metres, and leans the body into it, radians */
static const float STRIKE_LEAN  = 0.3f;
static const float HIP_OUT      = 0.30f;    /* a hip's distance from the middle */
static const float TORSO_SCALE  = 1.2f;     /* the torso and its guns are drawn this much larger than their own numbers */
static const float FOOT_SCALE   = 1.25f;    /* ... and the feet */
static const float WAIST_UP     = 0.12f;    /* the torso's turning point above the hips */
static const float SHOULDER_OUT = 0.40f;    /* a gun's pivot from the torso's middle ... */
static const float SHOULDER_UP  = 0.34f;    /* ... and above the waist */
static const float GUN_OUT      = 0.075f;   /* the gun's housing, out from its pivot */
static const float BARREL_BASE  = 0.20f;    /* where the barrels leave the housing ... */
static const float BARREL_LEN   = 0.34f;    /* ... and how long they are */
static const float TORSO_TOP    = 0.50f;    /* the shell's top above the waist */
static const float TARSUS_LEAN  = 0.45f;    /* radians the tarsus leans back from the toes, standing */

Mech3Walker mech3_walker_default(void)
{
    Mech3Walker w = { .look = mech3_look_default(), .hip_height = 1.08f, .thigh = 0.52f, .shin = 0.56f, .tarsus = 0.34f,
                      .stance = 0.36f, .cycle = 1.9f, .step_height = 0.22f, .duty = 0.6f, .aim_yaw_max = 1.3f,
                      .aim_pitch_max = 0.7f, .barrels = 2 };
    w.look.eye = (Paint){ { 1.00f, 0.42f, 0.08f, 1 }, 2.2f };
    return w;
}

/* The pivot the torso turns about, in the world, for a standing rig. */
static Vec3 walker_pivot(const Frame3 *root, const Mech3Walker *w)
{
    const float s = mech3i_scale(&w->look) * root->s;
    return vec3_add(root->o, vec3_scale(root->y, (w->hip_height + WAIST_UP + SHOULDER_UP * TORSO_SCALE) * s));
}

void mech3_walker_aim(const Frame3 *root, const Mech3Walker *w, Mech3Pose *pose, Vec3 target)
{
    float yaw, pitch;
    mech3_aim_angles(root, walker_pivot(root, w), target, &yaw, &pitch);
    pose->aim_yaw = SDL_clamp(yaw, -w->aim_yaw_max, w->aim_yaw_max);
    pose->aim_pitch = SDL_clamp(pitch, -w->aim_pitch_max, w->aim_pitch_max);
}

/* One leg's four frames: 'side' -1 the left, 1 the right; 'r' the root with the rig's scale, 'pelvis' the hips' frame. */
static void walker_leg(const Frame3 *r, const Frame3 *pelvis, const Mech3Walker *w, const Mech3Pose *pose, int side, Mech3Frames *out)
{
    const float sx = (float)side, st = pose->stride * (1.0f - pose->dead);
    const Mech3Step step = mech3_gait_step(pose->phase, side < 0 ? 0.0f : SDL_PI_F, w->duty);
    const float reach = w->cycle * SDL_clamp(w->duty, 0.1f, 0.9f) * st;   /* the metres a planted foot passes under the body */
    /* The toes: on the ground under the hip, moved by the step. The tarsus leans back from them to the ankle. */
    const Vec3 toes = vec3(sx * w->stance, step.lift * w->step_height * st, 0.06f + step.along * reach);
    const float lean = TARSUS_LEAN + 0.4f * step.lift * st;
    const Vec3 ankle_want = vec3(toes.x, toes.y + w->tarsus * SDL_cosf(lean), toes.z - w->tarsus * SDL_sinf(lean));
    const Vec3 hip = frame3_point(pelvis, vec3(sx * HIP_OUT, 0, 0));
    const Ik2 leg = ik2_solve(hip, frame3_point(r, ankle_want), w->thigh * r->s, w->shin * r->s, r->z);
    /* An ankle the leg could not reach carries its toes with it (a foot never stretches). */
    const Vec3 foot = vec3_add(frame3_point(r, toes), vec3_sub(leg.end, frame3_point(r, ankle_want)));
    const int at = side < 0 ? 0 : 1;
    out->f[MECH3_WALKER_THIGH_L + at] = mech3i_bone(hip, leg.middle, r->x, r->s);
    out->f[MECH3_WALKER_SHIN_L + at] = mech3i_bone(leg.middle, leg.end, r->x, r->s);
    out->f[MECH3_WALKER_TARSUS_L + at] = mech3i_bone(leg.end, foot, r->x, r->s);
    Frame3 pad = frame3_scaled(*r, FOOT_SCALE);
    pad.o = foot;
    out->f[MECH3_WALKER_FOOT_L + at] = frame3_turn(pad, 0.5f * step.lift * st, 0.0f, 0.0f);   /* a swinging foot's toes hang */
}

void mech3_walker_frames(const Frame3 *root, const Mech3Walker *w, const Mech3Pose *pose, Mech3Frames *out)
{
    SDL_memset(out, 0, sizeof *out);   /* sizeof *out: the whole struct, every frame */
    Frame3 r = *root;
    r.s = root->s * mech3i_scale(&w->look);
    const float k = SDL_clamp(pose->dead, 0.0f, 1.0f), fl = pose->flinch, st = pose->stride * (1.0f - k);
    const float alive = 1.0f - k;
    /* The hips: bobbing twice a cycle as it walks, breathing as it stands, sinking as it dies. */
    const float bob = -0.035f * SDL_fabsf(SDL_cosf(pose->phase)) * st + 0.012f * SDL_sinf(pose->phase * 0.5f) * (1.0f - st) * alive;
    const float hip_y = w->hip_height + bob - 0.06f * fl - (w->hip_height - 0.46f) * k;
    const float lunge = pose->strike * (1.0f - k);   /* a blow: the hips thrown forward, the whole body leaning into it */
    const Frame3 pelvis = frame3_turn(frame3_move(r, vec3(0, hip_y, -0.05f * fl - 0.1f * k + STRIKE_LUNGE * lunge)),
                                      0.06f * st - 0.1f * fl + 0.35f * k + STRIKE_LEAN * lunge, 0.0f,
                                      0.045f * SDL_sinf(pose->phase) * st + 0.3f * k);
    /* The torso turns to the aim and takes a share of its pitch; a hit throws it back; dead, it slumps forward. */
    const Frame3 torso = frame3_scaled(frame3_turn(frame3_move(pelvis, vec3(0, WAIST_UP, 0)), -0.4f * pose->aim_pitch * alive - 0.3f * fl + 0.55f * k,
                                                   pose->aim_yaw * alive, 0.2f * k), TORSO_SCALE);
    out->f[MECH3_WALKER_PELVIS] = pelvis;
    out->f[MECH3_WALKER_TORSO] = torso;
    for (int side = -1; side <= 1; side += 2) {
        /* A gun pitches the rest of the way, kicks back along its barrel as it fires, hangs when dead. */
        const float pitch = -0.6f * pose->aim_pitch * alive - 0.35f * fl + 0.9f * k;
        const Frame3 pivot = frame3_turn(frame3_move(torso, vec3((float)side * SHOULDER_OUT, SHOULDER_UP, 0)), pitch, 0.0f, 0.0f);
        const Frame3 gun = frame3_move(pivot, vec3(0, 0, -0.07f * pose->fire));
        const int at = side < 0 ? 0 : 1;
        out->f[MECH3_WALKER_GUN_L + at] = gun;
        out->muzzle[at] = frame3_point(&gun, vec3((float)side * GUN_OUT, -0.01f, BARREL_BASE + BARREL_LEN));
        out->aim = gun.z;
        walker_leg(&r, &pelvis, w, pose, side, out);
    }
    out->count = MECH3_WALKER_PARTS;
    out->muzzles = 2;
    out->eye = frame3_point(&torso, vec3(0, 0.30f, 0.34f));
    out->centre = frame3_point(&torso, vec3(0, 0.1f, 0));
    out->fire = pose->fire;
    out->power = alive;
    out->spin = pose->spin;
    out->stride = st;
}

/* ---- The drawing ------------------------------------------------------------------- */

static void draw_pelvis(Mech3Draw *m)
{
    Depth3 *d = m->d;
    shape_chamfer_box_in(d, m->part, vec3(0, 0, 0), vec3(0.20f, 0.09f, 0.15f), 0.03f, mech3i_metal(m, 1.3f));
    mech3i_joint(m, vec3(-HIP_OUT, 0, 0), 0.12f, 0.1f);
    mech3i_joint(m, vec3(HIP_OUT, 0, 0), 0.12f, 0.1f);
    shape_tube_in(d, m->part, vec3(0, 0.06f, 0), vec3(0, WAIST_UP + 0.02f, 0), 0.15f, 0.15f, 10, mech3i_metal(m, 1.9f));   /* the waist ring */
    /* A plate over the front, narrowing downwards. */
    const Vec3 apron[8] = { vec3(-0.07f, -0.17f, 0.12f), vec3(0.07f, -0.17f, 0.12f), vec3(-0.16f, 0.07f, 0.13f), vec3(0.16f, 0.07f, 0.13f),
                            vec3(-0.07f, -0.17f, 0.16f), vec3(0.07f, -0.17f, 0.16f), vec3(-0.16f, 0.07f, 0.19f), vec3(0.16f, 0.07f, 0.19f) };
    shape_block_in(d, m->part, apron, mech3i_armour(m, 0.92f));
    /* The tail boom: a counterweight out behind, with a fin. */
    shape_tube_in(d, m->part, vec3(0, 0.0f, -0.12f), vec3(0, -0.06f, -0.48f), 0.06f, 0.03f, 6, mech3i_metal(m, 1.5f));
    shape_chamfer_box_in(d, m->part, vec3(0, 0.01f, -0.26f), vec3(0.075f, 0.05f, 0.09f), 0.02f, mech3i_armour(m, 0.85f));
    shape_box_in(d, m->part, vec3(0, 0.02f, -0.44f), vec3(0.008f, 0.07f, 0.06f), mech3i_accent(m));
}

/* The torso's face: a dark plate sloping back under the brow, the eye in its middle, an intake under it. */
static void draw_face(Mech3Draw *m, const Frame3 *torso)
{
    const Frame3 face = frame3_turn(frame3_move(*torso, vec3(0, 0.26f, 0.25f)), -0.42f, 0.0f, 0.0f);
    const Frame3 *keep = m->part;
    m->part = &face;   /* the pieces below are placed on the face; its pictures stay the torso's (no new space) */
    shape_box_in(m->d, &face, vec3(0, 0.035f, 0.012f), vec3(0.17f, 0.095f, 0.012f), mech3i_dark(m));
    mech3i_lens(m, vec3(0, 0.035f, 0.02f), 0.07f);
    for (int s = -1; s <= 1; s += 2) {   /* two small lamps beside it */
        shape_box_in(m->d, &face, vec3((float)s * 0.125f, 0.06f, 0.027f), vec3(0.014f, 0.014f, 0.004f), mech3i_lit(m, m->look->eye, 0.5f));
    }
    mech3i_vent(m, vec3(0, -0.115f, 0.0f), 0.13f, 0.035f, 3, 1.0f);
    m->part = keep;
}

static void draw_torso(Mech3Draw *m)
{
    Depth3 *d = m->d;
    const Frame3 *t = m->part;
    /* The shell: wider below, its front sloping back to the brow. */
    const Vec3 shell[8] = { vec3(-0.30f, 0.02f, -0.26f), vec3(0.30f, 0.02f, -0.26f), vec3(-0.25f, TORSO_TOP, -0.30f), vec3(0.25f, TORSO_TOP, -0.30f),
                            vec3(-0.26f, 0.06f, 0.34f),  vec3(0.26f, 0.06f, 0.34f),  vec3(-0.22f, 0.46f, 0.16f),      vec3(0.22f, 0.46f, 0.16f) };
    shape_block_in(d, t, shell, mech3i_armour(m, 1.0f));
    const Frame3 hood = frame3_turn(frame3_move(*t, vec3(0, 0.475f, 0.12f)), 0.22f, 0.0f, 0.0f);
    shape_chamfer_box_in(d, &hood, vec3(0, 0, 0.08f), vec3(0.26f, 0.035f, 0.15f), 0.018f, mech3i_armour(m, 0.8f));   /* the brow */
    draw_face(m, t);
    for (int s = -1; s <= 1; s += 2) {
        const float sx = (float)s;
        shape_chamfer_box_in(d, t, vec3(sx * 0.305f, 0.24f, 0.0f), vec3(0.035f, 0.17f, 0.23f), 0.015f, mech3i_armour(m, 0.9f));   /* a cheek plate */
        mech3i_joint(m, vec3(sx * 0.37f, SHOULDER_UP, 0), 0.09f, 0.045f);                                                    /* the shoulder */
        shape_tube_in(d, t, vec3(sx * 0.13f, 0.40f, -0.38f), vec3(sx * 0.16f, 0.64f, -0.44f), 0.042f, 0.036f, 6, mech3i_metal(m, 2.0f));   /* an exhaust stack */
        shape_tube_in(d, t, vec3(sx * 0.16f, 0.64f, -0.44f), vec3(sx * 0.161f, 0.645f, -0.441f), 0.028f, 0.028f, 6, mech3i_lit(m, m->look->eye, 0.3f));
    }
    /* The stripe: on one cheek or both, by the seed. */
    const int stripes = (int)(mech3i_rand(m->look, 1) * 2.99f);   /* 0: left, 1: right, 2: both */
    for (int s = -1; s <= 1; s += 2) {
        if ((s < 0 && stripes == 1) || (s > 0 && stripes == 0)) continue;
        shape_box_in(d, t, vec3((float)s * 0.342f, 0.31f, 0.0f), vec3(0.003f, 0.03f, 0.2f), mech3i_accent(m));
    }
    /* The pack on its back, with a vent; a fin on top; an antenna on the side the seed picks. */
    shape_chamfer_box_in(d, t, vec3(0, 0.26f, -0.37f), vec3(0.2f, 0.18f, 0.09f), 0.025f, mech3i_metal(m, 1.6f));
    mech3i_vent(m, vec3(0, 0.27f, -0.46f), 0.14f, 0.09f, 4, -1.0f);
    shape_chamfer_box_in(d, t, vec3(0, TORSO_TOP + 0.03f, -0.1f), vec3(0.03f, 0.045f, 0.14f), 0.012f, mech3i_armour(m, 0.8f));
    const float side = mech3i_rand(m->look, 2) < 0.5f ? -1.0f : 1.0f, tall = 0.3f + 0.25f * mech3i_rand(m->look, 3);
    shape_tube_in(d, t, vec3(side * 0.2f, TORSO_TOP, -0.22f), vec3(side * 0.23f, TORSO_TOP + tall, -0.3f), 0.009f, 0.005f, 4, mech3i_metal(m, 3.0f));
    shape_box_in(d, t, vec3(side * 0.23f, TORSO_TOP + tall, -0.3f), vec3(0.012f, 0.012f, 0.012f), mech3i_lit(m, m->look->eye, 0.8f));
}

/* A gun: its housing out from the shoulder, an ammunition box under it, one or two barrels. 'side' -1 or 1. */
static void draw_gun(Mech3Draw *m, const Mech3Walker *w, float side)
{
    Depth3 *d = m->d;
    const float x = side * GUN_OUT;
    shape_chamfer_box_in(d, m->part, vec3(x, 0, 0.0f), vec3(0.08f, 0.1f, 0.22f), 0.025f, mech3i_armour(m, 1.0f));
    shape_box_in(d, m->part, vec3(x, 0.105f, -0.02f), vec3(0.055f, 0.008f, 0.14f), mech3i_armour(m, 0.78f));
    shape_chamfer_box_in(d, m->part, vec3(x, -0.12f, -0.08f), vec3(0.055f, 0.05f, 0.09f), 0.012f, mech3i_metal(m, 1.6f));
    shape_box_in(d, m->part, vec3(x + side * 0.081f, 0.0f, 0.0f), vec3(0.003f, 0.05f, 0.03f), mech3i_accent(m));
    if (w->barrels >= 2) {
        (void)mech3i_barrel(m, vec3(x - 0.04f, -0.01f, BARREL_BASE), BARREL_LEN, 0.027f);
        (void)mech3i_barrel(m, vec3(x + 0.04f, -0.01f, BARREL_BASE), BARREL_LEN, 0.027f);
    } else {
        (void)mech3i_barrel(m, vec3(x, -0.01f, BARREL_BASE), BARREL_LEN, 0.04f);
    }
}

/* The three bones of a leg, each hanging down its frame's -y; 'len' its length. */
static void draw_thigh(Mech3Draw *m, float len)
{
    shape_tube_in(m->d, m->part, vec3(0, 0, 0), vec3(0, -len, 0), 0.08f, 0.062f, 6, mech3i_metal(m, 1.2f));
    /* The thigh's armour: a deep plate over its front, widest at the hip. */
    const Vec3 plate[8] = { vec3(-0.085f, -len * 0.92f, -0.03f), vec3(0.085f, -len * 0.92f, -0.03f), vec3(-0.13f, 0.04f, -0.07f), vec3(0.13f, 0.04f, -0.07f),
                            vec3(-0.07f, -len * 0.92f, 0.11f),  vec3(0.07f, -len * 0.92f, 0.11f),  vec3(-0.115f, 0.04f, 0.2f),  vec3(0.115f, 0.04f, 0.2f) };
    shape_block_in(m->d, m->part, plate, mech3i_armour(m, 1.0f));
    shape_box_in(m->d, m->part, vec3(0, -len * 0.34f, 0.158f), vec3(0.095f, 0.02f, 0.004f), mech3i_armour(m, 0.7f));   /* a panel line */
    shape_box_in(m->d, m->part, vec3(0, -len * 0.12f, 0.19f), vec3(0.06f, 0.03f, 0.004f), mech3i_accent(m));
    mech3i_piston(m, vec3(0, -0.06f, -0.11f), vec3(0, -len * 0.84f, -0.075f), 0.03f);
    mech3i_joint(m, vec3(0, -len, 0), 0.1f, 0.095f);   /* the knee */
}

static void draw_shin(Mech3Draw *m, float len)
{
    for (int s = -1; s <= 1; s += 2) {
        shape_tube_in(m->d, m->part, vec3((float)s * 0.05f, 0, 0), vec3((float)s * 0.04f, -len, 0), 0.036f, 0.03f, 6, mech3i_metal(m, 1.3f));
    }
    const Vec3 guard[8] = { vec3(-0.06f, -len * 0.82f, 0.01f), vec3(0.06f, -len * 0.82f, 0.01f), vec3(-0.09f, -0.1f, 0.01f), vec3(0.09f, -0.1f, 0.01f),
                            vec3(-0.05f, -len * 0.82f, 0.07f), vec3(0.05f, -len * 0.82f, 0.07f), vec3(-0.08f, -0.1f, 0.115f), vec3(0.08f, -0.1f, 0.115f) };
    shape_block_in(m->d, m->part, guard, mech3i_armour(m, 0.92f));
    shape_box_in(m->d, m->part, vec3(0, -len * 0.3f, 0.105f), vec3(0.066f, 0.022f, 0.004f), mech3i_accent(m));
    mech3i_piston(m, vec3(0, -0.05f, -0.06f), vec3(0, -len * 0.7f, -0.045f), 0.02f);
    mech3i_joint(m, vec3(0, -len, 0), 0.075f, 0.075f);   /* the ankle */
}

static void draw_tarsus(Mech3Draw *m, float len)
{
    shape_tube_in(m->d, m->part, vec3(0, 0, 0), vec3(0, -len, 0), 0.058f, 0.046f, 6, mech3i_metal(m, 1.2f));
    shape_chamfer_box_in(m->d, m->part, vec3(0, -len * 0.5f, 0.055f), vec3(0.055f, len * 0.32f, 0.018f), 0.008f, mech3i_armour(m, 0.86f));
}

/* The foot, flat on the ground: a pad, two splayed toes with claws, a spur behind. */
static void draw_foot(Mech3Draw *m)
{
    Depth3 *d = m->d;
    shape_chamfer_box_in(d, m->part, vec3(0, 0.04f, 0), vec3(0.075f, 0.04f, 0.085f), 0.015f, mech3i_metal(m, 1.4f));
    for (int s = -1; s <= 1; s += 2) {
        const float sx = (float)s;
        const Vec3 toe[8] = { vec3(sx * 0.005f, 0, 0.05f), vec3(sx * 0.095f, 0, 0.05f), vec3(sx * 0.005f, 0.075f, 0.05f), vec3(sx * 0.095f, 0.075f, 0.05f),
                              vec3(sx * 0.075f, 0, 0.31f), vec3(sx * 0.14f, 0, 0.31f),  vec3(sx * 0.075f, 0.03f, 0.31f),  vec3(sx * 0.14f, 0.03f, 0.31f) };
        shape_block_in(d, m->part, toe, mech3i_armour(m, 0.95f));
        shape_tube_in(d, m->part, vec3(sx * 0.108f, 0.02f, 0.3f), vec3(sx * 0.118f, 0.0f, 0.38f), 0.024f, 0.0f, 5, mech3i_metal(m, 2.6f));
    }
    const Vec3 spur[8] = { vec3(-0.035f, 0, -0.05f), vec3(0.035f, 0, -0.05f), vec3(-0.035f, 0.065f, -0.05f), vec3(0.035f, 0.065f, -0.05f),
                           vec3(-0.02f, 0, -0.24f),  vec3(0.02f, 0, -0.24f),  vec3(-0.02f, 0.022f, -0.24f),  vec3(0.02f, 0.022f, -0.24f) };
    shape_block_in(d, m->part, spur, mech3i_armour(m, 0.85f));
}

void mech3_walker_draw(Depth3 *d, const Mech3Walker *w, const Mech3Frames *fr)
{
    Mech3Draw m = mech3i_begin(d, &w->look, fr);
    mech3i_part(&m, &fr->f[MECH3_WALKER_PELVIS]);
    draw_pelvis(&m);
    mech3i_part(&m, &fr->f[MECH3_WALKER_TORSO]);
    draw_torso(&m);
    for (int at = 0; at < 2; at++) {
        mech3i_part(&m, &fr->f[MECH3_WALKER_GUN_L + at]);
        draw_gun(&m, w, at == 0 ? -1.0f : 1.0f);
        mech3i_part(&m, &fr->f[MECH3_WALKER_THIGH_L + at]);
        draw_thigh(&m, w->thigh);
        mech3i_part(&m, &fr->f[MECH3_WALKER_SHIN_L + at]);
        draw_shin(&m, w->shin);
        mech3i_part(&m, &fr->f[MECH3_WALKER_TARSUS_L + at]);
        draw_tarsus(&m, w->tarsus);
        mech3i_part(&m, &fr->f[MECH3_WALKER_FOOT_L + at]);
        draw_foot(&m);
    }
    mech3i_end(&m);
}

void mech3_walker(Depth3 *d, const Frame3 *root, const Mech3Walker *w, const Mech3Pose *pose)
{
    Mech3Frames fr;
    mech3_walker_frames(root, w, pose, &fr);
    mech3_walker_draw(d, w, &fr);
}

Props3Solid mech3_walker_box(const Mech3Walker *w)
{
    const float s = mech3i_scale(&w->look), top = (w->hip_height + WAIST_UP + (TORSO_TOP + 0.08f) * TORSO_SCALE) * s;
    return (Props3Solid){ vec3(0, top * 0.5f, 0.02f * s), vec3((w->stance + 0.2f) * s, top * 0.5f, 0.5f * s) };
}
