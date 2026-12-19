/* =============================================================================
 * render3d/props3d_rig.c: posed rigs, a humanoid and a quadruped (see
 * render3d/props3d.h)
 *
 * A POSE is a short list of joint angles (Props3Joint). The pose makers
 * give one for what a creature does (walking with a stride, an attack's
 * blow through its wind-up, a flinch, going down), and props3_pose_mix
 * flows one into the next. The rig is then built as a tree of frames
 * (render3d/shape3d.h): the root at the feet facing its z, the hips and the
 * spine from it, the shoulders and the neck from the chest, each limb from
 * its joint, one box or taper a part. The _limbs forms also hand the
 * caller each part's frame as it is built (Props3Limbs), so a game can hang
 * its own things on a hand or a head; with no Depth3 they only work the
 * frames out and draw nothing.
 *
 * The humanoid is about 1.8 m tall (the box of a pmove3 body), with one
 * way of falling; how stooped, how its arms reach and its colours are the
 * caller's (Props3Humanoid). Drawing only.
 * ============================================================================= */
#include "render3d/props3d.h"

#include <SDL3/SDL.h>

static float smooth(float t)
{
    t = SDL_clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* ---- Poses ----------------------------------------------------------------------- */

Props3Pose props3_pose_mix(const Props3Pose *a, const Props3Pose *b, float k)
{
    Props3Pose out;
    k = SDL_clamp(k, 0.0f, 1.0f);   /* 'k' is the function's own copy: changing it changes nothing of the caller's */
    for (int i = 0; i < PROPS3_JOINTS; i++) out.v[i] = a->v[i] + (b->v[i] - a->v[i]) * k;
    return out;
}

Props3Pose props3_pose_walk(float phase, float stride)
{
    const float s = SDL_sinf(phase), c = SDL_cosf(phase), k = SDL_clamp(stride, 0.0f, 1.5f), still = 1.0f - SDL_min(k, 1.0f);
    const float breath = SDL_sinf(phase * 0.5f);
    Props3Pose p = { { 0 } };
    p.v[PROPS3_HUNCH] = 0.05f + 0.08f * k;
    p.v[PROPS3_LEG_L] = -0.5f * s * k;
    p.v[PROPS3_LEG_R] = 0.5f * s * k;
    p.v[PROPS3_KNEE_L] = 0.06f + 0.65f * SDL_max(0.0f, c) * k;
    p.v[PROPS3_KNEE_R] = 0.06f + 0.65f * SDL_max(0.0f, -c) * k;
    p.v[PROPS3_ARM_L] = 0.45f * s * k + 0.04f * breath * still;   /* each arm swings against its leg */
    p.v[PROPS3_ARM_R] = -0.45f * s * k - 0.04f * breath * still;
    p.v[PROPS3_ELBOW_L] = p.v[PROPS3_ELBOW_R] = -0.2f - 0.25f * k;
    p.v[PROPS3_SPLAY] = 0.06f;
    p.v[PROPS3_HEAD_PITCH] = 0.04f + 0.03f * breath * still;
    p.v[PROPS3_SWAY] = 0.035f * s * k;
    p.v[PROPS3_BOB] = -0.035f * SDL_fabsf(c) * k + 0.006f * breath * still;
    return p;
}

Props3Pose props3_pose_attack(float phase, float t, float windup)
{
    const Props3Pose rest = props3_pose_walk(phase, 0.0f);
    Props3Pose up = rest, down = rest;   /* the arms raised high, then brought down hard */
    up.v[PROPS3_ARM_L] = up.v[PROPS3_ARM_R] = -2.75f;
    up.v[PROPS3_ELBOW_L] = up.v[PROPS3_ELBOW_R] = -0.5f;
    up.v[PROPS3_HUNCH] = -0.1f;
    up.v[PROPS3_JAW] = 0.5f;
    up.v[PROPS3_HEAD_PITCH] = -0.1f;
    down.v[PROPS3_ARM_L] = down.v[PROPS3_ARM_R] = -0.55f;
    down.v[PROPS3_ELBOW_L] = down.v[PROPS3_ELBOW_R] = -0.1f;
    down.v[PROPS3_HUNCH] = 0.6f;
    down.v[PROPS3_JAW] = 0.3f;
    const float w = SDL_clamp(windup, 0.05f, 0.8f), strike = 0.15f;
    t = SDL_clamp(t, 0.0f, 1.0f);
    if (t < w) return props3_pose_mix(&rest, &up, smooth(t / w));
    if (t < w + strike) return props3_pose_mix(&up, &down, smooth((t - w) / strike));
    return props3_pose_mix(&down, &rest, smooth((t - w - strike) / SDL_max(1.0f - w - strike, 0.01f)));
}

Props3Pose props3_pose_hurt(float phase, float t)
{
    const Props3Pose rest = props3_pose_walk(phase, 0.0f);
    Props3Pose hit = rest;   /* thrown back: the torso up, the head back, the arms flung */
    hit.v[PROPS3_HUNCH] = -0.2f;
    hit.v[PROPS3_HEAD_PITCH] = -0.5f;
    hit.v[PROPS3_ARM_L] = -0.5f;
    hit.v[PROPS3_ARM_R] = -0.3f;
    hit.v[PROPS3_SPLAY] = 0.5f;
    hit.v[PROPS3_JAW] = 0.6f;
    return props3_pose_mix(&rest, &hit, SDL_sinf(SDL_PI_F * SDL_clamp(t, 0.0f, 1.0f)));
}

Props3Pose props3_pose_dead(float phase, float t)
{
    const Props3Pose rest = props3_pose_walk(phase, 0.0f);
    Props3Pose dead = { { 0 } };   /* on its back, one arm flung over its head, the head turned aside */
    dead.v[PROPS3_FALL] = SDL_PI_F * 0.5f;
    dead.v[PROPS3_LEG_R] = -0.35f;
    dead.v[PROPS3_KNEE_R] = 0.55f;
    dead.v[PROPS3_ARM_L] = -2.6f;
    dead.v[PROPS3_ARM_R] = -0.25f;
    dead.v[PROPS3_ELBOW_L] = -0.4f;
    dead.v[PROPS3_ELBOW_R] = -0.6f;
    dead.v[PROPS3_SPLAY] = 0.45f;
    dead.v[PROPS3_HEAD_ROLL] = 0.95f;
    dead.v[PROPS3_HEAD_PITCH] = -0.2f;
    dead.v[PROPS3_JAW] = 0.5f;
    /* First the knees buckle and it sinks, the arms dropping; then it goes over. */
    Props3Pose crumple = props3_pose_mix(&rest, &dead, 0.25f);
    crumple.v[PROPS3_KNEE_L] = 1.15f;
    crumple.v[PROPS3_KNEE_R] = 0.9f;
    crumple.v[PROPS3_LEG_L] = -0.65f;
    crumple.v[PROPS3_LEG_R] = -0.4f;
    crumple.v[PROPS3_BOB] = -0.3f;
    crumple.v[PROPS3_HUNCH] = 0.75f;
    crumple.v[PROPS3_FALL] = 0.2f;
    const float k = SDL_clamp(t, 0.0f, 1.0f), buckle = 0.35f;
    return k < buckle ? props3_pose_mix(&rest, &crumple, smooth(k / buckle))
                      : props3_pose_mix(&crumple, &dead, smooth((k - buckle) / (1.0f - buckle)));
}

/* ---- The humanoid ------------------------------------------------------------------- */

Props3Humanoid props3_humanoid_default(void)
{
    return (Props3Humanoid){ .scale = 1.0f, .hunch = 0.0f, .reach = 0.0f, .glow = 0.08f, .hurt = 0.0f,
                             .skin = { { 0.78f, 0.60f, 0.48f, 1 }, 0 }, .shirt = { { 0.20f, 0.32f, 0.55f, 1 }, 0 },
                             .trousers = { { 0.16f, 0.17f, 0.20f, 1 }, 0 }, .shoes = { { 0.10f, 0.08f, 0.06f, 1 }, 0 },
                             .eyes = { { 1.0f, 0.95f, 0.85f, 1 }, 1.2f } };
}

/* What every part of one humanoid needs: where to draw (NULL: draw nothing),
 * its look, and where to keep the frames (NULL: keep none). All BORROWED
 * from the caller for one call; the struct only saves passing three
 * pointers to every function below. 'p' is the proportions with every
 * "0 or less" turned into 1, so the code below never tests for it. */
typedef struct Body {
    Depth3 *d;
    const Props3Humanoid *h;
    Props3Limbs *out;
    Props3Proportions p;
} Body;

/* A proportion: itself, or 1 when it is 0 or less (the "standard" default). */
static float prop(float v)
{
    return v > 0.0f ? v : 1.0f;
}

static Props3Proportions resolve(const Props3Proportions *in)
{
    return (Props3Proportions){ prop(in->upper_arm), prop(in->forearm), prop(in->thigh), prop(in->shin),
                                prop(in->torso), prop(in->head), prop(in->arm_width), prop(in->leg_width),
                                prop(in->torso_width), prop(in->shoulders), prop(in->hips) };
}

static Paint part(const Body *b, Paint p)
{
    return props3_hurt_paint(b->h->hurt, p.color, p.glow + b->h->glow);
}

/* A box or a taper of the body, drawn only when there is a Depth3. */
static void body_box(const Body *b, const Frame3 *f, Vec3 c, Vec3 half, Paint p)
{
    if (b->d) shape_box_in(b->d, f, c, half, part(b, p));
}

static void body_taper(const Body *b, const Frame3 *f, Vec3 c, float hy, float tx, float tz, float bx, float bz, Paint p)
{
    if (b->d) shape_taper_in(b->d, f, c, hy, tx, tz, bx, bz, part(b, p));
}

/* Keeps a part's frame for the caller ('*f' is copied: a Frame3 is a value). */
static void keep(const Body *b, Props3Limb limb, const Frame3 *f)
{
    if (b->out) b->out->f[limb] = *f;
}

/* One leg from the hip: thigh, knee, shin, foot. 'side' -1 left, +1 right.
 * The standard lengths (0.43 m thigh and shin) are scaled by the thigh's and
 * the shin's proportion, the widths by the leg's. */
static void leg(const Body *b, const Frame3 *pelvis, float side, float hip, float knee)
{
    const int r = side > 0.0f;   /* 0 left, 1 right: the _R limb follows its _L in Props3Limb */
    const Props3Proportions *q = &b->p;
    const float lw = q->leg_width;
    const Frame3 thigh = frame3_turn(frame3_move(*pelvis, vec3(side * 0.11f * q->hips, -0.03f, 0)), hip, 0, side * -0.04f);
    body_box(b, &thigh, vec3(0, -0.21f * q->thigh, 0), vec3(0.078f * lw, 0.22f * q->thigh, 0.085f * lw), b->h->trousers);
    const Frame3 shin = frame3_turn(frame3_move(thigh, vec3(0, -0.43f * q->thigh, 0)), knee, 0, 0);
    body_box(b, &shin, vec3(0, -0.21f * q->shin, 0), vec3(0.065f * lw, 0.215f * q->shin, 0.07f * lw), b->h->trousers);
    const Frame3 foot = frame3_move(shin, vec3(0, -0.43f * q->shin, 0));
    body_box(b, &foot, vec3(0, -0.04f, 0.05f), vec3(0.06f * lw, 0.04f, 0.12f), b->h->shoes);
    keep(b, (Props3Limb)(PROPS3_LIMB_THIGH_L + r), &thigh);
    keep(b, (Props3Limb)(PROPS3_LIMB_SHIN_L + r), &shin);
    keep(b, (Props3Limb)(PROPS3_LIMB_FOOT_L + r), &foot);
}

/* One arm from the shoulder: upper arm, elbow, forearm, hand. */
static void arm(const Body *b, const Frame3 *chest, float side, float shoulder, float elbow, float splay)
{
    const int r = side > 0.0f;
    const Props3Proportions *q = &b->p;
    const float aw = q->arm_width;
    const Frame3 upper = frame3_turn(frame3_move(*chest, vec3(side * 0.25f * q->shoulders, 0.20f * q->torso, 0)),
                                     shoulder, 0, -side * splay);
    body_box(b, &upper, vec3(0, -0.15f * q->upper_arm, 0), vec3(0.058f * aw, 0.16f * q->upper_arm, 0.06f * aw), b->h->shirt);
    const Frame3 fore = frame3_turn(frame3_move(upper, vec3(0, -0.31f * q->upper_arm, 0)), elbow, 0, 0);
    body_box(b, &fore, vec3(0, -0.14f * q->forearm, 0), vec3(0.045f * aw, 0.15f * q->forearm, 0.048f * aw), b->h->skin);
    const Frame3 hand = frame3_move(fore, vec3(0, -0.30f * q->forearm, 0));
    body_box(b, &hand, vec3(0, -0.05f, 0), vec3(0.045f * aw, 0.06f, 0.024f * aw), b->h->skin);
    keep(b, (Props3Limb)(PROPS3_LIMB_UPPER_ARM_L + r), &upper);
    keep(b, (Props3Limb)(PROPS3_LIMB_FOREARM_L + r), &fore);
    keep(b, (Props3Limb)(PROPS3_LIMB_HAND_L + r), &hand);
}

/* The neck's foot sits on the chest; from there everything is the head's own
 * size: its frames carry the head's proportion in Frame3.s, as the figure's
 * scale does, so the boxes and the offsets between them grow together. */
static void head(const Body *b, const Frame3 *chest, const Props3Pose *p)
{
    const Frame3 neck = frame3_scaled(frame3_turn(frame3_move(*chest, vec3(0, 0.27f * b->p.torso, 0.03f)),
                                                  p->v[PROPS3_HEAD_PITCH] * 0.5f, 0, p->v[PROPS3_HEAD_ROLL] * 0.4f),
                                      b->p.head);
    body_box(b, &neck, vec3(0, 0.05f, 0), vec3(0.05f, 0.07f, 0.05f), b->h->skin);
    const Frame3 hd = frame3_turn(frame3_move(neck, vec3(0, 0.11f, 0.01f)), p->v[PROPS3_HEAD_PITCH] * 0.5f, 0,
                                  p->v[PROPS3_HEAD_ROLL] * 0.6f);
    body_box(b, &hd, vec3(0, 0.12f, -0.01f), vec3(0.10f, 0.115f, 0.11f), b->h->skin);
    body_box(b, &hd, vec3(0, 0.215f, -0.025f), vec3(0.105f, 0.03f, 0.1f), b->h->shoes);   /* hair */
    for (int s = -1; s <= 1; s += 2) {
        body_box(b, &hd, vec3((float)s * 0.045f, 0.14f, 0.106f), vec3(0.016f, 0.012f, 0.006f), b->h->eyes);
    }
    const Frame3 jaw = frame3_turn(frame3_move(hd, vec3(0, 0.05f, -0.02f)), p->v[PROPS3_JAW], 0, 0);
    body_box(b, &jaw, vec3(0, -0.02f, 0.07f), vec3(0.08f, 0.022f, 0.06f), b->h->skin);
    keep(b, PROPS3_LIMB_NECK, &neck);
    keep(b, PROPS3_LIMB_HEAD, &hd);
    keep(b, PROPS3_LIMB_JAW, &jaw);
}

void props3_humanoid(Depth3 *d, const Frame3 *root, const Props3Humanoid *h, const Props3Pose *pose)
{
    props3_humanoid_limbs(d, root, h, pose, NULL);
}

void props3_humanoid_limbs(Depth3 *d, const Frame3 *root, const Props3Humanoid *h, const Props3Pose *pose, Props3Limbs *out)
{
    const Body b = { d, h, out, resolve(&h->build) };
    const Props3Proportions *q = &b.p;
    const Props3Pose *p = pose;
    const float fall = p->v[PROPS3_FALL];
    /* Tipped back about the heels, lifted by the thickness of the back as it goes down. */
    Frame3 f = frame3_scaled(*root, h->scale > 0.0f ? h->scale : 1.0f);
    f = frame3_turn(frame3_move(f, vec3(0, 0.12f * SDL_fabsf(SDL_sinf(fall)), 0)), -fall, 0, 0);
    /* The hips stand as high as the legs are long (0.43 m thigh + 0.43 m shin
     * under the standard 0.95 m), so longer legs lift the pelvis. */
    const float hip_height = 0.95f + 0.43f * (q->thigh - 1.0f) + 0.43f * (q->shin - 1.0f);
    const Frame3 pelvis = frame3_move(f, vec3(0, hip_height + p->v[PROPS3_BOB], 0));
    body_box(&b, &pelvis, vec3(0, 0.03f, 0), vec3(0.17f * q->hips, 0.09f, 0.11f), h->trousers);
    keep(&b, PROPS3_LIMB_PELVIS, &pelvis);
    leg(&b, &pelvis, -1.0f, p->v[PROPS3_LEG_L], p->v[PROPS3_KNEE_L]);
    leg(&b, &pelvis, 1.0f, p->v[PROPS3_LEG_R], p->v[PROPS3_KNEE_R]);
    const float hunch = p->v[PROPS3_HUNCH] + h->hunch;
    const float tl = q->torso, tw = q->torso_width, sh = q->shoulders;
    const Frame3 waist = frame3_turn(frame3_move(pelvis, vec3(0, 0.1f, 0)), hunch * 0.5f, 0, p->v[PROPS3_SWAY]);
    body_taper(&b, &waist, vec3(0, 0.13f * tl, 0), 0.13f * tl, 0.18f * tw, 0.11f * tw, 0.16f * tw, 0.10f * tw, h->shirt);
    keep(&b, PROPS3_LIMB_WAIST, &waist);
    const Frame3 chest = frame3_turn(frame3_move(waist, vec3(0, 0.26f * tl, 0)), hunch * 0.5f, 0, 0);
    body_taper(&b, &chest, vec3(0, 0.12f * tl, 0), 0.13f * tl, 0.24f * tw * sh, 0.125f * tw, 0.19f * tw * sh, 0.11f * tw, h->shirt);
    keep(&b, PROPS3_LIMB_CHEST, &chest);
    arm(&b, &chest, -1.0f, p->v[PROPS3_ARM_L] + h->reach, p->v[PROPS3_ELBOW_L], p->v[PROPS3_SPLAY]);
    arm(&b, &chest, 1.0f, p->v[PROPS3_ARM_R] + h->reach, p->v[PROPS3_ELBOW_R], p->v[PROPS3_SPLAY]);
    head(&b, &chest, p);
}

/* ---- The quadruped ------------------------------------------------------------------- */

Props3Quadruped props3_quadruped_default(void)
{
    return (Props3Quadruped){ .length = 1.1f, .height = 0.75f, .glow = 0.08f, .hurt = 0.0f,
                              .body = { { 0.45f, 0.36f, 0.26f, 1 }, 0 }, .belly = { { 0.62f, 0.54f, 0.44f, 1 }, 0 },
                              .legs = { { 0.36f, 0.28f, 0.20f, 1 }, 0 }, .eyes = { { 1.0f, 0.75f, 0.2f, 1 }, 2.0f },
                              .teeth = { { 0.92f, 0.90f, 0.82f, 1 }, 0 } };
}

/* As Body: the pass (NULL: draw nothing), the look, the frames out (NULL: none). */
typedef struct Beast {
    Depth3 *d;
    const Props3Quadruped *q;
    Props3QuadLimbs *out;
} Beast;

static Paint beast_paint(const Beast *b, Paint p)
{
    return props3_hurt_paint(b->q->hurt, p.color, p.glow + b->q->glow);
}

static void beast_box(const Beast *b, const Frame3 *f, Vec3 c, Vec3 half, Paint p)
{
    if (b->d) shape_box_in(b->d, f, c, half, beast_paint(b, p));
}

static void beast_keep(const Beast *b, Props3QuadLimb limb, const Frame3 *f)
{
    if (b->out) b->out->f[limb] = *f;
}

/* One leg from its hip at 'hip' (in the body's frame): swung by 'swing', the lower part bent back by 'bend'. */
static void beast_leg(const Beast *b, const Frame3 *body, int i, Vec3 hip, float len, float swing, float bend)
{
    const float w = b->q->length * 0.05f;
    const Frame3 upper = frame3_turn(frame3_move(*body, hip), swing, 0, 0);
    beast_box(b, &upper, vec3(0, -len * 0.27f, 0), vec3(w, len * 0.28f, w * 1.2f), b->q->legs);
    const Frame3 lower = frame3_turn(frame3_move(upper, vec3(0, -len * 0.54f, 0)), bend, 0, 0);
    beast_box(b, &lower, vec3(0, -len * 0.23f, 0), vec3(w * 0.75f, len * 0.24f, w * 0.85f), b->q->legs);
    beast_box(b, &lower, vec3(0, -len * 0.46f, w * 0.4f), vec3(w * 0.9f, w * 0.4f, w * 1.4f), b->q->legs);
    beast_keep(b, (Props3QuadLimb)(PROPS3_QUAD_LEG_LB + i), &upper);
    beast_keep(b, (Props3QuadLimb)(PROPS3_QUAD_SHIN_LB + i), &lower);
}

static void beast_head(const Beast *b, const Frame3 *body, const Props3QuadPose *p, float hy, float hz)
{
    const float L = b->q->length;
    const Frame3 neck = frame3_turn(frame3_move(*body, vec3(0, hy * 0.6f, hz * 0.92f)),
                                    -0.75f + p->head_pitch + 0.9f * p->lunge, 0, 0);
    if (b->d) shape_taper_in(b->d, &neck, vec3(0, L * 0.12f, 0), L * 0.12f, L * 0.07f, L * 0.08f, L * 0.1f, L * 0.11f, beast_paint(b, b->q->body));
    const Frame3 hd = frame3_turn(frame3_move(neck, vec3(0, L * 0.25f, 0.0f)), 0.75f - 0.3f * p->lunge, 0, 0);
    beast_box(b, &hd, vec3(0, 0, L * 0.05f), vec3(L * 0.09f, L * 0.08f, L * 0.1f), b->q->body);
    beast_box(b, &hd, vec3(0, -L * 0.015f, L * 0.19f), vec3(L * 0.055f, L * 0.045f, L * 0.07f), b->q->belly);
    for (int s = -1; s <= 1; s += 2) {
        beast_box(b, &hd, vec3((float)s * L * 0.055f, L * 0.035f, L * 0.14f), vec3(L * 0.014f, L * 0.012f, L * 0.01f), b->q->eyes);
        if (b->d) shape_spike_in(b->d, &hd, vec3((float)s * L * 0.05f, L * 0.08f, 0.0f), L * 0.025f, L * 0.06f, beast_paint(b, b->q->body));   /* an ear (along the head's z: laid back) */
    }
    const Frame3 jaw = frame3_turn(frame3_move(hd, vec3(0, -L * 0.06f, L * 0.08f)), 0.1f + 0.6f * p->lunge, 0, 0);
    beast_box(b, &jaw, vec3(0, -L * 0.012f, L * 0.1f), vec3(L * 0.05f, L * 0.016f, L * 0.08f), b->q->belly);
    beast_box(b, &jaw, vec3(0, L * 0.008f, L * 0.16f), vec3(L * 0.045f, L * 0.006f, L * 0.012f), b->q->teeth);
    beast_keep(b, PROPS3_QUAD_NECK, &neck);
    beast_keep(b, PROPS3_QUAD_HEAD, &hd);
    beast_keep(b, PROPS3_QUAD_JAW, &jaw);
}

Props3QuadPose props3_quad_pose_walk(float phase, float stride)
{
    return (Props3QuadPose){ .phase = phase, .stride = stride };
}

Props3QuadPose props3_quad_pose_attack(float phase, float stride, float t)
{
    return (Props3QuadPose){ .phase = phase, .stride = stride, .lunge = SDL_sinf(SDL_PI_F * SDL_clamp(t, 0.0f, 1.0f)) };
}

Props3QuadPose props3_quad_pose_hurt(float phase, float t)
{
    return (Props3QuadPose){ .phase = phase, .head_pitch = -0.5f * SDL_sinf(SDL_PI_F * SDL_clamp(t, 0.0f, 1.0f)) };
}

Props3QuadPose props3_quad_pose_dead(float phase, float t)
{
    return (Props3QuadPose){ .phase = phase, .fall = SDL_clamp(t, 0.0f, 1.0f) };
}

Props3QuadPose props3_quad_pose_mix(const Props3QuadPose *a, const Props3QuadPose *b, float k)
{
    return (Props3QuadPose){
        .phase = a->phase + (b->phase - a->phase) * k,
        .stride = a->stride + (b->stride - a->stride) * k,
        .lunge = a->lunge + (b->lunge - a->lunge) * k,
        .fall = a->fall + (b->fall - a->fall) * k,
        .head_pitch = a->head_pitch + (b->head_pitch - a->head_pitch) * k,
    };
}

void props3_quadruped(Depth3 *d, const Frame3 *root, const Props3Quadruped *q, const Props3QuadPose *p)
{
    props3_quadruped_limbs(d, root, q, p, NULL);
}

void props3_quadruped_limbs(Depth3 *d, const Frame3 *root, const Props3Quadruped *q, const Props3QuadPose *p,
                            Props3QuadLimbs *out)
{
    const Beast b = { d, q, out };
    const float L = q->length, hy = q->height * 0.2f, hz = L * 0.5f, legs = q->height - hy * 2.0f;
    const float fall = SDL_clamp(p->fall, 0.0f, 1.0f), lunge = SDL_clamp(p->lunge, 0.0f, 1.0f);
    /* Lying on its side once fallen; lunging forward and down for a bite. */
    Frame3 f = frame3_turn(frame3_move(*root, vec3(0, hy * fall, 0)), 0, 0, fall * SDL_PI_F * 0.5f);
    const float bob = 0.03f * q->height * SDL_fabsf(SDL_sinf(p->phase)) * SDL_clamp(p->stride, 0.0f, 1.0f);
    const Frame3 body = frame3_turn(frame3_move(f, vec3(0, legs + hy + bob - 0.08f * q->height * lunge, L * 0.18f * lunge)),
                                    0.12f * lunge, 0, 0);
    if (d) shape_taper_in(d, &body, vec3(0, 0, 0), hy, L * 0.16f, hz, L * 0.13f, hz * 0.95f, beast_paint(&b, q->body));
    beast_box(&b, &body, vec3(0, -hy * 0.9f, 0), vec3(L * 0.11f, hy * 0.25f, hz * 0.8f), q->belly);
    beast_keep(&b, PROPS3_QUAD_BODY, &body);
    /* A trot: each leg swings with its diagonal partner (front left with back right). */
    const float k = SDL_clamp(p->stride, 0.0f, 1.0f) * (1.0f - fall * 0.7f);
    for (int i = 0; i < 4; i++) {
        const float side = (i & 1) ? 1.0f : -1.0f, front = (i & 2) ? 1.0f : -1.0f;
        const float ph = p->phase + ((side * front > 0.0f) ? 0.0f : SDL_PI_F);
        const float swing = 0.55f * k * SDL_sinf(ph) + fall * 0.6f * front;
        const float bend = front > 0.0f ? -0.5f * k * SDL_max(0.0f, SDL_cosf(ph)) : 0.5f * k * SDL_max(0.0f, SDL_cosf(ph));
        beast_leg(&b, &body, i, vec3(side * L * 0.12f, -hy * 0.5f, front * hz * 0.72f), legs + hy * 0.5f, swing, bend);
    }
    beast_head(&b, &body, p, hy, hz);
    /* The tail: three pieces from the rump, each swaying further with the gait. */
    Frame3 t = frame3_turn(frame3_move(body, vec3(0, hy * 0.6f, -hz)), -2.3f, 0, 0);
    for (int i = 0; i < 3; i++) {
        t = frame3_turn(t, 0.25f, 0.3f * SDL_sinf(p->phase * 0.5f + (float)i), 0);
        beast_box(&b, &t, vec3(0, L * 0.06f, 0), vec3(L * 0.03f * (1.0f - 0.25f * (float)i), L * 0.065f, L * 0.03f), q->body);
        beast_keep(&b, (Props3QuadLimb)(PROPS3_QUAD_TAIL_1 + i), &t);
        t = frame3_move(t, vec3(0, L * 0.12f, 0));
    }
}
