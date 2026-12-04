/* =============================================================================
 * render3d/mech3d_strider.c: the heavy STRIDER (see render3d/mech3d.h)
 *
 * A long armoured hull carried high on four legs, a head on a neck slung
 * under its bow with two cannons under the chin. What makes its shape: the
 * KNEES STAND ABOVE THE HULL. A leg's upper bone is short and its lower
 * bone long, much longer together than the way from hip to foot, and the
 * knee bends OUT: so the upper bone rises up and out from the hip to a
 * knee over the deck, and the lower drops nearly straight to the ground (a
 * harvestman's legs). It walks a slow four-beat crawl: one foot in the air
 * at a time (duty above three quarters), each a quarter of a cycle after
 * the last, so it never lurches.
 *
 * Sizes are metres at scale 1: about 5.8 m to the knees. A game sets
 * look.scale for a smaller or a vaster one. Two halves, as every rig: the
 * frames (pure), then the drawing of each part in its frame.
 * ============================================================================= */
#include "render3d/mech3d_parts.h"

#include <SDL3/SDL.h>

/* Where things sit, in metres at scale 1 (the frames and the drawing agree on them). */
static const float STRIKE_LUNGE = 0.25f;   /* a blow throws the hull this far forward, metres, and tips it this much, radians */
static const float STRIKE_LEAN  = 0.08f;
static const float HULL_HALF   = 0.55f;    /* half the hull's height */
static const float FOOT_SCALE  = 1.4f;     /* the feet are drawn this much larger than their own numbers */
static const float NECK_LEN    = 1.15f;    /* from the hull's bow down to the head, in the neck's own numbers */
static const float NECK_SCALE  = 1.3f;     /* the neck is drawn this much larger than its own numbers ... */
static const float HEAD_SCALE  = 1.25f;    /* ... and the head this much larger again */
static const float NECK_PITCH  = 0.45f;    /* radians the neck hangs below level */
static const float ANKLE_UP    = 0.5f;     /* the ankle's joint above the ground, in the foot's own numbers */
static const float CANNON_OUT  = 0.22f;    /* a chin cannon, from the head's middle ... */
static const float CANNON_DOWN = 0.28f;    /* ... below its origin ... */
static const float CANNON_FROM = 0.5f;     /* ... leaving the pod here ... */
static const float CANNON_LEN  = 0.65f;    /* ... and this long */

Mech3Strider mech3_strider_default(void)
{
    Mech3Strider s = { .look = mech3_look_default(), .ride = 3.4f, .length = 4.2f, .width = 2.0f, .upper = 2.2f, .lower = 5.0f,
                       .reach = 1.2f, .cycle = 5.0f, .step_height = 0.9f, .duty = 0.78f, .aim_yaw_max = 1.0f, .aim_pitch_max = 0.6f };
    s.look.armour = (Paint){ { 0.50f, 0.52f, 0.50f, 1 }, 0 };
    s.look.accent = (Paint){ { 0.62f, 0.10f, 0.08f, 1 }, 0 };
    s.look.eye = (Paint){ { 1.00f, 0.14f, 0.10f, 1 }, 3.0f };
    return s;
}

/* The head's turning point for a standing rig, in the root's coordinates (before the scale). */
static Vec3 strider_head_at(const Mech3Strider *s)
{
    const float reach = NECK_LEN * NECK_SCALE;
    return vec3(0, s->ride + HULL_HALF - 0.15f - reach * SDL_sinf(NECK_PITCH), s->length * 0.5f - 0.2f + reach * SDL_cosf(NECK_PITCH));
}

void mech3_strider_aim(const Frame3 *root, const Mech3Strider *s, Mech3Pose *pose, Vec3 target)
{
    const Frame3 scaled = { root->o, root->x, root->y, root->z, root->s * mech3i_scale(&s->look) };
    float yaw, pitch;
    mech3_aim_angles(root, frame3_point(&scaled, strider_head_at(s)), target, &yaw, &pitch);
    pose->aim_yaw = SDL_clamp(yaw, -s->aim_yaw_max, s->aim_yaw_max);
    pose->aim_pitch = SDL_clamp(pitch, -s->aim_pitch_max, s->aim_pitch_max);
}

/* Leg i's three frames: 0 front left, 1 front right, 2 back left, 3 back right. */
static void strider_leg(const Frame3 *r, const Frame3 *hull, const Mech3Strider *s, const Mech3Pose *pose, int i, Mech3Frames *out)
{
    /* A lateral-sequence crawl: back left, front left, back right, front right, a quarter of a cycle apart. */
    static const float OFFSET[MECH3_STRIDER_LEGS] = { 1.5708f, 4.7124f, 0.0f, 3.1416f };
    const float sx = i % 2 ? 1.0f : -1.0f, sz = i < 2 ? 1.0f : -1.0f, st = pose->stride * (1.0f - pose->dead);
    const Mech3Step step = mech3_gait_step(pose->phase, OFFSET[i], s->duty);
    const float travel = s->cycle * SDL_clamp(s->duty, 0.1f, 0.9f) * st;
    const Vec3 hip = frame3_point(hull, vec3(sx * (s->width * 0.5f - 0.05f), -0.05f, sz * (s->length * 0.5f - 0.55f)));
    const Vec3 pad = vec3(sx * (s->width * 0.5f + s->reach), step.lift * s->step_height * st, sz * (s->length * 0.5f + 0.3f) + step.along * travel);
    const Vec3 ankle_want = frame3_point(r, vec3(pad.x, pad.y + ANKLE_UP * FOOT_SCALE, pad.z));
    const Vec3 bend = vec3_add(vec3_scale(r->x, sx), vec3_scale(r->y, 0.3f));   /* out: the knee then rises over the hull */
    const Mech3Leg leg = mech3_ik2(hip, ankle_want, s->upper * r->s, s->lower * r->s, bend);
    const Vec3 hint = vec3_scale(r->z, -sx);
    const int at = MECH3_STRIDER_LEG + 3 * i;
    out->f[at] = mech3i_bone(hip, leg.knee, hint, r->s);
    out->f[at + 1] = mech3i_bone(leg.knee, leg.foot, hint, r->s);
    /* The foot under the ankle the leg really reached, its toes turned out, hanging a little while it swings. */
    Frame3 foot = frame3_scaled(*r, FOOT_SCALE);
    foot.o = vec3_sub(leg.foot, vec3_scale(r->y, ANKLE_UP * foot.s));
    out->f[at + 2] = frame3_turn(foot, 0.3f * step.lift * st, sx * (sz > 0.0f ? 0.5f : 2.6f), 0.0f);
}

void mech3_strider_frames(const Frame3 *root, const Mech3Strider *s, const Mech3Pose *pose, Mech3Frames *out)
{
    SDL_memset(out, 0, sizeof *out);
    Frame3 r = *root;
    r.s = root->s * mech3i_scale(&s->look);
    const float k = SDL_clamp(pose->dead, 0.0f, 1.0f), alive = 1.0f - k, fl = pose->flinch, st = pose->stride * alive;
    /* The hull: a slow heave as the feet change, a shudder when hit; dead, it settles low on its folded legs. */
    const float up = s->ride + HULL_HALF + 0.05f * SDL_sinf(2.0f * pose->phase) * st - 0.25f * fl - (s->ride - 0.9f) * k;
    const Frame3 hull = frame3_turn(frame3_move(r, vec3(0, up, -0.15f * fl + STRIKE_LUNGE * pose->strike * alive)),
                                    0.02f * SDL_sinf(pose->phase) * st - 0.06f * fl + 0.18f * k + STRIKE_LEAN * pose->strike * alive, 0.0f,
                                    0.025f * SDL_cosf(pose->phase) * st + 0.12f * k);
    /* The neck hangs forward and down from the bow and takes a third of the aim's turn; the head levels itself
     * again and takes the rest, with all of the pitch. It kicks back as the cannons fire. */
    const Frame3 neck = frame3_scaled(frame3_turn(frame3_move(hull, vec3(0, -0.15f, s->length * 0.5f - 0.2f)), NECK_PITCH - 0.15f * fl + 0.15f * k,
                                                  0.35f * pose->aim_yaw * alive, 0.0f), NECK_SCALE);
    const Frame3 head = frame3_scaled(frame3_turn(frame3_move(neck, vec3(0, 0, NECK_LEN - 0.12f * pose->fire)),
                                                  -NECK_PITCH - pose->aim_pitch * alive + 0.5f * k, 0.65f * pose->aim_yaw * alive, 0.0f), HEAD_SCALE);
    out->f[MECH3_STRIDER_HULL] = hull;
    out->f[MECH3_STRIDER_NECK] = neck;
    out->f[MECH3_STRIDER_HEAD] = head;
    for (int i = 0; i < MECH3_STRIDER_LEGS; i++) strider_leg(&r, &hull, s, pose, i, out);
    out->count = MECH3_STRIDER_PARTS;
    out->muzzle[0] = frame3_point(&head, vec3(-CANNON_OUT, -CANNON_DOWN, CANNON_FROM + CANNON_LEN));
    out->muzzle[1] = frame3_point(&head, vec3(CANNON_OUT, -CANNON_DOWN, CANNON_FROM + CANNON_LEN));
    out->muzzles = 2;
    out->eye = frame3_point(&head, vec3(0, 0.07f, 0.9f));
    out->aim = head.z;
    out->centre = hull.o;
    out->fire = pose->fire;
    out->power = alive;
    out->spin = pose->spin;
    out->stride = st;
}

/* ---- The drawing ------------------------------------------------------------------- */

/* The hull's armour: the body, the plate over its bow, the deck house, the skirts along its sides. */
static void draw_hull(Mech3Draw *m, const Mech3Strider *s)
{
    Depth3 *d = m->d;
    const float hw = s->width * 0.5f, hl = s->length * 0.5f, hh = HULL_HALF;
    shape_chamfer_box_in(d, m->part, vec3(0, 0, 0), vec3(hw, hh, hl), 0.12f, mech3i_armour(m, 1.0f));
    const Vec3 bow[8] = { vec3(-hw * 0.84f, -hh, hl - 0.05f),  vec3(hw * 0.84f, -hh, hl - 0.05f),  vec3(-hw * 0.6f, hh * 0.9f, hl - 0.05f), vec3(hw * 0.6f, hh * 0.9f, hl - 0.05f),
                          vec3(-hw * 0.7f, -hh * 0.8f, hl + 0.5f), vec3(hw * 0.7f, -hh * 0.8f, hl + 0.5f), vec3(-hw * 0.5f, hh * 0.7f, hl + 0.12f), vec3(hw * 0.5f, hh * 0.7f, hl + 0.12f) };
    shape_block_in(d, m->part, bow, mech3i_armour(m, 0.9f));
    /* The deck house: a hump over its back, its front a long slope with a strip of lit windows at the top. */
    const Vec3 house[8] = { vec3(-hw * 0.72f, hh, -hl * 0.9f),          vec3(hw * 0.72f, hh, -hl * 0.9f),          vec3(-hw * 0.46f, hh + 0.95f, -hl * 0.74f), vec3(hw * 0.46f, hh + 0.95f, -hl * 0.74f),
                            vec3(-hw * 0.72f, hh, hl * 0.5f),           vec3(hw * 0.72f, hh, hl * 0.5f),           vec3(-hw * 0.46f, hh + 0.95f, -hl * 0.1f),  vec3(hw * 0.46f, hh + 0.95f, -hl * 0.1f) };
    shape_block_in(d, m->part, house, mech3i_armour(m, 0.86f));
    shape_box_in(d, m->part, vec3(0, hh + 0.84f, -hl * 0.1f + 0.1f), vec3(hw * 0.36f, 0.05f, 0.03f), mech3i_lit(m, m->look->eye, 0.45f));   /* its windows */
    shape_chamfer_box_in(d, m->part, vec3(0, hh + 1.0f, -hl * 0.42f), vec3(hw * 0.3f, 0.07f, hl * 0.26f), 0.03f, mech3i_armour(m, 0.74f));
    for (int side = -1; side <= 1; side += 2) {
        const float sx = (float)side;
        shape_chamfer_box_in(d, m->part, vec3(sx * (hw + 0.06f), -0.08f, 0.0f), vec3(0.06f, 0.3f, hl * 0.52f), 0.03f, mech3i_armour(m, 0.92f));
        shape_box_in(d, m->part, vec3(sx * (hw + 0.122f), 0.08f, 0.0f), vec3(0.004f, 0.05f, hl * 0.48f), mech3i_accent(m));
        /* An exhaust stack each side, raked back. */
        shape_tube_in(d, m->part, vec3(sx * hw * 0.5f, hh + 0.5f, -hl * 0.78f), vec3(sx * hw * 0.6f, hh + 1.75f, -hl * 1.02f), 0.17f, 0.13f, 6, mech3i_metal(m, 1.8f));
        shape_tube_in(d, m->part, vec3(sx * hw * 0.6f, hh + 1.75f, -hl * 1.02f), vec3(sx * hw * 0.601f, hh + 1.76f, -hl * 1.022f), 0.1f, 0.1f, 6, mech3i_dark(m));
    }
    mech3i_vent(m, vec3(0, 0.05f, -hl), hw * 0.6f, 0.2f, 5, -1.0f);
    /* A mast: its side and height from the seed. */
    const float side = mech3i_rand(m->look, 1) < 0.5f ? -1.0f : 1.0f, tall = 1.0f + 0.8f * mech3i_rand(m->look, 2);
    shape_tube_in(d, m->part, vec3(side * hw * 0.3f, hh + 1.0f, -hl * 0.3f), vec3(side * hw * 0.34f, hh + 1.0f + tall, -hl * 0.37f), 0.03f, 0.012f, 4, mech3i_metal(m, 3.0f));
    shape_box_in(d, m->part, vec3(side * hw * 0.34f, hh + 1.0f + tall, -hl * 0.37f), vec3(0.03f, 0.03f, 0.03f), mech3i_lit(m, m->look->eye, 0.8f));
}

/* Under the hull: the keel with its glowing core, and the four hip housings. */
static void draw_hull_frame(Mech3Draw *m, const Mech3Strider *s)
{
    Depth3 *d = m->d;
    const float hw = s->width * 0.5f, hl = s->length * 0.5f, hh = HULL_HALF;
    const Vec3 keel[8] = { vec3(-hw * 0.3f, -hh - 0.3f, -hl * 0.4f), vec3(hw * 0.3f, -hh - 0.3f, -hl * 0.4f), vec3(-hw * 0.6f, -hh, -hl * 0.7f), vec3(hw * 0.6f, -hh, -hl * 0.7f),
                           vec3(-hw * 0.3f, -hh - 0.3f, hl * 0.4f),  vec3(hw * 0.3f, -hh - 0.3f, hl * 0.4f),  vec3(-hw * 0.6f, -hh, hl * 0.7f),  vec3(hw * 0.6f, -hh, hl * 0.7f) };
    shape_block_in(d, m->part, keel, mech3i_metal(m, 1.4f));
    shape_box_in(d, m->part, vec3(0, -hh - 0.305f, 0), vec3(hw * 0.2f, 0.006f, hl * 0.3f), mech3i_lit(m, m->look->eye, 0.7f));
    for (int i = 0; i < MECH3_STRIDER_LEGS; i++) {
        const float sx = i % 2 ? 1.0f : -1.0f, x = sx * (hw - 0.05f), z = (i < 2 ? 1.0f : -1.0f) * (hl - 0.55f);
        shape_tube_in(d, m->part, vec3(x - sx * 0.3f, -0.05f, z), vec3(x + sx * 0.22f, -0.05f, z), 0.46f, 0.4f, 8, mech3i_metal(m, 1.5f));
        shape_tube_in(d, m->part, vec3(x + sx * 0.22f, -0.05f, z), vec3(x + sx * 0.26f, -0.05f, z), 0.24f, 0.24f, 6, mech3i_accent(m));
        /* A shoulder plate over the hip, standing out from the hull. */
        const Frame3 over = frame3_turn(frame3_move(*m->part, vec3(x + sx * 0.05f, 0.42f, z)), 0.0f, 0.0f, sx * 0.35f);
        shape_chamfer_box_in(d, &over, vec3(0, 0, 0), vec3(0.5f, 0.09f, 0.62f), 0.04f, mech3i_armour(m, 0.94f));
    }
}

/* The neck: a tube along its frame's z with three armoured collars and a piston each side. */
static void draw_neck(Mech3Draw *m)
{
    Depth3 *d = m->d;
    shape_tube_in(d, m->part, vec3(0, 0, -0.1f), vec3(0, 0, NECK_LEN), 0.24f, 0.2f, 8, mech3i_metal(m, 1.3f));
    for (int i = 0; i < 3; i++) {
        const float z = 0.12f + 0.36f * (float)i;
        shape_tube_in(d, m->part, vec3(0, 0, z), vec3(0, 0, z + 0.14f), 0.31f - 0.02f * (float)i, 0.29f - 0.02f * (float)i, 8, mech3i_armour(m, 0.85f));
    }
    for (int s = -1; s <= 1; s += 2) mech3i_piston(m, vec3((float)s * 0.2f, 0.24f, -0.05f), vec3((float)s * 0.16f, 0.2f, NECK_LEN - 0.1f), 0.05f);
}

/* The head: a wedge of a skull under a brow, a slit of an eye across its face, the cannons' pod under its chin. */
static void draw_head(Mech3Draw *m)
{
    Depth3 *d = m->d;
    const Vec3 skull[8] = { vec3(-0.42f, -0.22f, -0.15f), vec3(0.42f, -0.22f, -0.15f), vec3(-0.38f, 0.3f, -0.15f), vec3(0.38f, 0.3f, -0.15f),
                            vec3(-0.26f, -0.1f, 0.88f),   vec3(0.26f, -0.1f, 0.88f),   vec3(-0.24f, 0.18f, 0.8f),  vec3(0.24f, 0.18f, 0.8f) };
    shape_block_in(d, m->part, skull, mech3i_armour(m, 1.0f));
    const Frame3 brow = frame3_turn(frame3_move(*m->part, vec3(0, 0.27f, 0.4f)), 0.12f, 0.0f, 0.0f);
    shape_chamfer_box_in(d, &brow, vec3(0, 0, 0.08f), vec3(0.37f, 0.05f, 0.42f), 0.025f, mech3i_armour(m, 0.8f));
    /* The face leans back a little: the slit is drawn in its plane. */
    const Frame3 face = frame3_turn(frame3_move(*m->part, vec3(0, 0.04f, 0.84f)), -0.28f, 0.0f, 0.0f);
    shape_box_in(d, &face, vec3(0, 0.02f, 0.012f), vec3(0.23f, 0.085f, 0.012f), mech3i_dark(m));
    shape_box_in(d, &face, vec3(0, 0.03f, 0.026f), vec3(0.19f, 0.03f, 0.006f), mech3i_lit(m, m->look->eye, 1.2f));
    for (int s = -1; s <= 1; s += 2) {
        const float sx = (float)s;
        shape_box_in(d, m->part, vec3(sx * 0.43f, 0.02f, 0.1f), vec3(0.012f, 0.13f, 0.22f), mech3i_accent(m));   /* a cheek fin */
        (void)mech3i_barrel(m, vec3(sx * CANNON_OUT, -CANNON_DOWN, CANNON_FROM), CANNON_LEN, 0.055f);
    }
    shape_chamfer_box_in(d, m->part, vec3(0, -CANNON_DOWN - 0.01f, 0.3f), vec3(0.32f, 0.1f, 0.32f), 0.03f, mech3i_metal(m, 1.5f));
}

/* A leg's upper bone: a beam from the hip up to the knee, armour along its top, a ram under it, the knee's drum. */
static void draw_upper(Mech3Draw *m, float len)
{
    shape_tube_in(m->d, m->part, vec3(0, 0, 0), vec3(0, -len, 0), 0.28f, 0.22f, 6, mech3i_metal(m, 1.2f));
    const Vec3 plate[8] = { vec3(-0.24f, -len * 0.9f, 0.1f),  vec3(0.24f, -len * 0.9f, 0.1f),  vec3(-0.34f, -0.25f, 0.1f),  vec3(0.34f, -0.25f, 0.1f),
                            vec3(-0.19f, -len * 0.9f, 0.38f), vec3(0.19f, -len * 0.9f, 0.38f), vec3(-0.29f, -0.25f, 0.52f), vec3(0.29f, -0.25f, 0.52f) };
    shape_block_in(m->d, m->part, plate, mech3i_armour(m, 1.0f));
    shape_box_in(m->d, m->part, vec3(0, -len * 0.45f, 0.455f), vec3(0.23f, 0.04f, 0.008f), mech3i_armour(m, 0.7f));
    shape_box_in(m->d, m->part, vec3(0, -len * 0.2f, 0.5f), vec3(0.2f, 0.07f, 0.008f), mech3i_accent(m));
    mech3i_piston(m, vec3(0, -0.2f, -0.33f), vec3(0, -len * 0.82f, -0.27f), 0.1f);
    mech3i_joint(m, vec3(0, -len, 0), 0.42f, 0.4f);
}

/* Its lower bone: two long struts down to the ankle, a blade of armour, a damper above the ankle's drum. */
static void draw_lower(Mech3Draw *m, float len)
{
    for (int s = -1; s <= 1; s += 2) {
        shape_tube_in(m->d, m->part, vec3((float)s * 0.2f, 0, 0), vec3((float)s * 0.13f, -len, 0), 0.16f, 0.11f, 6, mech3i_metal(m, 1.2f));
    }
    const Vec3 blade[8] = { vec3(-0.16f, -len * 0.74f, 0.06f), vec3(0.16f, -len * 0.74f, 0.06f), vec3(-0.34f, -0.35f, 0.06f), vec3(0.34f, -0.35f, 0.06f),
                            vec3(-0.11f, -len * 0.74f, 0.22f), vec3(0.11f, -len * 0.74f, 0.22f), vec3(-0.28f, -0.35f, 0.5f),  vec3(0.28f, -0.35f, 0.5f) };
    shape_block_in(m->d, m->part, blade, mech3i_armour(m, 0.95f));
    shape_box_in(m->d, m->part, vec3(0, -len * 0.16f, 0.44f), vec3(0.25f, 0.08f, 0.008f), mech3i_accent(m));
    shape_box_in(m->d, m->part, vec3(0, -len * 0.4f, 0.345f), vec3(0.2f, 0.03f, 0.008f), mech3i_armour(m, 0.7f));
    shape_tube_in(m->d, m->part, vec3(0, -len * 0.84f, 0), vec3(0, -len * 0.97f, 0), 0.24f, 0.24f, 8, mech3i_metal(m, 1.9f));
    mech3i_joint(m, vec3(0, -len, 0), 0.28f, 0.3f);
}

/* The foot, flat on the ground under the ankle: a column, a pad, two toes ahead and a spur behind. */
static void draw_foot(Mech3Draw *m)
{
    Depth3 *d = m->d;
    shape_tube_in(d, m->part, vec3(0, ANKLE_UP, 0), vec3(0, 0.16f, 0), 0.16f, 0.22f, 6, mech3i_metal(m, 1.4f));
    shape_chamfer_box_in(d, m->part, vec3(0, 0.09f, 0), vec3(0.34f, 0.09f, 0.4f), 0.05f, mech3i_metal(m, 1.6f));
    for (int s = -1; s <= 1; s += 2) {
        const float sx = (float)s;
        const Vec3 toe[8] = { vec3(sx * 0.04f, 0, 0.3f),  vec3(sx * 0.3f, 0, 0.3f),   vec3(sx * 0.04f, 0.22f, 0.3f), vec3(sx * 0.3f, 0.22f, 0.3f),
                              vec3(sx * 0.2f, 0, 0.95f),  vec3(sx * 0.4f, 0, 0.95f),  vec3(sx * 0.2f, 0.07f, 0.95f), vec3(sx * 0.4f, 0.07f, 0.95f) };
        shape_block_in(d, m->part, toe, mech3i_armour(m, 0.92f));
    }
    const Vec3 spur[8] = { vec3(-0.12f, 0, -0.3f), vec3(0.12f, 0, -0.3f), vec3(-0.12f, 0.2f, -0.3f),  vec3(0.12f, 0.2f, -0.3f),
                           vec3(-0.07f, 0, -0.8f), vec3(0.07f, 0, -0.8f), vec3(-0.07f, 0.06f, -0.8f), vec3(0.07f, 0.06f, -0.8f) };
    shape_block_in(d, m->part, spur, mech3i_armour(m, 0.85f));
}

void mech3_strider_draw(Depth3 *d, const Mech3Strider *s, const Mech3Frames *fr)
{
    Mech3Draw m = mech3i_begin(d, &s->look, fr);
    mech3i_part(&m, &fr->f[MECH3_STRIDER_HULL]);
    draw_hull(&m, s);
    draw_hull_frame(&m, s);
    mech3i_part(&m, &fr->f[MECH3_STRIDER_NECK]);
    draw_neck(&m);
    mech3i_part(&m, &fr->f[MECH3_STRIDER_HEAD]);
    draw_head(&m);
    for (int i = 0; i < MECH3_STRIDER_LEGS; i++) {
        const int at = MECH3_STRIDER_LEG + 3 * i;
        mech3i_part(&m, &fr->f[at]);
        draw_upper(&m, s->upper);
        mech3i_part(&m, &fr->f[at + 1]);
        draw_lower(&m, s->lower);
        mech3i_part(&m, &fr->f[at + 2]);
        draw_foot(&m);
    }
    mech3i_end(&m);
}

void mech3_strider(Depth3 *d, const Frame3 *root, const Mech3Strider *s, const Mech3Pose *pose)
{
    Mech3Frames fr;
    mech3_strider_frames(root, s, pose, &fr);
    mech3_strider_draw(d, s, &fr);
}

Props3Solid mech3_strider_box(const Mech3Strider *s)
{
    const float k = mech3i_scale(&s->look);
    const Vec3 head = strider_head_at(s);
    const float low = (head.y - 0.5f) * k, high = (s->ride + 2.0f * HULL_HALF + 0.95f) * k;
    const float back = -s->length * 0.5f * k, front = (head.z + 1.1f) * k;
    return (Props3Solid){ vec3(0, (low + high) * 0.5f, (back + front) * 0.5f),
                          vec3((s->width * 0.5f + 0.15f) * k, (high - low) * 0.5f, (front - back) * 0.5f) };
}
