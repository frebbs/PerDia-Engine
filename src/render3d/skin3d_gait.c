/* =============================================================================
 * render3d/skin3d_gait.c: the walk, run, idle and sit of people and animals (see skin3d_gait.h)
 *
 * Each motion is a set of joint ANGLES (radians, about the figure's own
 * axes: x across it, y up), worked out from the phase with sines. Standing,
 * walking and running are mixed angle by angle by speed, then sitting over
 * them by 'sit', and only then are the angles turned into the pose's
 * quaternions. Every bone of these skeletons turns about x (a swing forward
 * or back), y (a twist) or z (out to the side), so mixing angles is exact
 * enough and much cheaper than blending three poses.
 *
 * THE SIGNS, once: a limb hanging DOWN swings forward by a turn of minus
 * the angle about x (swing()); a part pointing UP leans forward by plus the
 * angle (lean()). A knee bends by swinging the shin back; an elbow by
 * swinging the forearm forward.
 * ============================================================================= */
#include "render3d/skin3d_gait.h"

static const float TWO_PI = 6.28318530718f;

/* A smooth step from 0 at 'a' to 1 at 'b'. */
static float ramp(float a, float b, float x)
{
    const float t = SDL_clamp((x - a) / SDL_max(b - a, 1e-6f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static Skin3Quat swing(float forward) { return skin3_quat_axis(vec3(1.0f, 0.0f, 0.0f), -forward); }
static Skin3Quat lean(float forward) { return skin3_quat_axis(vec3(1.0f, 0.0f, 0.0f), forward); }
static Skin3Quat twist(float left) { return skin3_quat_axis(vec3(0.0f, 1.0f, 0.0f), left); }
static Skin3Quat roll(float out) { return skin3_quat_axis(vec3(0.0f, 0.0f, 1.0f), out); }

/* ---- Gaits --------------------------------------------------------------------------- */

Skin3Gait skin3_human_gait(const Skin3Body *body)
{
    const float h = SDL_clamp(body->height, 0.9f, 2.2f), age = SDL_clamp(body->age, 0.0f, 1.0f);
    const float old = ramp(0.65f, 1.0f, age);
    const float scale = SDL_sqrtf(h / 1.75f);
    Skin3Gait g;
    g.walk_speed = 1.35f * scale * (1.0f - 0.3f * old);
    g.run_speed = 3.4f * scale * (1.0f - 0.45f * old);
    g.walk_cycle = 0.82f * h * (1.0f - 0.2f * old);
    g.run_cycle = 1.5f * h * (1.0f - 0.3f * old);
    g.stoop = 0.28f * old;
    g.swing = 1.0f - 0.35f * old;
    g.species = -1;
    return g;
}

Skin3Gait skin3_beast_gait(const Skin3Beast *beast)
{
    /* Walking and trotting speeds (m/s) and cycles a second, for the usual animal of each species. */
    static const float SPEEDS[SKIN3_SPECIES_COUNT][4] = {
        { 1.1f, 3.4f, 1.6f, 2.6f }, { 0.6f, 2.2f, 1.8f, 3.0f }, { 1.7f, 4.2f, 0.95f, 1.5f }, { 1.3f, 4.0f, 1.2f, 2.0f },
    };
    const int s = SDL_clamp((int)beast->species, 0, SKIN3_SPECIES_COUNT - 1);
    const float scale = SDL_sqrtf(SDL_clamp(beast->size, 0.5f, 1.6f) * SDL_clamp(beast->legs, 0.6f, 1.4f));
    Skin3Gait g;
    g.walk_speed = SPEEDS[s][0] * scale;
    g.run_speed = SPEEDS[s][1] * scale;
    g.walk_cycle = g.walk_speed / SPEEDS[s][2];
    g.run_cycle = g.run_speed / SPEEDS[s][3];
    g.stoop = 0.0f;
    g.swing = 1.0f;
    g.species = s;
    return g;
}

void skin3_gait_mix(const Skin3Gait *gait, float speed, float *walk, float *run)
{
    const float moving = ramp(0.03f, 0.5f * gait->walk_speed, speed);
    const float r = ramp(1.1f * gait->walk_speed, 0.85f * gait->run_speed, speed);
    *walk = moving * (1.0f - r);
    *run = moving * r;
}

float skin3_gait_advance(const Skin3Gait *gait, float phase, float speed, float dt)
{
    float walk, run;
    skin3_gait_mix(gait, speed, &walk, &run);
    const float t = walk + run > 0.0f ? run / (walk + run) : 0.0f;
    const float cycle = SDL_max(gait->walk_cycle + (gait->run_cycle - gait->walk_cycle) * t, 0.05f);
    float p = phase + SDL_max(speed, 0.0f) * dt / cycle;
    p -= SDL_floorf(p);   /* kept in 0 .. 1 */
    return p;
}

/* ---- A person ------------------------------------------------------------------------- */

/* A person's joint angles (all floats: mixed as an array of them). [0] left, [1] right. */
typedef struct HumanAngles {
    float thigh[2], knee[2], foot[2], arm[2], elbow[2], arm_out[2];
    float hips_twist, chest_twist, spine_lean, chest_lean, neck_lean, neck_twist, head_twist;
    float lift, forward;   /* the root's move up and forward, metres */
} HumanAngles;

enum { HUMAN_ANGLES = (int)(sizeof(HumanAngles) / sizeof(float)) };   /* how many floats: the struct's bytes over one's */

/* a += b * t, angle by angle (the structs hold floats only). */
static void add_scaled(float *a, const float *b, float t, int n)
{
    for (int i = 0; i < n; i++) a[i] += b[i] * t;
}

/* a = a + (b - a) * t. */
static void mix_into(float *a, const float *b, float t, int n)
{
    for (int i = 0; i < n; i++) a[i] += (b[i] - a[i]) * t;
}

static void human_idle(const Skin3Gait *g, const Skin3Motion *m, HumanAngles *a)
{
    SDL_memset(a, 0, sizeof *a);
    const float breath = SDL_sinf(m->time * 1.7f);
    for (int s = 0; s < 2; s++) {
        a->arm_out[s] = 0.06f + 0.01f * breath;
        a->elbow[s] = 0.12f;
        a->knee[s] = 0.02f;
    }
    a->spine_lean = g->stoop;
    a->chest_lean = 0.5f * g->stoop + 0.012f * breath;
    a->neck_lean = -1.1f * g->stoop;
    const float wander = 0.25f * SDL_sinf(m->time * 0.37f) + 0.1f * SDL_sinf(m->time * 0.83f + 1.0f);
    a->neck_twist = 0.4f * (m->look + wander);
    a->head_twist = 0.6f * (m->look + wander);
}

/* Walking ('run' false) or running at phase 'p'; 'leg': the legs' length, 'h': the height. */
static void human_stride(const Skin3Gait *g, float p, bool run, float leg, float h, HumanAngles *a)
{
    SDL_memset(a, 0, sizeof *a);
    const float s = SDL_sinf(TWO_PI * p), c = SDL_cosf(TWO_PI * p);
    const float step = 0.5f * (run ? g->run_cycle : g->walk_cycle);
    const float reach = SDL_asinf(SDL_clamp(step / (2.0f * SDL_max(leg, 0.1f)), 0.0f, run ? 0.8f : 0.6f)) * g->swing;
    for (int i = 0; i < 2; i++) {
        const float side = i == 0 ? 1.0f : -1.0f;   /* the right leg is half a cycle behind the left */
        const float u = side * s, v = side * c;    /* this leg's sine and cosine */
        if (run) {
            a->thigh[i] = reach * (u > 0.0f ? 1.15f : 0.7f) * u;
            a->knee[i] = 0.35f + 1.3f * SDL_max(v, 0.0f) + 0.25f * SDL_max(-u, 0.0f);
            a->arm[i] = -0.9f * reach * u;
            a->elbow[i] = 1.4f;
        } else {
            a->thigh[i] = reach * u;
            a->knee[i] = 0.06f + 0.6f * SDL_max(v, 0.0f) * SDL_max(v, 0.0f);
            a->arm[i] = -0.55f * reach * u;
            a->elbow[i] = 0.18f + 0.12f * SDL_max(-u, 0.0f);
        }
        a->foot[i] = -(a->thigh[i] - a->knee[i]) * 0.8f + (run ? 0.0f : 0.25f * SDL_max(-u, 0.0f) * SDL_max(-v, 0.0f));
        a->arm_out[i] = run ? 0.12f : 0.05f;
    }
    a->hips_twist = -(run ? 0.12f : 0.08f) * s;
    a->chest_twist = (run ? 0.2f : 0.14f) * s;
    a->spine_lean = g->stoop + (run ? 0.16f : 0.03f);
    a->chest_lean = 0.5f * g->stoop + (run ? 0.05f : 0.0f);
    a->neck_lean = -1.1f * g->stoop - (run ? 0.15f : 0.03f);
    a->lift = run ? 0.025f * h * (c * c - 0.5f) : 0.012f * h * (0.5f - s * s);
}

static void human_sit(const Skin3Gait *g, float hip_y, float knee_y, HumanAngles *a)
{
    SDL_memset(a, 0, sizeof *a);
    for (int s = 0; s < 2; s++) {
        a->thigh[s] = 1.5f;
        a->knee[s] = 1.5f;
        a->foot[s] = 0.0f;
        a->arm[s] = 0.35f;
        a->elbow[s] = 1.0f;
        a->arm_out[s] = 0.1f;
    }
    a->spine_lean = 0.5f * g->stoop - 0.05f;
    a->neck_lean = -0.5f * g->stoop;
    a->lift = knee_y - hip_y;   /* the hips down to the seat, at knee height */
}

static void human_to_pose(const HumanAngles *a, Skin3Pose *out)
{
    out->turn[SKIN3_HUMAN_HIPS] = twist(a->hips_twist);
    out->turn[SKIN3_HUMAN_SPINE] = lean(a->spine_lean);
    out->turn[SKIN3_HUMAN_CHEST] = skin3_quat_mul(lean(a->chest_lean), twist(a->chest_twist));
    out->turn[SKIN3_HUMAN_NECK] = skin3_quat_mul(lean(a->neck_lean), twist(a->neck_twist));
    out->turn[SKIN3_HUMAN_HEAD] = twist(a->head_twist);
    for (int s = 0; s < 2; s++) {
        const int arm = s == 0 ? SKIN3_HUMAN_L_ARM : SKIN3_HUMAN_R_ARM;
        const int thigh = s == 0 ? SKIN3_HUMAN_L_THIGH : SKIN3_HUMAN_R_THIGH;
        const float out_way = s == 0 ? 1.0f : -1.0f;   /* +z turns the left arm out, -z the right */
        out->turn[arm] = skin3_quat_mul(roll(out_way * a->arm_out[s]), swing(a->arm[s]));
        out->turn[arm + 1] = swing(a->elbow[s]);
        out->turn[thigh] = swing(a->thigh[s]);
        out->turn[thigh + 1] = swing(-a->knee[s]);
        out->turn[thigh + 2] = swing(a->foot[s]);
    }
    out->shift = vec3(0.0f, a->lift, a->forward);
}

void skin3_human_pose(const Skin3Skeleton *skel, const Skin3Gait *gait, const Skin3Motion *motion, Skin3Pose *out)
{
    skin3_pose_bind(out, skel);
    if (skel->count < SKIN3_HUMAN_BONES) return;   /* not a person's skeleton: the bind pose */
    const float hip_y = skel->bones[SKIN3_HUMAN_L_THIGH].joint.y, knee_y = skel->bones[SKIN3_HUMAN_L_SHIN].joint.y;
    const float leg = hip_y - skel->bones[SKIN3_HUMAN_L_FOOT].joint.y;
    const float h = skel->bones[SKIN3_HUMAN_HEAD].joint.y * 1.12f;
    float walk, run;
    skin3_gait_mix(gait, motion->speed, &walk, &run);
    HumanAngles a, part;
    human_idle(gait, motion, &a);
    const float still = 1.0f - walk - run;
    float *af = (float *)(void *)&a;   /* the struct as its floats (it holds nothing else) */
    for (int i = 0; i < HUMAN_ANGLES; i++) af[i] *= still;
    if (walk > 0.0f) {
        human_stride(gait, motion->phase, false, leg, h, &part);
        add_scaled(af, (const float *)(const void *)&part, walk, HUMAN_ANGLES);
    }
    if (run > 0.0f) {
        human_stride(gait, motion->phase, true, leg, h, &part);
        add_scaled(af, (const float *)(const void *)&part, run, HUMAN_ANGLES);
    }
    a.neck_twist += 0.4f * motion->look * (1.0f - still);   /* looking about while walking too */
    a.head_twist += 0.6f * motion->look * (1.0f - still);
    const float sit = SDL_clamp(motion->sit, 0.0f, 1.0f);
    if (sit > 0.0f) {
        human_sit(gait, hip_y, knee_y, &part);
        part.neck_twist = a.neck_twist;
        part.head_twist = a.head_twist;
        mix_into(af, (const float *)(const void *)&part, sit, HUMAN_ANGLES);
    }
    human_to_pose(&a, out);
}

/* ---- An animal -------------------------------------------------------------------------- */

/* An animal's joint angles; legs FL, FR, HL, HR. */
typedef struct BeastAngles {
    float upper[4], lower[4], foot[4];
    float pelvis_lean, chest_lean, chest_twist, neck_lean, neck_twist, head_lean, tail_lift, tail_twist, tip_twist;
    float lift;
} BeastAngles;

enum { BEAST_ANGLES = (int)(sizeof(BeastAngles) / sizeof(float)) };

static void beast_idle(const Skin3Gait *g, const Skin3Motion *m, BeastAngles *a)
{
    SDL_memset(a, 0, sizeof *a);
    const float breath = SDL_sinf(m->time * 2.2f);
    a->chest_lean = 0.01f * breath;
    a->neck_twist = 0.5f * (m->look + 0.3f * SDL_sinf(m->time * 0.41f));
    a->head_lean = 0.08f * SDL_sinf(m->time * 0.29f + 2.0f);
    const float wag = g->species == SKIN3_DOG ? SDL_sinf(m->time * 9.0f) * 0.45f : SDL_sinf(m->time * 1.3f) * 0.25f;
    a->tail_twist = wag;
    a->tip_twist = 0.6f * wag;
}

/* A walk (four beats: hind left, fore left, hind right, fore right) or a trot (diagonal pairs). */
static void beast_stride(const Skin3Gait *g, float p, bool run, float leg, BeastAngles *a)
{
    SDL_memset(a, 0, sizeof *a);
    static const float WALK[4] = { 0.25f, 0.75f, 0.0f, 0.5f }, TROT[4] = { 0.0f, 0.5f, 0.5f, 0.0f };
    const float step = 0.5f * (run ? g->run_cycle : g->walk_cycle);
    const float reach = SDL_asinf(SDL_clamp(step / (2.0f * SDL_max(leg, 0.05f)), 0.0f, run ? 0.7f : 0.5f));
    for (int i = 0; i < 4; i++) {
        const float q = p + (run ? TROT[i] : WALK[i]);
        const float u = SDL_sinf(TWO_PI * q), v = SDL_cosf(TWO_PI * q);
        const float up = SDL_max(v, 0.0f) * (run ? 1.3f : 0.8f);   /* the foot off the ground while it swings forward */
        if (i < 2) {   /* a front leg folds at the wrist */
            a->upper[i] = reach * u + 0.2f * up;
            a->lower[i] = 0.25f * up;
            a->foot[i] = -1.1f * up;
        } else {       /* a hind leg folds at the stifle and the hock */
            a->upper[i] = reach * u + 0.25f * up;
            a->lower[i] = -0.55f * up;
            a->foot[i] = 0.6f * up;
        }
    }
    const float s2 = SDL_sinf(2.0f * TWO_PI * p);
    a->lift = (run ? 0.04f : 0.015f) * leg * s2;
    a->neck_lean = (g->species == SKIN3_HORSE ? 0.08f : 0.03f) * s2;   /* a nod with each step */
    a->chest_twist = 0.04f * SDL_sinf(TWO_PI * p);
    a->tail_lift = run ? 0.25f : 0.0f;
    a->tail_twist = 0.12f * SDL_sinf(TWO_PI * p);
}

static void beast_sit(const Skin3Gait *g, float body_y, BeastAngles *a)
{
    SDL_memset(a, 0, sizeof *a);
    if (g->species == SKIN3_HORSE || g->species == SKIN3_DEER) {   /* grazing: the head down to the grass */
        a->neck_lean = 1.05f;
        a->head_lean = 0.35f;
        for (int i = 0; i < 2; i++) a->upper[i] = -0.08f;
        return;
    }
    const float tilt = 0.6f;   /* the body tipped up at the front, the haunches on the ground */
    a->pelvis_lean = -tilt;
    for (int i = 0; i < 2; i++) a->upper[i] = -tilt;   /* the front legs kept upright */
    for (int i = 2; i < 4; i++) {
        a->upper[i] = 1.25f - tilt;
        a->lower[i] = -2.1f;
        a->foot[i] = 1.25f;
    }
    a->neck_lean = -tilt * 0.8f;
    a->lift = -0.42f * body_y;
}

static void beast_to_pose(const BeastAngles *a, Skin3Pose *out)
{
    /* The root (the pelvis) tips by a lean about x: a negative lean raises the chest. */
    out->turn[SKIN3_BEAST_PELVIS] = skin3_quat_axis(vec3(1.0f, 0.0f, 0.0f), a->pelvis_lean);
    out->turn[SKIN3_BEAST_CHEST] = skin3_quat_mul(twist(a->chest_twist), skin3_quat_axis(vec3(1.0f, 0.0f, 0.0f), a->chest_lean));
    out->turn[SKIN3_BEAST_NECK] = skin3_quat_mul(twist(a->neck_twist), skin3_quat_axis(vec3(1.0f, 0.0f, 0.0f), a->neck_lean));
    out->turn[SKIN3_BEAST_HEAD] = skin3_quat_axis(vec3(1.0f, 0.0f, 0.0f), a->head_lean);
    out->turn[SKIN3_BEAST_TAIL] = skin3_quat_mul(twist(a->tail_twist), skin3_quat_axis(vec3(1.0f, 0.0f, 0.0f), -a->tail_lift));
    out->turn[SKIN3_BEAST_TAIL_TIP] = twist(a->tip_twist);
    for (int i = 0; i < 4; i++) {
        const int upper = SKIN3_BEAST_FL_UPPER + 3 * i;
        out->turn[upper] = swing(a->upper[i]);
        out->turn[upper + 1] = swing(a->lower[i]);
        out->turn[upper + 2] = swing(a->foot[i]);
    }
    out->shift = vec3(0.0f, a->lift, 0.0f);
}

void skin3_beast_pose(const Skin3Skeleton *skel, const Skin3Gait *gait, const Skin3Motion *motion, Skin3Pose *out)
{
    skin3_pose_bind(out, skel);
    if (skel->count < SKIN3_BEAST_BONES) return;   /* not an animal's skeleton: the bind pose */
    const float leg = skel->bones[SKIN3_BEAST_FL_UPPER].joint.y, body_y = skel->bones[SKIN3_BEAST_PELVIS].joint.y;
    float walk, run;
    skin3_gait_mix(gait, motion->speed, &walk, &run);
    BeastAngles a, part;
    beast_idle(gait, motion, &a);
    float *af = (float *)(void *)&a;   /* the struct as its floats */
    const float still = 1.0f - walk - run;
    for (int i = 0; i < BEAST_ANGLES; i++) af[i] *= still;
    if (walk > 0.0f) {
        beast_stride(gait, motion->phase, false, leg, &part);
        add_scaled(af, (const float *)(const void *)&part, walk, BEAST_ANGLES);
    }
    if (run > 0.0f) {
        beast_stride(gait, motion->phase, true, leg, &part);
        add_scaled(af, (const float *)(const void *)&part, run, BEAST_ANGLES);
    }
    const float sit = SDL_clamp(motion->sit, 0.0f, 1.0f);
    if (sit > 0.0f) {
        beast_sit(gait, body_y, &part);
        part.tail_twist = a.tail_twist;
        part.tip_twist = a.tip_twist;
        part.neck_twist += a.neck_twist;
        mix_into(af, (const float *)(const void *)&part, sit, BEAST_ANGLES);
    }
    beast_to_pose(&a, out);
}
