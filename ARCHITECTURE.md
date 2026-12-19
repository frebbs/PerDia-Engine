# Architecture

How the code is laid out and how a game plugs into the engine. [docs/MAKING_A_GAME.md](docs/MAKING_A_GAME.md) is the step-by-step
guide to starting a game (its chapters are in `docs/guide/`); [docs/reference/](docs/reference/README.md) lists every public
header, one page a layer; [PLAN.md](PLAN.md) has the milestones; [docs/IMPORT.md](docs/IMPORT.md) says where the code came from.

## Diagrams
Pictures of this page, in Mermaid (shown as diagrams on GitLab and GitHub, plain text to read anywhere):
[docs/diagrams/](docs/diagrams/README.md) has [the layers](docs/diagrams/layers.md), [the parts](docs/diagrams/parts.md),
[a game and the engine](docs/diagrams/contract.md), [one tick](docs/diagrams/tick.md), [one frame](docs/diagrams/frame.md),
[the three drawing paths](docs/diagrams/drawing-paths.md) and [making a new game](docs/diagrams/new-game.md).

## Two parts
| Part | Where | What |
|---|---|---|
| **The engine** | `src/`, `tools/`, `tests/`, `assets/shaders/`, `assets/fonts/`, `assets/styles/` | Everything the games share. It names no game, and the words its screens print come from the game: a test (`engine.words`, `tools/check_words.py`) keeps game words out of its strings. Its nouns for a stage and for what the player chooses default to WAVE and CRAFT; a game replaces them (`core/words.h`). |
| **A game** | its own folder; here `halls/`, and `labs/` (no game: one small world per engine feature) | Its rules, drawing, lists, data and tests. |

For a game, the engine is **compiled together with that game**. The game supplies its lists as header files that the engine
includes, so a game links "the engine built for this game". CMake's `PERDIA_GAMES` lists the game folders to build (default
`halls` and `labs`; the gate, `tools/check_games.sh`, builds them and the starter); each gets its own copy of the engine (`perdia_core_<id>`), its executable and tests, and everything it needs at
run time in `<build>/<id>/`. Only the engine files that see a game are compiled again for each (decided 2026-12-01): the
rest, 143 of the 194 source files, include no game header, directly or through another engine header, and are compiled once into
the object library `perdia_shared`, whose objects every game's library takes in. `tools/engine_split.py` sorts the files
when CMake configures; the shared library's include path holds `src/` alone, so a shared file that comes to include a
game header fails to compile there until the next configure moves it. Another game is added with `-DPERDIA_GAMES="halls;/path/to/mygame"`.

**The library and its hosts** (engine 0.52). The same game-free objects are also an archive, the library `perdia`
(`src/` and SDL3 public): the renderer and its layers, both fonts, the interface's pieces, the lit pass, `render3d`,
physics, the job queue and the generators. A **host** is a program that links it and no game:
`perdia_add_host(<target> SOURCES ... [FOLDER] [INCLUDES] [SHADERS] [SHADER_SOURCES])` builds one into `<build>/<FOLDER>/`
(`SHADERS`: the engine's compiled shaders copied beside it; `SHADER_SOURCES`: the host's own `.vert`, `.frag` and
`.comp` files compiled into the same `shaders/` folder). A project outside this repository includes the engine with
`add_subdirectory` and `set(PERDIA_GAMES "" CACHE STRING "")` before it: no game is built, the library is built only
for the hosts that link it, and the engine's own hosts and tests stay out (`tests/data/outside_host` is such a
project, built by the `engine.outside_host` test of the slow tier). Its
runtime is `core/host.h` (the window and the GPU, opened the way the App opens its own; a fixed-step loop with
update and draw callbacks; raw per-tick input, `HostInput`; unattended runs, a snapshot, and a recorder on a fixed
clock). Its options: `core/host_settings.h`, a plain `HostSettings` (fullscreen, vsync, the monitor,
the 1080p cap, bloom, the lit pass's quality preset, large text, reduced flashing) kept as `settings.cfg` in the
program's own folder and put into force by `host_settings_apply` (the window, the present mode, the renderer, the
interface, the mixer's volumes); `ui/ui_settings.h`, four ready-made option pages (DISPLAY, GRAPHICS, SOUND, ACCESS) for
a `UiScreen` whose words are a table the host may replace; `depth3_scene_quality` turns the preset into the lit scene's shadow map, cube map and ground detail (HOST
SETTINGS lab). Its sound: `audio/host_audio.h`, a mixer in `Host.audio` (the same core as a game's, below) (`HostDesc.audio`; off, and every
call a no-op, with no device and in unattended runs): a narrating voice (`audio/narration.h`: one Ogg Vorbis clip at a
time by path, decoded on a worker thread, replaced, stopped and paused with a short fade), sounds from samples or a
`.wav`, live sources the mixer pulls from a host's callback on the audio thread, and a duck (`audio/duck.h`) that
lowers everything but the voice while it speaks; the master, narration and sounds volumes and narration on / off are
`HostSettings` (HOST AUDIO lab). A host also has music (`host_audio_music_play`: a streamed Ogg file, samples or a generator, crossfaded; the MUSIC lab) and a music volume. A host cannot read a game's lists, its tuning or its actions, so nothing in the library does. The three
layers of [PLAN.md](PLAN.md) are this split seen from above: the runtime and the generators are the library, and a
game, a viewer and a headless tool are hosts of it.

| Host | What it is |
|---|---|
| `gen/` (`perdia_gen`) | **Headless.** Writes a seeded planet as one glTF 2.0 binary mesh with no window and no GPU (`render3d/planet3d.h`'s pure patch builder, `systems/gltf_write.h`); the same seed gives the same bytes whatever the number of workers. [gen/README.md](gen/README.md). |
| `view/` (`perdia_view`) | **A window that is not a game.** The same planet live in the lit pass, with a free camera from orbit to the ground, scripted tours and the recorder; its readout and keys are panels made of the interface's pieces. [view/README.md](view/README.md). |

| Game | What it is |
|---|---|
| `halls/` | **3D, first person, on foot.** A short walk through brush rooms and a courtyard: a door locked with a red key that lies in a side alcove, health and ammo, explosive barrels in a row, walkers (a shambling humanoid and a hound) that wander until they see the player and then find their way round walls by the walking map, trees, bushes, rocks, lamp posts and an arch under the sky; Quake's movement, mouse-look, a hitscan gun; lit by the engine's depth-buffered pass. The engine's example of the 3D world toolset: nearly all of it is `render3d/props3d.h`, `systems/doors3d.h`, `pickups3d.h`, `hazards3d.h`, `walker3d.h`, `nav3d.h` and `physics/pmove3d.h`. |
| `labs/` | **No game: the engine's test bench.** One program, `perdia_labs`, of many small labs, one per engine feature, each a world of its own to see, play and test that feature alone: Tab goes to the next, L opens a list. A lab is ONE file, `game/lab_<name>.c`, ending in a `LAB_DEFINE` line (its name, state, title, group and optional self-check); `game.cmake` globs `game/lab_*.c` and writes the table, so no list is edited. Each lab is in a group (`core`, `ui`, `input`, `save`, `sound`, `2d`, `lit`, `flight`, `world`) and `labs.<group>` starts, plays (with the lab's bot), replays and draws that group's labs and runs their checks; `labs.labs` checks the framework, the World and that the groups cover every lab. A lab that draws through the lit depth pass takes the program's one shared `Depth3` (`game/labs_gpu.h`: `lab_depth3`, made on the first frame with a GPU and released, after the labs' own GPU objects registered with `lab_gpu_on_release`, in the labs' `GAME_GPU_SHUTDOWN`). Every new engine feature comes with its lab (decided 2026-12-01); the recipe: [docs/guide/09-engine-work.md](docs/guide/09-engine-work.md#an-engine-features-lab). |

`halls/` is the one that walks in first person, and the lit 3D engine's example; the 2D and projected examples (a fixed shooter, a side view, top-down rooms, a flight round a ring station) went with PerDia Arcade Engine (2026-12-04).

## The engine's layers (`src/`)
| Folder | Job |
|---|---|
| `render` | SDL_GPU renderer, post-effects (bloom, CRT), shaders, textures, the GPU ledger (`gpu_ledger.h`: every GPU object made and released through `gpu_create_...` / `gpu_release_...`, counted by kind and tag, alive, peak, made in the last frame; the leak check at shutdown) and its BUDGET (`gpu_budget.h`: every buffer, texture and transfer buffer weighed before SDL is asked, refused when the program's budget or the card's reserve would be passed; the GPU BUDGET lab), compute shaders (`gpu_compute.h`: a compute pipeline from a `.comp` file with the counts of what it binds, one dispatch a pass on the frame's command buffer before anything reading its results draws, 2D and 3D textures compute shaders write and other shaders sample, storage buffers; the COMPUTE lab; `gpu_compute_submit_wait` and `gpu_compute_buffer_read` for a check that waits for the GPU), the FAST FOURIER TRANSFORM on the GPU (`gpu_fft.h`: complex floats in a storage buffer, 1D, 2D and 3D power-of-two grids up to 512^3, in place, one dispatch an axis with whole lines in shared memory, radix 4; checked against the CPU's double transform, `core/fft.h`, and timed: `gpu_fft_check`, `gpu_fft_time`) and a periodic POISSON SOLVER on it (`gpu_poisson.h`: a density's gravitational potential and pull, spectral or finite-difference, `core/poisson.h` in doubles beside it; the FFT lab), a NEIGHBOUR GRID built every frame on the GPU (`gpu_neighbours.h`: particles counting-sorted into the cells of a uniform grid in a box or a hashed grid without bounds, by atomic counts, a prefix sum and a scatter, leaving each cell's start and count, the particles' order and their sorted positions; searched from any compute shader through the GLSL include `engine_neighbours.glsl`, the 27 cells round a point; checked against `core/neighbours.h` and timed; the NEIGHBOURS lab) on a multi-level PREFIX SUM (`gpu_scan.h`: reduce, then scan, in blocks of 1024, up to 2^26 numbers), `gpu_staging.h` (a transfer buffer kept for uploads, cycled: a steady frame makes no GPU object), the vector font, neon lines and circles of straight pieces (`neon.h`: `neon_ring`, `neon_ngon`, `neon_arc`, `neon_dome`, each keeping the angle sums of the game it came from), the particle pool; `shake.h`: screen shake from "trauma" (`Shake`: knocks add it, each tick fades it, `shake_offset` gives the offset for `camera_begin` or `renderer_set_offset`; two wobbles and an optional floor as style fields, the cap passed in); `color.h`: `color_lerp`; `backdrop_lights.h`: the menus' drifting motes, fireflies and spores, pure functions of the clock, drawn from a style a game fills; `art.h`: a game's images by id, with animation strips; `camera.h`: a view onto a world bigger than the screen (follow, clamp, zoom, world to screen and back); `shape.h`: pictures made of lines, boxes and rings; `parallax.h`: ridges of far hills from a seed that slide slower than the world, and the repeatable hash for scattering looks-only things; `starfield.h`: a flat sky of star layers streaming past with twinkle, warp streaks, shooting stars, comets and dust, all from hashes (a style and a view the game owns); `atlas_clip.h`: a video clip played from one atlas of frames (its grid file, the frame for a time, half-texel cell coordinates, a crossfade between frames); `fog2d.h`: darkness over a flat world with holes round lights (`fog2d_light`: how lit a point is from a clear and a sight radius per light, the brightest light winning; `fog2d_draw_darkness`: one grid of gradient quads over the view, split at the holes' edges, within a vertex budget, in world units through a camera); `eyeview.h`: a plane seen from inside it, 2D projected to 1D (a ray per column against polygons, the nearest hit dimmed by a fog, the profile a bot reads, the line drawn as a band of light); textured triangles and the atlas mode (`renderer.h`) for pictures on 3D surfaces; `renderer_collect.c`: the renderer's collecting mode for headless tests (`renderer_begin_collect`: vertices and runs go into a caller-owned array, no GPU) and the helpers that inspect a batch (bounds, run sizes, run textures, a GPU-free test texture); `vecfont.h`: the vector font's glyphs, every printable ASCII character in a display face (the engine's look) and a proportional reading face, measuring and wrapping into caller-owned spans, pure (`font.h` draws them); `renderer_scale.c`: the offset and the scale every point goes through, scales that nest (`renderer_push_scale` / `renderer_pop_scale`: something drawn at WORLD_SCALE inside a camera's zoom keeps the zoom); `layer.h`: the layers of a frame (the scene, the interface over the finished picture, a second interface layer for a recording), the kinds of run (plain, distance field, corner, edge), round rectangles and capsules, and which layers the window and a captured frame take; `renderer_patch.h`: shapes already in the batch rewritten or moved (a panel's background sized after its rows); `sdffont.h`: the real font, Inter, drawn from a distance-field atlas baked at build time (measuring, layout and wrapping pure; the renderer's own copy made on first use; ASCII, Latin-1, Greek and the signs of mathematics Inter has: `SDFFONT_BAKED_EXTRA`); `formula.h`: TYPESET MATHS, a formula from a line of TeX-like markup laid out as a textbook prints it (fractions, powers and indices, roots, brackets that grow, Greek, marks over letters, sums and integrals with limits, words) into glyphs, rules and strokes in a caller-owned `Formula`, pure and without allocation (`formula_layout`), with NAMED PARTS (`\part{name}{...}`: a box each, found by name or under a point, lit by `formula_draw`), made smaller or broken at its signs when too wide, and malformed markup shown as its plain text; `font.h` also draws STYLED vector text (`FontStyle`: weight, slant, a gradient, a shadow, glow, spacing, round stroke ends), and `vecfont.h` has a third face, `VECFONT_ROUND`, with true curves; `uiview.h` (with `uiview2d.h`): the interface's seam to whichever renderer drew the world. "The frame, its layers and the interface" below |
| `render3d` | 3D views drawn through the 2D renderer: `math3d.h` (Vec3), `view3d.h` (a camera with yaw and pitch, perspective or orthographic (`view3_set_ortho`): project, depth, culling), `painter3d.h` (a list of things to draw, sorted far to near, since there is no depth buffer), `mesh3d.h` (3D vector shapes as data, turned, scaled and lit), `billboard.h` (upright pictures facing the camera, `billboard3_draw_roll` through a camera that rolls; like `view3_textured_triangle` and the atlas mode, deprecated for 3D games since 0.32: vector shapes and meshes instead), `particle3d.h` (sparks, glows and smoke in the world, sorted with the scene), `clip3d.h` (near-plane clipping: a segment or triangle cut where it passes the camera, texture coordinates carried through, with `view3_line`, `view3_triangle`, `view3_textured_triangle` and the opt-in `mesh3_draw_clipped`, so a first-person view has no holes), `orient3d.h` (full orientation: a quaternion and a right / up / forward basis with yaw, pitch and roll, and `View3R`, a camera that can roll, beside `View3`; clipping, particles and billboards have `view3r_` / `_roll` forms for it), `mesh3d_oriented.h` (a `Mesh3` turned by a basis through either camera, with optional back-face culling), `shake3d.h` (the screen shake as a move of the camera's eye along its right and up), `fog3d.h` (depth fog: `fog3_linear` with a floor, `fog3_linear_reach` by shares of the reach), `landdraw.h` (a `physics/heightmap.h` land drawn through a `View3`: the visible tiles queued into a `Painter3` at their unwrapped places, one tile drawn in the look a game's callback gives, a shadow and an aim marker laid on the ground), `sky3d.h` (hashed stars all round a `View3R`, an even point on a sphere, dust in boxes round the eye), `chase3d.h` (a camera that eases after a craft with a full orientation, or sits rigid in it, blended between ticks), `dvec3.h` (places in doubles for a world bigger than a float holds: `DVec3`, `dvec3_relative` to the camera, and `DVec3Origin`, a floating origin that rebases past its reach, so the float views only see small numbers), `kepler.h` (bodies on circles and ellipses placed from the clock in doubles, never stepped, so nothing drifts; an orbit's axes from its elements, `kepler_axes_from_elements`; orbit rings drawn clipped through either camera; gravity wells: the pull inside a radius, the innermost well that holds a point), `sphere3d.h` (lit spheres for any number of planets: a dot, a 2D disc with a terminator, bands and an atmosphere rim, or the close-up in 3D, by how big they look; rings drawn in a half behind and a half in front), `speedfx3d.h` (speed shown: the field of view by speed, eased tick by tick, and a jump tunnel with its spool-up, drawn in the camera's frame), `farscale3d.h` (far bodies drawn nearer with the same size on the screen, and distance keys that sort big spheres right in a `Painter3`); `vast3d.h` (a camera across vast ranges of scale: places in two levels, an anchor and an offset in doubles; a target camera that keeps the logarithm of its distance, zooms eased and at the pointer, and flies from one target to another on van Wijk and Nuij's zoom-out-pan-zoom-in path; a view that draws everything relative to the eye in units of its distance; the target rebased onto the nearest of a host's declared anchors; scale layers cross-faded in log scale; a scale bar in AU, parsecs or light years; `depth3d_vast.h` hands it to the lit pass and gives a point set its frame); `math3d.h` also turns a direction or a velocity towards a target (`vec3_turn_towards`, `vec3_steer_keep_speed`, `vec3_steer_set_speed`); `pick3d.h` turns the screen back into the world: the pointer's ray (`view3_screen_ray`, for `physics/collide3d.h`'s ray tests), where it meets the ground, the thing projected nearest the pointer (`view3_pick_nearest`); `orbit3d.h` (bodies under one planet's gravity stepped by velocity Verlet, in doubles, with a push held through the tick; a frame locked to an orbit; a planet's shadow with a soft edge; `kepler.h` holds the formulas both share, `kepler_mu_for_period`, `kepler_circular_speed`, `kepler_pull`, and a body goes between the clock and the integrator); `rig3d.h` (camera rigs: first person, third person on a lagging boom, orbit and top, switched with a blend, the eye in doubles); `planet_cam3d.h` (a map-style camera over a planet: grab, zoom to the pointer, orbit and tilt, ground picking in doubles through a ground callback); `flight3d.h` (a flight assist for a craft with full orientation: the sticks hold a velocity relative to a frame (a moving port, a spinning station, its match faded with distance) or, off, add Newtonian acceleration; eased turning, auto-level about the nose, an autopilot that flies to a point and holds station, its way round obstacles (a straight way checked against a distance callback, a detour point clear both ways), the time to a target for a HUD); `uiview3d.h` (a `UiView` from a `View3` or `View3R`). Optional: a 2D game never includes them. The batch they all draw into has a fixed size: `renderer_stats` (`render/renderer.h`) says how full a frame is and how much it had to drop |
| `input` | keyboard, gamepad and mouse; actions, rebinding; the engine's fixed actions that no game rebinds (the menu directions, and the two page actions `ACTION_MENU_PAGE_PREV` / `_NEXT`: Page Up / Page Down, a pad's LB / RB, read by the interface's screens as part of the `Input`, so a bot and a replay turn pages); `input_action_keys` / `input_action_buttons`: the names of what an action is bound to now, for a prompt; the mouse's motion per tick and a captured pointer for mouse-look (`GAME_MOUSE_LOOK`, or switched while running by `GAME_MOUSE_LOOK_ON`), the right stick; `pointer_stick.h`: the pointer's place as a joystick (a dead zone, a reach, a curve: -1..1 per axis, steering on a trackpad); game-defined actions and axes; how far a trigger is pulled (`input_amount`); the mouse wheel as bindings and `Input.wheel`; `input_autofire`: an action held for the player (Settings > Accessibility), pressed on the tick it goes down or on every tick; the trackpad: `Input.wheel_x` and `Input.pinch`, bindable as WHEEL LEFT / RIGHT and PINCH OPEN / CLOSE; `agent.h`: the `Agent` interface (one function that gives a player's input for a tick: the person from the devices, a tape of recorded ticks, a script or a bot), `InputTick` (the plain record of a tick's input) and `InputTape` |
| `physics` | world building that knows no game. `ground.h`: land as a height map with gravity, slopes, jumps, water and bridges, in a window that slides along a long world. `landgen.h`: land generated chunk by chunk from a seed. `blocks.h`: solid boxes to make objects from. `tilemap.h`: maps of cells with walls, sliding, line of sight and room for a body to walk straight, that a game can change. `mapgen.h`: rooms and corridors generated from a seed. `flow.h`: the way to a target from every cell, round the walls (a breadth-first search), for a point or a square body that it keeps off a maze's corners. `spread.h`: something spreading from cell to cell (a blight, fire). `aim3d.h`: aiming a falling shot at a moving target, and a target lock. `aim2d.h`: where a straight 2D flight reaches a height. `cellwall.h`: walls of cells with hit points, chipped by box hits, erased by boxes and blasts, growing back, sliding. `shots2d.h`: a fixed pool of 2D shots (first free slot) drawn as streaks, hot streaks or colour-aid arrows. `wrap.h`: a world that wraps round (a torus): a place put back inside, the short way from a to b, the copy nearest a point, in each of the float forms the games use, and for grid cells. `heightmap.h`: a wrapping height map of up to 256 x 256 corners from a seed (fractal noise stretched and shaped, a sea level, a flat home pad and outposts on dry land), with the height under a point, sea, pad and near-pad questions. `scatter.h`: props scattered over a height map by a density noise (not in the sea, on steep ground, by pads or where a game's callback says), into a caller-owned array, and a coarse grid so a hit test looks only at the spots round a point (upright cylinders, wrapping). `collide3d.h`: 3D collision questions (overlap, closest point, ray, swept ball and push-out for balls, axis-aligned boxes, capsules, triangles, level ground and upright cylinders), with no state, no drawing and no allocation. `sdf3d.h`: signed distances to simple solids that may move or spin (a box in its own axes, a capsule, a section swept round an axis: a ring's hull, a hub), each with its way out and its surface's velocity, the nearest of a caller's array, a push-out for a ball that keeps its speed along the surface, and a distance callback for `render3d/flight3d.h`'s way checks. Pure functions of their arguments: the game passes its own numbers. `poly2d.h`: turned convex polygons of up to 8 corners held by value (a turned rectangle, a pointed triangle, a regular polygon), point inside, the corners of one inside another, convex against convex by the separating axis test with the least push-out, a circle's push-out and a segment's entry point and normal (`core/math.h` has the vector pieces: `vec2_dot`, `vec2_cross`, `vec2_perp`, `vec2_rotate`, `vec2_normalise`) |
| `audio` | the mixer core (`mixer.h`: sounds, live sources, the voice, the duck, the reverb and music, under both the game's `audio.h` and the host's `host_audio.h`), streamed Ogg and generated music with crossfades (`music_file.h`, `mixer_music.h`, `music_synth.h`), WAV, the synth, event to sound; event to sound; the synth's layers (`sfx_internal.h`) may start late (`delay`) and strike each note of a stepped pitch again (`restrike`), and `sfx_render` / `sfx_design_render` make a sound into a caller's buffer without allocating; a host's front, game-free (`host_audio.h`: the voice channel `narration.h`, sounds, live sources, music, the duck `duck.h`) |
| `ui` | menus (keys, gamepad and mouse; a `Menu` placed, aligned and in any of five faces: `x`, `MenuAlign`, `MenuFace`) and toasts; `screen_layout.h`: a screen as a table of parts in drawing order (`ScreenLayout`, `ScreenPart`, `ScreenWords`, a `ScreenContent` of what it shows this frame; shared kinds and a screen's own kinds; `screen_fit_begin` for a drawing shown in another box than it was made for), with `title_layout.h`: the title's default table and three other layouts; `theme.h`: the look of the screens round the game (`UiTheme`, `ui_theme()`): colours by role, line colours, the words' faces and layer, how a menu's selected row is marked, its frame and row numbers, the title's effects, a heading's strokes, a corner label; the default is a holographic HUD (thin cyan-white line work, faceted frames, the real font after the bloom, nothing that pulses), `ui_theme_neon` the old neon arcade look, chosen by a game's `GAME_UI_THEME` (decided 2026-12-03); `hud.h`: nine anchors for putting HUD items on the screen's corners and edges, the large HUD's sizes (`hud_size`, `hud_grow`) and a framed bar for a share (`hud_bar`, `HudBarStyle`, with an optional low blink that respects REDUCE FLASHING); `inventory.h`: things carried and the row of slots that shows them, with a capacity and, optionally, one always in hand to cycle through and use; `speech.h`: a line of words over a character, a name under the pointer; `dialogue.h`: a dialogue box that plays a scene script (typing, pages by the font's wrap, the speaker's name and colour from the game's table, choices, the game's events); `blip.h`: `HudBlip` (a world place, a colour, a size) for `minimap.h` (the whole wrapping world in a HUD corner: a block query, grid corners, world places, blips, a frame) and `radar.h` (centred on a craft in its own axes, blips clamped to the rim with a stalk for height, segments of the world); `reticle.h`: the target-lock sight (brackets closing in, the locked colour and word, the lead ring) for an `Aim3Lock`; `tilemap_minimap.h`: a 2D Tilemap's map in a HUD corner (the whole map or centred on the player, walls as merged runs, an optional known mask dimming what is unexplored, cells lit, the camera's view, blips held at the rim, a heading arrow, all cut off at its rectangle); `cockpit.h`: a canopy frame round a cockpit eye (struts, a bow, the dash, the glass's tint, from a `CockpitStyle`) and dash gauges (a speed tape, a throttle bar, an attitude ball), all leaning and shaking with a `CockpitPose`; `perf_overlay.h`: the performance overlay (F12 or SETTINGS: PERFORMANCE, every build: fps, average and p99 frame, CPU, swapchain and pacer waits, the depth pass's counts, a frame-time graph, the game's own lines); `ui.h`: the interface's pieces (panels at the nine anchors with rows and columns; reading pieces; acting pieces with pointer, keys, pad and focus; one fixed `Ui`, a `UiInput` with two adapters, a `UiStyle` apart from layout and readable from text; labels pinned to the world; a Ui switched to a readout with `ui_set_enabled`; panels a person moves by their title and folds, `ui_panel_begin_movable` with a `UiPanelPlace`, and the interface's own size, `ui_set_scale`); `ui_keys.h`: key prompts named from the bindings (`UiKeyNames`, read in the update, shown by `ui_prompt_action`); `ui_screen.h`: an options and help overlay of tabs and pages; `ui_backdrop.h`: what lies behind a screen, drawn in code; `ui_graph.h`: graphs as reading pieces (`UiSeries`, a ring buffer of samples; `ui_graph`, series against time with a grid at nice numbers; `ui_plot_xy`, one series against another, a fading trail); `ui_teach.h`: pieces that teach (`ui_tip`, a hover tip beside the piece just placed after `UI_TIP_DELAY`, or with the keys' focus, clear of the other panels; `ui_more`, a section behind a row with an arrow, which the Ui keeps open by id; `ui_spotlight`, a pulsing frame round a piece, a readout or a panel named by its label, drawn over everything at `ui_end`; `ui_coach`, a guided tour's card placed beside the lit-up piece, with a task whose mark ticks, BACK / NEXT / END and the caller's words in a `UiCoachWords`; `ui_card_button`, a tall button with a line under its title and a badge; `ui_last_box`, the last piece's box); `ui_scroll.h`: panels taller than their room SCROLL (cut by a renderer clip with soft faded edges, a slim bar, the wheel, the keys and a pad, eased, kept per panel in its slot; `ui_panel_max_height`, a foot that stays with `ui_panel_footer`, `ui_scroll_to` / `ui_scroll_to_last`, a light or a lit formula part scrolled to once; the UI SCROLL lab); `ui_number.h`: a slider's or a stepper's NUMBER scrubbed (pressed and moved sideways, Shift finer, Ctrl coarser, a carry so slow motion still steps, a left-right pointer over it), typed (a double click or Enter opens a small text field: Enter keeps, Esc leaves, the keys are its own while open, `ui_wants_keys`) and held (arrows and keys repeat and accelerate to tens and hundreds); its mapping, fitting and parsing are pure functions; the UI NUMBERS lab; `ui_formula.h`: typeset maths as pieces (`ui_formula`, a formula as rows of a panel; `ui_formula_at`, one at a place and a size; a `UiFormula` of where it and its NAMED PARTS are and which part the pointer is on; `lit`, the name of the parts drawn in the accent on a soft box; `ui_formula_part`, a part's box as a `UiRect`; `ui_formula_tip`, a hover tip for one part; the FORMULA lab) |
| `core` | the App and main loop, the event bus, RNG, paths, tuning, snapshots, `heapcount.h` (SDL's allocations counted, installed first in `main`: allocations a frame, blocks alive, RSS, VRAM), `sort.h` (`sort_array`: a heapsort that never allocates), `fft.h` (the fast Fourier transform on the CPU in doubles, 1D to 3D power-of-two grids: the GPU's reference, `render/gpu_fft.h`), `poisson.h` (Poisson's equation on a periodic grid by Fourier transform: a density's gravitational potential and pull, spectral or finite-difference), `neighbours.h` (a neighbour grid on the CPU, uniform or hashed, its counting sort and its search: the GPU's reference, `render/gpu_neighbours.h`), `prefix_sum.h` (the exclusive prefix sum: the GPU scan's reference), the soak run (`bench_soak.c`: `PERDIA_BENCH_SOAK`, STABLE / GROWING / CHURNING), Debug scenes (also in a Release build configured with `-DPERDIA_MEDIA=ON`: `PERDIA_DEV_SCENES`, `core/app.h`), the benchmark (`bench.h`: `PERDIA_BENCH=1`; CPU or GPU bound from the swapchain wait and frame fences, `PERDIA_BENCH_GPU=1` for the GPU's own ms through `render/renderer_timing.c`, the depth pass's peaks through `renderer_report_pass`, its culling counts through `renderer_report_cull`, `PERDIA_BENCH_PARTS=1` for each part's share of the frame); `startup.h`: the command line (`--version`, `--check`) and a plain message, a dialog and an exit code for the step of the start that failed; `math.h` (vectors, boxes, the distance from a point to a segment for fast shots, `vec2_turn_towards` for a homing turn, `smoothstepf`, `approachf`, `ease_share`); `hash.h`: repeatable "random" numbers from whole numbers (the engine's `hash_01`, and the two other hashes the games were built with); `noise.h`: smooth value noise in octaves on a power-of-two grid that wraps; `pacing.h`: the player's frame-rate cap and vsync (the present mode, a deadline timer that does not drift, the frame snapped to whole ticks, nothing drawn while the window is hidden, a lower cap unfocused; off in an unattended run); `noise3d.h`: seeded 3D gradient noise in doubles, plain, fBm and ridged, pure and the same on every machine (for points on a globe; `noise.h` stays the 2D float one); `jobs.h`: a fixed queue of up to 64 jobs run by up to 8 worker threads, one owner thread, no allocation after `jobs_init`, and with 0 workers every job run inside `jobs_add` in order (tests, headless runs); the queue decides no order the world can see; `host.h`: the runtime for a program that is not a game ("The library and its hosts" above); `host_settings.h`: a host's options, as text, in a file and in force; `png_write.h`: a picture as a PNG file with no library (stored deflate blocks, streamed from the frame; a snapshot run's stills); `project.h`: the project's kind, a WORLD (the default: entered, no score) or a GAME (`GAME_KIND_GAME`), asked through `project_is_world` by the screens; `players.h`: the run's players (each one's agent and Input, the tick), the harness that plays a run headless and prints it field by field; `describe.h`, `dump.h`, `why.h`, `world_open.h`: a World described once (a table beside its structs), dumped as text or JSON, compared with another dump and hashed field by field, the "why" ring of decisions held outside the World, and the headless commands `--dump`, `--why`, `--diff` and `--ticks` (chosen with `--playtest` and `--replay` in `startup_parse_args`) |
| `systems` | save file (with a game's own settings), key-value files, score tables, achievements, stats; `rack.h`: a rack of weapons with ammo and levels; `worldchanges.h`: what the player changed in a world made from a seed (a chunk, a thing's number in it, its new state; sorted, a fixed 4096, forgetting the farthest, the oldest or nothing when full: the arena's broken crates); `lineparse.h`: the pieces of a reader for a game's own text files (lines without comments, words, comma items, whole and decimal numbers, keywords, the first mistake with its line); `run.h`: the run's rules every arcade game repeats (points times the difficulty, rounded; an extra life every N points up to a most; the combo, one more per quick hit or by a table of hits; a slowed or cheated run stays marked), which return what changed so the game emits its own events; `route.h`: routes of waypoints (loops or one-way, a wait at each) followed far away exactly by time and close by as a steered body, handed between the two without a jump, and `RouteLod` picking the near movers by distance with hysteresis and a budget (traffic, patrols, buses); `places2d.h` (2d part): places of their own (rooms, streets: bounds or a Tilemap each) joined by doors, a door's rectangle leading to an arrival point and facing in another place, keys for locked doors, and the trip through a door as a fade out, black and fade in ticked by dt, with the re-arm rule (a door the body arrives standing in is disarmed until it steps out); `script.h`: dialogue, choices and cut-scenes as text (say, choose, flags, if, goto, goal, checkpoint) with a pure runner that hands the game's own verbs back as commands (docs/script_format.md); `people2d.h` (part 2d): people who live in a top-down world, a fixed pool each keeping a schedule of stops (a place, an arrive-by time or a stay, a facing, a bark), walking round a Tilemap's walls on a planned path, turning at a capped rate, falling back when a way is shut (retry, give the stop up), taking a script's order (`people2d_go_now`, `people2d_resume`), events out; and `people2d_steer_to`, the move input that walks a bot's body to a goal through a maze; `gltf_write.h`: a streaming writer of glTF 2.0 binary files (positions with their bounds, normals, colours, 32-bit indices; a temporary file renamed when complete; the same input gives the same bytes; with materials and a PNG picture, a skin
and animation clips if asked); `gltf_read.h`: glTF 2.0 files (.glb, .gltf) read into plain arrays (parts, materials with
decoded pictures, one skin's joints parents first, clips) through the vendored cgltf (`cgltf_impl.c`), never fatal;
`gltf_pose.h`: poses from those clips (linear, step, cubic spline; slerp the short way; crossfades; morph weights), the joints' world
and skinning matrices, pure; `gltf_anim.h` (with `gltf_layers.h`, `gltf_ik.h`, `ik2.h`): layers over a pose (override and additive, masks by joint branch, two clips mixed on one phase), two-bone IK with a pole, an aim with an angle limit and root motion per fixed tick, all pure CPU code on a `GltfPose`: a `GltfAnimRig` set up once from joint names and a small copyable `GltfAnim` for the World (the lit pass takes the pose as before); `gltf_samples.h`: a textured box and a bending bar written from code (tests, the GLTF lab); `effects.h`: named timed effects (a shield for 20 seconds): a fixed array of clocks, started or refilled to a duration, counted down with the ones that ran out reported, asked whether on and how long is left; what an effect does stays the game's; `cityplan.h`: a town's plan from a seed, a generator of data (no drawing): the streets as a planar graph of junctions and segments with a kind (main road, high street, street, lane, industrial road, footpath) and widths, the blocks they enclose, and lots along every street side (convex polygons fronting one road, with a use of sixteen, a storey count, a setback, shared walls and a seed of their own), grown in a town's order (a market place with its church and hall, main roads to other towns, an old core of irregular streets, grids then curved streets and cul-de-sacs, an industrial district at the edge, parks and schools spread out) round the caller's water and steep ground; fixed pools in a caller-owned `CityPlan`, a lookup grid for the road nearest a point and the lot under one; `traffic.h`: life on a plan's streets, deterministic and in fixed pools (2000 vehicles, 5000 people) in a caller-owned `Traffic`: vehicles in lanes on the right or the left, following by the intelligent-driver rule with a hard gap so none overlap, slowing for turns, crossing junctions of three or more roads one at a time by a give-way claim (the bigger road, then the longest wait, only with room beyond), routed by Dijkstra a budget of searches a step, parking on residential streets, coming and going at gates on the main roads as a demand curve by the hour asks; people with a home and a workplace from the lots' uses walking a day's trips door to door along pavements and across junctions; full simulation near an eye, coarse (every fourth step, no claims) farther; `traffic.c` (init, lanes, poses, the search), `traffic_cars.c`, `traffic_people.c`, through `traffic_internal.h` |
| `states` | the screens: title, launch, play, pause, settings, accessibility, controls, achievements, high scores, name entry, demo, how to play, each but play and the demo drawn from a table of parts made when it opens; `screen_tables.h`: every screen's default table (`<screen>_layout_default`), the ids of its lines of words and its own kinds of part; `screen_draw.h` (engine only): what the states share to open and draw a table (`screen_open`, the backdrop and GAME-part callbacks); `launch_lines.h`: the lines of numbers under a craft on the launch screen, built by a pure function (the game's `GAME_LAUNCH_LINES` or the engine's shot stats) |

`physics` also has a 3D brush world, for a first-person game made of solid blocks (recipe:
docs/guide/3d-solids-and-movement.md): `brush3d.h` (convex solids of planes, their faces, points inside, Quake-style box
traces, with the axis bevels and the edge bevels a cut finds, so a box slides past a slanted edge as close as it can), `mover3d.h` (brushes moved by an offset, traced by shifting the move back, with hit numbers of their own: doors,
lifts, without their rules), `brushgrid3d.h` (a grid so a trace tests only the brushes near its move, same results) and
`pmove3d.h` (Quake's player movement through a trace callback, its numbers in a `PmoveTuning`), and `repeat3d.h` (a long repeating world's solids built round each move: a track of units along x, wrapping at a period with a rest after the last unit, whose boxes a callback gives in the unit's own space; the units a move may touch are found and their boxes clipped as brushes made on the stack, never kept). Beside them, `rigid3d.h` (rigid bodies: boxes, balls, pills and convex hulls from a `Brush3` that fall, tumble, stack and sleep; static, kinematic and dynamic bodies; ball, hinge, distance and fixed joints; a level's brushes as static bodies, rays and impulses, the walking body among them). It is the one stateful piece of `physics/`: the world is one caller-owned block (`RIGID3_STORE`, no pointers, no padding, so a copy is a save) and a step is bit-identical on every run and, with IEEE 754 single precision and `-ffp-contract=off`, between machines. The work is split across `rigid3d.c` (set-up, bodies, joints, fingerprint), `rigid3d_step.c` (broad phase by sort and sweep, islands, sleep, integration), `rigid3d_shape.c` (mass, hulls), `rigid3d_collide.c` and `rigid3d_sat.c` (narrow phase), `rigid3d_solve.c` (contacts: substeps with a soft push-out, as Box2D 3.0 does), `rigid3d_joint.c`, `rigid3d_query.c` (rays, the walking body's traces, poses) and `rigid3d_internal.h`. It runs on the CPU on purpose: bit-identical results need a fixed order of work. Depends on `brush3d`, `collide3d`, `orient3d` and `core/sort.h`.

A layer includes only layers above it in this table, plus the game's contract headers. `core` is two things: its base (`math.h`, `rng`, `hash.h`, `noise`, `config.h`, `paths`, `tuning`, `events`, `startup`, `words.h`) sits under `render`, included by every layer, and the App (`app`, `app_dev.c`, `bench`, `snap`) sits over `states`: it holds the renderer, the input, the audio, the save, the scores and the screen stack, and the screens include it in turn ([the layers diagram](docs/diagrams/layers.md)). Two exceptions: `render3d/landdraw.h` reads `physics/heightmap.h`, the land it draws (`physics` itself uses only `render3d/math3d.h` from `render3d`), and `core/tuning.c` reads its file with `systems/kvfile.h`.

**The walking map (`systems/nav3d.h`, `nav3d.c`, `nav3d_flow.c`):** a map of where a box-shaped body can stand and
step in a 3D world (columns of nodes at several heights, links by step and drop, forbidden spots and barriers left out,
edge costs), built from the world through the game's callbacks (`Nav3dWorld`: a box trace, the floors under a point,
optionally a forbidden test, a block's area and barrier boxes) and the game's numbers (`Nav3dConfig`), whole or a few
blocks a tick; six kept flow fields searched only as far as needed and resumed under a per-tick budget, and a
straight-walk check. Plain fixed-size data owned by the caller; it knows no game's level or tuning. Recipe:
[docs/guide/3d-walkers-nav.md](docs/guide/3d-walkers-nav.md); tested headless by `<id>.nav3d` (a tiny world of boxes).

**The lit 3D pass (`render3d`, beside the painter's).** `depth3d.h`: a depth-buffered pass of its own on the frame's command
buffer (reversed infinite depth, 4x MSAA, per-pixel sun, ambient, and many point and spot lights clustered by `depth3d_lights.c`, fog, patterns, sun shadows in two
cascades from `depth3d_shadow.c`, shadows from the lamps that ask (`depth3d_lamp_shadow*.c`: one depth atlas of tiles, a spot one face and a point lamp six, served by importance within a budget and cached while nothing near them changes; the pass reuses the sun's shadow pipelines), triplanar detail pictures from `depth3d_detail.c`, textured surfaces for level geometry from `depth3d_surface.c` (colour, relief, shine and glow pictures laid by world position, as layers of two array textures; decoded, packed and given their mipmaps on worker threads by `depth3d_surface_load.c`, and sent to the GPU by the first frame that finds them ready), see-through and veils, and a blended sub-pass from `depth3d_blend.c` and `depth3d_blend_gpu.c` (smoke, fire, beams and glass as quads sorted far to near, depth-tested, soft against solids, their look worked out in the shader), volumes from `depth3d_volume.c` and `depth3d_volume_gpu.c` in that same sub-pass (a box filled by a caller's 3D texture of light and extinction, ray-marched front to back and cut off at the opaque depth, the eye outside or inside it; one number a texel through a colour ramp; or a lit MEDIUM, scattering the sun and up to three lamps once by Henyey-Greenstein's phase function, shadowed by itself through a light texture a compute shader fills each frame and by the solids through the sun's shadow maps (light shafts), its optics on the CPU in `depth3d_volume_optics.c` for the tests; and marched at one pixel in 2 x 2 or 4 x 4 by a compute shader before the sub-pass, `depth3d_volume_compute.c`, then drawn full size by a depth-aware upsample), point sets from `depth3d_points.c` and `depth3d_points_gpu.c` in that sub-pass too (points of light by the hundred thousand read by the vertex shader straight from a GPU buffer a compute shader may write, added to the picture, depth-tested, kept at a least size on the screen with their light preserved, and a set may be split into chunks, each read with an offset of its own from a table the CPU works out in doubles each frame, so a galaxy is steady from any of its stars), height fields from `depth3d_field.c` and `depth3d_field_gpu.c` with the opaque things (a grid of values in a GPU buffer a compute shader may write, read by the vertex shader and lifted into a surface: a tank of water whose pixels follow the light, refracted to a lined floor, the floor lit through the waves by the lens law (caustics), tinted by absorption, mirroring the sky cube and the studio by Fresnel's share; or a coloured map of the value), highlights widened where the normal changes within a pixel (specular anti-aliasing)), GPU particles from `depth3d_particles.c`, `depth3d_particles_gpu.c` and `depth3d_particles_sums.c` in the blended sub-pass too (part `fps`: a CPU that sends a clock and emitters only, a compute shader that makes, moves and collides them against the frame's depth in a ring of 65,536 slots, drawn as blended quads by the quads' own pipeline, after the point sets; the sums are shared GLSL compiled as C for the headless tests and `depth3_particles_check`), drawn into the
scene as one HDR picture so bloom and tone mapping apply; a collecting mode and pure camera, projection and sun maths for
headless tests; `Depth3Look` holds what the shaders draw with (the patterns' sizes and colours, the sky's, the clouds'),
the engine's values by `depth3_look_default`, a game's own by `depth3_set_look`; a black hole in either sky
(`Depth3Scene.hole`, `Depth3BlackHole`: its rays traced through Schwarzschild's orbit equation in the sky's shader,
`engine_blackhole3d.glsl`, the shadow, the photon ring, the bent sky and a redshifted, Doppler-boosted accretion disc
carried round by its orbits; `blackhole3d.h` holds the same physics in C for the tests); a wormhole in space's sky
(`Depth3Scene.wormhole`, `Depth3Wormhole`: another galaxy's sky seen through its sphere; `wormhole3d.h` traces the rays
on the CPU into a table of bendings that `engine_wormhole3d.glsl` reads); shiny materials and reflections of the sky
(`depth3_material_shine`, `Depth3Scene.sky_cube`: `depth3d_reflect.c` draws the sky box into a mipmapped cube map
when the sky changes, and shiny faces mirror it, with highlights from the sun and the lamps, cut off at
`Depth3Scene.highlight_max`; `reflect_studio` mirrors a photographer's studio, a formula of the direction, where the sky is black); ambient occlusion
(`Depth3Scene.ambient_occlusion`: `depth3d_ao.c` works out from the picture's depth, at half size, how open each pixel is
to the ambient light, and the blended sub-pass multiplies the opaque picture by it before anything blended is drawn; `Depth3Scene.lens`, `depth3d_lens.h` and `depth3d_lens.c`: the scene's own EXPOSURE, set in stops or metered on the GPU from the lit picture, a histogram averaged between the 40th and 95th percentiles and adapted over the game's fixed ticks, applied to the lit 3D picture alone before it is handed to the 2D batch, so 2D drawn after it keeps its colours; a set exposure rides on the hand-over sprite's tint, a metered one adds two compute steps and one full-screen triangle; the tone map stays the renderer's; the glow is the renderer's (it sees the exposed picture), none, or the lens's own (`Depth3Lens.glow`, `depth3d_glow.c`: a chain of half-size levels down and up over the exposed picture, a share mixed in so no light is made, no threshold), the renderer's glow then leaving the 3D picture out by the scene layer's alpha (`RENDER_KIND_OWN_GLOW`); the EXPOSURE lab).
A volume (`depth3d_volume.h`) may be drawn as a lit SURFACE instead of a haze (`Depth3Volume.surface`: the skin where its
field reaches a level, with the field's gradient as its normal). `shape3d.h`: posed solids for it
(`Frame3`, boxes, tapers, prisms, spikes, quads and streaks facing the eye, soft veils). It reaches the renderer only through
`renderer_gpu`, `renderer_frame_commands`, `renderer_scene_width` and `renderer_is_collecting` (`render/renderer.h`, for any
game's own pass), and loads its pictures with `render/texture_array.h` (files to one array texture, mipmaps on the CPU, a
flat layer for a missing file). Its shaders are the engine's `engine_depth3d.*` and `engine_shadow3d.*`; a game's own shader may
not be named `engine_...`, and the engine's shaders are copied beside each game by name. Optional: a game that never calls
`depth3_init` pays nothing. Guide: docs/guide/3d-lit-pass.md.
**Geometry kept on the GPU, beside the streamed vertices.** `depth3d_mesh.h`: retained meshes (a GPU vertex buffer each,
made once) drawn as instances, one instanced draw per mesh in the main and the shadow pass, from a fixed per-frame instance
list; made lazily by the first mesh, so a game without meshes pays nothing. A mesh may also be made as a ROOM
(`depth3_mesh_init_room`) and refilled with other vertices later (`depth3_mesh_refill`, its buffer cycled): a fixed
pool of rooms streams geometry that changes now and then (a planet's patches) with no allocation in the loop. Rooms of
one layout may share their triangles as vertex numbers (`Depth3Indices`, `depth3_mesh_init_room_indexed`: one indexed
draw a mesh, each vertex stored and shaded once, no CPU copy on a GPU pass). `depth3d_terrain.h`: ground kept on the GPU,
a wrapping height field (a float texture with a level per ring size) drawn as nested rings of one fixed grid round the eye
(geometry clipmaps: snapped, morphing at their edges), heights and normals read in the vertex shader; its CPU side
(levels, rings, the vertex arithmetic) in `depth3d_terrain.c`, the GPU side in `depth3d_terrain_gpu.c`. `depth3d_water.h`: a sea
round the eye on the ground's rings and index lists, its Gerstner waves placed in the vertex shader and shaded per pixel,
drawn blended last in the main pass (never in the shadow pass); the same waves on the CPU for the rules
(`depth3_water_height_at`, `_normal_at`) in `depth3d_water.c`, the GPU side in `depth3d_water_gpu.c`. The files of the pass share their uniform
blocks, pipeline makers and the hooks `depth3_end` calls through the private `depth3d_internal.h`.
**Worlds and shapes for the lit pass (0.47 to 0.50).** `lathe3d.h`: hard-surface shapes from a few numbers, drawn
into a `Depth3` (usually a collecting pass kept as a retained mesh): a profile turned round an axis, a tapering beam
swept along a path, a row of lit and dark windows. `facet3d.h`: a faceted shape kit writing vertices into a caller's array: strips and sweeps of a cross-section along x, raised panels with chamfered borders, quads and fans lit on a hinted side, lathed prisms with chamfered corners; an optional bend (the caller's function) curves them as they are written, and a finish table the caller fills gives each colour its shine. `depth3_mesh_init_gpu_written` and `depth3_mesh_draw_gpu` (`depth3d_mesh.h`, "WRITTEN ON THE GPU") draw a mesh whose vertices, or runs of copies whose instances, a compute shader writes (a heightfield, grains by the hundred thousand): nothing listed by the CPU per item. `depth3_mesh_set_anchored` (`depth3d_mesh.h`) places a mesh's
patterns and detail pictures in the mesh's own space, so they ride with a mesh that moves or a world drawn relative
to the eye. `planet3d.h`: a whole planet, a cube sphere of patches in a quadtree refined round the eye, built from
the caller's pure surface function into a fixed pool of refilled indexed meshes with skirts against cracks, placed
in doubles; its patches are built as jobs on the host's `core/jobs.h` queue (borrowed; it starts no threads), and
`planet3_build_patch` gives one patch to a caller with no `Depth3` and no GPU. The surface is the same on every
machine; which level of detail is on the GPU at a given frame depends on thread timing, so the rules never read it;
a surface's glow (`Planet3Sample.glow`) with the night flag gives a planet's night lights. `planet_surface3d.h`: a whole planet's ground from one seed (a `Planet3Surface`: continents, ridged mountains, a flat sea, colour by height and slope, on `core/noise3d.h`, the ground `perdia_gen` and `perdia_view` draw), the questions a game's rules ask of it (the height, the ground's radius, sea or land, the slope), and up to 32 flat SITES for towns (a circle of perfectly flat ground and a smooth ring back to the terrain, `planet_surface3_add_site`; `planet_surface3_find_sites` finds good ones from a seed: on land, above the sea, gentle, near a coast, spread apart); pure, in doubles, the same on every machine. `depth3d_air.h` (`Depth3Scene.air`):
a planet's air from the street to orbit, single scattering through a shell (`engine_air3d_walk.glsl`, worked out at the
faces' vertices and the sky's pixels; `depth3d_air.c` is its CPU copy), the ground's own sky and fog giving way to it
as the eye climbs, the pass fitted to the eye's height (no sun shadows high up, the sky box beyond the planet), and the
material code's NIGHT flag (`depth3_material_night`: a glow only where the sun is down). `depth3d_sea.h`: a planet's sea
from orbit to the beach over a SEABED (`planet_surface3_set_seabed`: the ground goes on below the sea, so nothing z-fights
at the coast): near the eye the water's rings (`depth3d_water.h`, drawn SURFACE ONLY: reflection, glitter, crest foam, by
the Fresnel share) dropped by the curve, fading out towards their reach; everywhere, every lit pixel below the sea level
seen through the water (`engine_sea3d.glsl`, the lit pixel shader's third block: the seabed dimmed by the depth, the
water's colour by it, shore foam, wet sand above the sea) and, beyond the mesh, the surface too (the sky's reflection
and the sun's glint on the same waves' normals per pixel, the lost waves widening the glint); its pure CPU copy
(altitude, near mesh, shoreline, hand-over, normal) in `depth3d_sea.c`. RAISED WATER (lakes): a vertex may carry the level of the water over it above the sea's (`Depth3Vertex.water`,
`Planet3Sample.water`, 0 the sea), and the sea's shading treats everything below that level as under water, drawing the
surface itself per pixel with no mesh (`depth3_sea_surface_point`, a `water` argument to `depth3_sea_handover`), so any
number of lakes at different levels draw together from orbit to the shore; raised water keeps `Depth3Sea.raised_waves` of
the sea's wave slope and has no surf or crest foam (`depth3_sea_raised`; lab PLANET LAKE). The near mesh passes a last gate
(`depth3_sea_near_sane`: finite, bounded rings, cell and fades) or is refused (logged once, the shading alone draws
the sea). Every pipeline that uses the lit pixel shader takes it from `depth3_load_lit_fragment` (its samplers,
buffers and blocks: `DEPTH3_LIT_FRAGMENT_*`, checked against the compiled shader by a test), and every walk of the
lights' lists on the GPU is capped (`lamp_list`, `LAMP_MAX` in `engine_lit3d.glsl`).
`depth3d_clouds.h`
(`Depth3Air.clouds`): a planet's cloud deck between two heights, its coverage from 3D value noise in the planet's frame
sliding with a wind, in two layers: the weather's share of cloud (`depth3_clouds_share`) and in it single clouds that
far away blend into that share (`depth3_clouds_cover`, pure, in floats; `depth3d_clouds.c` is the CPU copy of
`engine_clouds3d.glsl`). Walked along each sky and face pixel's ray from where it crosses the deck
(`depth3_clouds_segment`: from above, from the top down; a ray that misses it costs nothing more) in many cheap steps
that read between a few look-ups of the noise (`engine_clouds3d_walk.glsl`: the coverage changes along a ray only as fast
as the ray moves over the ground), lit through the air with a second look towards the sun for a cloud's lit and shaded
sides; seen from orbit, from above, from inside and from below; its shadow on the ground, and with it the twilight's
glow and the stars by night on the ground's sky.
`depth3d_ground.h` (`Depth3Scene.ground`): close-up detail on natural ground, all procedural (`engine_ground3d.glsl`):
a vertex names a KIND of ground (sand, soil, grass, forest floor, rock, snow, blended in that order) in its see-through
below 0 (no vertex growth; `Planet3Sample.ground`, which `planet_surface3d.h` writes), and the lit pass draws per pixel
octaves of 3D value noise with their gradients for colour and relief, fields with crops, furrows and hedges, ripples,
strata, a crisp speckle, rock on steep faces, each faded by the pixel's footprint; anchored to the planet's frame
(`depth3_ground_place`, from `planet3_draw`) round a pattern origin snapped to 4,096 m, over which every pattern repeats.
`building3d.h` (prefix `building3_`): buildings from a LOT (a polygon on a flat plane, its frontage edge, a seed) and
a USE (houses, semis, terraces, flats, shops, offices, civic, workshops, warehouses, heavy industry), in two pure steps:
`building3_plan` decides a `Building3Spec` by the rules real buildings follow (setbacks, storey heights, roofs, masses,
features), `building3_mesh` writes its flat-shaded triangles at a level of detail (NEAR: windows cut into the walls with
reveals, frames and sills; MID: flat panes; FAR: masses and roofs), each within a budget, panes glowing only by night;
the plan in `building3d_plan.c` and the uses' rules in `building3d_homes.c`, `_town.c`, `_works.c`, the geometry in
`building3d_emit.c`, `_mesh.c`, `_window.c`, `_roof.c`, `_parts.c`, `_site.c`, shared through the private
`building3d_internal.h`.
`town3d.h` (prefix `town3_`): a whole town (a `CityPlan`) drawn in the lit pass, from orbit down to its pavements: the
JOIN (pure: plan lots to `Building3Lot`s, semi-detached halves paired, terraced runs into rows, shops into parades, civic
kinds kept, shared fences marked), the ground and the FAR level of all buildings merged per square chunk (built once as
jobs), MID and NEAR meshes of the buildings near the eye in fixed pools of refilled meshes of three room sizes (chosen
with hysteresis, built as jobs, uploaded within a budget a frame; a chunk switches to its buildings only when all have
their MID mesh, a building to NEAR only when its NEAR mesh is there), lamp posts and trees as copies of a few meshes, the
nearest lamps lit by night; placed by an origin and a turn, optionally dropped onto a sphere's curve; and its SOLIDS
(pure, no GPU, also made from a join alone for a game's rules: each building's masses as boxes cut by their roofs' slopes,
its chimneys, plant, stacks and tanks as boxes, in a grid of cells): `town3_height_at` (the highest point at a place),
`town3_ray` (the first face a ray meets) and `town3_solids_height`'s smooth cover for a camera's obstacles; `town3d.c`
(make, draw, release), `_join.c`, `_ground.c`, `_build.c` (the jobs), `_lod.c` (the update), `_solids.c` (the solids),
through `town3d_internal.h`. Labs: TOWN, TOWN CAMERA (the map camera low over the town, kept clear of its buildings).
`traffic3d.h` (prefix `traffic3_`): the vehicles and people of a `Traffic` drawn where a `Town3` is placed: six low-poly
procedural bodies (hatch, saloon, estate, van, double-decker, lorry) as paint (tinted with real cars' colours), trim and
lamps meshes plus a low one, people as rigid figures with swinging arms and legs plus a low one, all copies of meshes
made once; levels of detail by distance; head and tail lights glowing by night and the nearest vehicles' headlights as
spot lights; `Traffic3Desc.draw_person` takes a `Traffic3Person` (place, heading, speed, stride, look seed), the seam
where skinned figures replace the rigid ones; `traffic3d.c` (make, draw), `traffic3d_mesh.c` (the shapes, the colours).
`skin3d.h` (prefix `skin3_`): SKINNED, animated models in the lit pass: a skeleton (bones with a parent and a bind
joint), poses as quaternions turned into skinning matrices, a mesh whose vertices follow up to four bones each, drawn on
the GPU (`engine_depth3d_skin.vert`, `engine_shadow3d_skin.vert`: the frame's poses and palettes in one storage
buffer, each mesh's copies in one instanced draw, each copy its own pose or a shared one, culled per pass, shadows
cast); `skin3d.c` (the maths, the meshes, the frame's list, a collecting pass skinned on the CPU), `skin3d_gpu.c`
(pipelines, upload, the draws), through `skin3d_internal.h` (the hooks depth3_begin, depth3_end and the shadow pass
call). `skin3d_figure.h`: people (`Skin3Body`: height, build, sex, age, hair, clothes) and four-legged animals
(`Skin3Beast`: dog, cat, horse, deer) built into a skeleton and a mesh at three levels of detail, their colours a
palette from a seed (`skin3d_build.c` the pieces, `skin3d_human.c`, `skin3d_animal.c`). `skin3d_gait.h`: walk,
run, idle and sit (graze) made from a gait's numbers and a phase, mixed by speed (`skin3d_gait.c`).
`depth3d_gltf.h` (prefix `depth3_gltf_`): a model read from a glTF file (`systems/gltf_read.h`) as the lit pass's
textured models and materials, drawn many times a frame; its skinned parts bend on the GPU through
`depth3d_model_skin.h` (a textured model's joints and weights as a second vertex buffer, its poses in `skin3d.h`'s
frame rows, `engine_depth3d_model_skin.vert` and `engine_shadow3d_model_skin.vert`, culled by a sphere round each
joint's sphere moved by the pose; `depth3d_model_skin.c`, sharing the frame's list through `depth3d_model_internal.h`).
Morph targets: `depth3d_model_morph.h` keeps a model's deltas in one target-major storage buffer (24 bytes a vertex a
target, up to 64 targets) beside a CPU copy for `depth3_model_vertex_morphed`; the weights travel in the frame's rows
(`skin3d.h`) like a pose, so the Model block stays 96 bytes; a model's copies are of three kinds in the one list (still,
bent, morphed), each with its pipeline (`engine_depth3d_model_morph.vert`, `engine_shadow3d_model_morph.vert`, the shared
`engine_morph3d.glsl`); the reader's targets are `systems/gltf_read_morph.c`, the sample `gltf_samples_face.c`.
Labs: GLTF, MORPH.
**The material of a textured model (0.174).** `Depth3Material` is glTF's metallic-roughness material: numbers (base colour,
metallic, roughness, normal scale, occlusion, emissive, alpha mode and cutoff, double-sided, wraps) times three pictures
(`Depth3ModelPictures`: colour, finish, light; one-texel stand-ins of the pass's own where a picture is not given). The shader
is `engine_depth3d_model_shade.glsl`, the sums of the lighting are `assets/shaders/engine_pbr3d.glsl` (also compiled as C and
held to hand answers by `engine.pbr3d`), and the environment term (the sky's cube map, or the sky's own colours, never the
world) is one function there, the place a later probe read goes. A model's pipelines are three kinds (still, bent, morphed)
times opaque or cut-out times lit or shadow, twelve in all, made by `depth3d_model_pipes.c`; BLEND is the pass's screen door.
Lab: PBR.
`flora3d.h` (prefix `flora3_`): nature across a whole planet, all procedural, drawn by instancing: cells by direction
on a warped cube sphere (four layers: wood cells of items, the same cells merged as FULL far crowns, THIN cells of 4 x 4
keeping a share of the trees, small COVER cells of grass), PLACEMENT a pure function of the seed and the cell (a jittered
grid read against a caller's rule, ground and per-kind keep-out; `flora3_surface_rule` for a `PlanetSurface3`: woods in
noise clumps on gentle green ground, species by warmth and height, rocks on steep ground), fields and hedgerows round a
town, `flora3_tint` for the planet's ground colour; levels NEAR, MID (copies of species meshes), FULL, THIN (rooms of a
fixed pool of indexed meshes, refilled) dissolving into each other by screen-door see-through, a coarse cell going only
once the finer one is built; streamed round the eye as jobs; `flora3d.c` (make, stream, release), `_place.c`,
`_rule.c`, `_mesh.c`, `_species.c` (the near and mid trees), `_draw.c`, through `flora3d_internal.h`.
**Decals (`depth3d_decals*.c`, 0.173), an optional piece of the lit pass like the lamp shadows.** Marks are boxes in the world,
binned each frame with the lamps' boxes (the same grid, lists of their own) and read per pixel in the forward lit shaders before
lighting, through `assets/shaders/engine_decals3d.glsl` (included by `engine_depth3d.frag` and `engine_depth3d_model.frag`).
They ride in the lamps' two storage buffers, with their count and offsets in the Scene's spare slots, so no shader gains a
binding; the buffers grow once, on the first frame a decal is in view. A picture and never game state, as the particles are.
The skies of `engine_depth3d.frag` now live in `engine_sky3d.glsl` (included); `engine_lit3d.glsl` shares `cluster_box()`.
**Irradiance probes (`probe3d.h`, `probe3d_gpu.h`), a generator beside the lit pass (0.171).** A pure function of a level's
brushes, lamps, sun and sky: grids of first-order harmonics (48 bytes a probe a layer; layers for each switching source, mixed
by weights each frame), invalid probes and six free distances against leaks, a hash of what the bake read for the cached file.
`probe3d_bake.c` is the CPU reference on the job queue; the GPU bake (`probe3d_gpu.c`, `engine_probe3d_*.comp`) and the CPU
one call the same functions in `assets/shaders/engine_probe3d.glsl` (compiled as C by `probe3d_sums.c`, so one sampling rule is
tested on both). **The read (`depth3d_probes.*`, `systems/lamps3d_probes.*`, 0.177), part fps.** A Depth3 may be bound to a bake: its layers, and one
readers' buffer (grids, free rows, mixed light), live in a `Depth3ProbePass` (one pointer in Depth3, NULL when none). Every lit
shader with an ambient term takes `engine_probe3d_read.glsl` (fragment storage 3 in the main pass, 3 in the models', 2 in the blend
pass; the lamps' buffer stands in when none is bound) and `pr3_lit` of `engine_probe3d.glsl`: the bake's `pr3_read` with grid edges
blended over one spacing, to the coarser grid and then to the ambient. `depth3_end` records `probe3_gpu_mix` in a frame a weight
changed, and no other; the lamps are mapped to layers in `lamps3d_probes.c`. Water, the sea, volumes and height fields keep the ambient.
The Scene block gained one row (`probes`: grid count, bias share, light row, strength); the guide says how a game binds a block.
The convention for worlds larger than floats (`depth3d.h`): places in doubles, an origin chosen each frame,
everything drawn at `dvec3_relative(place, origin)`. The C structs pushed as uniform data are checked against their
shaders' std140 blocks when the code compiles (`_Static_assert` on each size and offset, 0.45): a struct and a shader
that disagree stop the build.

**The 3D world toolset (`render3d/props3d.h`; `systems/doors3d.h`, `pickups3d.h`, `hazards3d.h`, `walker3d.h`, `units3d.h`, `targets3d.h`).** Ready-made
things for a 3D game, each look from a params struct with an engine default (`props3_*_default`) and the caller's colours,
each shape from a seed (`props3_hash01`): trees (broadleaf, pine, palm, dead), bush, grass, mushroom, rock, crate,
barrel (plain and hazard-striped), wall panel, pillar, arch, door slab, keycard, health and ammo boxes, a lamp post that
returns its light, and two posed rigs (a humanoid and a quadruped; walk, attack, hurt and dead poses that mix; the
`props3_humanoid_limbs` / `props3_quadruped_limbs` forms hand back every part's frame, so a game hangs its own things on a
limb, and with no Depth3 only work the frames out), drawn
with `shape3d.h` into a Depth3 (`props3d.c`: the plants and rocks and the shared pieces in `props3d_parts.h`;
`props3d_build.c`; `props3d_rig.c`). A built prop may wear a SKIN (`Props3Skin`: a textured surface for its body and one
for its trim, laid in the prop's own frame, so the pictures ride with it as it turns, slides or tumbles) through a
PATTERN SPACE for streamed faces (`depth3d_space.h`: the faces added under one space are a run of the frame's vertices,
drawn after a uniform block with the run's world-to-space matrix; one more draw call a run, nothing per vertex), and has
its SOLID (`props3_<thing>_solid`, `props3_solid_box`: the box that blocks, from the numbers its shape is drawn from).
`props3d_fittings.h` adds ten more built things with skins and solids (console, pipe run, vent, locker, tank, ceiling
light, railing, girder and truss, rubble, hull fragment; `props3d_fittings.c`, `props3d_wreck.c`). `mech3d.h` is the
rigs of RIGID PARTS for machines (a walker, a crawler, a turret, a drone, a strider; `mech3d.c` and a file a rig, the
shared paints and pieces in `mech3d_parts.h`): one pose struct, legs planted by two-bone IK from a gait
(`ik2_solve` from `systems/ik2.h`, `mech3_gait_step`), an aim at a point, every part's frame with the eye and muzzle points
(`Mech3Frames`), a hit box, `mech3_burst` to throw the parts apart (each comes to rest on the floor a `Mech3Floor` callback gives under it), a `wear` amount in the `Mech3Look` (a second surface and tint on some of the parts, by the look's seed) and skins that fall back to the paint while their surface is not loaded (`depth3_surface_usable`; `shape_wear` and `shape_bare` give a game's own shapes a surface in their frame). `viewmodel3d.h` places a first-person weapon in
the view (sway, bob, kick, raise from a few numbers; the shape stays the game's). Labs: PROPS SKIN, MACHINES, WEAPON
VIEW. Their rules are pure, fixed pools with events out: doors as movers that open for
a body that may pass (keys as a small bit set, `Keys3`), wait, never close on a body (a box list), and answer the walking
map's barrier question; a pickup pool with a collect test and a callback for whether a body wants it; explosive barrels
whose fuses and chain blasts do not depend on the pool's order, damage by falloff through a callback, solid in traces;
and a walker (idle, wander, chase, attack, hurt, dead) moved by `pmove3d.h` through the game's trace, finding its way on
a `nav3d.h` map, its numbers per kind in a `Walker3Config` (a RANGED kind fires from a distance, an event with the muzzle and the aim, and steps back from a target that is too near, on the map; the walk cycle turns back while the body goes backwards; the hit box is any rectangle, turned with the walker), its randomness its own. Guide:
[docs/guide/3d-world-toolset.md](docs/guide/3d-world-toolset.md); the example: `halls/`. The four event lists become a game's
events through a table (`systems/events3d.h`, decided 2026-11-29: every first-person game wrote the same four loops):
one `Events3Row` an engine event (system, kind, a type or `EVENTS3_ANY`) gives the game's event, its value and an optional
act (the game's rule, run first; it may change the value); `events3_doors` / `_pickups` / `_hazards` / `_walkers` / `_units`
read a list once after its tick. Used by `halls/`; test `<id>.events3d`.

**Save slots (`systems/slots.h`).** A game's progress in N slots (`SaveSlots`, one file each, `<prefix>_<n>.cfg` in
the save folder), beside `systems/save.h`'s settings: a `SlotData` of named values (flags, counters, choices, by name so
an old slot still reads), the act, scene and checkpoint, the time played, a label and a stamp the caller gives (the
World has no clock). The pure half (`slot_encode` / `slot_decode`, kvfile text; a damaged or newer slot refused whole
and reported) is what a World or a lab may call; the file half (`save_slots_scan` / `_save` / `_load` / `_delete` /
`_continue`, atomic writes, nothing touched in an unattended run, or after `save_slots_set_writable(s, false)`) runs from the game's hooks. A slot also keeps named WORDS
(`slot_data_set_str`, a mission item's name), its summary carries up to two numbers of the game's own
(`save_slots_summary_keys`: a difficulty, a "finished" mark), `slot_latest` / `save_slots_continue` take a filter, and the
files' first number is the game's (`save_slots_init`'s `first`: 0 or 1). **The list of slots** (`ui/slot_list.h`,
`states/slots.c`): NEW (asks before a used slot is written over, NO first) and LOAD (a refused row says why), keys, pad
and pointer, in the theme; pure rules returning a `SlotListEvent` (a World that shows a list itself emits
`EVT_MENU_MOVE` / `_PICK` / `_DENIED` / `_BACK`, the engine's own menu sounds, `core/events.h`). Tests `<id>.slots`,
`<id>.slot_list`; labs `save_slots`, `slot_list`.

**Snapshots (`systems/snapshot.h`).** The state of a running world kept as bytes, for a CHECKPOINT (the bytes in memory,
put back on a death) and a mid-level SAVE (the same bytes in a file, put back by Continue or a quick-load): one mechanism.
The game registers blocks of plain data of its World by name in a `SnapSet` built on the stack (`snap_set_add`; the set
borrows the World's memory and is never stored); `snap_encode` writes a header (magic, format, game version, a key such
as `snap_key` of the level, the block count, the length, a CRC) and each block zero-run encoded with a CRC-32 of its raw
bytes, so a mostly empty pool costs little; `snap_set_bound` sizes a fixed buffer. `snap_decode` is all or nothing: it
verifies the whole stream (format, version, key, same block names, order and sizes, every CRC, the exact length) before it
writes a byte, and says `SNAP_DAMAGED`, `SNAP_TOO_NEW` or `SNAP_MISMATCH` (another key or layout, so a changed struct
is refused, never half-read). Numbers are the machine's raw bytes: a save is for the build's layout. Everything but
`snap_save_file` / `_load_file` / `_delete_file` is pure (no file, clock or malloc: a World may call it); the file
half runs from the hooks, atomic, and quiet with no path. Test `<id>.snapshot`; lab `snapshot`.

**Binary saves (0.180).** Text saves (settings, slots) are as above; a world too big for text is saved in binary files, all in
part core. `core/compress.h` is the door to compression (a method byte: stored or LZ4, the vendored 1.11.1 in `src/third_party/`
compiled by `core/lz4_impl.c` with its warnings off). `systems/savefs.h` is the file layer (read, write, sync, rename, link,
folder sync) with a crash injector for tests; it is POSIX only. `binfile.h` is the head and records every binary file has
(versions, CRC-32, named refusals, a `.bak` fallback). `regions.h` keeps chunk blobs in region files of 32 x 32 columns: a blob
is written into free sectors, a commit writes the whole index into the other of two copies, so a crash leaves the previous
commit whole. `chunkstore.h` puts a bounded queue and a disk thread over the regions, so a frame never waits for the disk (it
is not on `core/jobs`, whose jobs may not block). `worldrec.h` writes a World from its description (`core/describe.h`) and
loads it by field name into a newer World. `chunk_sample.h` makes block columns for tests. Lab: CHUNK STORE; tests
`<id>.binfile`, `.regions`, `.regions_crash`, `.chunkstore`, `.worldrec`. How a block world uses them is in
[the guide's block worlds chapter](docs/guide/block-worlds.md).

**The journal (`systems/journal.h`, `ui/journal_draw.h`):** a logbook of up to 64 entries kept between sessions (a
game-defined category, a key that adds each entry once, title, text, the caller's time stamp, read and done marks),
newest-first lists and unread counts, and a pure round trip through `kvfile` text so a game keeps it in its own save
(the file is the game's). Its panel draws tabs, a scrolling list and the chosen entry's words with `render/font.h`.
Both core. Lab: JOURNAL; test `<id>.journal`.

**Items, recipes, the hotbar and the item screen (`systems/items.h`, `systems/recipes.h`, `ui/hotbar.h`, `ui/item_screen.h`,
`ui/item_draw.h`, 0.181).** What a player carries and makes. The game's table of item kinds (`ItemKind`: largest stack, wear,
the block the item places, flags, its own numbers, a vector look) is set-up data borrowed by each call, never stored; a stack is
a kind, a count, a wear and a tag (the same item is the same kind, wear and tag, so worn tools never merge); a `Container` is
World state of up to 64 slots with total, exact operations (an out-of-range slot, an unknown kind or a bad count changes
nothing and the remainder is returned). `ItemKind.block` is the block kind an item places and `Block3Kind.drop` the item kind a
dug block gives, each by number, so neither table includes the other. Recipes are read from a game's text file
(`recipes_read.c`, through `lineparse.h`, errors as "line N: ..."): shaped (with a mirror), shapeless and timed, with stations,
groups and fuels, matched through a sorted index and then cell by cell, anywhere in a 2 x 2 or 3 x 3 grid; taking a recipe works
on copies and commits only when the result and every leftover fit. `ui/item_screen.h` is a pure step of the screen's state, a
setup made anew for each call (areas over the World's containers) and a press; a held stack is never lost on closing (it goes
back, then into the pack, then into a drop list for the game). `item_screen_input.c` and the hotbar's adapter are the only files
that read a game's `Input`, and only its tape-recorded fields. Words on screen are the game's. All core. Lab: ITEMS; tests
`<id>.items`, `.recipes`, `.item_screen`. `ui/inventory.h` (a short ordered list of unique things carried) is a separate idea and
is unchanged.

**Budgets as tests (`core/budget.h`, `tools/budget.py`, `tools/budgets.cfg`).** `PERDIA_BUDGET=<ticks>` plays a scene hidden on a
fixed clock and prints one `BUDGET <part> <value>` line a measure (draw runs, lit-pass vertices, instances and lights, heap
allocations, GPU bytes by owner from the ledger, times); the file holds each named scene's limits and a test per scene
(`<id>.budget.<scene>`) fails naming the part that grew. Counts are judged everywhere, times only on the reference machine.
Core.

**Picture checks (`core/picture_check.h`, `core/png_read.h`, `tests/approved/`).** A game's views are rendered as steady
snapshot runs (`PERDIA_SNAP_STEADY`), reduced and compared tile by tile with the approved PNGs of the GPU backend, by
structure, light and colour; a failure names the worst tiles and writes a difference picture. Approving is
`PERDIA_APPROVE`, never automatic. Core. Test `<id>.pictures` (slow).

**The mixer core (`audio/mixer.h`, 0.165).** One `Mixer`, embedded by value in a game's `Audio` and a host's `HostAudio`, makes
the whole mix: the voice pool (24), live sources, the voice channel, the duck, the reverb, and a music channel of three decks
(`mixer_music.h`) that crossfades at equal power, pauses and mixes a layer. A deck plays an Ogg file streamed by a worker
(`music_file.h`: four slots, one ring of 0.34 s each), samples in memory, or a generator (`music_synth.h`). The order of the
mix is fixed (sounds and live times the sounds volume, plus music times the music volume, ducked, plus the voice, master, soft
clip), so the same calls give the same buffer through either front. Four threads: main, SDL's audio callback, the music decoder
and narration's decoder; three locks: the stream's (held by SDL round the callback; every change the mix can see is made inside
it, briefly), the music pool's mutex (taken only outside the stream's, so the two are never held together) and narration's. The
audio thread takes no other lock and allocates nothing; each ring is a single-producer, single-consumer queue of C11 atomics,
so the decoder never waits on the audio thread nor the reverse. Offline there is no audio thread and no decoder thread: the
mix pumps the decoder before each chunk. The header of `mixer.c` has the full account. Lab: MUSIC.

**Sound at a world point (`audio/sound3d.h`, `audio3d.h`, `reverb.h`; `EventPlace` in `core/events.h`).** A `GameEvent` says
where it happened (`place`: the screen's `screen_x`, or the world's `at`). The game's `GAME_AUDIO_SCENE` hook hands the mixer
the listener, an occluder and the level's reverb zones once a tick; a sound at a point is then faded with distance, panned
from its bearing, muffled behind a wall and sent to the room's reverb, with handles for looping sounds (`audio_move`,
`audio_stop`). The sums are pure (`sound3_mix`, `sound3_room_at`); the host's front does not place sounds. Lab: SOUND 3D.

**Levels that respond (`systems/links3d.h`, `links3d_level.h`, `switches3d.h`, `lifts3d.h`, `lamps3d.h`, `areas3d.h`,
`render3d/props3d_controls.h`).** A fixed table of LINKS, stepped in the tick: a source (a switch used, an area entered, a
door opened, walkers killed, a pickup taken, a lift arrived, the start, a timer, a game's signal) drives a target (a door,
a lift, a lamp, a switch, walkers, another link, a game's own), once, repeating or toggling, after a delay. The pieces are
pure fixed pools with events out: switches (drawn by `props3d_controls.h`), lifts on a `Mover3` that carry bodies, lamps
with a state and a pattern fed to the lit pass, areas that report who entered and left, and doors that can be held open or
shut (`doors3_set_hold`). A level text names them with its `link`, `light`, `switch`, `lift` and `area` lines
(docs/level_format.md). Systems and 3d. Lab: LINKS; halls uses it.

**A day clock and a spawner (`systems/dayclock.h`, `daylight.h`, `daylight3d.h`, `spawn3d.h`, 0.178).** `DayClock` is World state:
a day and a tick (whole numbers), a length of day, an integer rate; the hour is derived from the integers, so it is exact, and
named hours are raised once each per step. `daylight.h` is a pure function of the hour: the sun on an arc, a moon with its
phase, colours keyed by the sun's height, `daylight` 0 to 1. `daylight3d.c` (part fps) is the one file that writes it into a
`Depth3Scene`, only the parts asked for, so the lit pass is untouched. `Spawn3` holds rules as data and a fixed pool of things;
the game's callbacks are passed to each call and never stored (the state has no pointers); random numbers come from the World's
seed, the tick and the rule; every outcome is noted for `core/why.h`. Parts: core, except `daylight3d` and `describe3d_day`
(fps). Labs: DAY, SPAWNER.

**A block grid (`physics/block3d.h` and its files, 0.179).** The world as cells: a `Uint16` of 12 bits of kind and 4 of state,
in 16 x 16 x 16 sections packed through palettes at 0, 1, 2, 4, 8 or 16 bits, stacked in columns of up to 64 sections over a
height the game sets. Sections take pages from a pool of 512-byte pages, and every pool is in one caller block (offsets, no
pointers, so a copy is a working grid). Edits stamp an epoch (`block3_mark`): a section has a stamp for its own cells and one for
its border, which is what a mesher and a light pass list (`block3_next_change`). A hash over all cells is kept on every edit. A
column is saved whole as a self-checking blob (`block3d_blob.h`) only when edited; the rest is generated again from the seed
through a hook (`block3d_gen.h`) that runs on a job into a draft. The kinds a game defines are a runtime table
(`block3d_kinds.h`). Only the main thread changes the grid; jobs read pinned columns. Parts: 3d (it includes core only), except
`describe3d_blocks` and `describe3d_stream` (fps). Lab: BLOCKS. A kind's `Block3Look` may give its top, sides and bottom looks of their own (`.top`, `.side`, `.bottom`; 0.189; lab FACE LOOKS). How the pieces call each other: [the guide's block worlds chapter](docs/guide/block-worlds.md).

**Rays and bodies in the grid (`physics/block3d_ray.h`, `block3d_sweep.h`, `block3d_trace.h`, 0.183).** A ray walked cell by cell
(each wall time computed afresh, so no drift; a tie steps every tied axis at once), a box swept through the solid cells, and the
walking body's trace over them, so `pmove3d` works in a block world unchanged. All positions are floats measured from a whole-cell
origin (`Block3Frame`); inside, the walk is in doubles from the start's own cell with `Sint64` cells, so the result is the same
bit for bit under any whole-cell shift. The sweep counts a solid cell's face only when the cell across it is not solid (exposed
faces only), so a body never catches on the seams between blocks. Parts: 3d, except `block3d_trace` (fps: it fills `Trace3` and
offers a `Pmove3TraceFn`). `block3d_read_internal.h` reads the grid's private section layout for speed (TECH_DEBT.md). Lab:
BLOCK RAYS. `block3_liquid_depth` measures how deep the body stands in a liquid for `PmoveCmd.liquid`, so `pmove3d` wades and swims (0.190; lab SWIM; walkers stay dry). Not built: rigid bodies against the grid, lifts of blocks, kinds that are not whole cubes.

**A world without an edge (`physics/block3d_stream.h`, 0.182).** A ring of columns round up to 8 points, loaded and unloaded as the
points move, over the grid above. A column comes from a store (`block3d_store.h`: a table of functions, with a store in memory;
`block3d_chunkstore.h` makes the table for `systems/chunkstore.h`, which is core, so this file is in 3d and not above it) when it was
edited, else from the game's generator, both on `core/jobs` and checked there (`block3_blob_check_seen`, so the main thread's
load is about 5 us). The ring's rule in STRICT mode is that the loaded set after a step is a function of the points' movement alone:
the stream waits for a late job and never loads on a timer, so job speed changes the length of a step and not the World (the
hash is the same with any worker count; LOOSE mode, for viewers, gives that up). A budget is a count of columns a step, not a time,
for the same reason. The streamer allocates once at init, keeps World state (the points, the request table, the save marks and the
counts: described) apart from machinery (works, drafts, job slots, times), and talks to a mesher and a light pass through
hooks (unloading, loaded, whole, settled), so those jobs can read the columns they pinned without the streamer unloading them
under them. Lab: BLOCK STREAM.

**Light in the grid (`physics/blocklight3d.h` and its files, 0.184).** Two lights a cell, sky and block, each 0 to 15 in one byte,
the least fixed point of one rule (a cell's light is the larger of what it gives off and the best neighbour's minus its cost, 1 plus
the kind's `dims`; opaque kinds let nothing in), so it depends only on the cells and a brute-force sweep gives the same bytes. It
is kept in one block of the caller's keyed by the grid's column slots, in 4 KB pages from a pool or, when a section is one value, in
the section's header. A column's own light is a pure function worked out on a job and put in at a tick fixed by when the column was
loaded; joins of borders and edits (a remove queue, then an add queue) run on the main thread within a budget of cell steps, never
time, so the bytes at every tick do not depend on the workers. A column may be relied on (`blocklight3_ready`) when it and its
eight neighbours are lit, joined and quiet; while a mend runs the light is too dark, never too bright. The light reads the grid's
private layout through `block3d_internal.h` (TECH_DEBT.md, TD-065), keeps no stamps of its own (it reads the grid's change epoch,
so a mesher keeps one mark), and joins the ring through `blocklight3d_stream` (the hooks) and the spawner through a callback of the
shape `Spawn3Game.light` expects. Parts: 3d, except `describe3d_blocklight` (fps). Lab: BLOCK LIGHT. Not built: coloured light.

**A block world in the lit pass (`render3d/block3d_mesh.h` in 3d, `render3d/depth3d_blocks.h` and its files in fps, 0.185).** The
mesher turns a padded section (a 16-cell cube and a border of one) into quads in three runs (opaque, cutout, clear): hidden faces
removed, faces merged greedily only where the four corners agree (so merging changes no pixel), corner shading, plants as crossed
quads, a lowered liquid top, 8-byte vertices with positions local to the section. The pass draws it as a kind of the lit pass:
`depth3_blocks_draw` keeps a mesh a section current from the grid's change list (and the light's), meshing on the caller's jobs,
and holds them in one GPU pool of 4 KB blocks; the sections are culled on the CPU against the view, both shadow cascades and the
casting lamps, and each list is one indirect draw. Six pipelines of its own (lit opaque, cutout and clear, a wireframe, shadow
opaque and cutout) and block shaders that work a kind's vector look out per pixel; it reads the lit pass's own bindings, so the
sun, probes, lamps, decals and fog light it as anything else. The hooks in the existing files are each a test for NULL: `depth3d.c`
(begin, prepare, upload and the main pass), the two shadow passes (`depth3d_shadow.c`, `depth3d_lamp_shadow_pass.c`: blocks cast,
cutout by `discard`) and the blended sub-pass (`depth3d_blend_gpu.c`: clear sections merged into its far-to-near order). The light
is read as the sky term in place of the ambient and block light added; `depth3_blocks_stream_attach` puts the pass on the ring
(a column is meshed once whole and its light ready). Labs: BLOCK MESHES, BLOCK WORLD. Not built: per-face colours, flowing water,
slabs and stairs, picture packs.

**Far from the origin on foot (`physics/block3d_origin.h`, 0.187).** A block world never keeps a world place in floats: it keeps a FLOATING ORIGIN, a whole cell (`Block3Pos`, about two million kilometres each way), and every float (the body, the eye, a ray's start) is measured from that cell's low corner. `block3_origin_follow` moves the origin to the walker's own cell, on x and z only (a grid is at most 1024 cells tall, and the height fog and clouds read y), once the walker is more than a reach away (`BLOCK3_ORIGIN_REACH`, 512 m, tuned and not derived), and returns the whole-metre shift; the game subtracts it from every float it keeps (`pmove3_shift`, `spawn3_shift`, `walkers3_shift`; the followed place moves exactly). The grid, ring, light and stores already work in whole cells, so they are untouched; `Block3Frame.origin` and `depth3_blocks_set_origin` place rays and meshes. Patterns are drawn by the WORLD place wrapped every `BLOCK3_LOOK_PERIOD` (4096) cells, worked out per section in the block vertex shaders (`engine_block3d_place.glsl`) from `block3_origin_look`: exact, bit-identical to before near zero, with the smooth noises starting afresh on lines every 4096 m (a seam, not a jump). `Depth3Scene.origin` (doubles) makes the shadow maps count their whole-texel steps from the world's zero, so shadows hold still across a rebase; `AudioScene.origin` moves every playing voice by the change in `audio_set_scene`. Part: 3d. Lab: FAR WALK; test `halls.block3d_origin`. Not built: the sky's cloud deck (it jumps at a rebase), a shift for projectiles, particles, decals, rigid bodies and lamps (the game moves them), a seamless smooth noise beyond 4096 m.

**Paths through blocks (`systems/blockpath3d.h`, `systems/walker3d_blocks.c`, 0.186).** A walker in a block world has no map built beforehand, so its way is searched in the grid round it: a cell is one a body can stand in (clear for its height, a solid floor under it), a move goes to one of the 8 cells round it (level, up to `climb` cells, or off a ledge down to `drop`), and the way is an A* search over those moves in whole-number costs, ties broken by the order cells were met, so the same world and request give the same path whatever the budget. A search stays in a box round its start and a fixed pool of cells; a `BlockPaths3` is plain data (no pointers, no allocation, about 150 KB) with one slot a walker, and the searches share a budget of cells a tick, served round-robin. A search that cannot reach its goal gives a PARTIAL path to the nearest cell it met, with the reason. Each step compares the column hashes (`Block3Column.hash`) under every kept path with the ones it was made with and checks again the moves of any path an edit touched: a cut path is shortened to its first broken move and marked STALE, for its owner to ask again. Cells are whole numbers (`Block3Pos`), so a path is exact at any distance. `walker3d_blocks.c` walks a `Walker3World` with `paths` and `blocks` set by these paths (a chase to the cell under the target, a wander to a floor near its spot). Part: fps. Lab: BLOCK PATHS; test `halls.blockpath3d`. Not built: bodies wider than one cell, a shared flow field for a crowd, paths kept in a save.

## The frame, its layers and the interface
What a person reads and acts through, in a game, a viewer or a world: one set of pieces over any of the renderers
(designed 2026-12-02, [PLAN.md](PLAN.md) "The interface"; the recipes are in
[docs/guide/05-screens-and-hud.md](docs/guide/05-screens-and-hud.md)).

**The frame's order** (`render/layer.h`). Every drawing call goes into the one 2D batch, and every run of the batch
remembers a LAYER. `renderer_end_frame` draws them in this order, whatever the order of the calls:

| Step | What | Where it is drawn |
|---|---|---|
| 1 | The SCENE (`RENDER_LAYER_SCENE`): the 2D batch as before, with the 3D passes' picture in it | the HDR target, 4x MSAA, at the scene's size (1080p, or the window's own pixels with RENDER NATIVE) |
| 2 | The post-effects: bloom, tone mapping, the CRT filter (`render/postfx.h`; their numbers are a `PostLook`, set with `renderer_set_look`) | out to the window |
| 3 | The working interface (`RENDER_LAYER_UI`) | over the finished picture, at the window's own pixels, one sample a pixel |
| 4 | The interface made for showing (`RENDER_LAYER_SHOW`) | the same, over that |

`renderer_set_layer` says which layer the calls that FOLLOW go to (it returns the one in force, to put back);
`renderer_begin_frame` resets it to the scene, so code that never names a layer draws as it always did, and an arcade
HUD blooms with the world. The interface's layers are not bloomed or graded and stay sharp when the scene is drawn
smaller than the window. A run also has a KIND, drawn by `ui.frag`: PLAIN (texture times colour), DISTANCE (the
texture is a distance field: the real font), CORNER (quarter circles with a one-pixel rim: `renderer_round_rect`,
`renderer_capsule`) and EDGE (a line's soft rim in an interface layer, set by `renderer_line` itself, since there is
no MSAA over the window), and OWN_GLOW (a lit 3D picture handed over by a scene whose glow is its own: its colour replaces what is under it and the scene layer's alpha becomes 0, which the renderer's bloom reads as "no glow here"; the interface's layers draw it as PLAIN). The window shows both interface layers (`renderer_set_window_layers`). A CAPTURED frame
(`core/snap.h`, the host's recorder; `render/renderer_capture.c`) takes the scene alone unless
`renderer_set_capture_layers` adds layers: `PERDIA_SNAP_HUD=none|show|ui|all` for a game, `HostDesc.capture_layers` for
a host, `--capture` for `perdia_view`. A game's snapshot run saves its frames at `PERDIA_SNAP_SIZE=1280x720` when asked
(`snap_parse_size`, `renderer_capture_set_size`: the scene is drawn with that many pixels, as in a window of that
size; 1920 x 1080 otherwise). Only the interface's layers can be left out; what is drawn in the scene is part
of the picture. A collecting renderer records layers and kinds the same way (`renderer_run_layer`,
`renderer_run_kind`, `renderer_layer_vertices`).

**Two kinds of font.** The VECTOR font (`render/vecfont.h`, drawn by `render/font.h`) is strokes on a grid: no
files, sharp at any size, bloomed in the scene; every screen of the engine uses it. It has three faces, each with
every printable ASCII character: `VECFONT_DISPLAY` (the engine's look, one width), `VECFONT_READING` (finer,
proportional, for longer text) and `VECFONT_ROUND` (proportional with true curves on quarter units; its table,
`render/vecfont_glyphs_round.c`, is written by `tools/vecfont_round.py`, never by hand). A `FontStyle` gives any face
weight, slant, a gradient, a shadow, glow, spacing and round stroke ends (`font_draw_styled`). The REAL font
(`render/sdffont.h`) is Inter, Regular and SemiBold (SIL OFL 1.1, `assets/fonts/`: the one exception to "no art files
in this repository"), for interfaces that are read rather than glanced at: ASCII and Latin-1 from UTF-8, kerned,
with tabular digits. The build's host tool `perdia_bake_font` (`tools/bake_font.c`, stb_truetype) turns each file into
a distance-field atlas, a glyph table, kerning pairs and line measures as constant C data
(`<build>/sdffont/sdffont_baked_<name>.c`), compiled into `perdia_shared`: no font file is opened at run time, and
one atlas is sharp from 12 units to 96, at 1080p and 4K. Every `Renderer` carries the two atlases, made the first
time `sdffont_draw` asks (about 3.5 MB), so a game that only uses the vector font never pays for them. Both fonts
take the same place, size (the capitals' height) and alignment, and both draw in any layer.

**The pieces** (`ui/ui.h`). Immediate mode: a piece is a function call that finds its place in the open panel, draws
itself and returns what the person did to it this tick. No tree of widgets is kept; the only state is one fixed `Ui`
(the focus, the pointer, the panels' heights from the pass before), owned by the host or the game. Four things are
kept apart:

| Part | What it is | Files (`src/ui/`) |
|---|---|---|
| `UiInput` | one tick's input as the pieces read it: a pointer and its button, confirm, back, directions, adjust, the wheel, tab | `ui_input_host.c` (from a `HostInput`), `ui_input_actions.c` (from a game's `Input`) |
| `UiStyle` | the face of the words (the vector font's three faces, the real font's two weights), sizes, colours by role (`UiRole` names one for words a caller places: `ui_note`, `ui_text_at`), a panel's shape and opacity, in the scene or after it; `ui_style_neon` and `ui_style_clean`; lines of `name = value` read by `ui_style_parse` / `ui_style_load` and written by `ui_style_write` (three shipped: `assets/styles/neon.style`, `clean.style` and `round.style`, the round vector face on dark panels) | `ui_style.c`, `ui_style_file.c` |
| Layout | units of the 1920 x 1080 picture; a panel at one of the nine anchors of `ui/hud.h` or at a point, rows stacked downward, `ui_row` columns; a panel's background sized after its rows in the same pass (`render/renderer_patch.h`); a panel's height remembered from the pass before by its id (its title), so a panel that comes and goes does not move another's pointer boxes | `ui_layout.c` |
| Pieces | reading (heading, label, note, value, bar, prompt, a prompt whose key is named from the bindings, paragraph, free text, a pin on the world whose label keeps clear of earlier pins and panels) and acting (button, toggle, slider, stepper, a choice of a few on one row, list, a pin that can be chosen), with hot, active and focus, the menus' parked-pointer rule, and every piece reached without a pointer; a Ui that is shown but not live (`ui_set_enabled(ui, false)`) draws its acting pieces as their values and takes no input | `ui_pieces.c`, `ui_act.c`, `ui_text.c`, `ui_pin.c`, `ui.c`; per game: `ui_keys.c` |

The same pieces are called in two passes: a TICK's pass in the update (`ui_begin(ui, NULL, &input, dt)`: they act,
nothing is drawn) and a FRAME's pass in the draw (`ui_begin(ui, r, NULL, 0)`: they draw, nothing is acted on). So a
tick's input is acted on exactly once whatever the frame rate, and every result is applied in the update, in tick
order: a world with an interface still replays. An acting piece reads its value through the pointer it is handed in
both passes and writes it only in a tick's pass, on the tick the person changed it; a frame's pass never writes, so
a draw handed its world as `const` gives the pieces locals to point at (`ui/ui.h`, "STATE THE DRAW MUST NOT
WRITE"). `ui/ui_screen.h` builds an options and help overlay from the pieces
(a `UiScreen` of state with no pointers, a `UiScreenDesc` of borrowed tables, pages that are the caller's
functions; `ui/ui_settings.h` holds four ready-made pages of a host's options); `ui/ui_backdrop.h` draws what lies behind it (a gradient, stars, a grid, a nebula, or a veil over the
live world), each a pure function of a time and a seed within a vertex budget.

**What a host and a game each use.** Everything above is in the library `perdia` and depends on no game, so a
host links it, with two exceptions that read a game's actions (`input/input.h`) and are compiled per game:
`ui_input_actions.c` and `ui_keys.c`. A host fills its `UiInput` with `ui_input_from_host` (keys and pointer; a
`HostInput` carries no gamepad); a game with `ui_input_from_actions` (the menu directions, confirm and back as the
engine's menus read them, so a pad drives every piece; `tab` from the Input's two fixed page actions,
`ACTION_MENU_PAGE_PREV` / `_NEXT`, so a recorded `Input` turns a screen's pages too). The arcade pieces are separate
and unchanged: `ui/hud.h`, the radar, minimap, reticle, cockpit, inventory, speech and toast. A game may use both in
one frame; a host can use only the pieces. `perdia_view`'s readout and keys (`view/view_hud.c`) and the labs UI and UI
SCREEN are the worked examples.

**The screens round a game are tables of parts** (`ui/screen_layout.h`, `ui/title_layout.h`,
`states/screen_tables.h`, `states/screen_draw.h`; decided 2026-12-02). The title, launch, pause, settings,
accessibility, controls, how to play, high scores, achievements and name entry (`states/`, per-game engine files
that read a game's lists) are not made of the pieces: each is drawn from a `ScreenLayout`, a fixed array of at most
16 `ScreenPart`s in drawing order. A part has a kind, an anchor and offset, a size, an alignment and a
`ScreenWords` (one of five faces, a colour by `UiTheme` role or its own, an opacity, a `FontStyle`, the scene or an
interface layer). The shared kinds are BACKDROP (the game's, none, or a `UiBackdrop` the part carries), VEIL, PANEL,
HEADING, RULE, SWEEP, TEXT, MENU, HINT and GAME; what only one screen has (the score table, the key columns, the
how-to rows, the letters, the craft, the achievements list) is a part of that screen's own kind, numbered from
`SCREEN_PART_OWN` and drawn by its state inside the part's box (`screen_fit_begin` scales and moves a drawing made
for the default box). The table is apart from the content: a state fills a `ScreenContent` on the stack each frame
(the heading, the lines of words, the `Menu` and its rows, the clock, three callbacks) and calls
`screen_layout_draw`. The flow, the same for every screen:

1. The state's `enter` calls `screen_open`, which calls `app_screen_layout` (`core/app_front.c`, the one place that
   knows every default): the default table is made from the tuning, then the game's `GAME_SCREEN_LAYOUT(screen,
   layout)` changes it. A screen worked through its menu that comes back with no MENU part is given its default
   again.
2. The `Menu` is placed from the MENU part (`screen_layout_place_menu`: x, alignment, face, row height, the
   pointer's area), at `enter` and each tick, so the pointer's rows are where the rows are drawn.
3. The draw hands every part to `screen_layout_draw`; a GAME part goes to the game's `GAME_SCREEN_DRAW`, an own part
   to the state's `draw_own`.

`ui/screen_layout.h` and `title_layout.h` know no App, game or tuning, so a lab or a test makes and draws a table by
hand. A game naming neither hook has every screen as it was before there were tables, vertex for vertex: each
screen's old drawing is kept in its test as a reference and compared bit for bit ("Tests"). PerDia Orbit's title,
pause menu and settings (`labs/game/lab_title_layout.c`) and the labs TITLE LAYOUT and SCREEN LAYOUT are the worked examples;
the recipe is in [docs/guide/05-screens-and-hud.md](docs/guide/05-screens-and-hud.md).

**UiView: the seam to the three ways of drawing a world** (`render/uiview.h`). The renderers stay three (the 2D
batch through a `Camera`, a projected view, the lit pass) with no single call over them; what is common is one
small struct of plain data, a `UiView` (an eye in doubles, three directions, a scale, a kind: perspective, ortho,
flat or strip), filled once a frame by whichever renderer drew the world. It answers "where on the screen is this
world point" (`ui_view_project`), "what ray lies under this screen point" (`ui_view_ray`) and "which of these points
is under the pointer" (`ui_view_pick_nearest`). Pins and picking go through it, so the interface never asks which
renderer is in use. The fillers follow the parts, which is why they are four files:

| Filler | From | Part |
|---|---|---|
| `render/uiview.h`: `ui_view_perspective`, `_ortho`, `_flat`, `_strip` | the caller's own numbers | core |
| `render/uiview2d.h`: `ui_view_from_camera`, `ui_view_from_eyeview` | a `Camera`, the eye-view's line | 2d |
| `render3d/uiview3d.h`: `ui_view_from_view3`, `_view3r` (and `_at`) | a `View3`, a `View3R` | 3d |
| `render3d/uiview_lit.h`: `ui_view_from_depth3` (and `_at`) | the lit pass's `Depth3Scene` | fps |

The `_at` forms are for a world drawn relative to an origin in doubles; `render3d/dvec3.h` is in the core part for
this (header only).

**Camera rigs** (`render3d/rig3d.h`, 3d part). Views of a world are not interface: a `Rig3` places a camera by one
of four rules (first person, third person on a boom whose swing lags as a critically damped spring, orbit, top)
from a subject and the look controls, switches between them with a blend (`rig3_set_kind`), and gives the eye in
doubles and a basis blended between ticks, for a `View3R` or the lit pass's scene. `rig3_fit(rig, radius)` sizes
every length of a rig (the boom, the orbit's and the top view's distances and their limits) for the ball its
subject fits in, so one rig suits a walker and a station. Deterministic and free of padding, so it may live in a
replayed World. `render3d/chase3d.h` stays for a craft the camera rolls with.

**A map-style camera over a planet** (`render3d/planet_cam3d.h`, 3d part). A `PlanetCam3` looks at a point of a
planet's ground (a direction, a distance on a log scale from metres to radii, a heading and a tilt allowed only when
low) and flies as a map program does: a grab that keeps the grabbed point under the pointer, a zoom toward the pointer,
an orbit and tilt about the target, keys whose speed grows with the height, the eye kept a clearance above the ground.
The ground is a callback (its distance from the centre for a direction) with the planet's largest radius as a bound,
so it needs no `Planet3`; picking is in doubles (the bounding sphere, a march, bisection). An optional OBSTACLES callback
(what stands on the ground: a town's solids) makes the pick find roofs and walls and lifts the pose's eye straight up
over their smooth cover, a clearance above, climbing a ramp toward a building rather than jumping onto it; the camera's
own numbers are not changed by the lift. Its frame is `planet3d.h`'s:
`planet_cam3_lat_lon` feeds `planet3_turn_below`. A plain value with no padding, for a replayed World. Lab: PLANET
CAMERA; test: `<id>.planet_cam3d`.

**Pieces for a host's world** (engine 0.136; each tested linked with `perdia` alone). `render3d/orbitcam3d.h` (3d): an
orbit camera for a host, turned by a drag, the arrow keys and the wheel from a `HostInput`, its axes RIGHT-HANDED (x right,
y up, z towards the eye: a mirrored `Basis3`, so a cross product looks as on paper). `render3d/ballcam3d.h` (3d): a
camera that flies over a ball in the ball's radii, by pose (the ground under the eye, a heading, a height, a tilt): a
map's slide, turn and tilt, a wheel eased on a log scale, and FLIGHTS between poses (a quaternion slerp, the height
hopping over a long way), the eye never under the surface; `planet_cam3d.h` stays the camera over a planet in metres.
`ui/ui_names.h` (core): names pinned to points of the world (`ui_pin`) chosen by rank, size on the picture and crowding,
an arrow at the edge for those that ask, a fast thing's name held on a calm place of its path (both ways round a closed
one), a name that is a button. `render3d/smear3d.h` (fps): a body that moves many of its widths a frame drawn as a
streak of points along its path with its light kept (the law, a floor for a named body, the frame's interval, a few
bodies sent to one point buffer). `render3d/glow3d.h` (fps): one retained mesh each for points of light, lit balls and
rods, drawn as instances. `render3d/material3d.h` (fps): ten materials (woods, metals, enamel, rubber, a knurl, glass
seen edge on) baked in code with no seam and loaded as the lit pass's surfaces 1 to 10. `audio/tone_note.h` (core): a
NOTE of pure tones handed over each tick and played through one live source of a host's mixer without a lock (a
sequence number), strikes, fades and glides with no click. Narration (core): `audio/narration_name.h` (a clip's file
name is the FNV-1a hash of its screen text), `audio/transcript.h` (a clip's timed words read from its JSON, a phrase
found among them: cues), `audio/voice_pace.h` (a breath after each sentence, the voice held in the clip's own
silence), and `tools/narration_bake.py` (the offline baker: a program's list of texts in, clips, transcripts and a
manifest out, each clip judged; held to the same vectors as the C by `engine.narration_bake`). Labs: NAMES, SMEARS,
ORBIT CAMERA, BALL CAMERA, MATERIALS, TONES, NARRATION; tests: `engine.ui_names`, `.smear3d`, `.orbitcam3d`, `.ballcam3d`,
`.tone_note`, `.material3d`, `.narration_text`, `.narration_bake`.
Many bodies on orbits (0.138, fps): `render3d/kepler_cloud3d.h` places up to hundreds of thousands of bodies on two-body
orbits in a compute shader from the date (two floats) and hands them over as a point set, and `render3d/kepler_lines3d.h`
draws up to 256 orbits as lines through a point set's new LINES mode (`strip`, `closed`; `engine_lines3d` shaders). Lab:
KEPLER CLOUD; test: `engine.kepler_cloud3d`.

Labs: LAYERS, SDF FONT, VECFONT, UI, UI SCREEN, GRAPH, RIG 3D, TITLE LAYOUT, SCREEN LAYOUT. Tests: `<id>.layer`,
`.sdffont`, `.vecfont`, `.ui`, `.ui_live`, `.ui_screen`, `.ui_backdrop`, `.ui_graph`, `.ui_panel`, `.uiview`, `.rig3d`, `.screen_parts`, for
every game `.title`, `.screens_menus` and `.screens_pages`, `labs.labs_interface`, and `engine.bake_font`.

## Parts
The layers say what a file does; the **parts** say which kind of game needs it. Each part is a source list in
`CMakeLists.txt` (`PERDIA_ENGINE_PART_CORE`, `_2D`, `_3D`, `_FPS`), not a folder: a header keeps its path whatever its part.
Every game is still compiled with all four (`PERDIA_ENGINE_SOURCES` is their union; the linker leaves out what a game never
calls). A part includes only the headers of the parts it needs: `engine.parts` (`tools/check_parts.py`) reads the lists and
every `#include` in `src/`, fails on a file in no list or in two, and on an include across the lines, unless the pair is
one of its written exceptions, each with its reason. `tools/check_parts.py --list` prints each header's part
(`core/app.h core`), one per line.

| Part | Folders and files | Needs | Who needs it | Starter kind |
|---|---|---|---|---|
| **core** | `core/` (with compress and lz4_impl), `input/`, `audio/`, `states/`, `main.c`; `systems/` dayclock, daylight, spawn3d (and spawn3d_try, spawn3d_internal.h), items, recipes (and recipes_read), savefs, binfile, regions (and regions_file, regions_compact, regions_internal.h), chunkstore, worldrec (and worldrec_decode, worldrec_internal.h), chunk_sample, kvfile (and kvfile_pref, the one per-game part: a game's save folder), save, rack, run, effects, achievements, stats, scores, lineparse, route, slots, snapshot, script, journal, worldchanges, gltf_write (and gltf_write_json, gltf_write_internal.h), gltf_read (and gltf_read_skin, gltf_read_internal.h, cgltf_impl), gltf_pose, gltf_anim (and gltf_layers, gltf_ik, ik2), gltf_samples (and gltf_samples_figure), cityplan (and cityplan_roads, cityplan_lots, cityplan_graph, cityplan_internal.h), traffic (and traffic_cars, traffic_people, traffic_internal.h); `ui/` menu, toast, theme, hud, hud_parts (strokes, plates, segmented bars), inventory, item_screen (and item_screen_input), item_draw, hotbar, speech, dialogue, front_menu, slot_list (and slot_list_draw), screen_layout (and screen_layout_draw), title_layout, journal_draw, perf_overlay, ui (the interface's pieces: and ui_layout, ui_style, ui_style_file, ui_pieces, ui_act, ui_number, ui_text, ui_scroll, ui_pin, ui_input_host, ui_input_actions, ui_internal.h), ui_keys (key prompts named from the bindings), ui_screen, ui_settings (a host's option pages), ui_backdrop, ui_graph (graphs and their ring buffer of samples), ui_teach (tips, sections, the spotlight, the coach card, card buttons), ui_formula (typeset maths as pieces), ui_names (names in the world, chosen and placed); `render/` shader, texture, renderer (and renderer_collect, renderer_scale, renderer_timing, renderer_capture), layer, renderer_patch, postfx, gpu_ledger, gpu_budget, gpu_staging, gpu_compute, gpu_fft (and gpu_fft_check), gpu_poisson, gpu_scan, gpu_neighbours (and gpu_neighbours_check), neon, font, art, shake, backdrop_lights, particle, color.h, vecfont (and vecfont_glyphs, vecfont_glyphs_round), sdffont (and sdffont_gpu, sdffont_wrap, sdffont_baked.h; the two baked faces are made by the build), formula (and formula_parse, formula_box, formula_layout, formula_draw, formula_internal.h); `physics/wrap.h`, `render3d/math3d.h` (the `Vec3` maths: header only, needing only `core/math.h`, and `wrap.h`'s two `Vec3` forms use it), `render3d/dvec3.h` (places in doubles: header only), `render/uiview` (the interface's seam to whichever renderer drew the world: `UiView`, `ui_view_project`, `ui_view_ray`, `ui_view_pick_nearest`; it holds its eye as a `DVec3`) | nothing | every game | all three |
| **2d** | `physics/` ground, landgen, blocks, tilemap, flow, mapgen, spread, cellwall, shots2d, aim2d.h, poly2d; `render/` camera, shape, parallax, starfield, atlas_clip, eyeview, fog2d, uiview2d (a `UiView` from a `Camera` or an eye-view); `ui/` tilemap_minimap; `systems/` places2d; `systems/` people2d | core | side views, top-down rooms, fixed shooters (`sample`, `arena`, `rooms`) | 2d: core + 2d |
| **3d** | `render3d/` view3d, painter3d, mesh3d, block3d_mesh (a block world's mesher: padded sections to quads), billboard, clip3d, particle3d, orient3d, mesh3d_oriented, sky3d, chase3d, landdraw, farscale3d, vast3d (and vast3d_fly, vast3d_scale), fog3d.h, shake3d.h, kepler, orbit3d, sphere3d, pick3d, speedfx3d, uiview3d (a `UiView` from a `View3` or `View3R`), orbitcam3d (a host's orbit camera), ballcam3d (a camera that flies over a ball), rig3d (camera rigs: first person, third person, orbit and top, blended), planet_cam3d (a map-style camera over a planet, ground picking in doubles), flight3d (a flight assist and an autopilot); `physics/` aim3d, collide3d, sdf3d, heightmap, scatter, block3d (and block3d_section, _region, _blob, _kinds, _gen, block3d_internal.h, and the ring: block3d_stream, _stream_work, _stream_internal.h, block3d_store, block3d_chunkstore; and the ray and the swept box: blocklight3d (and blocklight3d_column, _flow, _stream, blocklight3d_internal.h: light in the grid), block3d_ray, block3d_sweep, block3d_read_internal.h); `ui/` minimap, radar, reticle, blip.h, cockpit | core | any game drawn in perspective (`orbit`, and `halls` with fps) | projected: core + 3d |
| **fps** (the first-person part) | `render3d/` depth3d, smear3d (fast movers drawn as smears), material3d (ready-made materials baked in code), glow3d (shared point, ball and rod meshes), depth3d_shadow, depth3d_detail, depth3d_mesh, depth3d_cull, depth3d_blocks (a block world drawn: and depth3d_blocks_scan, _gpu, _draw, depth3d_blocks_internal.h), depth3d_lights, depth3d_terrain (and depth3d_terrain_gpu, depth3d_internal.h, depth3d_terrain_internal.h), depth3d_water (and depth3d_water_gpu, depth3d_water_internal.h), depth3d_field (a height field from a GPU buffer: water in a tank, a map; and depth3d_field_gpu, depth3d_field_internal.h), depth3d_model (textured models: detail read from pictures; and depth3d_model_skin, textured models that bend, depth3d_model_internal.h), depth3d_gltf (a glTF model on the lit pass), depth3d_surface (textured surfaces on level geometry, laid by world position), depth3d_space (a pattern space for streamed faces: pictures that ride with a thing), depth3d_ground (close-up detail on natural ground, per pixel), depth3d_air (a planet's air from the ground to orbit, the night flag), depth3d_clouds (its cloud deck), depth3d_sea (a planet's sea from orbit to the beach: and depth3d_sea_internal.h), building3d (buildings from a lot and a use: and building3d_plan, _homes, _town, _works, _emit, _mesh, _window, _roof, _parts, _site, building3d_internal.h), probe3d (irradiance probes baked from a level: and probe3d_scene, _bake, _file, _sums, probe3d_gpu, probe3d_internal.h), town3d (a town's plan drawn with levels of detail: and town3d_join, _ground, _build, _lod, town3d_internal.h), flora3d (nature across a planet: and flora3d_place, _rule, _mesh, _species, _draw, flora3d_internal.h), traffic3d (a town's vehicles and people drawn: and traffic3d_mesh), skin3d (skinned, animated models: and skin3d_gpu, skin3d_internal.h; skin3d_figure.h with skin3d_build, _human, _animal; skin3d_gait), shape3d, props3d (and props3d_build, props3d_skin, props3d_rig, props3d_parts.h), props3d_fittings (and props3d_wreck), mech3d (and mech3d_walker, mech3d_crawler, mech3d_turret, mech3d_strider, mech3d_parts.h), viewmodel3d, lathe3d, planet3d (and planet3d_build, planet3d_internal.h), planet_surface3d (a seeded planet's ground and flat town sites), habitat3d (a spinning habitat: rules on a flat deck, drawn bent into a turning ring, its gravity, units that close it, a mesh's place on it and its spin as a flight frame), uiview_lit (a `UiView` from the lit pass's scene); `render/texture_array` (only the lit pass loads array textures); `physics/` brush3d, block3d_trace, mover3d, brushgrid3d, pmove3d, repeat3d, rigid3d (and rigid3d_step, _shape, _collide, _sat, _solve, _joint, _query, rigid3d_internal.h); `systems/` daylight3d, describe3d_day, describe3d_blocks, describe3d_blocklight, describe3d_stream, nav3d (and nav3d_flow, nav3d_search), seeker3d (a first-person agent that plays: a walking map of its own to a goal the game names), doors3d, pickups3d, hazards3d, projectiles3d (shots that fly: a pool stepped as lines through the game's trace and body callbacks, events for hit, burst and expiry), walker3d (and walker3d_why), describe3d (and describe3d_walkers: the world toolset's structs described for `core/describe.h`), events3d | core, 3d | first-person games walking through a lit world (`halls`) | depth: core + 3d + fps |

No include crosses the lines: the list of written exceptions in `tools/check_parts.py` is empty since 2026-11-29
(TD-026), and stays so (a new crossing is cured by moving the function, [docs/RESTRUCTURE_PLAN.md](docs/RESTRUCTURE_PLAN.md)).
The two it held were cured so: `render3d/math3d.h` is in core's list (the part is the list's, not the folder's), so
`physics/wrap.h` (core) includes core; `render3d/sky3d.c` scatters its stars by `core/hash.h`'s `hash_01` (the same
numbers `render/parallax.h`'s `parallax_hash01` gives, so the sky is unchanged). (The landdraw exception of the layers
above is no exception here: `landdraw` and `heightmap` are both in 3d.)

## A game's folder
```
halls/
  game.cmake          its id, its executable's name, its source list, its tests (and helpers they share: PERDIA_GAME_TEST_SOURCES), the engine version it needs; optionally its own shaders (PERDIA_GAME_SHADERS) PERDIA_GAME_SLOW_TESTS (its tests over a second, labelled `slow`: optional, default none) and PERDIA_GAME_TIDY_TESTS (clang-tidy reads its tests); optionally code that is not the engine's: PERDIA_GAME_LIBRARY_DIRS (folders of CMake projects built with the game, each once however many games name it), PERDIA_GAME_LIBRARIES (what its program and tests link), PERDIA_GAME_INCLUDE_DIRS (more headers, as system headers) and PERDIA_GAME_LIBRARY_NEEDS (a version asked of a folder); the engine's own libraries never link them
  game/               its code and its manifest (below)
  data/tuning.cfg     every tuned number (baked into the build)
  data/...            optionally text files baked into the program as C arrays (PERDIA_GAME_BAKE_TEXT in game.cmake: perdia_bake_text, tools/bake_text.cmake; #include "baked/<C name>.h")
  data/achievements.txt
  assets/             sprites, backgrounds, music, sfx (optional: the example games ship none and draw vectors)
  tests/              its own tests (they link the engine's tests/test_common.c)
```

## The contract: what a game must supply
**Manifest (lists the engine includes, "X-macros"):**
| File | Gives the engine |
|---|---|
| `game/game_info.h` | the game's name, window title and save folder |
| `game/tuning_list.h` | the name, range and meaning of every one of the game's tuned numbers (the engine's own are in `core/tuning_engine_list.h`); a long list may be split into `game/tuning_list_<part>.h` files it includes |

**Headers and functions the engine calls:**
| Header | The engine uses |
|---|---|
| `game/world.h` | `World`, `GameSetup`, `WorldPhase` (`PHASE_PLAYING`, `PHASE_GAME_OVER`); `world_start / update / draw`, `world_set_speed`, `world_music_intensity`, `world_apply_autofire` (not with `GAME_ACCESS_NO_AUTOFIRE`), `world_cheat_set_immortal / skip_wave / clear_wave` (needed only in Debug builds, and `skip_wave` / `clear_wave` not with `GAME_DEV_NO_WAVES`, `set_immortal` not with `GAME_DEV_NO_IMMORTAL`; `world_cheat_skip_wave` returns the wave the game is at now, 0 for a game without waves: `app_skip_to_wave`). The fields the engine reads or writes: `GameSetup.mode`, `difficulty`, `seed`, `demo`, `speed_percent`, `infinite_lives` (the benchmark), and `ship` and `cheat_ship` unless the game has `GAME_FRONT_NO_LAUNCH`; `World.setup`, `mode`, `difficulty`, `phase`, `phase_time`, `cheated`, `cheat_immortal`, `shake_strength`, `events`. No score, wave, lives, craft or best: a game that keeps score hands them over through `GAME_SCORE_RUN` and `GAME_SCORE_BEST` |
| `game/demo_bot.h` | `demo_bot_input(w, player, in, tick)`: the scripted player of the attract mode, for one player |
| `game/backdrop.h` | `backdrop_draw`, `backdrop_draw_title`: what moves behind the menus |
| `game/tuning_list.h`, `data/tuning.cfg` | the game's own numbers, and any of the engine's defaults it changes (`core/tuning_engine_list.h`, `core/tuning_engine.cfg`) |
| `game/game_info.h` | the name, the save folder; optionally `GAME_WORD_WAVE / WAVES / CRAFT` and any other word of the screens (`GAME_WORD_*`, `core/words.h`) |
| `game/ship.h` (optional: without it the engine's default, `src/defaults/game/ship.h`, one unnamed craft, always open, drawn as nothing, for a game with no craft to choose) | `ShipType` (its craft, `SHIP_COUNT` of them, the first always open; the save file keeps the others by position, `ship_<n>_unlocked`, so their names are the game's: 0.28), `ship_def` (a `ShipDef` holding at least `name`, `about`, `unlock_text`, `color`, and `speed`, `shot_speed`, `extra_shots` for the launch screen's line unless the game has `GAME_LAUNCH_LINES`), `ship_unlocked_by`, `ship_draw` |
| `states/howto.h` (engine) | the game defines `game_howto_pages`; a row may be a KEYS row, `HOWTO_KEYS_OF(ACTION_X)`, printed from the player's current bindings (0.30) |

**Optional lists** (a game without one gets the default in `src/defaults/game/`; the engine includes each through a one-line wrapper that `perdia_add_game` writes into the build folder, `<build>/<id>/lists/game/`, naming the game's list or the default, and a `CONFIGURE_DEPENDS` glob of their names re-runs the configure when one appears or goes, so a list added to a built folder is compiled in by the next build: `engine.optional_lists`, TD-020):
| List | What it adds |
|---|---|
| `game/events.def` | its own events, after the engine's ten (`core/events.h`); default: none |
| `game/stats.def` | its own lifetime stats, after the engine's (`systems/stats.h`); default: none |
| `game/sounds.def` | which sound each of its own events plays; default: none |
| `game/art.def` | its images, one `GAME_ART(ID, "path")` line each, all optional: the engine (`render/art.h`) loads those whose files exist and `art_get` returns NULL for the rest, so everything has a vector shape; default: none |
| `game/modes.def` | the game's name and one line for each of the engine's three modes, and for `CAMPAIGN` if it offers one (0.17: a mode left out is never offered, `game_mode_offered / step`; `core/game_mode.h` owns `GameMode`, `game_mode_name / about / daily_seed`; `core/difficulty.h` owns the four levels and `difficulty_profile`, with the numbers in the tuning files); default: the three modes in plain words |
| `game/sfx.def` | the game's own sounds, designed as data: `GAME_SFX(ID, "name", { design })`, `GAME_SFX_IMPORTANT(ID)`; and an ENGINE sound designed again, with no file: `GAME_SFX_REDESIGN(MENU_MOVE, { design })` (`sfx_redesigned`, `SFX_ENGINE_COUNT`; the menus' are `SFX_MENU_MOVE / _SELECT / _BACK`, `SFX_PAUSE_OPEN / _CLOSE`, `SFX_DENIED`, `SFX_ACHIEVEMENT`) |
| `game/music.def` | its music tracks: `GAME_MUSIC(ID, "stem")` (default: one, `MUSIC_GAME`) |
| `GAME_ART_STREAMED` lines in `game/art.def` | big images streamed in and out, with 4K files |
| `game/actions.def` | its ACTIONS and AXES (input/input.h): each action's save name, the controls screen's words, flags, default keys, pad buttons and mouse button; each axis from two actions and a stick; optionally `#define GAME_CONTROLS_VERSION n` (0.28: a save made under an older one gets the new default bindings). The engine keeps only pause, the menu keys and the developer keys; without the list a game gets the default one (`src/defaults/game/actions.def`: move four ways, FIRE, JUMP, DASH, USE) |
| `game/ship.h` | its craft (the contract's row above); default: one unnamed craft, always open, drawn as nothing |
| `game/settings.def` | its own SETTINGS (systems/save.h): save name, words, how many values, default, the words for each value or a bar. Shown on the settings screen, saved as `game_<name>`, handed to `GAME_APPLY_SETTINGS` |

**Optional hooks:** a game names a function of its own in `game/game_info.h` and the engine calls it. Every engine file that asks
`#ifdef GAME_...` includes that header (the `engine.words` test checks, because a file that did not would find the hook off).
| Macro | The game's function answers |
|---|---|
| `GAME_MUSIC_WANTED(world, want[5])` | which track plays (the first entry; nothing is loaded ahead) |
| `GAME_ART_WANTED(world, in_menus, want, max)` | which streamed images are wanted now (`in_menus`: the title's picture is on screen) |
| `GAME_ART_WANTED_ON(world, view, want, max)` | the same, told what is on screen: a `const ScreenView *` (`states/state.h`, `state_view`): the top, bottom and shown screens, a game shown, a game waiting under the menus (paused under SETTINGS), the menus' backdrop or the title's picture shown. Used instead of `GAME_ART_WANTED` when a game names both |
| `GAME_SOUND_FOR_EVENT(event, &id, &volume)` | a sound that depends on the event's value, or silence |
| `GAME_DAILY_SEED(date)` | the Daily run's seed, for a game that shipped with its own |
| `GAME_DAILY_LOCAL_DAY` | (no function) the Daily's day is the player's own date, not UTC's (`game_mode_daily_local`, `core/game_mode.h`); the screens then print the date without "UTC" |
| `GAME_STARTED_UP(save_folder, writable)` | (no answer) once, in `app_init` before any player file is read: the save folder (ending in `/`) and whether the game may write in it; NULL and false in an unattended run, except one given a throwaway profile (`PERDIA_SAVE_DIR`, a home folder: the save folder is `<PERDIA_SAVE_DIR>/<org>/<app>/`): that folder, not writable, so a game can read saves a test put there; for files brought over from an older version of the game, and for the game's own slots (`app_started_up`, `core/app_hooks.c`) |
| `GAME_BETWEEN_TICKS(world)` | (no answer) after the World's ticks of every App tick of play and of the attract demo, drawn frame or not, and once more when the pause menu's QUIT TO TITLE or the game-over screen's menu key leaves play: the game's files (a save the rules asked for), with the World writable (`app_between_ticks`, `core/app_hooks.c`; the tick itself is over: no rules here) |
| `GAME_DEMO_MODE` | the mode the attract-mode demo plays |
| `GAME_LAUNCH_LINES(ship, lines, max)` | the launch screen's lines of numbers under a craft (`char lines[][LAUNCH_LINE_LEN]`, `states/launch_lines.h`), returns how many: 0 for none; without it, the engine's line of shot stats |
| `GAME_SHIP_ACHIEVEMENT(ship)` | the achievement that opens a craft (its id, or NULL): the craft is earned once it is unlocked |
| `GAME_BENCH_SCENES(&count)`, `GAME_BENCH_FRAME(world, scene, seconds)` | the benchmark's scenes (a table of `BenchScene`, `core/bench.h`), and what keeps the running scene heavy, once a frame |
| `GAME_ACHIEVEMENT_ICON(event)` | the default icon of an achievement on one of its events |
| `GAME_APPLY_SETTINGS(world, values)` | the values of its own settings (`game/settings.def`), after every change and every start of a game |
| `GAME_READ_STATS(world, stats)` | what the player has done before (the stats, read-only; a stat labelled `""` is a record kept off the stats screen), at the start of every played game: a campaign's open missions |
| `GAME_SCORE_RUN(world, entry)`, `GAME_SCORE_BEST(world, best)` | the game keeps score: a finished run's high-score entry (a `ScoreEntry *` to fill: `score`, `wave`, `ship`, and the `mark` it carries, 0..99, 0: none, kept in scores.cfg) and whether the run may enter the tables (false: a cheat, a slowed run, the demo); and the table's best for the World's mode and difficulty, handed at every start, for the HUD (`app_score_rank`, `app_show_best`, `core/app.c`). Without `GAME_SCORE_RUN` the game has no high scores: no HIGH SCORES row, hi-score line or name entry |
| `GAME_SCORE_MARK_WORD(mark)` | the word the high-score table shows beside the craft for a run's mark (or NULL) |
| `GAME_NO_JUMP`, `GAME_MOUSE_LOOK` | (no function) SPACE fires; no JUMP key or row |
| `GAME_RENDER_NATIVE` | (no function) `1`: new players start with RENDER on NATIVE (the window's own pixels) instead of 1080P; only the default, a saved choice and the Settings screen still win |
| `GAME_FRAME_INPUT(world, input)` | (no answer) every drawn frame of play and of the attract demo, before `world_draw`: the `Input` that drives the World (const: the App's in play, the bot's in the demo, so the player's mouse does not turn a demo's view), whose `mouse_dx_pending` / `mouse_dy_pending` are the mouse's motion since the last tick; the game keeps what its drawing needs in drawing-only fields of the World (a first-person view that turns with the mouse between ticks). The rules must not read them |
| `GAME_HOWTO_PICTURE(r, row, x, y, size, time)` | HOW TO PLAY: draws a row's vector shape while its image is not loaded (true: drawn; false: the screen draws a dot) (0.30) |
| `GAME_UI_THEME(theme)` | (no answer) the look of the engine's screens: the game changes the roles' colours it wants in the `UiTheme` it is given, filled with the defaults (the holographic look; `ui_theme_neon` itself gives the arcade one), and the face and layer of every screen's words (`face`, `heading_face`, `layer`: the parts' words through `screen_part`, a screen's own words through `screen_text`, the DEMO label, the toast; `ui/theme.h`); called once, before the first screen is drawn |
| `GAME_SFX_SET` | (no function) a folder's name, `"holo"`: at start-up the sounds are read from `assets/sfx/holo/<sfx_name>.wav` (sound set 1, `audio_load_sfx_set`), and a sound with no file keeps the synth's (not logged: one line says how many sounds the set gave, and a file that fails to load is logged); the screens' own are `menu_move`, `menu_select`, `menu_back`, `pause_open`, `pause_close`, `denied`, `achievement` |
| `GAME_GPU_SHUTDOWN(gpu)` | (no answer) the game releases GPU objects of its own (a pass of its own: pipelines, buffers, render targets), called at shutdown after the GPU is idle and before the renderer and the device go; made with `render/gpu_ledger.h`'s wrappers they are counted, and anything alive after the engine's own releases is logged as a leak (exit code 3 in a Debug build and in unattended runs) |
| `GAME_DEV_KEYS(world, input)`, `GAME_DEV_SCENE(world, stage)`, `GAME_DEV_HELP` | Debug builds: its own cheat keys, scene variables and help lines; with `GAME_DEV_SCENE_ALWAYS` (no function) the scene hook is called without `PERDIA_SCENE` too |
| `GAME_SNAP_READY(world)` | Debug and media builds: true when the moment a snapshot run should start from has come (a const World); until then nothing is saved and the run's times do not run (`core/snap.h`, `snap_wait`) |
| `GAME_PERF_LINES(world, lines, max)` | up to `max` lines of its own for the performance overlay (`char lines[][PERF_LINE_LEN]`, `ui/perf_overlay.h`), returns how many; called twice a second while the overlay shows (0.32) |
| `GAME_WORD_WAVE / WAVES / CRAFT` | (no function) the screens' nouns |
| `GAME_WORD_*` (`core/words.h` lists them) | (no function, words) EVERY word the engine's screens print, each with the word the screens have always shown as its default: the headings (`GAME_WORD_HEAD_PAUSE / _SETTINGS / _ACCESS / _CONTROLS / _HOWTO / _ACHIEVEMENTS / _STATS / ...`), the title's and the pause menu's rows (`GAME_WORD_PLAY`, `GAME_WORD_ROW_*`, `GAME_WORD_QUIT_TO_TITLE`), the settings', accessibility and controls rows and their values (`GAME_WORD_SET_*`, `GAME_WORD_ACCESS_*`, `GAME_WORD_CONTROLS_*`, `GAME_WORD_ON / _OFF / _BACK`), the key hints (`GAME_WORD_HINT_*`), `GAME_WORD_LOCKED / _UNLOCKED`, the corner label's word (`GAME_WORD_VERSION`), and the engine's stats' labels (`GAME_WORD_STAT_*`: a label of `""` keeps that stat off the stats page, still counted and saved). The `engine.words` test fails on a capital word written into `src/states/` |
| `GAME_MOUSE_LOOK_ON(world)` | true while the pointer should be captured for mouse-look, false for a free pointer (a pointer stick, `input/pointer_stick.h`): asked every tick of play, so a game switches while it runs; used instead of `GAME_MOUSE_LOOK` when a game names both (`app_update_mouse_look`, `core/app_hooks.c`) |
| `GAME_WANTS_BACK(world)` | who gets "back" in play, once a tick before the World's tick (a `GameBack`, `states/play_back.h`): `GAME_BACK_PAUSES` (the default: Esc / Start and Backspace / pad B pause, or at game over go to the title), `GAME_BACK_TO_WORLD` (Backspace / pad B reach the World's `Input`: a screen it draws inside play closes with them; Esc / Start still pause) or `GAME_BACK_AND_MENU_TO_WORLD` (both reach it); `app_wants_back`, `core/app_hooks.c` |
| `GAME_SLOTS_OPEN(action, list)`, `GAME_SLOTS_CHOSEN(action, number, overwrite, setup)` | the engine's list of save slots (`ui/slot_list.h`, `states/slots.c`): when a game's own action answers `FRONT_ROUTE_SLOTS` the first fills the rows (`slot_list_open`), and once a slot is chosen the second changes the `GameSetup` play starts with; Esc goes back to the title (`core/app_front.c`, `states/title.c`) |
| `GAME_PLAY_LEAVES(world, &action)` | asked after every tick of play (`states/play.c`): a `FrontRoute` other than NONE leaves play for the title (`FRONT_ROUTE_TITLE` says only that; `FRONT_ROUTE_SLOTS` also opens the list of save slots over it, for the game's own `action`): a World that is done with its run and does not want "play again" |
| `GAME_PLAY_LEFT(world, why)` | called once when play ends (0.188): `GAME_PLAY_LEFT_TITLE` from the pause menu's quit to title and the game-over way out, `GAME_PLAY_LEFT_QUIT` when the program closes with play on the stack; where a game writes its world |
| `GAME_FRONT_ASK(action, question)` | the route of a game's action was `FRONT_ROUTE_ASK`: fills a `FrontQuestion` (heading, question, note, `yes_action`; `front_question_set`) shown as a yes/no on the save slots' panel (`slot_list_ask`, `states/slots.c`); YES takes `yes_action` as if its row had been chosen, NO / Esc return to the title (`core/app_front.c`, `states/title.c`) |
| `GAME_FRONT_MENU(menu, flags)`, `GAME_FRONT_CHOSEN(action, setup)` | the title's rows (a `FrontMenu` handed filled with the arcade ones, `ui/front_menu.h`), and the route for one of the game's own actions (`FrontRoute`; for `FRONT_ROUTE_PLAY` it changes the `GameSetup` it is handed, filled as PLAY would start): a story's NEW GAME, CONTINUE, LOAD (`core/app_front.c`, `states/title.c`) |
| `GAME_KIND_GAME` | (no function) the project is a GAME: a score, high-score tables, the name entry, the attract demo. Without it the project is a WORLD, the default (`core/project.h`, `project_is_world`): ENTER for PLAY, no scores, no demo, no ACHIEVEMENTS row (unless `GAME_WORLD_ACHIEVEMENTS`), no launch screen with one craft, LEAVE on the pause menu (`app_front_flags`) |
| `GAME_KIND_CAMPAIGN` | (no function) the project is a CAMPAIGN (`PROJECT_CAMPAIGN`, `project_kind`): played through, nothing to beat on a table. PLAY and QUIT TO TITLE as a game; no HIGH SCORES row, hi-score line or name entry (even with `GAME_SCORE_RUN`), no attract demo, no launch screen with one craft as a world; the ACHIEVEMENTS row and screen shown; the corner label reads VER. Naming both kinds stops the build |
| `GAME_SETTINGS_NO_GRAPHICS`, `GAME_SETTINGS_NO_BACKGROUND`, `GAME_SETTINGS_NO_BLOOM`, `GAME_SETTINGS_NO_CRT` | (no function) the settings screen leaves out that row (`settings_rows`, `states/screen_tables.h`), and the setting behind it is held at its default whatever the save file says (`save_settings_hold`, `systems/save.h`): for a game with no art files to switch to, or one the arcade tube's look does not suit |
| `GAME_DEV_NO_WAVES`, `GAME_DEV_NO_IMMORTAL` | (no function) the Debug cheat keys F6 and F10 (clear, skip a wave) or F9 (immortal) are neither read nor listed in the F1 list, and the game need not define the `world_cheat_*` function behind them (`app_skip_to_wave` answers `wave <= 1` without asking the game); the F8 line is listed only with a launch screen (`engine.optional_lists` builds a game with both switches) |
| `GAME_FRONT_NO_LAUNCH`, `GAME_FRONT_NO_DEMO` | (no function) PLAY starts at once (and the engine fills no `GameSetup.ship` or `cheat_ship`); no attract demo (`app_front_flags`; its `no_scores` is true for a game without `GAME_SCORE_RUN`) |
| `GAME_ACCESS_NO_AUTOFIRE`, `GAME_ACCESS_NO_COLOUR_AID`, `GAME_ACCESS_NO_HUD_SIZE` | (no function) the accessibility screen leaves out that row (`access_rows`, `states/screen_tables.h`); with `GAME_ACCESS_NO_AUTOFIRE` the engine never calls `world_apply_autofire` |
| `GAME_ACCESS_NOTE_FLASHING / _COLOUR_AID / _SPEED / _AUTOFIRE / _HUD_SIZE / _SHAKE` | (no function, words) the accessibility screen's line about each option; the defaults (`core/words.h`) are an arcade game's, and the speed note speaks of high scores only with `GAME_SCORE_RUN` |
| `GAME_SCREEN_LAYOUT(screen, layout)`, `GAME_SCREEN_DRAW(renderer, art, screen, part_id, box, time)` | (no answer) a screen's parts: the game moves, restyles, removes and adds parts in the `ScreenLayout` it is handed, filled with the screen's default table, each time the screen opens (`screen` is a `ScreenId`: the hook is called for every one of the ten screens, so it looks at `screen` before it changes anything; `ui/screen_layout.h`, `ui/title_layout.h` and its three other title layouts, `states/screen_tables.h` for the other nine screens' tables, lines of words and own kinds of part; a screen worked through its menu and left with no MENU part gets its default back); and draws a `SCREEN_PART_GAME` part it added to any screen, in the box the layout gives it (a `const ScreenBox *`), with the App's art and the menus' clock (`app_screen_layout`, `app_screen_draw_part`, `core/app_front.c`; PerDia Orbit's title, pause menu and settings: `orbit/game/title.c`; the labs TITLE LAYOUT and SCREEN LAYOUT) |
| `GAME_SCREEN_ROW_DRAW(renderer, art, screen, row, time)` | true when the game drew the row's words (false: the engine draws them) | one row of a screen's menu (a `const MenuRow *`, `ui/menu.h`: its band, where its label goes, its words, whether it is chosen), asked for every row a MENU part draws, on every screen (not the controls screen's key rows or the achievements' list, which those screens draw in the theme's look); the engine keeps the rows' places, keys, pointer, sounds and the marks round them (a MENU part's `look`: the screen's own chosen colour and marker). While a GAME part is drawn, `screen_menu_rows` gives the same rows (`app_screen_draw_row`, `core/app_front.c`; `ui/screen_layout.h`; the lab MENU ROWS) |
| `GAME_PLAYERS` | (no function; default 1) | how many players the game has: the count `world_update` is given and the seats `players_start` makes (`core/players.h`); the engine seats the person as player 0 and the attract mode's bot as every player |
| `GAME_SCREEN_TICK(screen, time, dt, sounds)` | nothing: it adds to `sounds` (a `ScreenSounds *`, emptied first) with `screen_sounds_add` | the sounds to start this tick while `screen` is on top (every screen but a game and the demo): called once a fixed tick after the screen's update, `time` the menus' clock `GAME_SCREEN_DRAW` is handed and `dt` the tick's length; the engine plays each with `audio_play` at the settings' volume; a screen left is asked nothing more (`app_screen_tick`, `core/app_front.c`, called from `states/state.c`; `app_screen_tick_hook_set` swaps the hook for a test) |
| `GAME_PLAYTEST` | a `const PlaytestGame *` (`core/playtest.h`; `game/playtest.c` in halls), optional, no function call per tick | what an agent may play and be judged on: the levels, the goals (predicates on the World), the agents and the readout of the World a report is written from. With it the game's program answers `--playtest` and `--replay` (`core/playtest_command.c`); without it `--playtest` says the game offers none, and tapes still record and replay |
| `GAME_WORLD_DESC` | a `const WorldDesc *` (`core/describe.h`; `halls/game/world_desc.c`), optional, no function call per tick | the game's description of its World, field by field: with it the program answers `--dump`, `--why` and `--diff` (`core/world_open.h`), a Debug build writes dumps at `PERDIA_DUMP_AT` ticks, and `players_print` folds every live field (`dump_hash`). A tape keeps a key of the description (`world` in its head) and `tape_fits` refuses a tape made with another. Without it the dumps say the game describes no World and the print is as before |
| `GAME_AUDIO_SCENE(world, scene)` | true when the game has a listener now (false: no camera, world sounds play centred) | where the game hears from: fills an `AudioScene` (`audio/audio3d.h`: listener, occluder, reverb zones; zeroed first), called once a tick before the tick's events play |

The contract is what the two source games share today, not a designed interface: it changes as the ports (K5, K6) and game 3 show
what a game really needs. Known rough edges are in [TECH_DEBT.md](TECH_DEBT.md).

## Versions
The engine has a version (`VERSION` in `CMakeLists.txt`; the top entry of [CHANGELOG.md](CHANGELOG.md) is the current one). A game notes the one it was last built with
(`PERDIA_GAME_NEEDS_ENGINE` in `game.cmake`; since 0.44 a gate: a game that needs a newer engine than the one found stops the
configure, with a message naming the game, both versions and the engine's folder; test `engine.needs_engine_refuses`). The
build records which engine it was made from: the configure prints `PerDia Engine <version>, commit <hash>, in <folder>`,
and `--version` prints the game's version with the engine's and its commit (`-dirty` after the hash when the
engine's tracked files have uncommitted changes, `unknown` without git). [CHANGELOG.md](CHANGELOG.md)
lists, for each version, what a game must change and what it may now use. The rule (decided 2026-11-30): the contract may
change, and no compatibility shim is kept; a change to it updates the examples and the starter in the same
branch, and the CHANGELOG entry's migration line says what an older game does.

**Releases:** `tools/release/package.sh <game folder>` makes a game's Linux release: a Release build, its tests, `cmake
--install` of the game's component (the program in `game/` with its shaders, data and assets, the files and folders
`PERDIA_GAME_RELEASE_FILES` names at the same paths from the top: `tools/release/release_files.cmake`), SDL in `lib/` (the program's RPATH is `$ORIGIN/../lib`), the licences, the launcher
(`tools/release/launcher.sh`) and a README (`tools/release/README.md`, starting with the game's `ABOUT.md`: also the
GitHub Release's notes), checked to need no library but glibc's and SDL, then packed. The versions the
program prints come from `<build>/<id>/generated/perdia_version.h` (`PERDIA_GAME_VERSION`, by default the top-level project's
version). `.github/workflows/linux-release.yml` does it on GitHub for any game, and `release.yml` for the examples here.

**Media:** a game's README pictures and clips come from `tools/capture_media.py` and the game's list of shots
(`docs/media/shots.cfg`; here `docs/media/shots-<game>.cfg`), run against a Debug build or a Release build with
`-DPERDIA_MEDIA=ON`; the README's layout is [docs/README_STANDARD.md](docs/README_STANDARD.md). A shot may run another program of the
same build (`exe:`), so a `join` cuts between games: the engine's showreel (`docs/media/shots-engine.cfg`).

**What ships:** the engine and its example games draw vectors only. Sprites, music and other art belong to a game and are added
while it is being built; the engine's part is to make that a one-line change with a fallback.

## Rules that hold everywhere
- **The world is deterministic.** `world_update` is a pure function of the seed and the inputs; it never draws, plays a sound or
  touches the window.
  The inputs are the players': one `Input` for each, each given by an `Agent` (`input/agent.h`) the App asks once a World tick
  (`players_tick`, `core/players.h`): the person's devices, a tape or the bot. The World cannot tell them apart, so a recorded run
  replays to the same fingerprint (`players_print`: made from the inputs, the events and, when the game describes its World with `GAME_WORLD_DESC`, every live field of it, `dump_hash`, which skips free slots, caches, padding and pointers). A tape is a file (`input/tape_file.h`: a text head, then the ticks, refused when the program is another game, version, tuning, tick shape or description of the World); `PERDIA_TAPE` records the runs played in the window and `PERDIA_REPLAY` plays one back (`App.tape`, `core/app_tape.h`). A playtest's report is written from a watch that reads the World and its events, never the agent, so the same tape gives the same report and the World never reads the report. It emits events; the App hands them to the listeners (sounds, achievements, stats, craft unlocks).
- **No malloc in the game loop.** Pools are fixed arrays with `active` flags, embedded in the `World`.
- **Numbers live in `tuning.cfg`**, checked against `tuning_list.h` and baked in at build time; a Debug build re-reads the file with F7.
- **Everything has a vector fallback.** A missing image or music file is logged and the game carries on.
- **A snapshot run is unattended.** Started with `PERDIA_SNAP`, the game reads no keyboard or gamepad and writes no save, score,
  achievement or stats file (`App.unattended`), so it can be run beside someone's work and their saves. A benchmark
  (`PERDIA_BENCH`) and a `--check` run are unattended too. A recording's clock is fixed at 1/`PERDIA_SNAP_FPS` s a frame
  (30 unless set), and a game's `GAME_SNAP_READY` hook can hold the run until its moment (`core/snap.h`). A saved
  frame takes the scene alone; `PERDIA_SNAP_HUD` adds the interface's layers ("The frame, its layers and the interface").
  Stills are PNG pictures (`core/png_write.h`; `PERDIA_SNAP_FORMAT=raw` keeps the GPU's bytes), a recording raw frames.
  `PERDIA_VIEW` names a camera a game offers for such pictures (`snap_view_is`, `snap_view_arg`; `depth3_look_at` aims it).
- **A failed start says why.** Each step of `app_init` that can fail records its reason with `startup_fail` (the first one
  counts); `main` turns it into a message, a dialog and an exit code from 10 to 16 (`core/startup.h`).

## The MCP server
`tools/perdia_mcp.py` and `tools/perdia_mcp_server/` (`protocol`, `run`, `project`, `common`, `png`, and the tools in `tools_build`,
`tools_world`, `tools_look`) are a Model Context Protocol server for an agent. It is no part of the engine library and no part
of any game: it links nothing and reads no engine memory. It starts the same programs a person runs (`cmake`, `tools/check.sh`,
a game's `--dump`, `--why`, `--playtest`, `--replay`, its hidden snapshot runs, `perdia_picture_check`, `tools/budget.py`) and
answers with the command line it ran, so the engine keeps one way to do each thing. Guide: [testing](docs/guide/08-testing.md),
"The MCP server".

## Tests
How much is built and run is `PERDIA_TESTS` (decided 2026-12-03: building every test with every game made each change
slow). `game`, the default in a game's own repository: the game's own tests, its size limits and its tuning file's bake,
no engine test. `engine`, the default in the engine's build (the short check): also the engine's tests, built with the
first game of `PERDIA_GAMES` only, and the repository's quick checks. `full`, set by the gate and by a release: also, with
every other game, the engine's tests that read a game's own lists, hooks or data (`PERDIA_ENGINE_TESTS_PER_GAME`:
`systems`, `input`, `achievements`, `core`, `launch`, `front`, `helpers`, `slots`, `run`, `parts`, `title`,
`screens_menus`, `screens_pages`), and the slow checks that configure or compile a project of their own
(`engine.new_game`, `engine.optional_lists`, `engine.needs_engine_refuses`, `engine.bake_text`). Among them (`<id>.systems`, `<id>.achievements`, `<id>.physics`, `<id>.render3d`, `<id>.run`: the run's rules and the shake replayed against a copy of the games' old code, every value compared), `<id>.names` (a game's own `Body`, `Sound`, `Voice` compile beside the engine's headers), `<id>.parts` (the pieces moved in from one game: `tests/test_parts.c`), `<id>.helpers` (the shared helpers, most checked bit for bit against a copy of the game code they came from), `<id>.brush3d` (brushes, traces, movers, the brush grid against a scan of every brush, Quake's movement in a tiny brush world), `<id>.props3d` (every prop and rig in a collecting Depth3: drawn, deterministic by seed, fewer faces when low, inside its size), `<id>.doors3d`, `<id>.pickups3d`, `<id>.hazards3d`, `<id>.projectiles3d` (a point stepped as a line: a thin wall not jumped, a body before a wall, the stand-off, expiry, the pool full) and `<id>.walker3d` (the world toolset's rules in tiny worlds: keys and bodies at doors, collecting and respawning, a chain of barrels in two pool orders, a walker going round a wall by the walking map), `<id>.events3d` (the engine's event lists through a table: matching by system, kind and type, acts before emits, the values and places promised), `<id>.world3d` (the height map, scatter, land drawing, fog, minimap, radar and lock sight, against copies of the original land, trees, land drawing and map and of the orbit example's radar and sight: every height, pad, tree, hit, queued tile and vertex), `<id>.land3d` (the same pieces put together as a game would, the source of the projected cookbook's land recipes: `tests/test_land3d.c`), `<id>.sfx` (every sound of the game and the engine against a frozen copy of the synthesiser as it was before a layer's `delay` and `restrike`, bit for bit, and those two fields on sounds of its own: `tests/test_sfx.c`), `<id>.noise3d`, `<id>.jobs`, `<id>.lathe3d`, `<id>.orbit3d`, `<id>.mesh_anchored`, `<id>.planet3d` and `<id>.gltf_write` (0.45 to 0.51: the noise's pinned values, the queue with 0 and more workers, the shapes in a collecting pass, a circular orbit's radius and energy kept over twenty orbits, anchored patterns counted, a planet's patches chosen and built with no GPU, a `.glb` file's bytes), `<id>.layer`, `<id>.sdffont`, `<id>.ui`, `<id>.ui_screen`, `<id>.ui_backdrop`, `<id>.uiview` and `<id>.rig3d` (the interface, all on a collecting renderer with hand-made `UiInput`s: runs that remember their layer and kind, and what a capture takes; the baked font's tables, UTF-8, kerning, tabular digits and layout; every piece from the pointer and from the keys, a click counted once however many frames show a tick, and a frame's pass that changes nothing; a style's text refused line by line and the two shipped files giving the two built-in styles byte for byte, pins, the screen without a pointer; each backdrop within its vertex budget and the same for the same time and seed; a `UiView` from every renderer projecting where that renderer does and its ray passing through the point again, also a billion metres out; each rig's pose, the lag the same at 60 and 120 ticks, a blend with no jump), `<id>.ui_live` (the pieces after their first game: a Ui that is shown but not live, `ui_choice` from the keys and the pointer, a frame's pass that never writes through a piece's pointer and a tick's only when the person changed the value, a panel's height kept by its id, colours by role, the round vector face, an action's keys by name from the bindings, pins' labels moved clear of earlier ones and of panels), `<id>.title`, `<id>.screens_menus` and `<id>.screens_pages` (every screen as a table of parts, for each game: THE DEFAULT IS UNCHANGED. Each screen's drawing as it was written before it was a table is copied into its test as the reference, and the state's draw must give the same vertices bit for bit, in a handful of cases a screen; beside it the vertex count, run count and weighted sums (compared with a tolerance, so the same on every machine) recorded from the old code for the halls game and the starter. And the table is a table: moved as a whole, every part is drawn that much further on; an own part given half its box elsewhere is drawn inside it; the pointer's rows are where the menu's rows are drawn; a game's hook gets its own table. `title`: the title, its three other layouts and the table's own functions; `screens_menus`: pause, settings, accessibility, controls, launch; `screens_pages`: how to play, high scores, achievements and stats, the name entry; the method is in `tests/screen_test.h`), `<id>.screen_parts` (the kinds the tables share beyond the title's: the veil and the panel, a backdrop drawn in code, the colour roles and a part's opacity, a drawing made for one box shown in another, a menu's rows in the real font), the game's own
(`halls.halls`, `labs.<group>` (one for each of the seven groups of `labs/game.cmake`'s `PERDIA_LAB_GROUPS`: its labs played by their bots, replayed from the same seed, drawn, then each lab's own check, as UI, UI SCREEN, TITLE LAYOUT and SCREEN LAYOUT have: what the bot reached with its keys and pointer, and that the pointer picks the menu row a table draws under it), `labs.labs` (the table, that the groups cover every lab, the World, the list, the demo) and `labs.labs_interface` (the interface's redesigned sounds and frame hooks), and the starter's `starter_game.starter_game`), the tuning bake's refusal of a broken file, and the size limits (`tools/check_sizes.py`, which also checks the
game's folder), and, for a game whose folder has `docs/media/shots.cfg`, `<id>.shots` (the media tool reads its shots file). Twenty-one test the engine alone (the five since 0.43: `engine.needs_engine_refuses`, a game that needs a newer engine stops the configure; `engine.gen_planet` and `engine.gen_planet_same`, `perdia_gen`'s file read back by `tests/check_glb.py` and the same bytes with 0 and 4 workers; `engine.host`, the host runtime's input, ticks and fixed clock linked with `perdia` alone, which is also the proof that a host needs no game; `engine.bake_font`, the font bake run again gives the file the build compiled, byte for byte: `tests/check_bake_font.cmake`; the three added with the 0.36 review's fixes: `engine.tuning_refuses_unknown` and `engine.tuning_refuses_range`, the bake's refusal of one mistake each, matched by its message, and `engine.tuning_spelling`, a number baked as the value it reads; and `engine.bake_text` and `engine.optional_lists`): `engine.capture_media` (`tools/capture_media.py` reads a shots file as meant, refuses each kind of mistake and checks a JPEG's and a WebP's size from bytes, with no game or display: `tests/check_capture_media.py`; the example games' `docs/media/shots-<game>.cfg` read cleanly), `engine.release_files` (a game's release files keep their paths and replace
none of the release's own parts: `tests/check_release_files.cmake`), `engine.words`, `engine.api_reference` (every public header's page in
`docs/reference/` is what its comments say: `tools/api_index.py`, whose `--write` makes the pages from each header's opening block, Example and the comment above each declaration), `engine.api_index_parse` (that generator reads a made-up header as meant), `engine.docs` (links, anchors, verbatim snippets, the contents table and the structure of every Mermaid diagram: `tools/check_docs.py`), `engine.parts` (every file in one part, includes that follow the parts: `tools/check_parts.py`), `engine.new_game` (`tools/new_game.py` makes and configures a game from every starter, and warns when the save names it is given are another game's: `tests/check_new_game.py`), `engine.tuning_parts` with `engine.tuning_parts_missing` (the bake reads a list
split into parts), and `engine.tuning_override` (a game's value for one of the engine's numbers replaces the default:
`tests/check_tuning_override.cmake`), `engine.bake_text` (a text file baked into the program holds exactly its bytes, past 64 KB, and compiles with the warnings made errors: `tests/bake_text/check_bake_text.cmake`). The engine's tests take nothing for granted about a game's lists: no event, number or sound of a particular name.

clang-tidy (`cmake --build build --target tidy`, `.clang-tidy`) reads every `.c` under each game's `game/`, subfolders
included. A file with no `.clang-tidy` in its folder or any folder above it (a game in its own repository, usually) is
read with the engine's, passed by `--config-file`; a game's own `.clang-tidy`, where it has one, wins (the walk up is
done when CMake configures; the two lists are `tidy_sources.txt` and `tidy_sources_engine_config.txt` in the build folder).
It reads the tests as well as the code (decided 2026-11-29, TD-019):
the engine's `tests/*.c` once for each game that builds them (all of them with the first game, the per-game ones with each), and the `tests/*.c` of each game whose `game.cmake` sets
`PERDIA_GAME_TIDY_TESTS` (optional, so a game whose tests were never analysed is not failed by the change; every game in
this repository and the starter set it). A check the next lines rely on (a
pointer they read through) is a `REQUIRE` (`tests/test_common.h`: count the failure and leave the test function), so a
failed test reports instead of crashing, and the analyser sees the same.

`<id>.depth3d` (`tests/test_depth3d.c`) checks the lit 3D pass with no GPU: the camera, projection and sun shadow maths,
the collecting mode's marks (casters, see-through, detail, the material code), the look, the shapes and veils, retained
meshes drawn into a collecting pass (their instances' transform and normals), the ground's levels and rings (their
edges meeting with no cracks), the array
texture's sizes and mipmaps, the detail pictures' preparation, and every call being safe with no GPU.

## The gate: the starter
Decided 2026-11-30: the compatibility surface is the starter, not every game built on the engine (three starters, one
per kind, until 2026-12-01; since then one blank starter, with 2D and 3D kept up by the examples and the labs).
`tools/check_games.sh <build> [<before>]` is the gate, run before a release: one build folder with the examples here
and the starter as it is and as a game generated from it by `tools/new_game.py`; one `ctest` run (`PERDIA_CHECK_JOBS`
threads, 12 unless set). A game from its own repository is added with `PERDIA_CHECK_GAMES` ("/path/a;/path/b"), and
its replay fingerprints, if it has a replay tool, are compared with an earlier run's. A game outside the repository
finds the engine beside it (`../perdia-engine`) or where `-DPERDIA_ENGINE_DIR=` says; it is allowed to lag and is
fixed when it is next worked on (CHANGELOG.md's migration lines say how).
