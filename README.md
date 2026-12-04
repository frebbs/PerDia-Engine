<h1 align="center">PerDia Engine</h1>

<p align="center"><b>A C engine for lit 3D worlds and first-person games, drawn in one depth-buffered pass.</b></p>

<p align="center">
  <img src="docs/media/view-descent.webp" alt="A generated planet with blue seas and white mountains seen from far away, then coming closer until a lake with a sandy shore and snow-capped mountains fill the view" width="800"><br>
  <sub>Down from orbit to a bay on a planet generated from a seed, drawn live in the planet viewer.</sub>
</p>

<p align="center"><sub>C17 &middot; SDL3 &middot; SDL_GPU on Vulkan &middot; Linux &middot; no editor, no scripting language &middot; version 0.79 (pre-1.0) &middot; MIT</sub></p>

---

## What it is

PerDia Engine is an engine for building lit 3D worlds and games **in code**. A game is a folder of C files and a few
lists; the engine owns the window, the renderer, sound, menus, settings, saves, controls and the test runner. Generators
make planets and terrain from a seed, and small host programs show or export them without a game.

**Who it is for:** people who want to write first-person games, games on foot, in a ship or on a station, or tools that
show and export generated worlds, in plain C, without an editor. Every file opens with a comment saying its job, written
for a reader with basic C, so the code also works as a way to learn C memory and pointers.

Its sister engine, [PerDia Arcade Engine](https://github.com/frebbs/PerDia-Arcade-Engine), covers 2D and projected-3D
arcade games. The first game built on this engine, **PerDia Shooter**, is a first-person campaign shooter in development
in its own repository (not public).

## What it can do

**Rendering**
- One lit, depth-buffered pass (`render3d/depth3d.h`): sun shadows in two cascades, 4x multisampling where the GPU has it, fog, a space or planet sky with clouds, an HDR target with bloom and tone mapping.
- Up to 4,096 point and spot lights a frame, clustered over the screen, the 1,024 that matter most shaded.
- GPU-resident meshes drawn by instancing (up to 32,768 copies a frame), with culling of copies, ground blocks and shadow casters.
- Textured surfaces with relief, shine and glow, laid by world position so neighbouring brushes continue without a seam; textured models.
- Shiny surfaces that mirror the sky from a mipmapped cube map.
- Blended smoke, fire, beams and glass, sorted and soft where they meet solids.
- A sea to the horizon with GPU waves and the same waves on the CPU, so a boat bobs on the height the player sees; height-field ground drawn in nested rings.
- A black hole traced through the Schwarzschild orbit equation in the sky shader, and wormholes showing another sky through a sphere.

**Worlds and generators**
- Whole planets as a quadtree of patches, built on a job queue from 3D noise in doubles, the same on every machine, from orbit down to a few metres.
- `perdia_view`, a live planet viewer with scripted tours; `perdia_gen`, which writes a planet to a glTF file with no window and no GPU.
- Props from a params struct (trees, rocks, crates, barrels, doors, pickups, lamp posts and ten fittings), lathed and swept shapes, faceted panels, spinning ring habitats.
- Levels as text files, read again whenever they are saved; a mistake keeps the old level and shows the line and the reason.

**First-person play**
- Quake-style player movement through convex brushes, moving doors and lifts, a weapon in hand that sways, bobs and kicks, and camera rigs (first person, third person, orbit, top).
- A walking map built from the game's own traces, with walkers that chase, strike or fire from range; turrets, drones and projectiles; doors, keys, pickups and explosive barrels.
- Machines posed from rigid parts (walker, crawler, turret, drone, strider) that plant their feet and burst apart when killed.

**Game shell and interface**
- An interface of pieces (panels, readouts, buttons, sliders, lists, labels pinned to the world) for pointer, keys and pad, in styles read from text files, drawn in the Inter font from a distance-field atlas or in a vector font.
- Title, settings, rebindable controls, pause, achievements and high-score screens, each a table of parts a game can move and restyle; dialogue, scripts and a journal driven by text.
- Snapshots for checkpoints and mid-level saves, save slots, a pack; a tuning file baked into the build; synthesised sound effects and streamed music.
- A Linux release tarball of any game, with its own SDL 3 and a launcher that says what is missing, built by GitHub Actions.

### Gallery

<table>
  <tr>
    <td width="50%"><img src="docs/media/halls-lights.webp" alt="A dark room in first person lit by hundreds of small coloured moving lights, a magenta spotlight sweeping across a wall"><br><sub><b>Lights:</b> 400 moving point and spot lights in the halls example</sub></td>
    <td width="50%"><img src="docs/media/halls-water.webp" alt="A beach at dusk with a bright low sun glittering on a rough sea; red buoys, crates and a boat ride the waves"><br><sub><b>Water:</b> a rough sea at dusk; the boat and buoys ride the waves</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/media/labs-black-hole.webp" alt="A black hole with a bright accretion disc bent over its top and under its bottom against a starfield, then against a daytime sky and a night sky"><br><sub><b>Black hole:</b> bent light and a boosted disc in three skies</sub></td>
    <td width="50%"><img src="docs/media/labs-machines.webp" alt="A walker, a crawler, a turret, a drone and a strider on a grey plain: legs plant their feet, heads and guns turn to a target"><br><sub><b>Machines:</b> five rigs from rigid parts; feet plant, heads turn</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/media/labs-blend.webp" alt="A walled yard with a small fire and a column of dark smoke rising behind a crate, a sweeping beam of light, and a pane of glass"><br><sub><b>Blending:</b> fire, smoke, a lamp's beam and glass</sub></td>
    <td width="50%"><img src="docs/media/halls-courtyard.webp" alt="First person through a red door into a courtyard of sand with trees, lamp posts, an arch and walkers, then to a glowing exit"><br><sub><b>Halls:</b> the example game: brush rooms, a courtyard, walkers</sub></td>
  </tr>
</table>

<details>
<summary>More stills from the labs, the viewer and the starter</summary>

<table>
  <tr>
    <td width="33%"><img src="docs/media/view-orbit.jpg" alt="A small generated planet against stars: blue seas, green lowland, brown highland and white snowy peaks"><br><sub><b>A planet from orbit</b></sub></td>
    <td width="33%"><img src="docs/media/view-coast.jpg" alt="The same kind of planet from a few tens of metres up: snow-capped mountains above green slopes and a blue lake"><br><sub><b>The same planet, 60 m up</b></sub></td>
    <td width="33%"><img src="docs/media/labs-wormhole.jpg" alt="A sphere in a starry sky showing the sky of another galaxy through it, with stars bent round its edge"><br><sub><b>Wormhole</b></sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/labs-surface.jpg" alt="A brick wall, a concrete ramp and a tiled floor lit by raking sunlight"><br><sub><b>Surfaces:</b> brick, tile and concrete by world position</sub></td>
    <td width="33%"><img src="docs/media/labs-reflect.jpg" alt="Five faceted spheres from matte to mirror on a dark floor under a starry sky"><br><sub><b>Reflections:</b> matte to mirror</sub></td>
    <td width="33%"><img src="docs/media/labs-model.jpg" alt="A textured sphere with panels and a glowing band beside a plain grey sphere"><br><sub><b>Model:</b> detail from pictures</sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/labs-props-skin.jpg" alt="Crates, barrels, a pillar, rocks, pickups and lamp posts in front of a brick wall, some wearing textured skins"><br><sub><b>Props, plain and skinned</b></sub></td>
    <td width="33%"><img src="docs/media/labs-facet.jpg" alt="Raised silver panels, a lathed column with a glowing band and a curved parapet"><br><sub><b>Faceted shapes</b></sub></td>
    <td width="33%"><img src="docs/media/labs-lathe3d.jpg" alt="A tank, a dome with lit windows, an upright ring and a tapering pylon"><br><sub><b>Lathe 3D</b></sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/labs-habitat.jpg" alt="Inside a spinning ring habitat: the floor climbs up and over ahead and behind"><br><sub><b>Spinning habitat</b></sub></td>
    <td width="33%"><img src="docs/media/labs-level-text.jpg" alt="A level seen from above with ceilings left out: rooms, doorways, steps, a ramp, crates and a light"><br><sub><b>Level from a text file</b></sub></td>
    <td width="33%"><img src="docs/media/halls-store.jpg" alt="First person in a lit store room with a walker standing close and a pistol at the lower right"><br><sub><b>A walker on the walking map</b></sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/labs-weapon-view.jpg" alt="A white gun in first person over a tiled floor with a tracer flying away"><br><sub><b>Weapon view</b></sub></td>
    <td width="33%"><img src="docs/media/labs-ui-screen.jpg" alt="A settings panel with tabs, a switch, a slider and a stepper over a world with pinned labels"><br><sub><b>Interface pieces</b></sub></td>
    <td width="33%"><img src="docs/media/labs-sdffont.jpg" alt="The same words in two weights of a real font and in the vector font at several sizes"><br><sub><b>SDF font:</b> Inter beside the vector face</sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/labs-snapshot.jpg" alt="Three panels: a world of bouncing dots, a checkpoint in memory and a save, each drawn as a grid of dots"><br><sub><b>Snapshots</b></sub></td>
    <td width="33%"><img src="docs/media/labs-slot-list.jpg" alt="A NEW GAME screen with four save slots in a neon style"><br><sub><b>Save slots</b></sub></td>
    <td width="33%"><img src="docs/media/labs-pack.jpg" alt="Eight inventory slots, two holding items, with a cursor"><br><sub><b>Pack</b></sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/new-game-title.jpg" alt="The title screen of a game just made by new_game.py: the name MY GAME above the engine's menu"><br><sub><b>A new game,</b> seconds old</sub></td>
    <td width="33%"></td>
    <td width="33%"></td>
  </tr>
</table>
</details>

## How it is built

- **Plain C17 on SDL3.** Rendering goes through SDL_GPU on Vulkan (SPIR-V shaders); built with CMake and Ninja. No editor and no scripting language: worlds, levels and games are code and text files.
- **Deterministic rules.** A game's World is a pure function of its seed and its inputs, updated 60 times a second with a fixed step. Tests run it headless, bots and demos replay it, and recordings are the same on every run. Nothing in the game loop allocates; heavy work goes to a fixed job queue.
- **Tested without a GPU.** The renderers can collect what they would draw, so tests check vertices and draw runs. The default build has 122 tests; Debug builds add AddressSanitizer and UBSan and a ledger that fails a run on a leaked GPU object. Zero compiler warnings, clang-tidy, and size limits (800 lines a file, 80 a function) are enforced.
- **Labs.** `perdia_labs` holds 44 small worlds, one per engine feature, each played by a bot, replayed and compared byte for byte in its group's test.
- **Parts with checked boundaries.** `src/` is split into parts (`core`, `fps`, and the older `2d`/`3d`) and a test rejects any include that crosses them.
- **Built AI-first.** The code and documents are written by Claude Code agents, working in parallel branches, directed and reviewed by the author. The working rules the agents follow are in [CLAUDE.md](CLAUDE.md), and the helper subagents (a build-and-test runner, a read-only search agent, a docs checker) are in [.claude/agents/](.claude/agents/). `tools/new_game.py` gives every new game the same setup.

More in [ARCHITECTURE.md](ARCHITECTURE.md) and the [diagrams](docs/diagrams/README.md).

## Quick start

Linux with a Vulkan GPU. Needs CMake 3.26 or newer, Ninja, a C17 compiler (GCC or Clang), SDL3, Python 3 and `glslc`
(or `glslangValidator`). On macOS (Metal), see [docs/BUILDING_ON_MACOS.md](docs/BUILDING_ON_MACOS.md).

```sh
git clone https://github.com/frebbs/PerDia-Engine.git perdia-engine
cd perdia-engine
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug   # halls and labs; "-DPERDIA_GAMES=halls;labs;starter" adds the starter
cmake --build build
./build/halls/perdia_halls          # the example game
./build/labs/perdia_labs            # the labs: Tab next, L the list
./build/view/perdia_view --seed 42  # the planet viewer
tools/check.sh build quick          # build, then the quick test tier, with one summary line
```

Make a game in its own repository, beside the engine:

```sh
tools/new_game.py "My Game"
cd ../my-game && cmake --preset debug && cmake --build build && ./build/engine/my_game/my_game
```

Where to go next: [docs/MAKING_A_GAME.md](docs/MAKING_A_GAME.md) (the guide), [docs/reference/](docs/reference/README.md)
(every public header), [DEVELOPERS.md](DEVELOPERS.md) (building, testing, measuring, releases).

## Status

**Version 0.79, pre-1.0.** The lit pass and the features listed above each have a header, a reference page, a test and
a lab, and the default build passes its 122 tests on Linux with Vulkan.

Not yet:
- The contract with games may still change; each [CHANGELOG.md](CHANGELOG.md) entry says what a game has to do.
- Checked on Linux with Vulkan (AMD, Mesa RADV) only; the macOS and Metal path is documented but not part of the current checks. Windows is untested.
- The older `2d` and `3d` parts are still in `src/` and are being removed piece by piece.
- Planned next: skinned models, particles in the lit pass, exposure and bloom set per scene, then levels that respond (links, live lights, fire, lifts) and sound and music. Known limits are listed in [TECH_DEBT.md](TECH_DEBT.md); the plan is in [PLAN.md](PLAN.md).

## Related

[PerDia Arcade Engine](https://github.com/frebbs/PerDia-Arcade-Engine), the sister engine for 2D and projected-3D arcade games &middot; [perdia.co.uk](https://perdia.co.uk)

## Licence

Code: MIT ([LICENSE](LICENSE)). Third-party code and the Inter font (SIL Open Font License 1.1): [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
