# Controls, settings and the mouse

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For every kind of game: the game's own actions and keys, analog
controls, its own settings, the mouse and mouse-look (the first-person and flying games' way of turning), and what to do
when the default controls change.

**The mouse wheel.** Put `INPUT_MOUSE_WHEEL_DOWN` (or `_UP`) in an action's mouse column in `game/actions.def`:
each notch presses it for one tick. For a scroll amount, read `Input.wheel`.

**The trackpad: scrolling both ways and pinching**. Two fingers swiped on a trackpad arrive as the wheel,
in small fractions every tick and both ways at once: `Input.wheel` (up positive) and `Input.wheel_x` (right positive),
"natural" scrolling undone, so a view moved the way a page scrolls follows the fingers when it is on. A pinch arrives
as `Input.pinch`: the natural log of the zoom the fingers asked for since the last tick (0 none, above 0 spreading), so
`zoom *= expf(in->pinch)` follows them exactly, and the pinch, an ALT-and-wheel zoom and a key zoom can be added
before the `expf`. As bindings, `INPUT_MOUSE_WHEEL_LEFT` / `_RIGHT` and `INPUT_MOUSE_PINCH_OPEN` / `_CLOSE` go in an
action's mouse column like the wheel's (a scroll event presses only the way it went furthest), and players can bind
them on the controls screen by scrolling or pinching. Pinches need SDL 3.4 (`INPUT_HAS_PINCH` is 0 with an older
one, and `pinch` stays 0). Give a trackpad game a fallback for a plain mouse (a modifier and the wheel) and for the
keys. The TRACKPAD lab shows every reading as a bar and a trace:
```c
    const bool alt = input_down(in, ACTION_ALT);
    s->cam_x += (in->wheel_x * PAN_PER_NOTCH + in->move_x * KEY_PAN * t->dt) / s->zoom;
    s->cam_y += ((alt ? 0.0f : -in->wheel * PAN_PER_NOTCH) + in->move_y * KEY_PAN * t->dt) / s->zoom;
    /* Zooming: logs add, so the pinch, the wheel and the keys simply sum. */
    const float zoom_log = in->pinch + (alt ? in->wheel * WHEEL_ZOOM : 0.0f) - in->axis[AXIS_LOOK_Y] * KEY_ZOOM * t->dt;
    s->zoom = clampf(s->zoom * SDL_expf(zoom_log), ZOOM_MIN, ZOOM_MAX);
```

**Your own actions and controls** (`game/actions.def`). List what the player can do, in your words, with default keys,
pad buttons and a mouse button: `GAME_ACTION(FIRE, "fire", "FIRE", INPUT_ACTION_CONFIRMS, SDL_SCANCODE_LCTRL,
SDL_SCANCODE_UNKNOWN, INPUT_PAD_RT, SDL_GAMEPAD_BUTTON_WEST, INPUT_MOUSE_LEFT)`; and the axes that pair two actions with a
stick: `GAME_AXIS(MOVE_X, MOVE_LEFT, MOVE_RIGHT, INPUT_STICK_LEFT_X)`. The rules read `input_down(in, ACTION_FIRE)` and
`in->axis[AXIS_MOVE_X]`; the controls screen lists the actions in your order and words; the save file keeps the player's
bindings under each save name (keep it once players have saves). Flag movement actions `INPUT_ACTION_MOVES` (they may
use the arrows and the d-pad, which also move the menus) and one or two main buttons `INPUT_ACTION_CONFIRMS` (they also
confirm in menus). With no list, the game gets the engine's default one (move, FIRE, JUMP, DASH, USE). The halls
example's `halls/game/actions.def` is a full list for a game on foot, with mouse-look.

**An analog control** (a throttle, a brake). Bind the action to a trigger (`INPUT_PAD_LT` / `INPUT_PAD_RT` in
`game/actions.def`) and read `input_amount(in, ACTION_THRUST)`: 0..1 as far as the trigger is pulled, 1 for a key or
button. `input_down` still says "held" (past half way), for everything else.

**The engine's own settings: the frame rate** (engine 0.32, `core/pacing.h`). Every game's settings screen has FRAME
RATE (DISPLAY, 30, 60, 75, 90, 120, 144, 165, 240 or UNLIMITED; 60 for a new player), VSYNC (on: no tearing) and
PERFORMANCE (the overlay, also F12 in every build), saved as `frame_cap`, `vsync` and `show_perf`. The game does
nothing: the fixed tick runs the same rules at every cap (two ticks a frame at 30, one at 60, blending between ticks at
144), so a game that draws by blending the last two ticks (`alpha`) looks smooth at all of them. The engine draws no
frame while the window is minimised or covered (the loop wakes `tune.pace_hidden_fps` times a second, sound plays on, a
game in play is paused by the focus loss) and caps an unfocused window at `tune.pace_unfocused_fps` (30; 0 = no lower
cap): both are engine numbers a game may change in its `data/tuning.cfg`. A benchmark (`PERDIA_BENCH`) and a snapshot run
are never paced.

**Your own settings** (`game/settings.def`). One line each, the engine shows them on the settings screen and saves them:
```c
GAME_SETTING(PILOTING,    "piloting",    "PILOTING",    2, 0, "CLASSIC|ASSISTED")   /* words for each value */
GAME_SETTING(MOUSE_SPEED, "mouse_speed", "MOUSE SPEED", 9, 4, "")                   /* "": a bar of 8 steps */
```
Name a function in `game/game_info.h` (`#define GAME_APPLY_SETTINGS my_apply_settings`) taking `(World *w, const int
*values)`: it gets `values[GAME_SETTING_PILOTING]` and the rest after every change and at the start of every game. Put
what they change in the World (the rules stay a function of the World and the input), and leave the demo as it is.

**Mouse-look** (a game seen from behind its player, a flight or shooting game). `#define GAME_MOUSE_LOOK 1` in
`game/game_info.h`: while the game is played the engine captures the pointer, and `in->mouse_dx` / `in->mouse_dy` say how far
the mouse moved since the last tick (window pixels). Turn the view by `mouse_dx` times a sensitivity from the tuning file,
and the aim by `mouse_dy`; for a pad (and the keyboard), list LOOK axes on the right stick in `game/actions.def` and add
`in->axis[AXIS_LOOK_X]` times a rate and dt (`in->look_x` / `look_y` are the raw right stick). Keep the view's
direction in the World, so the rules and the tests see it. The halls example does it (`halls/game/world.c`).

**Mouse-look between ticks.** The rules turn the view once a tick, so a view drawn by blending the last two ticks lags
the mouse by up to a tick and turns unevenly when a frame gets no tick or two (a first-person view shows it most). The
optional hook `GAME_FRAME_INPUT(world, input)` (`game/game_info.h`) is called every drawn frame of play, before
`world_draw`, with the App's `Input` (and every drawn frame of the attract demo, with the bot's `Input`, whose mouse
never moves: a game that also looks at a watched file in this hook does so while the demo plays): `input->mouse_dx_pending` / `mouse_dy_pending` are the motion since the last tick,
not yet used by a tick. Keep them in drawing-only fields of the World and draw the view at the LAST tick's direction
plus that motion times the sensitivity (not blended); the tick then turns by the same amount, so nothing jumps. The
rules and the shots still use the tick's direction: the screen is at most one tick of mouse motion ahead.

**The mouse.** `in->mouse_x / mouse_y` are in game units; `camera_to_world` gives the place in the world; `in->mouse_down[INPUT_MOUSE_LEFT]`,
`mouse_pressed`, `mouse_moved`. Check `mouse_seen` first: before the mouse has been used its place means nothing. A point-and-click
game walks its character to where a click landed.

**Steering by the pointer's place** (a flight or driving game played on a trackpad). Mouse-look reads the pointer's
MOTION, so a long turn on a trackpad is one swipe after another. A pointer stick (`input/pointer_stick.h`) reads its
PLACE as a joystick's tilt: inside a dead zone round the screen's middle nothing turns, from there out to a reach the
turn grows to full along a curve, and past the reach it is full; the zone is round, so a diagonal is no stronger than
straight on. Keep a `PointerStickStyle` (`dead`, `reach`, `curve`) in the World or fill it from the tuning file, and add
the answer to the keys' axes in the rules:
```c
const PointerStickStyle style = { .dead = tune.pointer_dead, .reach = tune.pointer_reach, .curve = tune.pointer_curve };
const Vec2 stick = pointer_stick_from_input(in, &style);   /* -1..1 each; (0, 0) until the pointer has moved */
c.yaw = clampf(in->axis[AXIS_YAW] + stick.x, -1.0f, 1.0f);
c.pitch = clampf(in->axis[AXIS_PITCH] + stick.y, -1.0f, 1.0f);   /* y + is DOWN the screen: pointer low, nose down */
```
`pointer_stick_axes(pointer, centre, &style)` takes a centre of the game's own (a reticle off the middle), and
`pointer_stick_amount(distance, &style)` is the curve alone, for one axis or for drawing it. The pointer must be FREE for
this: no `GAME_MOUSE_LOOK`, or the switch below. The POINTER STICK lab (`labs/game/lab_pointer_stick.c`) shows it.

**Mouse-look switched while running** (a player's choice: a mouse or a trackpad). Instead of `GAME_MOUSE_LOOK`, name a
function in `game/game_info.h`, `bool my_mouse_look(const struct World *w)`, as `#define GAME_MOUSE_LOOK_ON my_mouse_look`.
The engine asks it every tick of play and captures the pointer while it answers true, frees it when it answers false
(menus, the pause screen, the demo and snapshot runs are always free: `app_mouse_look_wanted`, `core/app.h`). Keep the
choice in the World (a key, or a setting applied by `GAME_APPLY_SETTINGS`); while it is false read the pointer's place
(a pointer stick), while it is true read `mouse_dx` / `mouse_dy`. When the pointer comes back from being captured it
may reappear anywhere: wait for `in->mouse_moved` before steering by its place again. The labs answer for their open
lab (`labs_mouse_look`, `labs/game/world.c`; ALT in the POINTER STICK lab).

**When the default controls change** (engine 0.28). A save keeps every action's keys, pad buttons and mouse button, so
a player who saved before the game changed a default keeps the old one (a mouse button that does nothing, two actions
on one key). Add once, in `game/actions.def`:
```c
#define GAME_CONTROLS_VERSION 2   /* 2026-12-01: FIRE on the left mouse button, CROUCH off Left Ctrl */
```
and raise it at each change of a default. It is saved as `controls_version`; a save made under a smaller number (or
before the line existed: 0) gets every action's new defaults when it is read, once, and the log says so. A game without
the line is version 0 and its players' bindings are always kept. The rest of the save (difficulty, volumes, the craft
earned) is never touched.

**RENDER starts on NATIVE.** By default new players start with RENDER on 1080P (drawn at most 1920 x 1080, then scaled
up). A game drawn for sharpness on HiDPI and 4K windows says `#define GAME_RENDER_NATIVE 1` in `game/game_info.h`, and
new players start on NATIVE (drawn at the window's own pixel size). It is only the default: a saved setting is kept,
and the player can change RENDER in Settings.

**Back closes a screen of the World's own.** In play, Esc / Start (`ACTION_MENU`) and Backspace / pad B (`ACTION_BACK`)
pause the game before the World's tick, so a screen the World draws inside play (a journal, a map, an inventory)
never sees "back". Name a function of the game in `game/game_info.h` that answers who gets it now
(`states/play_back.h`): `GAME_BACK_PAUSES` (the default, and what a game without the hook gets),
`GAME_BACK_TO_WORLD` (Backspace and pad B reach the World, found pressed in its `Input`; Esc and Start still pause,
so the pause menu is always one key away) or `GAME_BACK_AND_MENU_TO_WORLD` (both reach the World, which then gives
its own way out). The engine asks once a tick, before the tick, about the World as the last tick left it; the same
answer applies on the game-over screen, where a taken press goes back to the title. `play_takes_back(answer, menu,
back)` is the decision itself, a pure function to test against. The labs do it: BACK shuts the lab list, and the
WANTS BACK lab (`labs/game/lab_wants_back.c`) has a panel to try every answer with.
```c
#include "states/play_back.h"
struct World;
GameBack world_wants_back(const struct World *w);
#define GAME_WANTS_BACK world_wants_back
```
