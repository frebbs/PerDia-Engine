# A first-person game: the quick start

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For a **3D depth** game, and the first-person view of a projected one. The quickest start
is `tools/new_game.py` (a copy of the blank starter [`starter/`](../../starter/), [starting a game](01-start.md)), then the 3D added from `halls/`; the steps
below say what such a game is made of. The 3D chapters, in reading order for a depth game: [the quick start](3d-quick-start.md), [the lit pass](3d-lit-pass.md), [solids and movement](3d-solids-and-movement.md), [walkers and their way](3d-walkers-nav.md), [the world toolset](3d-world-toolset.md); [3D recipes](07-3d-recipes.md) holds the 3D pieces a lit game shares with views, orbits and picking.

The fewest steps from the starter to a game seen through its player's eyes. Each step names the chapter
with the details. The worked example in this repository is `halls/` (walking, rooms seen from inside, a depth-buffered lit pass).

**1. Copy the template into a repository of its own.** The starter's folders (or `halls/`'s) (`game/`, `data/`, `tests/`,
`game.cmake`) and a `CMakeLists.txt` of a few lines that calls `add_subdirectory(../perdia-engine engine)`
([rules and lists](03-rules-and-lists.md), "A game in its own repository"). Set the id, the executable and the save
folder ([starting a game](01-start.md)); keep `PERDIA_GAME_NEEDS_ENGINE` at the engine version it needs.

**2. Say it is a mouse-look game.** In `game/game_info.h`: `#define GAME_MOUSE_LOOK 1` (the pointer is captured in
play) and `#define GAME_FRAME_INPUT my_frame_input` (the view turns with the mouse between ticks, not a tick behind
it). Both are in [controls and settings](04-controls-and-settings.md).

**3. List the controls** in `game/actions.def`: walking on WASD, FIRE on the left mouse button, JUMP on Space, LOOK
axes on the right stick:
```c
GAME_ACTION(FORWARD,  "forward", "FORWARD",  INPUT_ACTION_MOVES,    SDL_SCANCODE_W,     SDL_SCANCODE_UP,      INPUT_PAD_NONE,  INPUT_PAD_NONE, INPUT_MOUSE_NONE)
GAME_ACTION(BACK,     "back",    "BACK",     INPUT_ACTION_MOVES,    SDL_SCANCODE_S,     SDL_SCANCODE_DOWN,    INPUT_PAD_NONE,  INPUT_PAD_NONE, INPUT_MOUSE_NONE)
GAME_ACTION(LEFT,     "left",    "STEP LEFT",  INPUT_ACTION_MOVES,  SDL_SCANCODE_A,     SDL_SCANCODE_UNKNOWN, INPUT_PAD_NONE,  INPUT_PAD_NONE, INPUT_MOUSE_NONE)
GAME_ACTION(RIGHT,    "right",   "STEP RIGHT", INPUT_ACTION_MOVES,  SDL_SCANCODE_D,     SDL_SCANCODE_UNKNOWN, INPUT_PAD_NONE,  INPUT_PAD_NONE, INPUT_MOUSE_NONE)
GAME_ACTION(FIRE,     "fire",    "FIRE",     INPUT_ACTION_CONFIRMS, SDL_SCANCODE_RCTRL, SDL_SCANCODE_UNKNOWN, INPUT_PAD_RT,    INPUT_PAD_NONE, INPUT_MOUSE_LEFT)
GAME_ACTION(JUMP,     "jump",    "JUMP",     INPUT_ACTION_CONFIRMS, SDL_SCANCODE_SPACE, SDL_SCANCODE_UNKNOWN, SDL_GAMEPAD_BUTTON_SOUTH, INPUT_PAD_NONE, INPUT_MOUSE_NONE)
GAME_AXIS(MOVE_X, LEFT, RIGHT,   INPUT_STICK_LEFT_X)
GAME_AXIS(MOVE_Y, FORWARD, BACK, INPUT_STICK_LEFT_Y)
```
(and two LOOK actions with `GAME_AXIS(LOOK_X, ...)` on `INPUT_STICK_RIGHT_X`). When a default changes after players
have saves, raise `GAME_CONTROLS_VERSION` ("When the default controls change").

**4. The player in the World.** A place (`Vec3`, `render3d/math3d.h`), a velocity, a yaw and a pitch, all in the
World so the rules and the tests see them. Each tick: `yaw += in->mouse_dx * tune.mouse_turn + in->axis[AXIS_LOOK_X]
* tune.turn_rate * dt`, the pitch the same way, clamped short of straight up and down; walk along the yaw from
`in->axis[AXIS_MOVE_X]` and `in->axis[AXIS_MOVE_Y]`. Keep the last tick's place and view for drawing between ticks.
Every number goes in `game/tuning_list.h` and `data/tuning.cfg` ([rules and lists](03-rules-and-lists.md), "A tuned
number").

**5. Walls, floors and shots.** Push the player's ball out of walls and pillars with `physics/collide3d.h`
(`sphere3_resolve_aabb`, `sphere3_resolve_cylinder`), sweep fast shots (`sweep3_sphere_aabb`) and aim with rays
(`ray3_aabb`) ([3D recipes](07-3d-recipes.md), "Things that collide in 3D"). Level geometry of convex solids, a
Quake-style player movement and walking monsters are in the engine too (the chapters below).

**6. Draw it from the eye.** In `world_draw`: `view3_init(&view, eye, yaw, pitch, fov, screen, centre, near)` with the
eye from the blended place and the view from `GAME_FRAME_INPUT`; walls and floors through `render3d/clip3d.h`
(`view3_line`, `view3_triangle`, `mesh3_draw_clipped`): the camera stands inside the room, so everything must be
clipped at the near plane ([3D recipes](07-3d-recipes.md), "Things that reach past the camera"). Sort with a
`Painter3` far to near, or, for rooms seen from inside, record a depth-buffered pass of your own ("A GPU pass of your
own"), or use the engine's own lit pass ([a lit, depth-buffered 3D pass](3d-lit-pass.md)). Draw the HUD after, unshaken ([screens and HUD](05-screens-and-hud.md)).

**7. Give the menus the game's look.** A `GAME_UI_THEME` function in `game/game_info.h` (["The screens' colours: a
theme"](05-screens-and-hud.md)) and the `backdrop_draw` behind them.

**8. Test it and look at it.** Headless tests of the rules (start a world, feed inputs, check the state); a demo bot that
walks the level; a snapshot run, `PERDIA_SCENE=bot PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=4,12` (or `PERDIA_SCENE=play`: a
snapshot run never pauses) ([testing](08-testing.md)).

**Next chapters:** [a lit, depth-buffered 3D pass](3d-lit-pass.md), [solids and movement](3d-solids-and-movement.md)
(convex solids, traces, movers and a first-person player's movement), [walkers and their way](3d-walkers-nav.md) (a
walking map for monsters) and [the world toolset](3d-world-toolset.md) (ready-made props, doors and keys, pickups, explosive
barrels and walkers). `halls/` (PerDia Halls) is a first-person game made of them all, the place to start a copy from.
