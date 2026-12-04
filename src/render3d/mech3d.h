/* =============================================================================
 * render3d/mech3d.h: rigs of RIGID PARTS for machines, drawn into the lit pass
 *
 * WHAT. Five posed machines in the manner of the props' humanoid and
 * quadruped (render3d/props3d.h), but built as a machine is: every part a
 * rigid piece of armour on a joint, legs that PLANT their feet, a head or a
 * gun that turns to a target, and parts that can fly apart:
 *   a WALKER: two digitigrade ("chicken-walker") legs under a torso pod
 *     with a glowing sensor eye and a gun on each shoulder;
 *   a CRAWLER: a low hull on four or six jointed legs, knees high, with a
 *     small sensor head that turns;
 *   a TURRET: a base, a yaw ring with a yoke, a pitching cradle of barrels
 *     with its sensor;
 *   a DRONE: a hovering pod on four ducted rotors, a big lens, a gun slung
 *     under it; it bobs, and tilts into its motion;
 *   a STRIDER: a heavy hull high on four long legs, a head on a neck with
 *     cannons under its chin: a boss, or a shape on a skyline.
 *
 * THE PATTERN, the same for every rig (walker shown):
 *   1. a LOOK-AND-PROPORTIONS struct from its *_default (a value: change
 *      its fields freely; its Mech3Look holds the colours, the glow, the
 *      hit flash, the scale, a seed for small differences, and the textured
 *      surfaces it wears);
 *   2. a POSE (Mech3Pose: one small struct for all five) from the pose
 *      makers: walking by a phase, firing, flinching, dead; mixed freely;
 *      mech3_<rig>_aim turns its head or gun to a point;
 *   3. mech3_<rig>_frames works out where every part is (Mech3Frames: a
 *      frame a part, plus the eye and muzzle points in the world), with no
 *      drawing: a game reads the muzzle for its bolt, the eye for its sight;
 *   4. mech3_<rig>_draw draws the parts where the frames say. To BLOW IT
 *      APART a game keeps the frames of the moment it died and draws them
 *      through mech3_burst(t): every part then tumbles on its own.
 *   mech3_<rig> does 3 and 4 in one call.
 *
 * LEGS PLANT. A leg is two bones from a hip to a foot target, solved by
 * mech3_ik2 (the knee's place from two lengths and the side it bends to).
 * The foot target comes from the GAIT: mech3_gait_step says, for a phase,
 * whether a foot is on the ground (moving back under the body at the
 * body's speed, so it stays put in the world) or swinging forward in an
 * arc. A rig's 'cycle' is the metres its body travels in one turn of the
 * phase: a game that advances the phase by 2 pi / cycle radians a metre
 * walked (systems/walker3d.h: Walker3Config.stride) sees no foot slide.
 *
 * SKINS. With look.surface above 0 the armour wears that textured surface
 * (render3d/depth3d_surface.h), each part's pictures laid in the part's own
 * frame (render3d/depth3d_space.h: one more draw call a skinned part, so
 * about 12 a machine), tinted by look.armour. With none, the armour is its
 * colour with a shine (depth3_set_shine).
 *
 * AXES as render3d/math3d.h and the props': a rig stands on its ROOT frame
 * (at its feet, facing the frame's z, x to its right); the drone's root is
 * its middle, in the air. Angles in radians; an aim's yaw is positive to
 * the right, its pitch positive UP.
 *
 * OWNERSHIP: everything is a value or BORROWED for the call; nothing
 * allocates or keeps state. A Mech3Frames is about 2 KB: fine on the stack,
 * or kept by a game for each machine it has blown apart. Pure but for the
 * faces added to the Depth3; with a collecting pass (depth3_begin_collect)
 * a test counts them. No events: the rules of a machine are a game's, or
 * systems/walker3d.h's.
 *
 * COST: a walker is about 2,700 triangles, a crawler 2,300 with six legs
 * (1,800 with four), a turret 1,300, a drone 1,250, a strider 3,100: the
 * chamfered plates and round barrels are what they cost. All streamed each
 * frame: thirty machines in view are a third of the pass's vertices.
 *
 * MACHINES (labs/game/lab_machines.c) is the lab.
 *
 * Example (as labs/game/lab_machines.c draws its walker):
 *     Mech3Walker walker = mech3_walker_default();
 *     walker.look.surface = 5;                              // optional: armour plating that rides with each part
 *     Mech3Pose pose = mech3_pose_walk(m->walk, 1.0f);      // the phase from the game (a Walker3's 'walk')
 *     if (firing) pose = mech3_pose_fire(pose, shot_t);     // 0..1 through the shot: the recoil
 *     const Frame3 root = frame3_yaw(feet, yaw);
 *     mech3_walker_aim(&root, &walker, &pose, target);      // the torso and guns turn to it
 *     Mech3Frames fr;
 *     mech3_walker_frames(&root, &walker, &pose, &fr);
 *     mech3_walker_draw(d, &walker, &fr);
 *     const Vec3 muzzle = fr.muzzle[0];                     // where its bolt starts, in the world
 *     const Props3Solid box = mech3_walker_box(&walker);    // its hit box, in the root's frame
 *     props3_solid_box(&root, &box, &lo, &hi);
 *     // dead: the parts of the moment it died, each tumbling
 *     Mech3Frames flying;
 *     mech3_burst(&died_frames, &flying, died_centre, seed, seconds_since, 5.0f, mech3_floor_flat, &floor_y);
 *     mech3_walker_draw(d, &walker, &flying);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render3d/depth3d.h"
#include "render3d/shape3d.h"
#include "render3d/props3d.h"   /* Props3Solid: a rig's hit box */

/* ---- What every rig shares ----------------------------------------------------- */

enum {
    MECH3_MAX_PARTS   = 32,   /* frames in a Mech3Frames */
    MECH3_MAX_MUZZLES = 4,    /* muzzle points in one */
};

/* A machine's LOOK: its colours and what it wears. Each rig's *_default
 * fills one (a pale armour on dark metal, an eye in the rig's own colour). */
typedef struct Mech3Look {
    float scale;             /* 1: the rig's own size (0 or less counts as 1) */
    Uint32 seed;             /* small differences: an antenna, a stripe, a plate (the same seed, the same machine) */
    Paint armour;            /* the plates */
    Paint metal;             /* the frame under them: joints, pistons, barrels */
    Paint accent;            /* markings: a stripe, a pad, a fin */
    Paint eye;               /* the sensor's glow, and the muzzles' flash */
    float glow;              /* a faint glow added to every part, so it reads in the dark */
    float hurt;              /* 0..1: a hit's flash (props3_hurt_paint) */
    float shine, gloss;      /* the unskinned armour's shine (depth3_set_shine: 0..1 each) */
    int   surface;           /* the textured surface the ARMOUR wears (1..DEPTH3_MAX_SURFACES; 0: none) */
    int   surface_metal;     /* ... and the frame (0: none) */
    float surface_size;      /* metres of a part one metre of the pictures covers (0 counts as 1) */
    Color tint;              /* the colour skinned armour and accent are drawn in over their pictures (alpha 0: the paint's own colour) */
    Color tint_metal;        /* ... and the skinned frame (alpha 0: the metal's own colour) */
    float wear;              /* 0..1: the share of the parts that are WORN, picked by the look's seed and the part's index (0: none) */
    int   surface_worn;      /* the surface a worn part's armour and accent wear instead of 'surface' (0: the same one) */
    Color tint_worn;         /* the tint a worn skinned part is drawn in (alpha 0: 'tint') */
} Mech3Look;

/* The engine's look: pale grey armour on gunmetal, an orange stripe and a
 * red eye glowing 2.5, a faint glow of 0.04, some shine, no surfaces, no
 * tints, no wear.
 *
 * A surface that is NOT LOADED (render3d/depth3d_surface.h:
 * depth3_surface_usable) is left out: the part is drawn as an unskinned one
 * is, in its paint's colour, so a look can name its surfaces without asking
 * whether the pictures arrived. WEAR is how a unit shows its age: with
 * 'wear' 0.5 and a 'surface_worn' about half the parts (each by the look's
 * seed and its own number, so the same machine always has the same worn
 * plates) wear that second surface in 'tint_worn'; 1: every part is worn. */
Mech3Look mech3_look_default(void);

/* A machine's POSE: what it is doing, as a few numbers every rig reads its
 * own way. Made by the pose makers below; all zero is standing still. */
typedef struct Mech3Pose {
    float phase;             /* the gait's cycle, radians (a full turn: every leg has stepped once); a drone's bob */
    float stride;            /* 0 standing .. 1 walking at full stride */
    float aim_yaw;           /* the head, torso or ring turned to its target: radians to the right of the root's z ... */
    float aim_pitch;         /* ... and up from level */
    float fire;              /* 0 .. 1: the recoil of a shot (1 at the instant it fires) and its muzzle flash */
    float flinch;            /* 0 .. 1: thrown back by a hit */
    float strike;            /* 0 .. 1: a blow from close: the body thrown forward and the head or torso down (the walker,
                              * the crawler and the strider; the turret and the drone ignore it) */
    float dead;              /* 0 standing .. 1 collapsed, its eye dark */
    float lean_x, lean_z;    /* -1 .. 1: a hovering rig tilting into its motion (to its right, ahead) */
    float spin;              /* radians: a drone's rotors, a vent, anything that turns with the clock */
} Mech3Pose;

/* The pose makers: pure, a pose returned by value. Walking: 'phase' the
 * cycle, 'stride' 0 (standing: a slow idle sway from the phase) .. 1. */
Mech3Pose mech3_pose_walk(float phase, float stride);
/* Hovering at 'time' seconds: the bob's phase and the rotors' spin from the
 * clock, the lean from the speed it moves at in its own frame ('right' and
 * 'ahead', each -1..1 of its top speed). */
Mech3Pose mech3_pose_hover(float time, float right, float ahead);
/* 'base' firing, 't' 0..1 through the shot: the recoil kicks at once and
 * eases back (fire = (1 - t) squared; before 0 or past 1: none). */
Mech3Pose mech3_pose_fire(Mech3Pose base, float t);
/* 'base' flinching, 't' 0..1 through it: thrown back and recovering (flinch = sin(pi t)). */
Mech3Pose mech3_pose_hurt(Mech3Pose base, float t);
/* 'base' striking, 't' 0..1 through the blow (clamped): the body lunges forward and comes back (strike = sin(pi t)), so
 * 0 and 1 are the walk's own pose and 0.5 the furthest forward. For an attack from close; a gun's recoil is mech3_pose_fire. */
Mech3Pose mech3_pose_strike(Mech3Pose base, float t);
/* 'base' going down, 't' 0..1 (clamped): its stride stops, it collapses. */
Mech3Pose mech3_pose_dead(Mech3Pose base, float t);
/* 'a' to 'b' by 'k' (clamped to 0..1), field by field; the two aim angles
 * and the phase take the short way round. 'a' and 'b' are read only. */
Mech3Pose mech3_pose_mix(const Mech3Pose *a, const Mech3Pose *b, float k);

/* The yaw and pitch (out; neither NULL) that turn something pivoting at
 * 'pivot' (a point of the world) on the root frame 'root' to face
 * 'target': yaw to the right of the root's z (-pi..pi), pitch up from the
 * root's level (-pi/2..pi/2). A target on the pivot: both 0. Pure. */
void mech3_aim_angles(const Frame3 *root, Vec3 pivot, Vec3 target, float *yaw, float *pitch);

/* ---- Legs: two-bone IK and the gait (pure; the tests check them) -------------- */

/* One solved leg: where its knee is, where its foot really is (the target,
 * or as near as the leg reaches), and whether it reached. */
typedef struct Mech3Leg {
    Vec3 knee, foot;
    bool reached;
} Mech3Leg;

/* A leg of two bones, 'upper' long from 'hip' to the knee and 'lower' from
 * the knee to the foot, placed so the foot is at 'foot' with the knee out
 * on the side 'bend' points to (any direction not along the leg: forward
 * for a knee, back for a bird's ankle, up for a spider's). A target too
 * far (or too near) is reached as nearly as the bones allow: the foot
 * returned is then short of it, and 'reached' false. Both bones keep their
 * lengths exactly, always. */
Mech3Leg mech3_ik2(Vec3 hip, Vec3 foot, float upper, float lower, Vec3 bend);

/* Where one foot is in its step. */
typedef struct Mech3Step {
    float along;             /* 0.5 (as far ahead as it steps) .. -0.5 (as far back), of its stride */
    float lift;              /* 0 on the ground .. 1 at the top of its swing */
    bool  planted;           /* on the ground, carrying the body */
} Mech3Step;

/* The step of a foot whose cycle is 'offset' radians ahead of 'phase',
 * spending 'duty' of each cycle on the ground (0.1..0.9; above a half and
 * a two-legged rig always has a foot down). Planted, it moves back at an
 * even rate from 0.5 to -0.5 (the body passing over it); swinging, it
 * lifts and eases forward again. Continuous all the way round. */
Mech3Step mech3_gait_step(float phase, float offset, float duty);

/* ---- Frames and pieces ---------------------------------------------------------- */

/* Where every part of one posed rig is: a frame a part (indexed by the
 * rig's own enum; 'count' of them), each with its origin at the joint the
 * part turns about and carrying the rig's scale; and the points a game
 * asks for, in the world. Written whole by mech3_<rig>_frames. */
typedef struct Mech3Frames {
    Frame3 f[MECH3_MAX_PARTS];
    int    count;
    Vec3   eye;                         /* the sensor: where it sees from */
    Vec3   aim;                         /* the way its weapons point, length 1 */
    Vec3   muzzle[MECH3_MAX_MUZZLES];   /* where its shots start */
    int    muzzles;
    Vec3   centre;                      /* its middle: what a blast throws its parts away from */
    float  fire, power, spin;           /* from the pose, for the drawing: the muzzle flash, 1 - dead (the eye's
                                         * glow), the rotors' turn */
    float  stride;                      /* ... and the stride (a thruster's glow) */
} Mech3Frames;

/* The FLOOR a burst's parts come to rest on: the height of the highest
 * floor at or below 'at' (a point of the world), at its x and z; 'user' is
 * the pointer given to mech3_burst, read only. Pure: it may be asked
 * about the same point again. A game answers from its level (the tops of
 * the solids under the point); the answer for a point with none is the
 * game's to choose (the height it started from, say). */
typedef float (*Mech3Floor)(Vec3 at, const void *user);

/* A Mech3Floor for ONE flat floor: 'user' points to its height, a float
 * (the caller's; read only). Pass NULL as 'floor_at' to mech3_burst for a flat floor at y = 0. */
float mech3_floor_flat(Vec3 at, const void *user);

/* The parts of 'at' 't' seconds after a blast at 'centre' threw them, into
 * '*out' (out; may not be 'at' itself): each part flies out from the
 * centre at about 'force' metres a second (its own share and way from
 * 'seed' and its index), turns about an axis of its own, falls, and comes
 * to rest on the floor that 'floor_at' (NULL: y = 0) gives under the place it
 * lands (asked at the part's start, then where that fall ends, from the
 * part's starting height: a part thrown off a ledge comes down to the
 * lower floor), lying as it landed, no bounce. The
 * points and the flash are carried over; power is 0 (dark). t <= 0: 'at'
 * as it is. Pure: the same arguments, the same pieces, so a game stores
 * only the moment of death. 'at' is read only. */
void mech3_burst(const Mech3Frames *at, Mech3Frames *out, Vec3 centre, Uint32 seed, float t, float force, Mech3Floor floor_at, const void *user);

/* ---- The walker ------------------------------------------------------------------- */

/* The walker's parts (indices into a Mech3Frames). A bone's frame has its
 * origin at the joint it hangs from and its y back along the bone to that
 * joint (the foot end at -y), as the humanoid's limbs. The torso's origin
 * is the waist it turns on; a gun's the shoulder it pitches about. */
typedef enum Mech3WalkerPart {
    MECH3_WALKER_PELVIS, MECH3_WALKER_TORSO, MECH3_WALKER_GUN_L, MECH3_WALKER_GUN_R,
    MECH3_WALKER_THIGH_L, MECH3_WALKER_THIGH_R, MECH3_WALKER_SHIN_L, MECH3_WALKER_SHIN_R,
    MECH3_WALKER_TARSUS_L, MECH3_WALKER_TARSUS_R, MECH3_WALKER_FOOT_L, MECH3_WALKER_FOOT_R,
    MECH3_WALKER_PARTS
} Mech3WalkerPart;

/* A WALKER's proportions and look (mech3_walker_default). */
typedef struct Mech3Walker {
    Mech3Look look;
    float hip_height;        /* metres from the ground to its hips, standing */
    float thigh, shin, tarsus;   /* the three bones of a leg, hip to toe */
    float stance;            /* half the distance between its feet */
    float cycle;             /* metres its body travels in one turn of the phase (both legs step once) */
    float step_height;       /* how high a swinging foot lifts */
    float duty;              /* the share of a cycle each foot is planted */
    float aim_yaw_max, aim_pitch_max;   /* how far the torso turns and its guns pitch */
    int   barrels;           /* barrels a gun (1 or 2) */
} Mech3Walker;

/* The engine's walker: about 1.9 m to the top of its torso, hips at 1.08 m, 1.9 m a cycle, two barrels a gun, an orange eye. */
Mech3Walker mech3_walker_default(void);
/* Sets the pose's aim so the torso faces 'target' (a point of the world)
 * as far as the rig allows. 'root' and 'w' are read only; '*pose' is changed. */
void mech3_walker_aim(const Frame3 *root, const Mech3Walker *w, Mech3Pose *pose, Vec3 target);
/* Every part's frame, the eye, both muzzles (left, then right) and the aim, into '*out'. */
void mech3_walker_frames(const Frame3 *root, const Mech3Walker *w, const Mech3Pose *pose, Mech3Frames *out);
/* Draws the parts where 'fr' puts them into 'd'. 'w' and 'fr' are read only. */
void mech3_walker_draw(Depth3 *d, const Mech3Walker *w, const Mech3Frames *fr);
/* mech3_walker_frames then mech3_walker_draw. */
void mech3_walker(Depth3 *d, const Frame3 *root, const Mech3Walker *w, const Mech3Pose *pose);
/* Its hit box standing, in the root's frame (props3_solid_box gives the world's). Pure. */
Props3Solid mech3_walker_box(const Mech3Walker *w);

/* ---- The crawler ------------------------------------------------------------------ */

enum { MECH3_CRAWLER_MAX_LEGS = 6 };

/* The crawler's parts. Leg i (0: front left, 1: front right, then back
 * along the body, left before right) has its FEMUR at MECH3_CRAWLER_LEG + 2 i
 * (hip to knee) and its TIBIA at MECH3_CRAWLER_LEG + 2 i + 1 (knee to foot). */
typedef enum Mech3CrawlerPart {
    MECH3_CRAWLER_BODY, MECH3_CRAWLER_HEAD, MECH3_CRAWLER_LEG,
    MECH3_CRAWLER_PARTS = MECH3_CRAWLER_LEG + 2 * MECH3_CRAWLER_MAX_LEGS
} Mech3CrawlerPart;

/* A CRAWLER's proportions and look (mech3_crawler_default). */
typedef struct Mech3Crawler {
    Mech3Look look;
    int   legs;              /* 4 or 6 */
    float length, width;     /* the hull, metres */
    float ride;              /* metres from the ground to the hull's underside, standing */
    float femur, tibia;      /* a leg's two bones */
    float reach;             /* metres out from the hull's side a foot stands */
    float cycle;             /* metres its body travels in one turn of the phase */
    float step_height, duty;
    float aim_yaw_max, aim_pitch_max;   /* the head's */
} Mech3Crawler;

/* The engine's crawler: six legs, a hull 1.1 m long 0.26 m off the ground, 0.75 m tall at the knees, a yellow eye. */
Mech3Crawler mech3_crawler_default(void);
/* As the walker's five. The eye is the head's lens; one muzzle, under it. */
void mech3_crawler_aim(const Frame3 *root, const Mech3Crawler *c, Mech3Pose *pose, Vec3 target);
void mech3_crawler_frames(const Frame3 *root, const Mech3Crawler *c, const Mech3Pose *pose, Mech3Frames *out);
void mech3_crawler_draw(Depth3 *d, const Mech3Crawler *c, const Mech3Frames *fr);
void mech3_crawler(Depth3 *d, const Frame3 *root, const Mech3Crawler *c, const Mech3Pose *pose);
/* Its hit box: LOW (the hull and its head, not the knees over it). Pure. */
Props3Solid mech3_crawler_box(const Mech3Crawler *c);

/* ---- The turret ------------------------------------------------------------------- */

/* The turret's parts: the base stands still, the ring turns on it (the
 * aim's yaw), the cradle pitches in the ring's yoke (its origin: the trunnion). */
typedef enum Mech3TurretPart {
    MECH3_TURRET_BASE, MECH3_TURRET_RING, MECH3_TURRET_CRADLE,
    MECH3_TURRET_PARTS
} Mech3TurretPart;

/* A TURRET's proportions and look (mech3_turret_default). */
typedef struct Mech3Turret {
    Mech3Look look;
    float height;            /* metres from its foot to the trunnion the guns pitch about */
    float radius;            /* the base plate's */
    int   barrels;           /* 1..4, side by side */
    float barrel_length;
    float pitch_min, pitch_max;   /* how far the cradle pitches (radians: negative down) */
    float scan;              /* radians either way it sweeps while idle (mech3_turret_idle) */
} Mech3Turret;

/* The engine's turret: its guns 0.85 m up, two barrels 0.6 m long, pitching -0.5..1.0, a red eye. */
Mech3Turret mech3_turret_default(void);
/* An idle turret's pose at 'time' seconds: sweeping slowly from side to side, level. Pure. */
Mech3Pose mech3_turret_idle(const Mech3Turret *t, float time);
/* As the walker's five. The ring turns all the way round; the muzzles are its barrels', left to right. */
void mech3_turret_aim(const Frame3 *root, const Mech3Turret *t, Mech3Pose *pose, Vec3 target);
void mech3_turret_frames(const Frame3 *root, const Mech3Turret *t, const Mech3Pose *pose, Mech3Frames *out);
void mech3_turret_draw(Depth3 *d, const Mech3Turret *t, const Mech3Frames *fr);
void mech3_turret(Depth3 *d, const Frame3 *root, const Mech3Turret *t, const Mech3Pose *pose);
/* Its hit box: the base plate's width, from the ground to the sensor above the trunnion. The barrels reach past it (see
 * mech3_turret_reach): a shot that meets only the barrels misses. Pure. */
Props3Solid mech3_turret_box(const Mech3Turret *t);
/* How far the muzzles are from the turret's vertical axis at most, in metres (the guns level, an outer barrel's tip; the
 * look's scale counts): the radius a game widens a hit box to, or keeps people away by, when the guns count. Pure. */
float mech3_turret_reach(const Mech3Turret *t);
/* The solid of its BASE alone, the part a game lets block the way (the
 * cradle turns and pitches over it, so a shot and a sight pass above):
 * the base plate's width less 'inset' metres on each side (never under 5 cm
 * a half), standing up 'share' (0..1) of the way to the trunnion the guns
 * pitch about, so the machine sees and fires over its own solid. In the
 * root's frame, like the other boxes; the look's scale counts. Pure. */
Props3Solid mech3_turret_solid(const Mech3Turret *t, float inset, float share);

/* ---- The drone -------------------------------------------------------------------- */

/* The drone's parts: the body, four rotor pods (front left, front right,
 * back left, back right) and the gun slung under it. */
typedef enum Mech3DronePart {
    MECH3_DRONE_BODY, MECH3_DRONE_ROTOR_FL, MECH3_DRONE_ROTOR_FR, MECH3_DRONE_ROTOR_BL, MECH3_DRONE_ROTOR_BR,
    MECH3_DRONE_GUN,
    MECH3_DRONE_PARTS
} Mech3DronePart;

/* A DRONE's proportions and look (mech3_drone_default). Its ROOT is its
 * middle, in the air where it hovers (not on the ground). */
typedef struct Mech3Drone {
    Mech3Look look;
    float span;              /* metres from rotor to rotor, corner to corner */
    float body;              /* the pod's half length */
    float bob;               /* metres it rises and falls as it hovers */
    float tilt;              /* radians it leans at a full lean */
    float aim_pitch_min, aim_pitch_max;   /* the gun's (it yaws with the whole drone: a game turns the root) */
} Mech3Drone;

/* The engine's drone: 0.95 m across, bobbing 5 cm, leaning up to 0.4 rad, a cyan eye. */
Mech3Drone mech3_drone_default(void);
/* As the walker's five; the aim sets the gun's pitch only (and the yaw the
 * game should turn the root by, in pose->aim_yaw, which the rig ignores). */
void mech3_drone_aim(const Frame3 *root, const Mech3Drone *dr, Mech3Pose *pose, Vec3 target);
void mech3_drone_frames(const Frame3 *root, const Mech3Drone *dr, const Mech3Pose *pose, Mech3Frames *out);
void mech3_drone_draw(Depth3 *d, const Mech3Drone *dr, const Mech3Frames *fr);
void mech3_drone(Depth3 *d, const Frame3 *root, const Mech3Drone *dr, const Mech3Pose *pose);
/* Its hit box round the root (its middle): the pod and the rotors. Pure. */
Props3Solid mech3_drone_box(const Mech3Drone *dr);

/* ---- The strider ------------------------------------------------------------------ */

enum { MECH3_STRIDER_LEGS = 4 };

/* The strider's parts. Leg i (0: front left, 1: front right, 2: back left,
 * 3: back right) has its UPPER bone at MECH3_STRIDER_LEG + 3 i (hip to
 * knee), its LOWER at + 1 (knee to ankle) and its FOOT at + 2. */
typedef enum Mech3StriderPart {
    MECH3_STRIDER_HULL, MECH3_STRIDER_NECK, MECH3_STRIDER_HEAD, MECH3_STRIDER_LEG,
    MECH3_STRIDER_PARTS = MECH3_STRIDER_LEG + 3 * MECH3_STRIDER_LEGS
} Mech3StriderPart;

/* A STRIDER's proportions and look (mech3_strider_default). */
typedef struct Mech3Strider {
    Mech3Look look;
    float ride;              /* metres from the ground to the hull's underside, standing */
    float length, width;     /* the hull */
    float upper, lower;      /* a leg's two bones */
    float reach;             /* metres out from the hull a foot stands */
    float cycle;             /* metres its body travels in one turn of the phase (each foot steps once, one after another) */
    float step_height, duty;
    float aim_yaw_max, aim_pitch_max;   /* the head's */
} Mech3Strider;

/* The engine's strider: its hull 3.4 m up and 4.2 m long, about 5.8 m to its knees, a red eye; a slow four-beat walk. */
Mech3Strider mech3_strider_default(void);
/* As the walker's five. The eye is the head's visor; two muzzles, under its chin. */
void mech3_strider_aim(const Frame3 *root, const Mech3Strider *s, Mech3Pose *pose, Vec3 target);
void mech3_strider_frames(const Frame3 *root, const Mech3Strider *s, const Mech3Pose *pose, Mech3Frames *out);
void mech3_strider_draw(Depth3 *d, const Mech3Strider *s, const Mech3Frames *fr);
void mech3_strider(Depth3 *d, const Frame3 *root, const Mech3Strider *s, const Mech3Pose *pose);
/* Its hit box: the hull and head (its legs are shot between). Pure. */
Props3Solid mech3_strider_box(const Mech3Strider *s);
