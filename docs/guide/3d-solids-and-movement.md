# 3D solids and movement: brushes, movers and Quake's player movement

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For a **3D depth** game. The 3D chapters, in reading order for a depth game: [the quick start](3d-quick-start.md), [the lit pass](3d-lit-pass.md), [solids and movement](3d-solids-and-movement.md), [walkers and their way](3d-walkers-nav.md), [the world toolset](3d-world-toolset.md); [3D recipes](07-3d-recipes.md) is the projected kind's chapter and holds the 3D pieces both kinds share.

For a first-person game whose levels are made of solid blocks, the way the 1990s shooters were built. Four headers in
`src/physics/`, all pure functions on data the game owns (no state, no drawing, no allocation). The halls
example is the worked example (`halls/game/level.c`, `halls/game/world.c`):

| Header | What it gives |
|---|---|
| `physics/brush3d.h` | `Brush3`: a convex solid made of planes. `brush3_box`, `brush3_cut` (a ramp is a box with a slanted cut), `brush3_prism` (a column), `brush3_face` (a face's corners, for drawing), `brush3_contains`. Box TRACES (`Trace3`): `brush3_trace_begin`, `brush3_trace_clip` per brush, `brush3_trace_finish`; `brush3_trace_may_touch` is the cheap test first. |
| `physics/mover3d.h` | MOVERS: a brush moved by an offset (a door, a lift). `mover3_clip` and `mover3_contains` on a brush and an offset, or a pool of `Mover3` with `mover3_trace`, `mover3_point_solid`; a hit number of their own (`first_hit + k`, `mover3_index`); `mover3_slide_offset`. |
| `physics/brushgrid3d.h` | `BrushGrid3`: a grid over the level so a trace tests only the brushes near its move (the same answers as testing all of them, in brush order). `brushgrid3_build` once the level stands, `brushgrid3_trace`; `brushset3_near` and `brushset3_next` for other questions (a point, a box). Up to 8192 brushes. |
| `physics/pmove3d.h` | Quake's movement for an upright box (`PmoveBody`): friction, ground and air acceleration (strafe-jumping, bunny-hopping), gravity, jumps, the slide move, steps up and down, crouching, the eye's easing, and free flight (`pmove3_fly`). The world is a TRACE CALLBACK; the numbers are a `PmoveTuning` (`pmove3_default_tuning` for a start). |

## How a trace works
A trace sweeps a box (its centre and half size) from `start` to `end` and says how far it got (`fraction`, `end`),
what it touched (`hit`: the number the game gave the brush) and which way that surface faces (`normal`). It always stops
1/256 m short of a surface, so the next trace starts outside. A trace with `start == end` asks "does a box fit here?"
(`start_solid`). The method is Quake's: each plane is pushed out by the box's size and the box becomes a point; the six
planes of the brush's own box are tested too ("bevels"), so a slanted face does not stick out past its corners, and so
are the brush's EDGE bevels: where two faces slanted off the axes meet, the plane through their edge parallel to an axis,
so a box slides past such an edge as close as it really can. `brush3_cut` and `brush3_prism` find them (`Brush3.bevels`);
nothing needs to be done for them, but a brush whose planes are written by hand gets none (zero it first, or build it
with `brush3_box` and `brush3_cut`).

A mover is never rebuilt when it moves: the trace's move is shifted back by the mover's offset and tested against the
brush where it stands at rest. The share of the move made is the same either way.

## Using them
The level keeps its brushes and their grid; one function answers every trace, and the movement asks it through a callback:

```c
#include "physics/brushgrid3d.h"
#include "physics/mover3d.h"
#include "physics/pmove3d.h"

enum { MAX_BRUSHES = 512, MAX_DOORS = 8, DOOR_HIT = 1000 };

typedef struct MyLevel {
    Brush3     brushes[MAX_BRUSHES];
    int        brush_count;
    BrushGrid3 grid;               /* ~274 KB: keep the level static or in the World, never on the stack */
    Mover3     doors[MAX_DOORS];
    int        door_count;
} MyLevel;

/* Every trace of the game: the brushes near the move, then the doors. */
static void level_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
{
    const MyLevel *l = user;
    brush3_trace_begin(t);
    brushgrid3_trace(&l->grid, l->brushes, l->brush_count, start, end, half, t);
    mover3_trace(t, l->doors, l->door_count, DOOR_HIT, start, end, half);
    brush3_trace_finish(t, start, end);
}

/* Building: brushes, then the grid once they all stand. */
brush3_box(&l->brushes[l->brush_count++], vec3(-50, -1, -50), vec3(50, 0, 50), MAT_FLOOR);
Brush3 *ramp = &l->brushes[l->brush_count++];
brush3_box(ramp, vec3(0, 0, 0), vec3(4, 2, 4), MAT_FLOOR);
brush3_cut(ramp, vec3(4, 2, 0), vec3(-2, 4, 0));          /* the top slopes down to the west */
brushgrid3_build(&l->grid, l->brushes, l->brush_count);

/* A door: a slab that slides 3.6 m up as 'open' goes from 0 to 1 (the game's rules move it). */
Brush3 slab;
brush3_box(&slab, vec3(-1, 0, 9.9f), vec3(1, 3, 10.1f), MAT_DOOR);
mover3_init(&l->doors[l->door_count++], &slab);
l->doors[0].offset = mover3_slide_offset(vec3(0, 3.6f, 0), open);
l->doors[0].passable = open >= 1.0f;                       /* tucked away: skipped */

/* The player: spawned once, then one tick at a time. */
PmoveTuning tuning = pmove3_default_tuning();              /* or filled from the game's tune.* values */
PmoveBody body = { 0 };
pmove3_spawn(&body, &tuning, l->spawn, 0.0f);
const PmoveWorld world = { level_trace, l };
const PmoveCmd cmd = { .forward = input_forward, .side = input_side, .jump = jump_held, .crouch = crouch_held };
body.prev_pos = body.pos;                                  /* for drawing between ticks */
pmove3_tick(&body, &tuning, &world, &cmd, GAME_TICK_DT);
```

What it does not decide: who may open a door, keys, lava and damage, footstep sounds. A game reads them from the body after
the tick: `body.on_ground`, `body.ground_hit` (the trace's number of what it stands on: a brush index, or `DOOR_HIT + k`),
`pmove3_centre` and `pmove3_half` for its own box tests. A game can fill a `PmoveTuning` from its tuning values at every
call (a value changed in the tuning file acts at once) and keep its own `Player` beside the engine's body (the halls
example keeps `pmove3_default_tuning()` in its World: `halls/game/world.c`).

Numbers that matter: `PmoveTuning.step_height` (stairs higher than this are walls), `max_slope_degrees` (steeper ground
slides), `air_speed_cap` (small: strafe-jumping works; 0: no air control), `jump_hold_repeats` (bunny-hopping by holding
JUMP). Tests: `tests/test_brush3d.c`.

## Rigid bodies: things that tumble
Brushes and the walking body do not turn. For crates that fall over, a heap of barrels, a door on a hinge or a chain,
`physics/rigid3d.h` is a solver for rigid bodies (boxes, balls, pills, convex hulls), the same on every run. The recipe:
declare the world's block once with `RIGID3_STORE(bodies, hulls, joints, manifolds)` and `rigid3_init` it; add the level's
brushes as static bodies with `rigid3_add_brush`, then the bodies and joints; call `rigid3_step` once a tick; draw each body at
`rigid3_pose` with the tick's blend. A body that stops goes to sleep. Shots: `rigid3_raycast`, then `rigid3_apply_impulse` at the
hit point. Because the block holds no pointers, a copy of it is a save.

To let the walking body share the world: give `PmoveWorld`'s trace callback a call to `rigid3_trace_box` after the level's
brushes, and keep the player as a kinematic box in the rigid world (`rigid3_move_kinematic` each tick, with a push limit and a
category of its own that the walker's traces leave out), a few centimetres wider than the walking box. Standing on a crate:
`rigid3_point_velocity` gives the speed to carry the player with. What it leaves out is listed in CHANGELOG.md, 0.166. The lab
`RIGID BODIES` (`labs/game/lab_rigid.c`) and `tests/test_rigid3d_world.c` are worked examples.
