/* =============================================================================
 * physics/pmove3d.h: a walking body's movement, the Quake way ("pmove")
 *
 * A first-person player (or a monster that walks like one) is an upright
 * BOX that walks, runs, jumps and falls through solid brushes, the way the
 * 1990s games moved:
 *   - on the GROUND, friction slows it and the keys accelerate it towards
 *     the wanted speed; the velocity follows the slope of the floor;
 *   - in the AIR, gravity pulls it down and the keys can only add a little
 *     speed ACROSS the way it goes (air_speed_cap). That cap is measured
 *     along the wanted direction, not along the velocity, so steering the
 *     view while strafing keeps adding speed: STRAFE-JUMPING; and the tick
 *     it lands, a held jump goes off again before friction acts:
 *     BUNNY-HOPPING;
 *   - a SLIDE MOVE clips the velocity against what it touches (up to four
 *     surfaces in a tick), so it slides along walls and into corners;
 *   - a STEP: blocked on the ground, it tries the same move raised by
 *     step_height, and keeps it if it went further (stairs); walking off a
 *     step down, it is pressed back onto the ground;
 *   - CROUCHING makes the box shorter (its feet stay), and standing up waits
 *     for room; the EYE eases to its height after a step or a crouch.
 *
 * The world is the game's: pmove3 asks it through one TRACE CALLBACK (a box
 * swept from start to end, answered as a Trace3 of physics/brush3d.h),
 * with a pointer of the game's own handed back each call ('user': its
 * level). A level of brushes answers with brush3_trace_* (physics/
 * brushgrid3d.h and mover3d.h make that quick and add doors). The numbers
 * are the game's too, in a PmoveTuning: pmove3_default_tuning gives a
 * starting set, which a game changes or fills from its own tuning values.
 *
 * LIQUIDS. The game says how deep the body is in a liquid, each tick, in
 * the command (PmoveCmd.liquid: the surface's height above the feet,
 * metres; physics/block3d_sweep.h's block3_liquid_depth measures it in a
 * block world, a brush world measures its own water volume). pmove3 knows
 * nothing of blocks or water volumes, and a command with no liquid (0, as
 * every command built with designated fields gives) moves exactly as
 * before, bit for bit:
 *   - WADING (shallower than swim_depth): it walks, jumps and falls as on
 *     land, slower the deeper (wade_speed_scale); falling, the liquid
 *     brakes it by the share of the box under;
 *   - SWIMMING (swim_depth or deeper): no gravity, no friction; the
 *     velocity eases to the one wanted (swim_response, and swim_drag that
 *     grows with the speed, so a fall into deep liquid is braked before the
 *     bottom: no hard landing). The keys swim along the VIEW (yaw and
 *     pitch); with the eye out at the surface, looking up does not lift it
 *     out. JUMP swims up, CROUCH dives; left alone it rises at
 *     swim_float_speed, swimming without JUMP it sinks at swim_sink_speed;
 *     it never rises past floating, the surface float_depth over its feet,
 *     and settles there without bobbing;
 *   - CLIMBING OUT: at the surface, JUMP and forward against a wall whose
 *     top is at most swim_climb_height above the surface jumps out onto it
 *     (a jump just high enough, held towards the wall: water_jump).
 *
 * Pure: the same body, tuning, world and command always give the same
 * result. No drawing, no clock, no allocation.
 *
 * Axes as in render3d/math3d.h: x east, y up, z north; yaw 0 faces north,
 * a quarter turn (pi / 2) faces east; pitch is DOWN from level.
 *
 * Used by halls/ (the player) and the engine's systems/walker3d.c (monsters
 * that walk like the player). The pattern: a tuning struct with an engine
 * default (pmove3_default_tuning), a body the game owns (one per walker,
 * plain data), and a world given as a callback; no events go out
 * (the game reads on_ground, ground_hit and the velocity after a tick).
 *
 * Example (from halls/game/world.c):
 *     w->move = pmove3_default_tuning();
 *     w->move.move_speed = tune.player_speed;   // the game's own number
 *     pmove3_spawn(&w->player.body, &w->move, feet, yaw);
 *     // each tick: keep last tick's values for drawing, then move
 *     b->prev_pos = b->pos;   // (and prev_yaw, prev_pitch, prev_eye)
 *     const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x,
 *                            .jump = input_down(in, ACTION_JUMP), .crouch = input_down(in, ACTION_CROUCH) };
 *     const PmoveWorld pw = { trace_cb, w };   // trace_cb: begin, clip the level and doors, finish
 *     pmove3_tick(b, &w->move, &pw, &cmd, dt);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "physics/brush3d.h"   /* Trace3 */
#include "render3d/math3d.h"

/* The design numbers (metres, seconds, radians as stated). */
typedef struct PmoveTuning {
    float half_width;          /* the box: half its width and depth */
    float height;              /* standing */
    float crouch_height;       /* crouched */
    float eye_height;          /* the eye above the feet, standing ... */
    float crouch_eye_height;   /* ... and crouched */
    float eye_ease_speed;      /* metres a second the eye moves to its height */
    float eye_near;            /* the eye stays this far below the top of the box */
    float move_speed;          /* running, metres a second */
    float crouch_speed;        /* crouched */
    float ground_accelerate;   /* how fast the keys bring it to speed on the ground */
    float friction;            /* the share of the speed lost per second on the ground */
    float stop_speed;          /* below this speed friction acts as if at this speed */
    float air_accelerate;      /* the keys' push in the air */
    float air_speed_cap;       /* in the air the keys add speed only up to this along the way asked (small: strafe-jumping) */
    float gravity;             /* metres a second, each second */
    float jump_speed;          /* upward speed of a jump (height = speed^2 / 2 gravity) */
    bool  jump_hold_repeats;   /* true: holding JUMP jumps again on landing; false: each jump a new press */
    float step_height;         /* the highest step walked up */
    float max_slope_degrees;   /* steeper ground is not stood on: it slides */
    float fly_speed;           /* pmove3_fly: flying speed ... */
    float fly_response;        /* ... and how fast it gets there (per second) */
    /* In a liquid (PmoveCmd.liquid; see "Liquids" above): */
    float wade_speed_scale;    /* x the walking speed with the liquid at swim_depth over the feet (1 dry, eased between) */
    float swim_depth;          /* the liquid this deep over the feet, metres: it swims (shallower: it wades, walking) */
    float float_depth;         /* left alone it floats with the surface this far above its feet (above swim_depth, below the eye) */
    float swim_speed;          /* swimming, metres a second */
    float swim_response;       /* per second: how fast the velocity turns to the one wanted, in the liquid */
    float swim_drag;           /* per metre: drag that grows with the speed (it brakes a fall into the liquid) */
    float swim_float_speed;    /* left alone, it rises toward the surface at this, m/s (below 0: it sinks at it) */
    float swim_sink_speed;     /* swimming with the keys and without JUMP, it sinks at this, m/s */
    float swim_climb_height;   /* the highest edge above the surface it climbs out onto (JUMP and forward against it), metres */
} PmoveTuning;

/* A starting set: a person-sized box (0.8 m wide, 1.8 m tall) and Quake's
 * feel in metres (running 10 m/s, friction 4, acceleration 10, a jump of
 * about 1.4 m, steps of 0.55 m, slopes up to 45 degrees); in a liquid it
 * wades at down to 0.6 of its speed, swims at 4.5 m/s from 1.2 m deep,
 * floats with its eye 0.2 m out and climbs out over an edge up to 1.1 m
 * above the surface (a block and a bit). */
PmoveTuning pmove3_default_tuning(void);

/* The body. 'prev_' values are the last tick's, kept by the game (it copies
 * them before a tick) so drawing can go smoothly between ticks. */
typedef struct PmoveBody {
    Vec3  pos, prev_pos;        /* the FEET (the middle of the bottom of the box), metres */
    Vec3  vel;                  /* metres per second */
    float yaw, prev_yaw;        /* radians: 0 looks north (+z), a quarter turn east (+x) */
    float pitch, prev_pitch;    /* radians DOWN from level (pmove3_fly flies along it) */
    float eye, prev_eye;        /* the eye's height above the feet: eases on crouching and on steps */
    bool  on_ground;            /* standing on walkable ground (found at the end of the last tick) */
    Vec3  ground_normal;        /* that ground's slope (up when not on ground) */
    int   ground_hit;           /* the trace's hit number of that ground (Trace3.hit), -1 none */
    bool  crouched;             /* the short box */
    bool  jump_held;            /* JUMP was down last tick */
    float speed_scale;          /* x the walking speed; 0, below 0 or NaN counts as 1; pmove3_spawn keeps it */
    bool  swimming;             /* this tick it swam (the liquid at least swim_depth over the feet) */
    float liquid;               /* the liquid over the feet this tick, metres (PmoveCmd.liquid; 0 dry): a game's splashes */
    float water_jump;           /* seconds left of a jump out of the liquid (0: none); the keys do not steer it */
} PmoveBody;

/* What the body is asked to do this tick, and what it is in. */
typedef struct PmoveCmd {
    float forward;   /* -1..1: ahead (+) or back (-) along the yaw */
    float side;      /* -1..1: right (+) or left (-) */
    bool  jump;      /* held */
    bool  crouch;    /* held */
    float liquid;    /* metres of liquid over the feet now (its surface's height above them; 0, below 0 or NaN: dry):
                        the game's, measured before the tick (block3_liquid_depth in a block world) */
} PmoveCmd;

/* The world's answer to one question: sweep a box (centre 'start' to 'end',
 * 'half' its half size) and fill '*out' (begun and finished: fraction, end,
 * normal, hit, start_solid, all_solid). 'user' is PmoveWorld.user. */
typedef void (*Pmove3TraceFn)(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out);

/* The world as pmove3 sees it: one trace callback and the pointer it is
 * handed back. Small: build it on the stack where it is needed. */
typedef struct PmoveWorld {
    Pmove3TraceFn trace;
    void         *user;   /* handed to 'trace': the game's level (never touched here) */
} PmoveWorld;

/* Puts the body standing at 'feet', looking along 'yaw', at rest: every
 * field of '*b' is reset (prev_ ones too, eye at the standing height) except
 * the speed scale. On purpose: the speed scale is the game's (a ship's or a
 * loadout's speed) and outlives a respawn; 0, a negative value or NaN
 * becomes 1. So '*b' must hold a value there already: zero a new body
 * (static, or '= { 0 }') before its first spawn, or the scale is whatever
 * the memory held. */
void pmove3_spawn(PmoveBody *b, const PmoveTuning *t, Vec3 feet, float yaw);

/* One tick of walking, jumping and falling through the world: reads 'cmd',
 * writes '*b' (pos, vel, eye, ground, crouch), asks the world through
 * w->trace. On purpose, it does not set the prev_ values: the game copies
 * them before the tick (b->prev_pos = b->pos and the rest), as it does for
 * pmove3_fly, a cutscene or a teleport, so it alone decides where drawing
 * between ticks starts from. The tuning, world and command are only read. */
void pmove3_tick(PmoveBody *b, const PmoveTuning *t, const PmoveWorld *w, const PmoveCmd *cmd, float dt);

/* One tick of free flight through everything (a NOCLIP cheat, a ghost
 * camera): along the view (yaw and pitch), JUMP up, CROUCH down. It asks
 * no world: nothing stops it. */
void pmove3_fly(PmoveBody *b, const PmoveTuning *t, const PmoveCmd *cmd, float dt);

/* The box's half size, and its centre for feet at 'feet', standing or
 * crouched (the centre is half the box's height above the feet). */
Vec3 pmove3_half(const PmoveTuning *t, bool crouched);
Vec3 pmove3_centre(const PmoveTuning *t, Vec3 feet, bool crouched);

/* True if the box (centre, half size) is clear of the world (a trace that
 * does not move, not start_solid). */
bool pmove3_box_fits(const PmoveWorld *w, Vec3 centre, Vec3 half);

/* The horizontal speed, metres per second (what strafe-jumping raises). */
float pmove3_ground_speed(const PmoveBody *b);

/* The body's places moved by -'by' (pos and prev_pos; nothing else holds a
 * place): what a game does when its floats' zero moves by 'by', a floating
 * origin's rebase (physics/block3d_origin.h). prev_pos goes too, so drawing
 * between ticks blends two places of the same frame. */
void pmove3_shift(PmoveBody *b, Vec3 by);
