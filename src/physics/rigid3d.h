/* =============================================================================
 * physics/rigid3d.h: rigid bodies that fall, tumble, stack, sleep and hang
 *                    from joints, the same on every run
 *
 * The rest of physics/ is game-style collision: a level of brushes, a walking
 * box (pmove3d.h), doors that slide (mover3d.h). Nothing there TURNS. This is
 * the other kind: a RIGID BODY is a solid that keeps its shape and has a mass,
 * a place, a way of facing (a quaternion, render3d/orient3d.h), a velocity and
 * a spin. Gravity pulls it; where two bodies touch, the solver pushes them
 * apart just hard enough that they do not sink into each other, and rubs them
 * (friction) so a box on a slope stays put and a ball rolls. A body that has
 * stopped goes to SLEEP and costs almost nothing until something touches it.
 *
 * SHAPES: a ball (RIGID3_SPHERE), a pill (RIGID3_CAPSULE, along its own y), a
 * box (RIGID3_BOX) and any convex solid made of planes (RIGID3_HULL: a
 * Brush3, physics/brush3d.h, turned into corners, faces and edges once by
 * rigid3_add_hull). A level's brushes become STATIC bodies (rigid3_add_brush):
 * they never move, and every shape collides with them.
 *
 * MOTION: a STATIC body never moves (walls, floors). A KINEMATIC one moves
 * only as the game says (a lift, the player: rigid3_move_kinematic), pushes
 * what it meets and is never pushed back. A DYNAMIC one is moved by the
 * solver: gravity, contacts, joints, impulses.
 *
 * JOINTS tie two bodies (or a body and a point of the world): a BALL joint
 * keeps two points together (a chain's links), a HINGE also keeps two axes
 * together (a door, a wheel; with limits and a motor), a DISTANCE joint keeps
 * two points a length apart (a rod, or a rope that only pulls), a FIXED joint
 * keeps everything (welds two bodies into one).
 *
 * ---- How a step works (rigid3_step) ------------------------------------------
 *
 *   1. BROAD PHASE: each body's box round it (grown by how far it may move
 *      this step) is sorted along x; boxes that overlap make CANDIDATE PAIRS
 *      ("sort and sweep"). Pairs of two bodies that cannot move are skipped.
 *   2. NARROW PHASE: each pair's shapes are tested exactly and give a
 *      MANIFOLD: one normal and up to four contact points with their
 *      separation (below 0: sunk in). Points up to a small distance APART are
 *      kept too ("speculative" contacts): the solver lets the bodies close
 *      the gap but not pass it, so a fast ball does not jump through a thin
 *      wall in one step. Manifolds are kept from step to step, and a point
 *      that is still there keeps the push it needed last step (WARM
 *      STARTING): a stack then starts each step already almost solved.
 *   3. ISLANDS: bodies that touch (or are jointed) form an island; an island
 *      whose bodies have all been still long enough goes to sleep, and one
 *      that something awake touches wakes as a whole.
 *   4. SOLVER: "soft step" sequential impulses (the method of Box2D 3.0):
 *      the step is cut into a few SUBSTEPS; in each, gravity is added, the
 *      last pushes are applied again, then every contact and joint is visited
 *      in a fixed order and given the impulse (a sudden push, newton
 *      seconds) that corrects its velocity. A contact sunk in is pushed out
 *      like a stiff, well damped SPRING (60 times a second), never faster than
 *      RIGID3_PUSH_OUT_SPEED, so a body sunk in does not shoot out. Positions
 *      move, and a last pass without the spring ("relax") takes away the
 *      speed the spring added. Bouncing (restitution) is applied once, after.
 *
 * ---- The same on every machine and run (what is guaranteed) -----------------
 *
 * Two worlds with the same bytes, stepped with the same calls, have the same
 * bytes after (the tests compare them with memcmp). That holds on every run of
 * one build, and between builds and machines whose floats follow IEEE 754
 * single precision with rounding to nearest and denormals kept (x86-64 SSE,
 * arm64; not with -ffast-math or a flush-to-zero mode), because:
 *   - the step uses only + - * / and sqrt, which IEEE 754 rounds the same
 *     everywhere; no sinf, cosf, atan2f, expf or powf (whose last bit differs
 *     between maths libraries): the one angle it needs (a hinge's) comes from
 *     rigid3_atan2, a polynomial of its own;
 *   - CMake builds the engine with -ffp-contract=off, so a * b + c is never
 *     fused into one instruction that rounds once;
 *   - every loop runs in a fixed order: bodies by number, pairs by their two
 *     body numbers; nothing is ordered by a pointer or a hash, nothing runs
 *     on another thread;
 *   - every field of every struct kept in the block (the world, bodies,
 *     hulls, joints, manifolds) is 4 bytes wide (float, Sint32, Uint32) or
 *     an array of bytes a multiple of 4 long, so none has padding whose
 *     bytes could differ (the definitions handed to the add functions are
 *     only read, never kept).
 * What is NOT covered: hulls and turns made with the maths library (a
 * brush3_prism's corners, quat_from_axis_angle) differ in the last bit
 * between libraries when they are MADE; once in the world they step the same.
 *
 * ---- Ownership and memory -----------------------------------------------------
 *
 * Everything lives in ONE block of the caller's, a struct declared with
 * RIGID3_STORE (below): the world's header first, then fixed arrays of
 * bodies, hulls, joints and manifolds, sized by the caller. No pointer is kept
 * in it (bodies are named by NUMBER), nothing is allocated, ever: copying the
 * block (memcpy, or '=' of the struct) copies the whole world, and a saved
 * game or a replay is that copy. A body, hull or joint number stays valid
 * until it is removed; numbers of removed ones are given out again, lowest
 * first. Not for two threads at once.
 *
 * Units: metres, kilograms, seconds, radians. Axes as everywhere: x east,
 * y up, z north.
 *
 * Example (from labs/game/lab_rigid.c):
 *     typedef RIGID3_STORE(LAB_BODIES, LAB_HULLS, LAB_JOINTS, LAB_MANIFOLDS) LabRigidStore;   // a field of the lab's state
 *     rigid3_init(w, sizeof s->store, LAB_BODIES, LAB_HULLS, LAB_JOINTS, LAB_MANIFOLDS);
 *     brush3_box(&b, lo, hi, 0);
 *     rigid3_add_brush(w, &b, 0.6f, 0.0f, -1);   // a level's brush: a static body
 *     Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, vec3(STACK_HALF, STACK_HALF, STACK_HALF));
 *     d.pos = vec3(STACK_AT.x, STACK_HALF * (1.0f + 2.0f * (float)k), STACK_AT.z);
 *     s->stack[k] = rigid3_add(world(s), &d);
 *     // each tick
 *     rigid3_step(world(s), t->dt);
 *     // drawing between two ticks: where the body is 'alpha' of the way on
 *     if (b == NULL || !rigid3_pose(w, id, alpha, &c, &q)) return;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/brush3d.h"      /* Brush3, Plane3, Trace3 */
#include "render3d/math3d.h"
#include "render3d/orient3d.h"    /* Quat */

/* The fixed sizes. A hull has at most RIGID3_HULL_FACES faces (a brush's
 * planes), RIGID3_HULL_CORNERS corners and RIGID3_HULL_EDGES edges; a
 * manifold at most RIGID3_POINTS points. */
enum {
    RIGID3_HULL_CORNERS = 32,
    RIGID3_HULL_FACES = BRUSH3_MAX_PLANES,
    RIGID3_HULL_EDGES = 56,                       /* corners + faces - 2 (Euler), and a little room */
    RIGID3_HULL_FACE_CORNERS = 2 * RIGID3_HULL_EDGES,   /* every edge is on two faces */
    RIGID3_POINTS = 4,
    RIGID3_MAX_BODIES = 65535,                    /* a pair's key is a * bodies + b in 32 bits */
};

/* The solver's fixed numbers (metres, seconds). */
#define RIGID3_SPECULATIVE    0.02f    /* contacts are kept this far apart, plus how far the bodies move in a step */
#define RIGID3_PUSH_OUT_SPEED 3.0f     /* a body sunk in is pushed out no faster, m/s */
#define RIGID3_SLEEP_SPEED    0.05f    /* slower than this (its edges' speed too), m/s, a body may sleep ... */
#define RIGID3_SLEEP_TIME     0.5f     /* ... once its whole island has been that still this long, s */

/* The four shapes. Stored as a Uint32 in the body. */
typedef enum Rigid3Shape {
    RIGID3_SPHERE = 0,    /* size.x: the radius */
    RIGID3_CAPSULE = 1,   /* size.x: the radius; size.y: half the length of its middle, along its own y */
    RIGID3_BOX = 2,       /* size: half its width, height and depth, along its own x, y, z */
    RIGID3_HULL = 3,      /* Rigid3Body.hull: the hull's number (rigid3_add_hull) */
} Rigid3Shape;

/* How a body moves (above). */
typedef enum Rigid3Motion {
    RIGID3_STATIC = 0,
    RIGID3_KINEMATIC = 1,
    RIGID3_DYNAMIC = 2,
} Rigid3Motion;

/* A symmetric 3 x 3 matrix (an inertia, or its inverse): six numbers, as
 * the three below the diagonal mirror the three above. */
typedef struct Rigid3Sym {
    float xx, yy, zz, xy, xz, yz;
} Rigid3Sym;

/* A box round something, its lowest and highest corners. */
typedef struct Rigid3Box {
    Vec3 lo, hi;
} Rigid3Box;

/* What rigid3_add makes a body from: rigid3_body_def gives a dynamic body of
 * a shape at the world's middle, at rest, 500 kg per cubic metre (wood),
 * friction 0.6, no bounce; change what differs. */
typedef struct Rigid3BodyDef {
    Rigid3Motion motion;
    Rigid3Shape  shape;
    Vec3         size;              /* as Rigid3Shape says */
    int          hull;              /* RIGID3_HULL: the hull's number */
    Vec3         pos;               /* its centre of mass (a hull's: rigid3_add_hull says where that is) */
    Quat         rot;               /* its way of facing (length 1) */
    Vec3         vel, spin;         /* metres a second; radians a second about the axis it points along */
    float        density;           /* kg per cubic metre: the mass is density x volume ... */
    float        mass;              /* ... unless this is above 0: the mass in kg */
    float        friction;          /* 0 ice .. 1 rubber; two bodies' mix: the square root of their product */
    float        restitution;       /* 0 no bounce .. 1 bounces back as fast; two bodies' mix: the larger */
    float        linear_damping;    /* the share of the speed lost a second (air), about 0 .. 1 */
    float        angular_damping;   /* the same for the spin */
    float        rolling;           /* rolling resistance, m: a ball on a floor slows as if pushed this far off its
                                     * centre (0.01 a hard ball, 0.05 a soft one); also stops a spin on the spot */
    float        push_limit;        /* a kinematic body's most force on each body it pushes, newtons; 0 no limit */
    Uint32       category, mask;    /* two bodies meet when each one's category has a bit of the other's mask */
    int          user;              /* the game's own number, kept */
} Rigid3BodyDef;

/* One body, in the world's array. Read it (rigid3_body); change it only
 * through the functions here, so the solver's copies stay right. Every
 * field is 4 bytes wide (no padding: the block compares byte for byte). */
typedef struct Rigid3Body {
    Uint32    used;                 /* 1: a body; 0: a free slot */
    Uint32    motion, shape;        /* a Rigid3Motion, a Rigid3Shape */
    Sint32    hull;                 /* RIGID3_HULL: its hull; else -1 */
    Vec3      size;                 /* as Rigid3Shape says */
    Vec3      pos, prev_pos;        /* the centre of mass now, and at the start of the last step (for drawing) */
    Quat      rot, prev_rot;        /* the way it faces, now and then */
    Quat      turned;               /* the solver's: rot x the inverse of prev_rot (its turn this step so far) */
    Vec3      vel, spin;            /* m/s, rad/s (the spin is in the world's axes) */
    float     inv_mass;             /* 1 / kg; 0 for a body that does not move under forces */
    Rigid3Sym inv_inertia_local;    /* 1 / inertia, in the body's own axes */
    Rigid3Sym inv_inertia;          /* the same in the world's axes, for its facing now */
    float     friction, restitution, linear_damping, angular_damping, push_limit, rolling;
    float     extent;               /* the farthest point of the shape from its centre, m */
    float     sleep_time;           /* seconds it has been slow enough to sleep */
    Uint32    asleep;               /* 1: asleep (still, skipped by the solver) */
    Sint32    island;               /* the solver's: the island it is in this step */
    float     island_rest;          /* the solver's: on an island's first body, the least sleep_time in it */
    Uint32    category, mask;
    Rigid3Box box;                  /* the box round it this step, grown by its move */
    Sint32    user;
} Rigid3Body;

/* A convex solid, in its own axes with its centre of mass at (0, 0, 0):
 * corners, faces (planes, and the corners round each, anticlockwise from
 * outside) and edges (two corners, and the faces on either side). Made by
 * rigid3_add_hull from a brush; only read after. */
typedef struct Rigid3Hull {
    Sint32    corner_count, face_count, edge_count;
    Vec3      corners[RIGID3_HULL_CORNERS];
    Plane3    planes[RIGID3_HULL_FACES];            /* face f's plane: normal out, dot(normal, p) <= dist inside */
    Sint32    face_first[RIGID3_HULL_FACES];        /* face f's corners are face_corners[face_first[f] ..] */
    Sint32    face_size[RIGID3_HULL_FACES];         /* ... this many of them */
    Uint8     face_corners[RIGID3_HULL_FACE_CORNERS];
    Uint8     edges[RIGID3_HULL_EDGES][4];          /* corner a, corner b, the face with a -> b in its loop, the other face */
    float     volume;                               /* cubic metres */
    Rigid3Sym inertia;                              /* of the solid at 1 kg per cubic metre, about its centre */
    Rigid3Box bounds;                               /* the box round its corners */
} Rigid3Hull;

/* One contact point of a manifold (the solver's numbers, kept between steps). */
typedef struct Rigid3Point {
    Vec3  local_a;                       /* the point in body a's own axes (to know it again next step) */
    Vec3  ra, rb;                        /* from each body's centre to the point, at the step's start */
    float separation;                    /* at the step's start, minus dot(rb - ra, normal) */
    float normal_impulse;                /* the push along the normal, N s per substep (warm starting) */
    float tangent_impulse1, tangent_impulse2;   /* the rub along the two tangents */
    float normal_mass, tangent_mass1, tangent_mass2;   /* 1 / how hard each direction is to change */
    float approach;                      /* the speed along the normal before the solve (bouncing) */
    float max_impulse;                   /* the largest push of this step (a "was it hit" for sounds) */
} Rigid3Point;

/* Two bodies near each other: what touches, where, and how hard. */
typedef struct Rigid3Manifold {
    Uint32      used;
    Sint32      a, b;                    /* body numbers, a < b */
    Sint32      count;                   /* points 0 .. RIGID3_POINTS */
    Vec3        normal;                  /* from a towards b, length 1 */
    Vec3        tangent1, tangent2;      /* at right angles to it and to each other */
    float       friction, restitution;
    float       rolling;                 /* the larger of the two bodies' */
    Vec3        rolling_impulse;         /* the turning push against rolling and spinning (warm starting) */
    Rigid3Point points[RIGID3_POINTS];
} Rigid3Manifold;

/* The four joints. */
typedef enum Rigid3JointKind {
    RIGID3_JOINT_BALL = 0,
    RIGID3_JOINT_HINGE = 1,
    RIGID3_JOINT_DISTANCE = 2,
    RIGID3_JOINT_FIXED = 3,
} Rigid3JointKind;

/* What rigid3_add_joint makes a joint from (rigid3_joint_def: a ball joint).
 * The anchor and the axis are given in the WORLD, where the bodies stand when
 * it is made; the joint remembers them in each body's own axes. */
typedef struct Rigid3JointDef {
    Rigid3JointKind kind;
    int   a, b;                 /* body numbers; b = -1: body a is tied to the world itself */
    Vec3  anchor;               /* the shared point (DISTANCE: the point on a) */
    Vec3  anchor_b;             /* DISTANCE: the point on b (the length is how far apart they are now) */
    Vec3  axis;                 /* HINGE: the axis it turns about (any length but 0) */
    bool  rope;                 /* DISTANCE: only pulls (a rope), never pushes */
    bool  limit;                /* HINGE: keep the turn between lower and upper ... */
    float lower, upper;         /* ... radians from where it was made, lower <= 0 <= upper */
    float motor_speed;          /* HINGE: turn at this speed, rad/s ... */
    float motor_torque;         /* ... with at most this torque, N m (0: no motor) */
    bool  collide;              /* the two bodies still collide with each other (false: they pass through) */
} Rigid3JointDef;

/* One joint, in the world's array (the solver's numbers kept between steps). */
typedef struct Rigid3Joint {
    Uint32 used, kind;
    Sint32 a, b;                         /* b = -1: the world */
    Uint32 rope, limit, collide;
    Vec3   local_a, local_b;             /* the anchors in each body's own axes (b = -1: in the world) */
    Vec3   axis_a, axis_b;               /* HINGE: the axis in each body's axes */
    Vec3   perp_b1, perp_b2;             /* HINGE: two directions at right angles to axis_b, in b's axes */
    Vec3   ref_a, ref_b;                 /* HINGE: the direction of angle 0, in each body's axes */
    Quat   rel_rot;                      /* FIXED: b's facing seen from a, when made */
    float  length;                       /* DISTANCE */
    float  lower, upper, motor_speed, motor_torque;
    Vec3   ra, rb;                       /* the solver's: the anchors from the centres, at the step's start */
    Vec3   gap;                          /* the solver's: the anchors' gap at the step's start */
    Vec3   linear_impulse, angular_impulse;   /* kept for warm starting */
    float  axial_impulse, lower_impulse, upper_impulse, motor_impulse;
} Rigid3Joint;

/* The world's header: its settings, counts, and where its arrays start in
 * the block (byte offsets from the header, set by rigid3_init). */
typedef struct Rigid3World {
    Uint32 bytes;                        /* the whole block */
    Sint32 max_bodies, max_hulls, max_joints, max_manifolds;
    Sint32 body_count;                   /* bodies 0 .. body_count - 1 may be used (the high-water mark) */
    Sint32 hull_count, joint_count;      /* the same for hulls and joints */
    Sint32 manifold_count;               /* manifolds alive, listed in key order */
    Sint32 order_count;                  /* bodies in the sort and sweep's order */
    Vec3   gravity;                      /* m/s^2: (0, -9.81, 0) */
    Sint32 substeps;                     /* the step cut into this many (4) */
    float  contact_hertz, contact_damping;   /* the contacts' spring: 60 a second (at most a quarter of the substeps), 10 times "just enough" damping */
    float  joint_hertz, joint_damping;       /* the joints' spring: 60, 2 */
    float  restitution_speed;            /* closing slower than this (1 m/s) never bounces */
    float  max_speed, max_spin;          /* 100 m/s, 100 rad/s: no body goes faster */
    Uint32 steps;                        /* steps taken */
    /* What the last step did (for a readout and the tests). */
    Sint32 pairs_dropped;                /* pairs that found no free manifold (raise the manifolds) */
    Sint32 awake, points, islands;       /* awake dynamic bodies, contact points, islands */
    Uint32 off_bodies, off_hulls, off_joints, off_manifolds, off_slots, off_slots2, off_keys, off_order;
} Rigid3World;

/* The caller's block: the header, then the arrays (bodies, hulls, joints,
 * manifolds), then the solver's lists: the manifolds in key order (two
 * lists), the candidate pairs' keys, the bodies in sweep order. Declare it as
 * a type and keep one where it lives (a game's World, a lab's state, a
 * 'static'): it is big (about 300 bytes a body and 350 a manifold).
 *     typedef RIGID3_STORE(128, 8, 16, 512) MyRigid;   // then: MyRigid store; rigid3_init(&store.world, sizeof store, 128, 8, 16, 512); */
#define RIGID3_STORE(bodies, hulls, joints, manifolds) \
    struct {                                           \
        Rigid3World    world;                          \
        Rigid3Body     body[bodies];                   \
        Rigid3Hull     hull[hulls];                    \
        Rigid3Joint    joint[joints];                  \
        Rigid3Manifold manifold[manifolds];            \
        Sint32         slots[manifolds];               \
        Sint32         slots2[manifolds];              \
        Uint32         keys[manifolds];                \
        Sint32         order[bodies];                  \
    }

/* ---- The world ------------------------------------------------------------------ */

/* Starts a world, empty, in the block whose header is '*w' and whose size is
 * 'bytes' (sizeof the RIGID3_STORE struct): every byte zeroed, the settings
 * set (gravity down, four substeps, the springs above). The four counts must
 * be those the store was declared with (at least 1 each; at most
 * RIGID3_MAX_BODIES bodies): false, and nothing done, when they do not add up
 * to 'bytes'. */
bool rigid3_init(Rigid3World *w, Uint32 bytes, int max_bodies, int max_hulls, int max_joints, int max_manifolds);

/* One step of 'dt' seconds (the game's tick: GAME_TICK_DT): the broad and
 * narrow phase, islands and sleep, the solver. Every body's prev_pos and
 * prev_rot become where it was before. A dt of 0 or below does nothing. */
void rigid3_step(Rigid3World *w, float dt);

/* The bodies' array (body_count of them may be used), read only; one body
 * (NULL for a number not in use). */
const Rigid3Body *rigid3_bodies(const Rigid3World *w);
const Rigid3Body *rigid3_body(const Rigid3World *w, int id);
/* The joints' and manifolds' arrays, read only (for drawing and the tests);
 * rigid3_manifold_at(w, i) is the i-th manifold alive in key order
 * (0 .. manifold_count - 1). */
const Rigid3Joint *rigid3_joints(const Rigid3World *w);
const Rigid3Manifold *rigid3_manifold_at(const Rigid3World *w, int i);
/* A hull (NULL for a number not made). */
const Rigid3Hull *rigid3_hull(const Rigid3World *w, int hull);

/* A number made from every body's place, facing, speed and spin and the
 * world's step count (FNV-1a over their bytes): two worlds that agree have
 * the same; a replay or a test compares it. */
Uint64 rigid3_fingerprint(const Rigid3World *w);

/* ---- Bodies and hulls ----------------------------------------------------------- */

/* A dynamic body of 'shape' and 'size' at rest at the world's middle (the
 * defaults of Rigid3BodyDef above). */
Rigid3BodyDef rigid3_body_def(Rigid3Shape shape, Vec3 size);

/* Adds a body; returns its number, or -1 when the world is full or the
 * definition is not usable (a size of 0 or below, a hull not made). The
 * definition is only read. */
int rigid3_add(Rigid3World *w, const Rigid3BodyDef *def);

/* Removes body 'id', the joints on it and its manifolds; what touched it
 * wakes. Its number is free for the next rigid3_add. */
void rigid3_remove(Rigid3World *w, int id);

/* Makes a hull from the convex solid 'b' (only read; its bevels are not
 * used): its corners welded, faces and edges found, its volume and inertia
 * worked out, all moved so its centre of mass is at (0, 0, 0). '*centre'
 * (may be NULL) gets where that centre was in b's own coordinates: a body of
 * this hull at pos = centre stands where the brush stood. Returns the hull's
 * number, or -1 (the hulls are full, or b has more corners or edges than a
 * hull holds, or is not a closed solid). */
int rigid3_add_hull(Rigid3World *w, const Brush3 *b, Vec3 *centre);

/* A level's brush as a STATIC body: a box when its planes all face along the
 * axes (no hull used), else a hull of its own. Returns the body's number, or
 * -1 as rigid3_add and rigid3_add_hull. */
int rigid3_add_brush(Rigid3World *w, const Brush3 *b, float friction, float restitution, int user);

/* Puts body 'id' at 'pos' facing 'rot' with velocity 'vel' and spin 'spin'
 * at once (a respawn, a teleport): no sweep, drawn there at once (prev_ too).
 * It and what touched it wake. */
void rigid3_set_pose(Rigid3World *w, int id, Vec3 pos, Quat rot, Vec3 vel, Vec3 spin);

/* A KINEMATIC body is to be at 'pos' facing 'rot' after the next step of
 * 'dt': its velocity and spin are set to get it there (so what it meets is
 * pushed as by something moving at that speed). Call it every tick before
 * rigid3_step, with where the game moved it (the player's box after its
 * pmove3_tick, a lift's next height). Does nothing for other bodies. */
void rigid3_move_kinematic(Rigid3World *w, int id, Vec3 pos, Quat rot, float dt);

/* Wakes body 'id' (and, at the next step, its island). */
void rigid3_wake(Rigid3World *w, int id);

/* Gives dynamic body 'id' a sudden push 'impulse' (newton seconds: kg m/s)
 * at world point 'at': it speeds up by impulse / mass and starts turning
 * about its centre as the push is off it. Wakes it. A shot: the bullet's
 * mass times its speed, along the shot, at where it hit. */
void rigid3_apply_impulse(Rigid3World *w, int id, Vec3 impulse, Vec3 at);

/* The velocity of the point 'at' (world) of body 'id': its velocity plus its
 * spin crossed with the way from its centre to the point (what a body
 * standing on it is carried along at). Zero for a number not in use. */
Vec3 rigid3_point_velocity(const Rigid3World *w, int id, Vec3 at);

/* Where body 'id' is drawn 'alpha' (0 .. 1) of the way from the last step's
 * start to now: its place blended in a straight line, its facing the short
 * way round (quat_nlerp). Both outputs are the caller's. False (and nothing
 * written) for a number not in use. */
bool rigid3_pose(const Rigid3World *w, int id, float alpha, Vec3 *pos, Quat *rot);

/* The box round body 'id' as it stands now (not grown): its shape turned. */
Rigid3Box rigid3_body_bounds(const Rigid3World *w, int id);

/* ---- Joints ----------------------------------------------------------------------- */

/* A ball joint of bodies a and b at 'anchor' (the other fields: off). */
Rigid3JointDef rigid3_joint_def(Rigid3JointKind kind, int a, int b, Vec3 anchor);

/* Adds a joint; returns its number, or -1 when the joints are full or a body
 * number is not in use (or a is b, or neither is dynamic). Wakes both. */
int rigid3_add_joint(Rigid3World *w, const Rigid3JointDef *def);

/* Removes joint 'id'; its bodies wake. */
void rigid3_remove_joint(Rigid3World *w, int id);

/* A hinge's turn now, radians from where it was made (about its axis on a,
 * the right-hand way); 0 for any other joint. */
float rigid3_hinge_angle(const Rigid3World *w, int id);

/* ---- Questions: rays, the walking body ---------------------------------------- */

/* Where a ray first meets a body. */
typedef struct Rigid3RayHit {
    int   body;       /* -1: nothing */
    float distance;   /* metres along the ray (its 'dir' is made length 1) */
    Vec3  point;      /* where it meets the surface */
    Vec3  normal;     /* the surface's normal there, out of the body */
} Rigid3RayHit;

/* The first body the ray from 'origin' along 'dir' (any length but 0) meets
 * within 'max_distance' metres; static bodies only when 'statics'. Exact for
 * every shape. Ties go to the lower number. */
Rigid3RayHit rigid3_raycast(const Rigid3World *w, Vec3 origin, Vec3 dir, float max_distance, bool statics);

/* Clips the move of an upright box (centre start..end, 'half' its half size:
 * a walking body's, physics/pmove3d.h) by every NON-static body whose
 * category the 'mask' takes, into trace 't' (as brush3_trace_clip: the
 * caller begins and finishes it). Body k is hit number first_hit + k. Boxes
 * and hulls are their planes; a ball is exact; a pill is traced as the box
 * round it in its own axes. A body the box already overlaps at 'start' is
 * left out: the walker walks out of it instead of being stuck or thrown (a
 * crate dropped on the player, one shoved under its feet). The player's own
 * kinematic box (rigid3_move_kinematic) is given a category of its own that
 * 'mask' leaves out. Read only. */
void rigid3_trace_box(const Rigid3World *w, Vec3 start, Vec3 end, Vec3 half, Uint32 mask, Trace3 *t, int first_hit);

/* The body a hit number of rigid3_trace_box names (k for first_hit + k, when
 * k is a body), or -1. */
int rigid3_trace_body(const Rigid3World *w, int hit, int first_hit);

/* ---- Small sums the step uses, for the tests ---------------------------------- */

/* atan2(y, x) to about 1e-5 radians, with + - * / only (so the same on every
 * machine: see above). (0, 0) gives 0. */
float rigid3_atan2(float y, float x);

/* Two unit directions at right angles to unit 'n' and to each other, made
 * without a branch on anything but n's own numbers (the same n gives the
 * same pair everywhere). */
void rigid3_tangents(Vec3 n, Vec3 *t1, Vec3 *t2);
