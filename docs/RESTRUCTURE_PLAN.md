# A plan: the engine as optional parts

A plan; steps 1 and 2 are done (2026-11-29). Written 2026-11-29, when the engine had grown to about 21,000 lines in `src/` (93 `.c` files) and
a first-person game was moving its own parts into it. It says what the parts would be, how a game would choose them,
what would break, the order of the work, and whether it is worth doing.

## Where the engine stands
- **One engine, compiled with each game.** A game's lists (`game/actions.def`, `game/tuning_list.h`, `game/events.def`...)
  are headers the engine includes, so there is no ready-made engine library: CMake builds `perdia_core_<id>` from every
  source in `PERDIA_ENGINE_SOURCES` once for each game (ARCHITECTURE.md, "Two parts"). A 2D game compiles the 3D code too;
  the linker leaves out what it never calls, so the program is no bigger, but the build is longer and the engine is
  harder to see whole.
- **Layers are folders** (`core`, `render`, `render3d`, `physics`, `input`, `audio`, `ui`, `systems`, `states`), and a
  layer includes only the layers above it in ARCHITECTURE.md's table, with one written exception. Two places mix 2D and
  3D: `physics/` holds both (`ground.h`, `tilemap.h`, `shots2d.h` beside `collide3d.h`, `heightmap.h`, `aim3d.h`), and
  `ui/` holds the 3D HUD pieces (`radar.h`, `minimap.h`, `reticle.h`, which read `render3d/` and `physics/`).
- **About half of the `.c` files read nothing of a game** (no `game/` header, no `tune.`, no `App`, no actions): the
  maths, the hashes and noise, the collision questions, most of `physics/` and `render3d/`, the font and the neon
  lines. They could be built ONCE for every game. The rest (the App, the screens, the save file, the input, the sound
  tables, anything reading `tune.`) must stay per game.

## The parts
| Part | What is in it | Who needs it |
|---|---|---|
| **core** (the arcade shell) | `core/`, `input/`, `audio/`, `systems/`, `states/`, `ui/` menus, toast, theme, HUD anchors, inventory, speech; `render/` renderer, post-effects, textures, shaders, font, neon lines, art, particles, shake, colours, backdrop lights | every game |
| **2d** | `physics/` ground, landgen, blocks, tilemap, mapgen, flow, spread, cellwall, shots2d, aim2d; `render/` camera, shape, parallax, starfield, atlas_clip | side views, top-down rooms, fixed shooters |
| **3d** | `render3d/` (all but math3d.h), `physics/` collide3d, aim3d, heightmap, scatter; `ui/` radar, minimap, reticle, blip | any game drawn in perspective |
| **first-person part** | the depth-buffered lit pass, convex solids and box traces, movers and doors, the player's movement, the walking map for monsters, posed solid shapes | first-person games |

A part needs only the parts above it: 2d and 3d need core; the first-person part needs 3d. `physics/wrap.h` and
`core/hash.h` / `core/noise.h` are shared by 2d and 3d and stay in core, with `render3d/math3d.h` (the `Vec3` maths
`wrap.h` uses; header only).

## How a game would choose
One optional line in `game.cmake`, `set(PERDIA_GAME_ENGINE_PARTS 2d)` or `3d;fps`. **Without the line a game gets every part**,
so no game changes and every game's build stays as it is. The parts are SOURCE LISTS in CMake, not new folders: the
headers keep their paths (`#include "physics/tilemap.h"` still works), so no game and no engine file changes an include.
A game that leaves a part out and still includes one of its headers gets a link error naming the function; a check
like `engine.words` (a script over the includes) can say it earlier and in words.

## What would break
- **Nothing, while the default is every part.** That is the rule (CLAUDE.md: additive changes only).
- A game that opts out of a part it uses: a link error, at once, in its own build. Its fix is one word in `game.cmake`.
- **The engine's own tests** are one program per test file for each game (`systems`, `physics`, `render3d`, `world3d`...).
  `test_physics.c` mixes 2D and 3D cases and would be split along the parts, so each part's tests build only where the
  part does. The file names in `PERDIA_ENGINE_TESTS` change; nothing a game calls does (but a game must still not name a
  test after one of the engine's: the list of reserved names in the guide grows).
- **The ui/ pieces that read 3D** (radar, minimap, reticle) move to the 3d part's list; a 2D game using the minimap
  would have to ask for 3d. None does today (the orbit example, a 3D game, uses them).
- `tools/check_games.sh` and the release workflow: unchanged (they build what each game asks for).

## The order
1. **Source lists by part, every game still gets all of them** (CMakeLists.txt only; no file moves). The build, the
   tests and every replay fingerprint stay the same: a pure refactor, checked by `tools/check_games.sh <build> <before>`.
   **Done 2026-11-29:** `PERDIA_ENGINE_PART_CORE`, `_2D`, `_3D` and `_FPS` (and `PERDIA_ENGINE_PART_CORE_PROGRAM`, core's
   two files compiled into each program); `PERDIA_ENGINE_SOURCES` is their union. Each list names its headers too, so
   every file in `src/` has a part. The compile commands of all five default games (`compile_commands.json`:
   every file, its output and its flags) are identical before and after. The first-person part is a list already
   (step 6's list without its opt-out): its pieces landed in 0.28.
2. **A layering test** (`tools/check_parts.py`, ctest `engine.parts`): no core file includes a 2d, 3d or first-person
   header, and no 2d file a 3d one. Fix what it finds by moving a function, not by moving a folder.
   **Done 2026-11-29:** the script reads the part lists from CMakeLists.txt (one table, so the list that compiles a
   file is the list that gives its part) and fails on a file in no list or in two, and on an include across the
   lines. It found two, kept as written exceptions with their reasons until their functions move:
   `physics/wrap.h` (core) includes `render3d/math3d.h` for two `Vec3` forms, and `render3d/sky3d.c` (3d)
   includes `render/parallax.h` (2d) for `parallax_hash01`. A 3d file may not include a 2d one either.
   **Both cured 2026-11-29 (TD-026), the list is empty:** `render3d/math3d.h` (header-only maths needing only
   `core/math.h`) moved to core's list, and `sky3d.c` uses `core/hash.h`'s `hash_01`, the same numbers.
   `--list` prints each header's part, for the API reference. ARCHITECTURE.md has the "Parts" table.
3. **The game-independent files built once** (a static library `perdia_shared`, compiled without any game's include
   path, which also proves they read nothing of a game). Build time for the gate's nine games falls by roughly the
   share of those files.
4. **`PERDIA_GAME_ENGINE_PARTS`** in `game.cmake`, default every part; the example games say what they use (`sample`,
   `arena`, `rooms`: 2d; `orbit`: 3d), which keeps the opt-out tested.
5. **The engine's tests split by part** (`test_physics.c` into a 2D and a 3D file; `render3d` and `world3d` with the
   3d part).
6. **The first-person code as a part**, once its pieces have landed (0.28) and a second first-person game, or the
   orbit example, uses them.
7. **The docs follow:** the guide's chapters already split 2D and 3D recipes; ARCHITECTURE.md gets a "parts" table;
   the API reference (`docs/reference/`) groups headers by part as well as by layer.

## Is it worth it?
- **Steps 1, 2 and 7: yes, soon.** They cost an afternoon, change nothing a game sees, and make the engine easier to
  learn: a reader of a 2D game knows which half of `src/` to read, and the layering test keeps the parts apart as
  the first-person part lands. They are the part of a "refactor" that pays for itself.
- **Step 3: worth it when build time matters.** Every game compiles the whole engine; the gate builds it nine times.
  Building the shared half once roughly halves the engine's share of a clean build. Measure first.
- **Steps 4 to 6: not yet.** A game gains nothing it can feel from leaving a part out (the linker already drops what
  it never calls), and each opted-out part is one more configuration to test. Do them when a game wants a smaller
  build or a cleaner dependency (a 2D-only release, an engine split across repositories), or when the first-person part
  is big enough to deserve a name of its own.
- **Moving folders (`src/2d/`, `src/3d/`): no.** It would change every include in every game for no gain the source
  lists do not already give.
