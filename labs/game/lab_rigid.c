/* =============================================================================
 * game/lab_rigid.c: the RIGID BODIES lab (physics/rigid3d.h)
 *
 * What it shows: a walled yard of the rigid body world. On the left a stack
 * of ten boxes stands; in the middle a spout pours sixty bodies (boxes,
 * balls, pills, eight-sided columns and wedges) into a heap that settles and
 * goes to sleep (sleeping bodies are drawn darker); on the right a door
 * swings on its hinge between two stops, and at the back a chain of pills
 * hangs from a beam with a weight at its end. FIRE throws a heavy ball from
 * the camera into the scene; ALT sets off a blast at the heap's foot, which
 * wakes it. MOVE and LOOK turn the camera round the yard. The readout counts
 * the bodies, awake and asleep, the islands, manifolds and contact points,
 * and the door's angle.
 *
 * The lab is a game's side of the rigid world: it keeps the world's block in
 * its state (RIGID3_STORE: plain data, so the labs test's replay compares it
 * byte for byte), adds the level's boxes as static bodies, steps it once a
 * tick, and draws each body at its interpolated pose (rigid3_pose) with the
 * lit pass's shapes.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/snap.h"   /* snap_view_is: named cameras for pictures */
#include "physics/brush3d.h"
#include "physics/rigid3d.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

/* The world's sizes: the lab's state holds the whole block (about 220 KB). */
enum { LAB_BODIES = 120, LAB_HULLS = 6, LAB_JOINTS = 16, LAB_MANIFOLDS = 448 };
enum { POUR_COUNT = 60, CHAIN_LINKS = 6, STACK_COUNT = 10, BALLS = 8 };
typedef RIGID3_STORE(LAB_BODIES, LAB_HULLS, LAB_JOINTS, LAB_MANIFOLDS) LabRigidStore;

typedef struct LabRigid {
    LabRigidStore store;                 /* the rigid world: header and arrays */
    float  yaw, prev_yaw;                /* the camera's turn round the yard, radians */
    Sint32 hull_column, hull_wedge;      /* the two hulls the spout pours */
    Sint32 poured;                       /* bodies poured so far */
    float  pour_clock;                   /* seconds to the next */
    Sint32 balls[BALLS];                 /* the thrown balls' bodies (-1: not yet) */
    Sint32 thrown;                       /* balls thrown (the next reuses balls[thrown % BALLS]) */
    float  cooldown;                     /* seconds until FIRE may throw again */
    Sint32 blasts;                       /* ALT presses */
    Sint32 door, door_joint;             /* the door's body and hinge */
    Sint32 stack[STACK_COUNT];           /* the stack's bodies (the check reads them) */
} LabRigid;

/* Starts the lab: the yard, the stack, the door, the chain; the spout full. */
static void lab_rigid_start(LabRigid *s, Uint64 seed);

/* One tick: the camera turns, the spout pours, FIRE throws, ALT blasts, the world steps. */
static void lab_rigid_update(LabRigid *s, const LabTick *t);

/* The yard through the labs' lit pass, every body at its pose; then the readout. */
static void lab_rigid_draw(const LabRigid *s, Renderer *r, float alpha, float time);

/* Turns the camera slowly, throws a ball now and then, blasts once. */
static void lab_rigid_bot(const LabRigid *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians, kilograms. */
static const float YARD       = 6.0f;                 /* the floor: from -YARD to YARD east and north */
static const float WALL_H     = 1.2f;                 /* the walls' height */
static const Vec3  SPOUT      = { 0.0f, 6.5f, 0.8f }; /* where the pour starts */
static const float POUR_EVERY = 0.14f;                /* seconds between two bodies */
static const Vec3  STACK_AT   = { -3.6f, 0.0f, 2.0f };
static const float STACK_HALF = 0.25f;
static const Vec3  HINGE_AT   = { 3.0f, 1.05f, 1.2f };   /* the door's hinge line (its foot 5 cm up) */
static const float DOOR_STOP  = 1.4f;                 /* radians either way */
static const float DOOR_SHOVE = 40.0f;                /* N s on its free edge at the start: it swings to a stop */
static const Vec3  BEAM_AT    = { 0.0f, 4.6f, 4.2f }; /* where the chain hangs from */
static const float LINK_HALF  = 0.18f;                /* half a link's middle */
static const float LINK_R     = 0.06f;
static const float BALL_R     = 0.22f;
static const float BALL_SPEED = 16.0f;                /* m/s */
static const float BALL_KG    = 30.0f;
static const float RELOAD     = 0.6f;
static const float BLAST      = 220.0f;               /* N s at the blast's middle, less further out */
static const Vec3  BLAST_AT   = { 0.0f, 0.0f, 0.8f };
static const Vec3  LOOK_AT    = { 0.0f, 1.2f, 1.8f };
static const float CAM_DIST   = 11.5f;
static const float CAM_PITCH  = 0.36f;                /* radians down */
static const float TURN_RATE  = 0.7f;
static const float HUD_X      = 40.0f;
static const float HUD_Y      = 915.0f;
static const float HUD_SIZE   = 20.0f;
static const float HUD_STEP   = 32.0f;

/* Colours: art direction, so they stay in code. */
static const Color FLOOR_COLOR = { 0.30f, 0.31f, 0.33f, 1.0f };
static const Color WALL_COLOR  = { 0.42f, 0.38f, 0.33f, 1.0f };
static const Color KINDS[5]    = { { 0.85f, 0.35f, 0.25f, 1.0f }, { 0.25f, 0.6f, 0.85f, 1.0f }, { 0.9f, 0.75f, 0.3f, 1.0f },
                                   { 0.4f, 0.75f, 0.4f, 1.0f },   { 0.7f, 0.45f, 0.8f, 1.0f } };   /* by shape: ball, pill, box, column, wedge */
static const Color BALL_COLOR  = { 0.9f, 0.9f, 0.95f, 1.0f };
static const Color STACK_ALT   = { 0.3f, 0.55f, 0.6f, 1.0f };   /* every other box of the stack */
static const Color DOOR_COLOR  = { 0.55f, 0.36f, 0.22f, 1.0f };
static const Color LAMP_LIGHT  = { 2.6f, 2.2f, 1.7f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

static Rigid3World *world(LabRigid *s)
{
    return &s->store.world;
}

static const Rigid3World *cworld(const LabRigid *s)
{
    return &s->store.world;
}

/* ---- The scene -------------------------------------------------------------------- */

/* A static box from 'lo' to 'hi' (a level's brush). */
static void add_static(Rigid3World *w, Vec3 lo, Vec3 hi)
{
    Brush3 b;
    brush3_box(&b, lo, hi, 0);
    rigid3_add_brush(w, &b, 0.6f, 0.0f, -1);
}

static void build_yard(Rigid3World *w)
{
    const float y = YARD, t = 0.2f;
    add_static(w, vec3(-y - t, -0.5f, -y - t), vec3(y + t, 0.0f, y + t));   /* the floor, its top at 0 */
    add_static(w, vec3(-y - t, 0.0f, y), vec3(y + t, WALL_H, y + t));       /* north */
    add_static(w, vec3(-y - t, 0.0f, -y - t), vec3(-y, WALL_H, y));         /* west */
    add_static(w, vec3(y, 0.0f, -y - t), vec3(y + t, WALL_H, y));           /* east */
    add_static(w, vec3(-y, 0.0f, -y - t), vec3(y, 0.3f, -y));               /* a kerb at the front (low: the camera sees in) */
    add_static(w, vec3(HINGE_AT.x - 0.08f, 0.0f, HINGE_AT.z - 0.12f), vec3(HINGE_AT.x + 0.08f, 2.3f, HINGE_AT.z - 0.04f));   /* the door post */
    add_static(w, vec3(BEAM_AT.x - 1.0f, BEAM_AT.y, BEAM_AT.z - 0.1f), vec3(BEAM_AT.x + 1.0f, BEAM_AT.y + 0.2f, BEAM_AT.z + 0.1f));   /* the beam */
}

static void build_stack(LabRigid *s)
{
    for (int k = 0; k < STACK_COUNT; k++) {
        Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, vec3(STACK_HALF, STACK_HALF, STACK_HALF));
        d.pos = vec3(STACK_AT.x, STACK_HALF * (1.0f + 2.0f * (float)k), STACK_AT.z);
        d.user = k % 2 == 0 ? 2 : 6;   /* two colours, so the ten boxes read as ten */
        s->stack[k] = rigid3_add(world(s), &d);
    }
}

static void build_door(LabRigid *s)
{
    Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, vec3(0.6f, 1.0f, 0.04f));
    d.pos = vec3(HINGE_AT.x - 0.6f, HINGE_AT.y, HINGE_AT.z);
    d.angular_damping = 0.4f;
    d.user = -2;
    s->door = rigid3_add(world(s), &d);
    Rigid3JointDef j = rigid3_joint_def(RIGID3_JOINT_HINGE, s->door, -1, HINGE_AT);
    j.axis = vec3(0, 1, 0);
    j.limit = true;
    j.lower = -DOOR_STOP;
    j.upper = DOOR_STOP;
    s->door_joint = rigid3_add_joint(world(s), &j);
    rigid3_apply_impulse(world(s), s->door, vec3(0.0f, 0.0f, -DOOR_SHOVE), vec3(HINGE_AT.x - 1.2f, HINGE_AT.y, HINGE_AT.z));   /* swung open */
}

static void build_chain(LabRigid *s)
{
    Vec3 top = vec3(BEAM_AT.x, BEAM_AT.y, BEAM_AT.z);
    int above = -1;
    for (int k = 0; k < CHAIN_LINKS; k++) {
        Rigid3BodyDef d = rigid3_body_def(RIGID3_CAPSULE, vec3(LINK_R, LINK_HALF, 0.0f));
        d.pos = vec3(top.x, top.y - LINK_HALF - LINK_R, top.z);
        d.user = 1;
        const int link = rigid3_add(world(s), &d);
        rigid3_add_joint(world(s), &(Rigid3JointDef){ .kind = RIGID3_JOINT_BALL, .a = link, .b = above, .anchor = top });
        top.y -= 2.0f * (LINK_HALF + LINK_R);
        above = link;
    }
    Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, vec3(0.2f, 0.2f, 0.2f));   /* the weight */
    d.pos = vec3(top.x, top.y - 0.2f, top.z);
    d.density = 2000.0f;
    d.user = 2;
    const int weight = rigid3_add(world(s), &d);
    rigid3_add_joint(world(s), &(Rigid3JointDef){ .kind = RIGID3_JOINT_BALL, .a = weight, .b = above, .anchor = top });
}

static void lab_rigid_start(LabRigid *s, Uint64 seed)
{
    (void)seed;   /* the pour's scatter comes from the tick's generator, seeded from it */
    Rigid3World *w = world(s);
    rigid3_init(w, sizeof s->store, LAB_BODIES, LAB_HULLS, LAB_JOINTS, LAB_MANIFOLDS);
    build_yard(w);
    Brush3 b;
    Vec3 centre;
    brush3_prism(&b, vec3(0, 0, 0), 0.2f, 0.5f, 8, 0);
    s->hull_column = rigid3_add_hull(w, &b, &centre);
    brush3_box(&b, vec3(0, 0, 0), vec3(0.6f, 0.35f, 0.4f), 0);
    brush3_cut(&b, vec3(0.6f, 0.0f, 0.0f), vec3(0.35f, 0.6f, 0.0f));
    s->hull_wedge = rigid3_add_hull(w, &b, &centre);
    build_stack(s);
    build_door(s);
    build_chain(s);
    for (int i = 0; i < BALLS; i++) s->balls[i] = -1;
    s->yaw = s->prev_yaw = 0.35f;
}

/* ---- The rules ---------------------------------------------------------------------- */

/* The next body out of the spout: kinds in turn, scattered a little. */
static void pour_one(LabRigid *s, Rng *rng)
{
    const int kind = s->poured % 5;
    static const Rigid3Shape SHAPES[5] = { RIGID3_SPHERE, RIGID3_CAPSULE, RIGID3_BOX, RIGID3_HULL, RIGID3_HULL };
    Rigid3BodyDef d = rigid3_body_def(SHAPES[kind], kind == 0 ? vec3(0.2f, 0, 0) : kind == 1 ? vec3(0.12f, 0.22f, 0) : vec3(0.22f, 0.16f, 0.26f));
    d.hull = kind == 3 ? s->hull_column : s->hull_wedge;
    d.pos = vec3_add(SPOUT, vec3(rng_float_range(rng, -0.35f, 0.35f), 0.0f, rng_float_range(rng, -0.35f, 0.35f)));
    d.rot = quat_normalise((Quat){ rng_float_range(rng, -1, 1), rng_float_range(rng, -1, 1), rng_float_range(rng, -1, 1), 1.0f });
    d.spin = vec3(rng_float_range(rng, -2, 2), rng_float_range(rng, -2, 2), rng_float_range(rng, -2, 2));
    d.rolling = 0.03f;
    d.user = kind;
    if (rigid3_add(world(s), &d) >= 0) s->poured++;
}

/* The camera's eye and the way it looks, for a turn 'yaw'. */
static void camera(float yaw, Vec3 *eye, Vec3 *dir)
{
    const Vec3 back = vec3(SDL_sinf(yaw) * SDL_cosf(CAM_PITCH), SDL_sinf(CAM_PITCH), -SDL_cosf(yaw) * SDL_cosf(CAM_PITCH));
    *eye = vec3_add(LOOK_AT, vec3_scale(back, CAM_DIST));
    *dir = vec3_scale(back, -1.0f);
}

/* FIRE: a heavy ball from the eye along the view (the oldest one reused). */
static void throw_ball(LabRigid *s, const LabTick *t)
{
    Vec3 eye, dir;
    camera(s->yaw, &eye, &dir);
    const Vec3 from = vec3_add(eye, vec3_scale(dir, 2.0f));
    const Vec3 vel = vec3_add(vec3_scale(dir, BALL_SPEED), vec3(0.0f, 1.2f, 0.0f));   /* a little up: it drops on the way */
    Sint32 *slot = &s->balls[s->thrown % BALLS];
    if (*slot < 0) {
        Rigid3BodyDef d = rigid3_body_def(RIGID3_SPHERE, vec3(BALL_R, 0, 0));
        d.mass = BALL_KG;
        d.restitution = 0.3f;
        d.rolling = 0.05f;
        d.pos = from;
        d.vel = vel;
        d.user = 5;
        *slot = rigid3_add(world(s), &d);
    } else {
        rigid3_set_pose(world(s), *slot, from, quat_identity(), vel, vec3(0, 0, 0));
    }
    s->thrown++;
    s->cooldown = RELOAD;
    lab_emit(t, EVT_LAB_PING, s->thrown, (float)GAME_WIDTH * 0.5f);
}

/* ALT: every dynamic body near the blast gets a push up and out. */
static void blast(LabRigid *s, const LabTick *t)
{
    Rigid3World *w = world(s);
    for (int i = 0; i < w->body_count; i++) {
        const Rigid3Body *b = rigid3_body(w, i);
        if (b == NULL || b->motion != RIGID3_DYNAMIC) continue;
        const Vec3 off = vec3_sub(b->pos, BLAST_AT);
        const float dist = vec3_length(off);
        if (dist > 3.0f) continue;
        const Vec3 way = vec3_normalise(vec3_add(off, vec3(0, 1.0f, 0)), vec3(0, 1, 0));
        const float share = (3.0f - dist) / 3.0f / (float)(1 + w->body_count / 20);
        rigid3_apply_impulse(w, i, vec3_scale(way, BLAST * share / b->inv_mass * 0.02f), vec3_add(b->pos, vec3(0.05f, 0.05f, 0.0f)));
    }
    s->blasts++;
    lab_emit(t, EVT_LAB_BOOM, s->blasts, (float)GAME_WIDTH * 0.5f);
}

static void lab_rigid_update(LabRigid *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->yaw += (in->move_x + in->axis[AXIS_LOOK_X]) * TURN_RATE * t->dt;
    s->cooldown = SDL_max(0.0f, s->cooldown - t->dt);
    s->pour_clock -= t->dt;
    if (s->poured < POUR_COUNT && s->pour_clock <= 0.0f) {
        pour_one(s, t->rng);
        s->pour_clock = POUR_EVERY;
    }
    if (input_down(in, ACTION_FIRE) && s->cooldown <= 0.0f) throw_ball(s, t);
    if (input_pressed(in, ACTION_ALT)) blast(s, t);
    rigid3_step(world(s), t->dt);
}

/* ---- The draw side ------------------------------------------------------------------ */

/* A ball of facets (8 round, 6 from pole to pole), striped so its turning shows. */
static void draw_ball(Depth3 *d, Vec3 c, Quat q, float r, Color col)
{
    enum { ROUND = 8, UPDOWN = 6 };
    for (int i = 0; i < ROUND; i++) {
        for (int k = 0; k < UPDOWN; k++) {
            Vec3 p[4];
            for (int n = 0; n < 4; n++) {
                const float a = 2.0f * SDL_PI_F * (float)(i + (n == 1 || n == 2)) / ROUND;
                const float e = SDL_PI_F * ((float)(k + (n >= 2)) / UPDOWN - 0.5f);
                p[n] = vec3_add(c, quat_rotate(q, vec3(r * SDL_cosf(e) * SDL_cosf(a), r * SDL_sinf(e), r * SDL_cosf(e) * SDL_sinf(a))));
            }
            const Vec3 mid = vec3_scale(vec3_add(vec3_add(p[0], p[1]), vec3_add(p[2], p[3])), 0.25f);
            const Color shade = ((i / 2) % 2 == 0) ? col : color_scale(col, 0.55f);
            depth3_polygon(d, p, 4, vec3_normalise(vec3_sub(mid, c), vec3(0, 1, 0)), shade, 0.0f, DEPTH3_PATTERN_PLAIN);
        }
    }
}

/* A hull's faces, each turned and moved to the pose. */
static void draw_hull(Depth3 *d, const Rigid3Hull *h, Vec3 c, Quat q, Color col)
{
    for (int f = 0; f < h->face_count; f++) {
        Vec3 p[RIGID3_HULL_CORNERS];
        const int n = h->face_size[f];
        for (int k = 0; k < n; k++) p[k] = vec3_add(c, quat_rotate(q, h->corners[h->face_corners[h->face_first[f] + k]]));
        depth3_polygon(d, p, n, quat_rotate(q, h->planes[f].normal), col, 0.0f, DEPTH3_PATTERN_PLAIN);
    }
}

/* One body at its pose between the last tick and this. */
static void draw_body(Depth3 *d, const LabRigid *s, int id, float alpha)
{
    const Rigid3World *w = cworld(s);
    const Rigid3Body *b = rigid3_body(w, id);
    Vec3 c;
    Quat q;
    if (b == NULL || !rigid3_pose(w, id, alpha, &c, &q)) return;
    Color col = b->motion == RIGID3_STATIC ? WALL_COLOR : b->user == 5 ? BALL_COLOR : b->user == 6 ? STACK_ALT : b->user == -2 ? DOOR_COLOR : KINDS[SDL_clamp(b->user, 0, 4)];
    if (id == 0) col = FLOOR_COLOR;
    if (b->asleep) col = color_scale(col, 0.45f);   /* asleep: darker */
    const Basis3 ax = quat_to_basis(q);
    if (b->shape == RIGID3_BOX) {
        shape_box(d, c, ax.right, ax.up, ax.forward, b->size, (Paint){ col, 0.0f });
    } else if (b->shape == RIGID3_SPHERE) {
        draw_ball(d, c, q, b->size.x, col);
    } else if (b->shape == RIGID3_CAPSULE) {
        const Frame3 f = frame3_axes(c, ax.right, ax.up, ax.forward);
        shape_tube_in(d, &f, vec3(0, -b->size.y, 0), vec3(0, b->size.y, 0), b->size.x, b->size.x, 8, (Paint){ col, 0.0f });
        draw_ball(d, vec3_add(c, vec3_scale(ax.up, b->size.y)), q, b->size.x, col);
        draw_ball(d, vec3_sub(c, vec3_scale(ax.up, b->size.y)), q, b->size.x, col);
    } else {
        draw_hull(d, rigid3_hull(w, b->hull), c, q, col);
    }
}

static void draw_yard(const LabRigid *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    Vec3 eye, dir;
    camera(s->prev_yaw + (s->yaw - s->prev_yaw) * alpha, &eye, &dir);
    depth3_look_at(&scene, eye, LOOK_AT, vec3(0, 1, 0));
    /* Named cameras for pictures (PERDIA_VIEW, Debug builds: core/snap.h). */
    if (snap_view_is("heap")) depth3_look_at(&scene, vec3(3.5f, 3.2f, -4.0f), vec3(0.0f, 0.4f, 1.0f), vec3(0, 1, 0));
    if (snap_view_is("door")) depth3_look_at(&scene, vec3(5.0f, 2.4f, -2.5f), vec3(2.6f, 1.0f, 1.6f), vec3(0, 1, 0));
    scene.time = time;
    const Rigid3World *w = cworld(s);
    for (int i = 0; i < w->body_count; i++) draw_body(d, s, i, alpha);
    depth3_add_light(d, &(Depth3Lamp){ .light = { vec3(0.0f, 4.0f, 0.0f), 9.0f, LAMP_LIGHT } });
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabRigid *s, Renderer *r)
{
    const Rigid3World *w = cworld(s);
    int bodies = 0, asleep = 0;
    for (int i = 0; i < w->body_count; i++) {
        const Rigid3Body *b = rigid3_body(w, i);
        if (b == NULL || b->motion != RIGID3_DYNAMIC) continue;
        bodies++;
        asleep += b->asleep ? 1 : 0;
    }
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.55f });
    char line[200];   /* a small buffer on the stack; SDL_snprintf never writes past its size */
    SDL_snprintf(line, sizeof line, "BODIES %d  AWAKE %d  ASLEEP %d  ISLANDS %d  MANIFOLDS %d  POINTS %d  JOINTS %d", bodies, w->awake,
                 asleep, w->islands, w->manifold_count, w->points, w->joint_count);
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    SDL_snprintf(line, sizeof line, "POURED %d OF %d  THROWN %d  BLASTS %d  DOOR %+.2f RAD", s->poured, POUR_COUNT, s->thrown, s->blasts,
                 (double)rigid3_hinge_angle(w, s->door_joint));
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "FIRE: THROW A BALL   ALT: BLAST   MOVE / LOOK: TURN", vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_rigid_draw(const LabRigid *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_yard(s, d, r, alpha, time);
    draw_hud(s, r);              /* after depth3_end: the 3D picture is under it */
}

static void lab_rigid_bot(const LabRigid *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_X] = ((tick / 400) % 2 == 0) ? 0.15f : -0.15f;   /* a slow swing */
    in->down[ACTION_FIRE] = tick > 180 && (tick % 120) < 2;               /* a ball every 2 s, from 4 s */
    in->down[ACTION_ALT] = tick == 420;                                   /* one blast at 7 s */
}

/* ---- The lab's own checks (labs.world runs them) -------------------------------------- */

static void lab_rigid_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("rigid"), 1, LAB_TEST_TICKS);
    const LabRigid *s = LAB_AS(LabRigid, &run.state);
    const Rigid3World *w = &s->store.world;
    CHECK(w->steps == LAB_TEST_TICKS);
    CHECK(s->poured == POUR_COUNT && s->thrown >= 3 && s->blasts == 1);
    CHECK(w->pairs_dropped == 0);
    /* Everything is still in the yard, above the floor. */
    for (int i = 0; i < w->body_count; i++) {
        const Rigid3Body *b = rigid3_body(w, i);
        if (b == NULL || b->motion != RIGID3_DYNAMIC) continue;
        CHECK(b->pos.y > -0.05f && SDL_fabsf(b->pos.x) < YARD + 0.5f && SDL_fabsf(b->pos.z) < YARD + 0.5f);
    }
    /* The door stays within its stops; the stack's top box is still up
     * (a thrown ball may knock it: still above the floor's first layer). */
    CHECK(SDL_fabsf(rigid3_hinge_angle(w, s->door_joint)) < DOOR_STOP + 0.05f);
    CHECK(SDL_fabsf(rigid3_hinge_angle(w, s->door_joint)) > 1.0f);   /* the shove swung it most of the way */
    CHECK(rigid3_body(w, s->stack[0]) != NULL && rigid3_body(w, s->stack[0])->pos.y > 0.2f);
    /* Twenty more seconds with no hand on it: the whole yard goes to sleep
     * but the chain, which swings for long (it has nothing to rub on). */
    LabRigid *live = LAB_AS(LabRigid, &run.state);
    for (int i = 0; i < 60 * 20; i++) rigid3_step(&live->store.world, 1.0f / 60.0f);
    int awake_outside_chain = 0;
    for (int i = 0; i < w->body_count; i++) {
        const Rigid3Body *b = rigid3_body(w, i);
        if (b != NULL && b->motion == RIGID3_DYNAMIC && !b->asleep && b->user != 1 && !(b->user == 2 && b->pos.z > 3.5f)) awake_outside_chain++;
    }
    CHECK(awake_outside_chain == 0);
    const RendererStats st = draw_lab(lab_find("rigid"), &run.state);
    CHECK(st.vertices > 0 && st.dropped == 0);   /* the readout, drawn without a GPU */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(rigid, LabRigid, "RIGID BODIES", "STACK, POUR, DOOR, CHAIN: BODIES THAT TUMBLE, STACK AND SLEEP. FIRE: THROW  ALT: BLAST", "world",
           lab_rigid_check);
