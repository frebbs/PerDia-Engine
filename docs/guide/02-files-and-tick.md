# The files of a game, and how a tick works

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For every kind of game: the files a game folder holds and what each
gives the engine, and what happens in one tick of the rules. Read it second, after [starting a game](01-start.md); the
pictures are [a game and the engine](../diagrams/contract.md) and [one tick](../diagrams/tick.md).

## The files of a game
```
mygame/
  game.cmake              id, executable name, source list, tests
  game/
    game_info.h           names and save folder                         (manifest)
    tuning_list.h         the game's own tuned numbers: name, range, meaning (manifest)
    events.def            the game's own events                         (manifest)
    stats.def             the game's own lifetime stats                 (manifest)
    sounds.def            which sound each of its events plays          (manifest)
    art.def               its images: one line each, all optional       (manifest)
    actions.def           its actions and axes, words and default keys (manifest, optional)
    world.h / world.c     the play session: state and rules             (contract)
    world_draw.c          drawing the field and the HUD
    demo_bot.h / .c       the scripted player of the attract mode       (contract)
    ship.h / ship.c       the "craft" a player chooses between          (contract)
    modes.def             this game's words for the engine's modes: three, and CAMPAIGN if offered (manifest)
    backdrop.h / .c       what moves behind the menus                   (contract)
    howto_pages.c         the words of HOW TO PLAY                      (contract)
  data/tuning.cfg         their values, and any engine default this game changes
  data/achievements.txt   the achievements
  tests/test_<name>.c     its rules, run headless
  assets/                 sprites, backgrounds, music, sfx (optional: everything has a vector fallback)
```
"Contract" files must keep the types and functions the engine calls; `ARCHITECTURE.md` lists them, and the fields marked
`engine:` in each example's `world.h` are the ones the engine reads.

## How a tick works
`world_update(world, inputs, players, dt)` is called 60 times a second with a fixed `dt`; `inputs` holds one `Input` for each of the `players` (a one-player game reads `inputs[0]`, written `input` below). It:
1. clears the event queue;
2. moves the player from `input` (`in->move_x`, `in->move_y`, `input_down(in, ACTION_FIRE)`, `input_pressed(in, ACTION_JUMP)`...).
   The actions and their default keys are the engine's (`input/input.h`): arrows or WASD move, **Left Ctrl fires, Space jumps**,
   Left Shift is DASH, E is USE; on a gamepad X fires and A jumps. Players rebind them on the controls screen;
3. moves shots, enemies, pickups; finds hits;
4. **emits events** for what happened (`EVT_SHOT_FIRED`, `EVT_PLAYER_HIT`, the game's own...);
5. changes phase when a wave is cleared or the last life is lost.

It never draws, plays a sound, reads a file or allocates memory. The App hands the events to the listeners: sounds,
achievements, stats, craft unlocks. `world_draw` only reads the world and draws it, interpolating between the last two ticks.

Rules that keep this working:
- **Deterministic:** the same seed and the same inputs must give the same game. All randomness comes from `w->rng`; effects use the
  particle system's own generator. Never use the clock or `rand()` in the rules.
- **No malloc in the loop:** every pool is a fixed array with `active` flags inside the `World`.
- **No number in the code that a designer would tune:** it goes in `tuning_list.h` and `tuning.cfg` and is read as `tune.name`.
  Shapes and colours are design and stay in code.
