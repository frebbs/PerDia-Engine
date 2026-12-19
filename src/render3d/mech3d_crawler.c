/* =============================================================================
 * render3d/mech3d_crawler.c: the many-legged CRAWLER (see render3d/mech3d.h)
 *
 * A low hull under a ridged carapace, pincers at its nose, a small sensor
 * head on top that turns to its target, and four or six legs of two bones
 * each: a femur up and out to a knee held HIGH over the hull, a tibia down
 * and out to a pointed foot. The legs step in two sets (six legs: the
 * alternating tripod of an insect; four: a trot), each foot planted while
 * the body passes over it (mech3_gait_step) and its knee found by
 * ik2_solve (systems/ik2.h), bent upwards.
 *
 * Two halves, as every rig: the frames (pure), then the drawing of each
 * part in its frame. A leg bone's frame has its z on the bone's upper,
 * outer side: that is where its armour goes.
 * ============================================================================= */
#include "render3d/mech3d_parts.h"

#include <SDL3/SDL.h>

/* Where things sit, in metres at scale 1 (the frames and the drawing agree on them). */
static const float HULL_HALF   = 0.10f;    /* half the hull's height */
static const float STRIKE_LUNGE = 0.3f;   /* a blow throws the hull this far forward, metres, and tips the head down this much, radians */
static const float STRIKE_DIP  = 0.35f;
static const float HEAD_UP     = 0.13f;    /* the head's turning point above the hull's middle ... */
static const float HEAD_AHEAD  = 0.22f;    /* ... and ahead of it, as a share of the hull's length */
static const float GUN_OUT     = 0.11f;    /* the head's gun, to the right of its middle */
static const float GUN_UP      = 0.05f;
static const float GUN_LEN     = 0.24f;

Mech3Crawler mech3_crawler_default(void)
{
    Mech3Crawler c = { .look = mech3_look_default(), .legs = 6, .length = 1.1f, .width = 0.56f, .ride = 0.26f, .femur = 0.40f,
                       .tibia = 0.62f, .reach = 0.42f, .cycle = 0.9f, .step_height = 0.14f, .duty = 0.6f, .aim_yaw_max = 1.4f,
                       .aim_pitch_max = 0.6f };
    c.look.eye = (Paint){ { 1.00f, 0.80f, 0.10f, 1 }, 2.4f };
    c.look.accent = (Paint){ { 0.85f, 0.70f, 0.10f, 1 }, 0 };
    return c;
}

/* How many legs are drawn: 4 or 6. */
static int crawler_legs(const Mech3Crawler *c)
{
    return c->legs >= 6 ? 6 : 4;
}

/* Where along the hull pair 'pair' of 'pairs' has its hips, as a share of the half length (1: the nose). */
static float pair_along(int pair, int pairs)
{
    return pairs > 1 ? 0.72f * (1.0f - 2.0f * (float)pair / (float)(pairs - 1)) : 0.0f;
}

void mech3_crawler_aim(const Frame3 *root, const Mech3Crawler *c, Mech3Pose *pose, Vec3 target)
{
    const float s = mech3i_scale(&c->look) * root->s;
    const Vec3 pivot = frame3_point(&(Frame3){ root->o, root->x, root->y, root->z, s },
                                    vec3(0, c->ride + HULL_HALF + HEAD_UP, c->length * HEAD_AHEAD));
    float yaw, pitch;
    mech3_aim_angles(root, pivot, target, &yaw, &pitch);
    pose->aim_yaw = SDL_clamp(yaw, -c->aim_yaw_max, c->aim_yaw_max);
    pose->aim_pitch = SDL_clamp(pitch, -c->aim_pitch_max, c->aim_pitch_max);
}

void mech3_crawler_frames(const Frame3 *root, const Mech3Crawler *c, const Mech3Pose *pose, Mech3Frames *out)
{
    SDL_memset(out, 0, sizeof *out);
    Frame3 r = *root;
    r.s = root->s * mech3i_scale(&c->look);
    const float k = SDL_clamp(pose->dead, 0.0f, 1.0f), alive = 1.0f - k, fl = pose->flinch, st = pose->stride * alive;
    const float lunge = pose->strike * alive;   /* a blow: the hull thrown forward over its planted feet, the head down */
    /* The hull: a small bob twice a cycle, a sway with it; dead, its belly on the ground. */
    const float up = (c->ride + HULL_HALF) * alive + 0.11f * k + 0.012f * SDL_sinf(2.0f * pose->phase) * st - 0.04f * fl;
    const Frame3 body = frame3_turn(frame3_move(r, vec3(0, up, -0.04f * fl + STRIKE_LUNGE * lunge)), -0.1f * fl + 0.05f * k, 0.0f,
                                    0.03f * SDL_sinf(pose->phase) * st + 0.22f * k);
    const Frame3 head = frame3_turn(frame3_move(body, vec3(0, HEAD_UP, c->length * HEAD_AHEAD)), -pose->aim_pitch * alive + 0.4f * k + STRIKE_DIP * lunge,
                                    pose->aim_yaw * alive, 0.0f);
    out->f[MECH3_CRAWLER_BODY] = body;
    out->f[MECH3_CRAWLER_HEAD] = head;
    const int legs = crawler_legs(c), pairs = legs / 2;
    const float reach = c->cycle * SDL_clamp(c->duty, 0.1f, 0.9f) * st;
    for (int i = 0; i < legs; i++) {
        const int pair = i / 2, right = i % 2;
        const float sx = right ? 1.0f : -1.0f, along = pair_along(pair, pairs) * c->length * 0.5f;
        /* Two sets step in turn: a leg belongs to the set its pair and side add up to. */
        const Mech3Step step = mech3_gait_step(pose->phase, (pair + right) % 2 == 0 ? 0.0f : SDL_PI_F, c->duty);
        const Vec3 hip = frame3_point(&body, vec3(sx * c->width * 0.5f, 0.02f, along));
        /* The foot: out to the side, splayed fore and aft; a dead crawler's feet draw in under it. */
        const Vec3 foot = frame3_point(&r, vec3(sx * (c->width * 0.5f + c->reach * (1.0f - 0.5f * k)), step.lift * c->step_height * st,
                                                along * 1.55f + step.along * reach));
        const Vec3 bend = vec3_add(r.y, vec3_scale(r.x, sx * 0.35f));   /* the knee: up, and a little out */
        const Ik2 leg = ik2_solve(hip, foot, c->femur * r.s, c->tibia * r.s, bend);
        const Vec3 hint = vec3_scale(r.z, -sx);   /* so each bone's z is its upper, outer side on both sides of the hull */
        out->f[MECH3_CRAWLER_LEG + 2 * i] = mech3i_bone(hip, leg.middle, hint, r.s);
        out->f[MECH3_CRAWLER_LEG + 2 * i + 1] = mech3i_bone(leg.middle, leg.end, hint, r.s);
    }
    out->count = MECH3_CRAWLER_LEG + 2 * legs;
    out->eye = frame3_point(&head, vec3(0, 0.07f, 0.16f));
    out->muzzle[0] = frame3_point(&head, vec3(GUN_OUT, GUN_UP, 0.02f + GUN_LEN - 0.04f * pose->fire));
    out->muzzles = 1;
    out->aim = head.z;
    out->centre = body.o;
    out->fire = pose->fire;
    out->power = alive;
    out->spin = pose->spin;
    out->stride = st;
}

/* ---- The drawing ------------------------------------------------------------------- */

/* The hull's two shells and what is on them; the hips are drawn by draw_hips. */
static void draw_body(Mech3Draw *m, const Mech3Crawler *c)
{
    Depth3 *d = m->d;
    const float hw = c->width * 0.5f, hl = c->length * 0.5f;
    shape_chamfer_box_in(d, m->part, vec3(0, 0, 0), vec3(hw, HULL_HALF, hl), 0.04f, mech3i_metal(m, 1.5f));
    /* The carapace: over the hull's edges, its nose low and its back high. */
    const Vec3 shell[8] = { vec3(-hw - 0.03f, 0.05f, -hl - 0.03f), vec3(hw + 0.03f, 0.05f, -hl - 0.03f), vec3(-hw + 0.07f, 0.18f, -hl + 0.06f),
                            vec3(hw - 0.07f, 0.18f, -hl + 0.06f),  vec3(-hw + 0.02f, 0.03f, hl + 0.06f), vec3(hw - 0.02f, 0.03f, hl + 0.06f),
                            vec3(-hw + 0.1f, 0.13f, hl * 0.45f),   vec3(hw - 0.1f, 0.13f, hl * 0.45f) };
    shape_block_in(d, m->part, shell, mech3i_armour(m, 1.0f));
    shape_chamfer_box_in(d, m->part, vec3(0, 0.2f, -hl * 0.42f), vec3(hw * 0.62f, 0.035f, hl * 0.42f), 0.02f, mech3i_armour(m, 0.84f));   /* the hump */
    shape_box_in(d, m->part, vec3(0, 0.24f, -hl * 0.42f), vec3(0.022f, 0.012f, hl * 0.36f), mech3i_accent(m));                           /* its ridge */
    for (int s = -1; s <= 1; s += 2) {
        const float sx = (float)s;
        /* A pincer at the nose, and a dark slot along the side. */
        shape_tube_in(d, m->part, vec3(sx * 0.13f, -0.03f, hl), vec3(sx * 0.15f, -0.06f, hl + 0.14f), 0.04f, 0.03f, 5, mech3i_metal(m, 2.0f));
        shape_tube_in(d, m->part, vec3(sx * 0.15f, -0.06f, hl + 0.14f), vec3(sx * 0.05f, -0.07f, hl + 0.27f), 0.03f, 0.006f, 5, mech3i_metal(m, 3.0f));
        shape_box_in(d, m->part, vec3(sx * (hw + 0.001f), 0.0f, -hl * 0.1f), vec3(0.002f, 0.035f, hl * 0.5f), mech3i_dark(m));
    }
    /* Three small lamps on the nose; the power pod out behind, glowing at its end. */
    for (int i = -1; i <= 1; i++) {
        shape_box_in(d, m->part, vec3((float)i * 0.075f, 0.0f, hl + 0.002f), vec3(0.02f, 0.02f, 0.004f), mech3i_lit(m, m->look->eye, i == 0 ? 0.7f : 0.35f));
    }
    shape_tube_in(d, m->part, vec3(0, 0.02f, -hl), vec3(0, 0.05f, -hl - 0.24f), 0.14f, 0.075f, 8, mech3i_metal(m, 1.3f));
    shape_tube_in(d, m->part, vec3(0, 0.05f, -hl - 0.24f), vec3(0, 0.0505f, -hl - 0.244f), 0.055f, 0.055f, 8, mech3i_lit(m, m->look->eye, 0.4f));
    /* An aerial at the back: its side and height from the seed. */
    const float side = mech3i_rand(m->look, 1) < 0.5f ? -1.0f : 1.0f, tall = 0.35f + 0.3f * mech3i_rand(m->look, 2);
    shape_tube_in(d, m->part, vec3(side * hw * 0.5f, 0.22f, -hl * 0.75f), vec3(side * hw * 0.6f, 0.22f + tall, -hl - 0.15f), 0.008f, 0.004f, 4,
                  mech3i_metal(m, 3.0f));
}

/* A hip a leg: a drum along the hull, a cap in the accent at each end. */
static void draw_hips(Mech3Draw *m, const Mech3Crawler *c)
{
    const int pairs = crawler_legs(c) / 2;
    for (int i = 0; i < pairs * 2; i++) {
        const float sx = i % 2 ? 1.0f : -1.0f, x = sx * c->width * 0.5f, z = pair_along(i / 2, pairs) * c->length * 0.5f;
        shape_tube_in(m->d, m->part, vec3(x, 0.02f, z - 0.055f), vec3(x, 0.02f, z + 0.055f), 0.075f, 0.075f, 8, mech3i_metal(m, 1.2f));
        shape_tube_in(m->d, m->part, vec3(x, 0.02f, z + 0.055f), vec3(x, 0.02f, z + 0.066f), 0.045f, 0.045f, 6, mech3i_accent(m));
        shape_tube_in(m->d, m->part, vec3(x, 0.02f, z - 0.055f), vec3(x, 0.02f, z - 0.066f), 0.045f, 0.045f, 6, mech3i_accent(m));
    }
}

/* The head: a ring it turns on, a low dome, a visor with the lens, a gun on its right and a sensor on its left. */
static void draw_head(Mech3Draw *m)
{
    Depth3 *d = m->d;
    shape_tube_in(d, m->part, vec3(0, -0.03f, 0), vec3(0, 0.02f, 0), 0.125f, 0.125f, 10, mech3i_metal(m, 1.8f));
    shape_tube_in(d, m->part, vec3(0, 0.02f, 0), vec3(0, 0.115f, 0), 0.118f, 0.07f, 8, mech3i_armour(m, 1.0f));
    shape_chamfer_box_in(d, m->part, vec3(0, 0.07f, 0.085f), vec3(0.08f, 0.048f, 0.055f), 0.015f, mech3i_armour(m, 0.85f));
    mech3i_lens(m, vec3(0, 0.07f, 0.14f), 0.045f);
    shape_chamfer_box_in(d, m->part, vec3(GUN_OUT, GUN_UP, -0.01f), vec3(0.03f, 0.035f, 0.07f), 0.008f, mech3i_metal(m, 1.6f));
    (void)mech3i_barrel(m, vec3(GUN_OUT, GUN_UP, 0.02f - 0.04f * m->fire), GUN_LEN, 0.017f);
    shape_chamfer_box_in(d, m->part, vec3(-0.11f, 0.06f, 0.0f), vec3(0.022f, 0.03f, 0.05f), 0.006f, mech3i_accent(m));
}

/* The femur: a strut from the hip up to the knee, armour along its top, a piston under it, the knee's drum. */
static void draw_femur(Mech3Draw *m, float len)
{
    shape_tube_in(m->d, m->part, vec3(0, 0, 0), vec3(0, -len, 0), 0.046f, 0.038f, 6, mech3i_metal(m, 1.2f));
    const Vec3 plate[8] = { vec3(-0.04f, -len * 0.9f, 0.015f), vec3(0.04f, -len * 0.9f, 0.015f), vec3(-0.055f, -0.05f, 0.015f), vec3(0.055f, -0.05f, 0.015f),
                            vec3(-0.032f, -len * 0.9f, 0.06f), vec3(0.032f, -len * 0.9f, 0.06f), vec3(-0.048f, -0.05f, 0.085f), vec3(0.048f, -0.05f, 0.085f) };
    shape_block_in(m->d, m->part, plate, mech3i_armour(m, 1.0f));
    mech3i_piston(m, vec3(0, -0.04f, -0.055f), vec3(0, -len * 0.78f, -0.048f), 0.018f);
    mech3i_joint(m, vec3(0, -len, 0), 0.062f, 0.052f);
}

/* The tibia: a strut down from the knee that narrows to a point, a blade of armour down its outer side. */
static void draw_tibia(Mech3Draw *m, float len)
{
    shape_tube_in(m->d, m->part, vec3(0, 0, 0), vec3(0, -len * 0.55f, 0), 0.04f, 0.03f, 6, mech3i_metal(m, 1.2f));
    shape_tube_in(m->d, m->part, vec3(0, -len * 0.55f, 0), vec3(0, -len, 0), 0.03f, 0.004f, 6, mech3i_metal(m, 2.6f));
    const Vec3 blade[8] = { vec3(-0.018f, -len * 0.74f, 0.012f), vec3(0.018f, -len * 0.74f, 0.012f), vec3(-0.042f, -0.05f, 0.012f), vec3(0.042f, -0.05f, 0.012f),
                            vec3(-0.012f, -len * 0.74f, 0.035f), vec3(0.012f, -len * 0.74f, 0.035f), vec3(-0.036f, -0.05f, 0.1f),   vec3(0.036f, -0.05f, 0.1f) };
    shape_block_in(m->d, m->part, blade, mech3i_armour(m, 0.94f));
    shape_box_in(m->d, m->part, vec3(0, -len * 0.2f, 0.088f), vec3(0.036f, 0.016f, 0.004f), mech3i_accent(m));
}

void mech3_crawler_draw(Depth3 *d, const Mech3Crawler *c, const Mech3Frames *fr)
{
    Mech3Draw m = mech3i_begin(d, &c->look, fr);
    mech3i_part(&m, &fr->f[MECH3_CRAWLER_BODY]);
    draw_body(&m, c);
    draw_hips(&m, c);
    mech3i_part(&m, &fr->f[MECH3_CRAWLER_HEAD]);
    draw_head(&m);
    for (int i = 0; i < crawler_legs(c); i++) {
        mech3i_part(&m, &fr->f[MECH3_CRAWLER_LEG + 2 * i]);
        draw_femur(&m, c->femur);
        mech3i_part(&m, &fr->f[MECH3_CRAWLER_LEG + 2 * i + 1]);
        draw_tibia(&m, c->tibia);
    }
    mech3i_end(&m);
}

void mech3_crawler(Depth3 *d, const Frame3 *root, const Mech3Crawler *c, const Mech3Pose *pose)
{
    Mech3Frames fr;
    mech3_crawler_frames(root, c, pose, &fr);
    mech3_crawler_draw(d, c, &fr);
}

Props3Solid mech3_crawler_box(const Mech3Crawler *c)
{
    const float s = mech3i_scale(&c->look), top = (c->ride + 2.0f * HULL_HALF + HEAD_UP + 0.12f) * s;
    return (Props3Solid){ vec3(0, top * 0.5f, 0), vec3((c->width * 0.5f + 0.12f) * s, top * 0.5f, (c->length * 0.5f + 0.12f) * s) };
}
