# PerDia Labs

`labs/`, the program `perdia_labs`: no score, no lives, no waves, but the engine's menus, settings and screens round
it all the same. It draws vectors only.

PerDia Labs is no game: it is the engine's test bench. One program holds a small world, a "lab", for each engine
feature, so each feature can be seen, played and tested on its own, with nothing of a game round it. The first lab,
HELLO, turns a neon square and a 3D cube; every new engine feature adds its lab beside it.

**Controls:** Tab (or Page Down) opens the next lab, Page Up the one before, L a list to pick from (the labs under their groups' headings, each with its count; up / down or the
pointer, then Space or a click; L again, Backspace or pad B shut it). In a lab: Space or a click is FIRE, Left Shift or a right click is ALT, WASD moves,
the arrows look, and some labs follow the pointer and the wheel; each lab says what its keys do. Esc pauses. A gamepad
works too (RB / LB between labs, Y the list, A fire, X alt, the sticks). Leave it at the title and the demo goes
through the labs.

Every lab has a header strip along the top: its number and title (`LAB 1/65  HELLO`), a line about what it shows,
and the keys that move between labs.

## Run it

```sh
cmake -S . -B build-labs -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPERDIA_GAMES=labs   # the labs alone (the default build has them too)
cmake --build build-labs
./build-labs/labs/perdia_labs
ctest --test-dir build-labs --output-on-failure                                 # everything: labs.<group> for each group, labs.labs (the framework), labs.labs_interface
ctest --test-dir build-labs -R 'labs\.ui'                                       # one group only: the UI labs (basics ui controls save sound lit world)
cd build-labs/labs && PERDIA_SCENE=bot PERDIA_LAB=hello PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=2,6 ./perdia_labs
cd build-labs/labs && PERDIA_LAB=group:lit ./perdia_labs      # Debug: only the lit labs (Tab and Page keys stay inside the group)
```

In a Debug build, `PERDIA_LAB=<name>` opens that lab and keeps the demo on it (the header says PINNED); `PERDIA_LAB=list`
opens the list; `PERDIA_LAB=group:<g>` opens the group's first lab and keeps Tab, the Page keys and the demo inside that group (the header says GROUP and its name); an unknown name logs the names there are. `PERDIA_LAB_GROUP=<g>` (any build) limits the attract demo to a group. A saved frame takes the scene alone: for a lab that draws
in the interface's layer (LAYERS, UI in its clean style, UI SCREEN) add `PERDIA_SNAP_HUD=ui` to see that layer in it. Without `PERDIA_LAB` the demo (`PERDIA_SCENE=bot`, or the
title left alone) shows each lab for `demo_lab_seconds` (data/tuning.cfg) and moves on; the same file sets the
engine's `demo_seconds` long enough for one demo to show every lab. A frame of a snapshot run is raw BGRA,
1920 x 1080.

## The labs

| Lab | What it shows | Its file |
|---|---|---|
| HELLO | The labs themselves: a square of neon lines in 2D screen units (`render/neon.h`) that FIRE recolours with a flash and a sound (an event), and a cube drawn in 3D through a `View3` and `mesh3_draw_oriented` (`render3d/view3d.h`, `mesh3d_oriented.h`) that MOVE turns. The template for every lab | `game/lab_hello.c` |
| ANCHORED | Patterns anchored to a mesh (`render3d/depth3d_mesh.h`: `depth3_mesh_set_anchored`): two retained meshes made from one panelled box, drifting and turning the same way side by side in the lit depth pass. The plain one's panels are placed by the world, so its seams swim across it; the anchored one's are placed in its own space and ride with it. FIRE swaps the sides; labels say which is which | `game/lab_anchored.c` |
| BAKE TEXT | A text file baked into the program at build time (`PERDIA_GAME_BAKE_TEXT` in `game.cmake`, `perdia_bake_text`): `data/bake_lab.txt` shown as the array `lab_bake_text`, quotes and backslashes as they are, with its bytes, lines and a checksum counted at the start. FIRE scrolls on, ALT back, the wheel a line | `game/lab_bake_text.c` |
| BLACK HOLE | A black hole in the lit pass's sky (`Depth3Scene.hole`, `depth3_black_hole_default`; the physics in `render3d/blackhole3d.h`): the engine's default, a hole of 1e9 suns about 1,000 AU away with a 0.05 rad shadow, its rays traced in the sky's shader. The shadow, the photon ring, the disc in front and its far side bent over the top and under the bottom, the approaching side brighter and bluer, the stars bent round it in space; the disc's streaks and hot spots carried round at their orbits' speeds. ALT: the next sky (space, a planet's by day, at night); FIRE: the disc's clock (45,000 times, 400,000 times, stopped); MOVE: look round | `game/lab_black_hole.c` |
| BLEND | The lit pass's blended quads (`render3d/depth3d_blend.h`) in a walled yard in fog: a fire (flames, a glow, sparks) with a column of smoke rising behind a crate, a lamp sweeping a beam across the floor, a gun's muzzle flash, tracer and impact ring, and a pane of glass with the beam behind it. All sorted far to near, depth-tested, fogged, and faded where they meet a solid. FIRE: the same things by the old screen-door dither, to compare; ALT: the soft edges off and on; the HUD counts the quads | `game/lab_blend.c` |
| COMPUTE | GPU compute shaders (`render/gpu_compute.h`): on the left a Gray-Scott reaction-diffusion grid stepped on the GPU, about ten steps a tick, ping-ponging between two storage textures (one sampled, the other written) and turned into colours by a second shader, drawn as a sprite through the 2D batch; on the right a glowing cloud in a 64 x 64 x 64 3D texture, filled by a shader from points another shader moves in a storage buffer, and seen through a third that walks a ray a pixel through the volume (sampled as a `sampler3D`). FIRE: the next pattern (coral, worms, a maze, spots: only the feed and kill rates differ); ALT: new spots; MOVE turns round the cloud. The shaders are the labs' own (`labs/shaders/`, `PERDIA_GAME_SHADERS`); with no GPU the lab draws its frames and says so | `game/lab_compute.c` |
| DIALOGUE | The dialogue box (`ui/dialogue.h`) playing a scene written in the script format: lines that type out, pages, two speakers with their colours, a choice that sets a flag and a branch on it, looping for ever | `game/lab_dialogue.c` |
| FACETED SHAPES | The faceted shape kit (`render3d/facet3d.h`): a wall section of three facets cut into raised panels with chamfered borders (`facet3_panel`) and closed by fans, an eight-sided lathed column with chamfered corners, a plinth, a glowing band and a capital (`facet3_lathe`), and a parapet built straight along x and bent round the column as it is written (the builder's `bend`), its faces panelled and an ochre rail on top; all in one retained mesh in the lit pass under space's sky. Every colour's finish comes from the builder's finish table (`facet3_finish_add`): ALT steps through three tables (satin silver with polished edges, none, mirror silver with satin edges) and the mesh is refilled; MOVE turns the view | `game/lab_facet.c` |
| FFT | The Fourier transform and a Poisson solver on the GPU (`render/gpu_fft.h`, `render/gpu_poisson.h`): a 256 x 256 field a compute shader writes (two waves, a turning square, a ring, a turning grating: FIRE picks), its spectrum (the field's forward transform in place, the zero wave in the middle), and the gravitational potential of four masses going round, solved by Fourier transform each frame on a periodic plane and drawn with contour lines (MOVE speeds them). The first frame with a GPU checks the GPU against the CPU's double transform (`gpu_fft_check`, `gpu_poisson_check`) and shows the errors; ALT times 3D grids of 128^3, 256^3 and 512^3 there and back, and a 3D solve with the pull. Its self-check plays the rules, the plan and, on the CPU, that the deepest well is at the heaviest mass and the pull points into it | `game/lab_fft.c` |
| SPINNING HABITAT | A ring that spins for gravity (`render3d/habitat3d.h`): 40 m from the axis to the floor, one turn in 12.7 s (about one g), built of deck tiles that close the ring (`habitat3_units`) with walls, pillars and lamps. The walker moves on the FLAT deck and only the drawing bends it (`habitat3_point`, `habitat3_dir`): the floor climbs up and over ahead and behind, and the sky turns with the ring. MOVE: walk; LOOK: turn; ALT: the view from outside the ring (the walker a green post turning with it); the HUD: the gravity at the floor and up the wall, the deck x, the tiles, the turn | `game/lab_habitat.c` |
| JOBS | A job queue (`core/jobs.h`): each tick a field of 32 rows is split into one job a row, the lab waits for them and takes the rows in slot order, so the field and its hash are the same with 0, 2, 4 or 8 worker threads (FIRE cycles them), while the count of jobs each worker happened to run changes from tick to tick. The queue is made by the first update and shut down when the lab is left (`lab_on_leave`) | `game/lab_jobs.c` |
| JOURNAL | A journal of entries (`systems/journal.h`, `ui/journal_draw.h`): a panel with three tabs, a list newest first with unread dots, the oldest dropped when it is full. ALT writes it to text and reads it back, and shows the two match | `game/lab_journal.c` |
| LATHE 3D | Hard-surface shapes from a few numbers (`render3d/lathe3d.h`): a tank and a dome (profiles turned round an axis, `lathe3_draw`), an upright ring (a closed profile) and a pylon (a tapering beam swept up a curve, `sweep3_draw`), with a row of lit and dark windows on the dome (`window3_row_draw`). Each is drawn once into a collecting pass and kept as a refilled mesh, turning slowly in the lit depth pass. FIRE steps the segments round the axis (6 to 96), ALT stops the turning; the HUD gives each shape's triangles | `game/lab_lathe3d.c` |
| LAYERS | The layers of a frame (`render/layer.h`): a bright ring turns behind two panels of words, the left drawn in the scene (it blooms with the ring), the right in the interface's layer, over the finished picture (no bloom, round corners, sharp at the window's own pixels); a caption at the bottom is in the SHOW layer. FIRE moves the right panel between the layers. A snapshot of this lab takes the scene alone unless `PERDIA_SNAP_HUD` says otherwise | `game/lab_layers.c` |
| LEVEL TEXT | A first-person level as a text file (`systems/level3d_text.h`, [the format](../docs/level_format.md)) read again each time the file is saved (`core/filewatch.h`): a hall, a store and a yard of rooms with doorways, a window, a skylight and a shaft (the store set against the hall's wall with `open`), a wall of its own with a gateway, a column, steps, ramps, turned solids, a row by `repeat`, a group by `define` and `place`, things as plain markers (a switch that `needs` a named pickup, a pickup with a label), point and spot lights with the lab's own keys (one flickers), objectives and links as records without a place (the first objective is on the HUD), the spawn, a named point and area, drawn in the lit depth pass from above with the ceilings left out. The lab's own check refuses a name that nothing has, with its line. Edit `data/lab_level.level` beside the program and save: the picture follows; a mistake keeps the level before and shows the file, the line and the reason. FIRE stands at the spawn | `game/lab_level_text.c` |
| MESH REFILL | A pool of meshes refilled as they change (`render3d/depth3d_mesh.h`: `depth3_mesh_init_room`, `depth3_mesh_refill`) and drawn through shared indices (`Depth3Indices`, `depth3_mesh_init_room_indexed`), in the lit depth pass: nine rippling grid patches, refilled in turn, lit by the sun and casting shadows. FIRE switches to plain triangles, ALT stops the refills; the HUD gives the vertices and bytes a mesh and the refills a second | `game/lab_mesh_refill.c` |
| NEIGHBOURS | A neighbour grid built on the GPU (`render/gpu_neighbours.h`, with the prefix sum `render/gpu_scan.h` and the GLSL include `engine_neighbours.glsl`): 262,144 soft spheres start as a block in one end of a 2 x 1.2 x 1 box (a dam) and fall, spread and slosh. Before every step (480 a second) the GPU sorts them into a 65 x 39 x 33 grid (counts by atomics, a scan, a scatter); the step's shader (`labs/shaders/lab_neighbours_step.comp`) meets each sphere's neighbours through the include, pushes overlapping spheres apart (a spring and a damper) and colours each by how many others are within a cell, blue alone to red crowded; the spheres are Depth3Points drawn straight from the buffer the step writes. FIRE: a splash; MOVE left and right: tilt the gravity; MOVE up: the dam again; ALT: time the build and a search at 256 thousand, 1 million and 4 million particles, uniform and hashed (the frame waits). The first frame with a GPU checks three scans and a uniform and a hashed grid of 100,000 clumped particles against the CPU (`core/neighbours.h`: every count, start, cell and neighbour list). Its self-check plays the rules and, on the CPU, the starting block's neighbours (33 inside, 11 at a corner) against every pair | `game/lab_neighbours.c` |
| NOISE 3D | 3D gradient noise in doubles (`core/noise3d.h`): a flat slice through the field as a grid of cells, sliding through the third axis so the hills and hollows swell and merge. FIRE switches the field: plain (one octave), fBm (six octaves) and ridged (crests). Nothing is stored: the draw asks the noise for each cell | `game/lab_noise3d.c` |
| PLANET 3D | A whole planet for the lit pass (`render3d/planet3d.h`) built on a job queue (`core/jobs.h`): a cube sphere of patches in a quadtree whose ground is 3D noise (`core/noise3d.h`: fBm continents, ridged mountains, a flat sea), seen by an eye that circles it and dips to a few tens of metres over the ground. The patches under the eye split level by level as their jobs finish, and go back to the pool as it climbs. FIRE cycles the queue's workers (0, 2, 4; the planet is made again on the new queue); the HUD gives the patches drawn, their triangles, the deepest level and the jobs building | `game/lab_planet3d.c` |
| POINTER STICK | Steering by where the pointer is, as a joystick's tilt (`input/pointer_stick.h`): the dead zone, the reach and the response curve drawn (FIRE steps the curve); ALT switches mouse-look on and off while running (`GAME_MOUSE_LOOK_ON`) | `game/lab_pointer_stick.c` |
| REFLECTIONS | Shiny faces in the lit pass (`Depth3Scene.sky_cube`, `reflect_strength`, `depth3_material_shine`, `depth3_set_shine`; the work in `render3d/depth3d_reflect.c`): five faceted spheres on a dark floor under space's sky with the default wormhole, lit by the sun and two lamps, from plain through satin, brushed and polished to a mirror; they turn slowly, so the mirrored sky and the highlights move from facet to facet. ALT: the albedo (silver, gold, copper-red); FIRE: the reflections on and off (sky_cube 256 or 0: highlights only); MOVE: turn round the row | `game/lab_reflect.c` |
| REPEATING TRACK | The solids of a long repeating world built round each move (`physics/repeat3d.h`): a corridor of twelve units that closes on itself, each with a wall across it and a doorway at its own place (every third: two pillars), then a short rest that is a low step. None of it is kept as brushes: each move of the walker (Quake's movement, `physics/pmove3d.h`) asks the track for the units it may touch and clips by their boxes, built on the stack (`repeat3_trace`); the floor and side walls are three long brushes. The HUD gives the place, the unit, the laps and what the walker stands on (`repeat3_hit_unit`). MOVE: walk; FIRE: jump | `game/lab_repeat.c` |
| SAVE SLOTS | A game's progress kept in save slots (`systems/slots.h`), in memory here: three slot cards with status, label, play time and values; save, load, clear, and a damaged slot whose load is refused | `game/lab_save_slots.c` |
| SCREEN LAYOUT | The engine's screens other than the title as tables of parts (`ui/screen_layout.h`, `states/screen_tables.h`), each drawn small in a frame from its `ScreenLayout` and a content made up in the lab: FIRE steps through pause, settings, high scores, name entry and launch, ALT between the engine's default table and one changed as a game's `GAME_SCREEN_LAYOUT` hook would (parts moved and resized, one removed, a PANEL added, words in another face or in the interface's layer, a menu's rows in the real font, a backdrop drawn in code). What only one screen has (the score table, the letters, the craft) is a part of that screen's own kind: the lab draws made-up lines in the box the table gives it, with the corners marked, so a moved or resized part is seen to take its drawing with it. The menu works in both tables | `game/lab_screen_layout.c` |
| SCRIPT | A scene of dialogue played from text (`systems/script.h`): lines, a choice, flags, a branch, the lab's own verbs, a goal and a loop, with the script's source and an arrow at the step being played | `game/lab_script.c` |
| SDF FONT | The real font (`render/sdffont.h`): Inter Regular and SemiBold from a distance-field atlas at cap heights from 12 to 96 units, beside the vector font's display face at the same sizes; a line of kerned pairs and Latin-1 letters; one number that changes every tick drawn with tabular digits (its columns hold) and without (it jitters); and the atlas itself. FIRE holds the number still | `game/lab_sdffont.c` |
| SNAPSHOT | A running world kept as bytes (`systems/snapshot.h`): a pool of bouncing dots and a counter registered as blocks; FIRE takes a checkpoint (bytes in memory), ALT goes back to it, UP saves to a buffer standing in for a file, DOWN loads it, D flips a byte of the save so the next load is refused and the world is untouched. Each card shows the bytes used against the world's size (the empty places of the pool cost almost nothing) | `game/lab_snapshot.c` |
| STORY FRONT END | The title menu a story game would declare (`ui/front_menu.h`): CONTINUE, NEW GAME, LOAD and the engine's rows, each choice routed as the title routes it and answered with what the title would do, beside the arcade front end | `game/lab_story_frontend.c` |
| SYNTH | A synthesiser layer that starts late (`delay`) or strikes each stepped note again (`restrike`: `audio/sfx_internal.h`): a ding-dong, a bell rung three times and an echo (`game/sfx.def`), each beside the same sound without the fields, their waveforms drawn from `sfx_render` with a mark at every strike. The arrows (or a click) pick, FIRE plays, ALT plays the before | `game/lab_synth.c` |
| TITLE LAYOUT | A title screen as a table of parts (`ui/screen_layout.h`, `ui/title_layout.h`), drawn small in a frame from a `ScreenLayout` and a content made up in the lab: FIRE steps through the default layout and the three others (`title_layout_left`, `_low`, `_poster`), ALT through three ways of drawing the words (the display face in the scene, the round face with a gradient and a shadow, the real font in the interface's layer); the menu works in every layout, the layouts that leave room have a part the lab draws itself, as a game's `GAME_SCREEN_DRAW` hook would, and two layouts lie over a backdrop drawn in code that their BACKDROP part carries (stars, the grid) | `game/lab_title_layout.c` |
| UI | The interface's pieces (`ui/ui.h`), every one: on the left the reading pieces (words, a note, values, a bar, key prompts), on the right the acting ones (a button, a switch, a slider, a stepper, a choice of a few on one row, a list), which change the lab's numbers. The pointer (move, click, drag, the wheel) or the keys and a pad (walk the focus, change the piece in focus, confirm). One function of pieces called in a tick's pass and a frame's pass, reading the state as `const` and changing one small struct. ALT swaps the neon and the clean style; MOVE LEFT makes the interface a readout and live again (`ui_set_enabled`); the prompts name the keys the actions are bound to now (`ui/ui_keys.h`); a line counts the pieces and their vertices | `game/lab_ui.c` |
| UI SCREEN | Pins, a screen, backdrops and styles from text, all on the pieces: bodies circling in 3D each carry a label pinned through a `UiView` (`render/uiview.h`), an arrow at the edge when out of the picture, and can be picked (`ui_pin_button`); ALT opens an overlay of three pages (`ui/ui_screen.h`: OPTIONS, LOOK, HELP) over the live world or a backdrop made in code (`ui/ui_backdrop.h`: a veil, a gradient, stars, a grid, a nebula); its four looks are text files baked into the program (`ui_style_parse`: the engine's `neon.style`, `clean.style` and `round.style`, the labs' `data/dusk.style`); a pin's label keeps clear of the other pins' and of the readout's panel. Usable with a gamepad alone | `game/lab_ui_screen.c` |
| VECFONT | Every printable ASCII character in the vector font's three faces (`render/vecfont.h`, `render/font.h`), a paragraph measured and wrapped into a box in each, whose width and letter size can be changed, and a page of styled text (`FontStyle`: bold, light, italic, a gradient, a shadow, spacing, flat and glowing) | `game/lab_vecfont.c` |
| WALKERS | Ground units of `systems/walker3d.h` on a flat floor: a SENTRY (a ranged kind: it fires from 11 m, a `WALKER3_EV_FIRE` with the muzzle and the aim, and walks backwards, facing the marker, when it is nearer than 5 m, its walk cycle running back with it) and a CRAWLER (a melee kind that runs in and strikes from close: `mech3_pose_strike`, its hull thrown forward), their hit boxes drawn as glass: the crawler's is longer than it is wide and turns with it. MOVE: the marker; FIRE: hurt the nearest; ALT: new machines | `game/lab_walkers.c` |
| WANTS BACK | "Back" closing a screen the World draws inside play (`states/play_back.h`, the `GAME_WANTS_BACK` hook): Backspace or pad B shut the lab's panel instead of pausing; ALT switches whether Esc goes to the lab too | `game/lab_wants_back.c` |
| WORMHOLE | A wormhole in the lit pass's space sky (`Depth3Scene.wormhole`, `depth3_wormhole_default`; the optics in `render3d/wormhole3d.h`): a sphere showing another galaxy's sky (a warm band, violet nebulae) crowded in towards its edge, a thin ring where both skies wind round the throat, this sky's stars bent round it, a soft glow; its rays traced on the CPU into a table the sky's shader reads. ALT: the lens (0.05 a crisp sphere and a thin ring, 0.3, 1 a wide halo of bent stars); FIRE: the radius (0.12, 0.3, 0.06 rad); MOVE: look round | `game/lab_wormhole.c` |

Each lab's own file (`game/lab_<name>.c`) says in full what it shows and what its keys do; its title, its one line and its group are in its `LAB_DEFINE` at the end.

## Groups

Every lab is in one group; the groups are the unit of testing (`ctest -R labs.<group>`), of pinning (`PERDIA_LAB=group:<g>`) and of the list's headings. The list of groups is `PERDIA_LAB_GROUPS` in `game.cmake`:

| Group | What its labs are about |
|---|---|
| `basics` | The labs themselves and the engine's plumbing: HELLO, baked text, timed effects, the job queue, doubles from a floating origin |
| `ui` | The interface: pieces, screens and layouts, the theme, fonts, dialogue and scripts, the journal |
| `controls` | Pointer and BACK |
| `save` | Save slots, the slot list, snapshots |
| `sound` | The synth |
| `lit` | The lit depth pass: shapes, meshes, surfaces, blending, reflections, the sky, planets and a spinning habitat |
| `world` | Things that live in a level: levels, machines, units, walkers, projectiles, packs |

## Adding a lab

Every new engine feature comes with a lab (decided 2026-12-01, PLAN.md). The full recipe is in
[docs/guide/09-engine-work.md](../docs/guide/09-engine-work.md#an-engine-features-lab); in short:

1. ONE file: `game/lab_<name>.c`, copied from `lab_hello.c`, `hello` and `Hello` renamed. It holds the state (fixed-size
   data with no pointer it owns), the four functions (`lab_<name>_start`, `_update`, `_draw`, `_bot`; static), an
   optional self-check, and ends with one line:
   ```c
   LAB_DEFINE(hello, LabHello, "HELLO", "THE LABS THEMSELVES: A 2D SHAPE AND A 3D CUBE", "basics", lab_hello_check);
   ```
   The name, the state's type, the title and one line about it (in the vector font's characters), the group (one of
   `PERDIA_LAB_GROUPS`) and the check (`NULL` for none). Start and update are pure (they read the `LabTick` of
   `game/lab_tick.h` and nothing else), draw only reads, and the bot sets a player's controls. The state lives in the
   framework's arena (`LAB_STATE_BYTES` in `game/lab.h`: a compile error says to raise it if the new state is the
   biggest yet).
2. Nothing else: `game.cmake` finds `game/lab_*.c` itself (a glob that CMake checks again at each build) and writes
   the table of labs, HELLO first and the rest in alphabetical order. A header, `game/lab_<name>.h`, only if another
   file needs the lab's state or one of its functions (SURFACE, UI SCREEN and WANTS BACK have one).
3. Its checks, if it has any, are the `check` function in the same file: `run_lab` plays the lab with its bot,
   `draw_lab` draws it into a collecting renderer, `CHECK` counts a failure (`game/labs_run.h`). Without a check the
   lab is still started, played by its bot for ten seconds, replayed from the same seed and compared byte for byte, and
   drawn into a collecting renderer that must not overflow (and the draw must leave the state's bytes as they were).
   Its group's test, `ctest -R labs.<group>`, runs all of that for the group's labs only.

A lab that draws through the lit depth pass asks for the labs' one shared pass with `lab_depth3(r)` and registers a
release for its own GPU objects with `lab_gpu_on_release` (`game/labs_gpu.h`; MESH REFILL is the example). A lab that
owns something else outside its state (threads, a job queue) hands its release to `lab_on_leave` (`game/lab.h`; JOBS).
A lab with an interface keeps a `Ui` in its state and calls one function of pieces from its update and its draw, the
draw on a copy of the `Ui` and of what the pieces may change (UI is the example).

A lab's own numbers are named constants at the top of its `.c` file; the labs' shared numbers (the header strip,
the list, the demo) are in `data/tuning.cfg`. A lab may emit the labs' events (`EVT_LAB_PING`, `EVT_LAB_BOOM`:
`game/events.def`) or any of the engine's for its sounds, or `EVT_LAB_SOUND` with any sound's `SfxId` as its value
(the labs' `GAME_SOUND_FOR_EVENT` hook plays it: `game/lab.c`); the labs' own sounds are in `game/sfx.def`.

## How it is built

| File | Its job |
|---|---|
| `game/lab_tick.h` | `LabTick`: what a lab's update is handed (the input, the step, its clock, the events, a generator); `lab_emit` |
| `game/lab.h`, `game/lab.c` | `LAB_DEFINE` (how a lab registers itself), `LabDef`, the state arena, the table's calls, the groups and the list's rows, and `lab_start` / `_update` / `_draw` / `_bot` |
| `game/lab_table.h` | What the table written by CMake holds; `<build>/labs/generated/lab_table.c` is made by `game.cmake` from `game/lab_*.c` |
| `game/lab_<name>.c` | One lab each: its state, rules, drawing, bot, self-check and registration. `lab_hello.c` is the template |
| `game/labs_run.h`, `game/labs_run.c` | What a lab's self-check uses: `run_lab`, `draw_lab`, `CHECK`, and helpers to drive a World |
| `game/labs_gpu.h`, `game/labs_gpu.c` | The labs' one lit 3D pass (`lab_depth3`), the labs' GPU releases, and the GPU shutdown hook |
| `game/world.h`, `game/world.c` | The World: the open lab and its state, the list, moving between labs; the engine's contract (always playing, nothing scored) |
| `game/scene_draw.c` | A frame: the lab, the header strip, the list |
| `game/demo_bot.c` | The demo: the lab's bot, and the next lab every `demo_lab_seconds` (one demo, `demo_seconds` long, goes through them all) |
| `game/dev.c` | `PERDIA_LAB` (Debug) and `PERDIA_LAB_GROUP` |
| `game/actions.def` | The controls every lab shares |
| `game/backdrop.c`, `game/ship.c`, `game/howto_pages.c` | The menus' backdrop, the one "craft", HOW TO PLAY |
| `tests/test_labs.c` | With no argument (`labs.labs`): the table, the groups cover every lab, the World, the list, the demo. With a group's name (`labs.<group>`): that group's labs, each played, replayed, drawn, and its self-check |
| `tests/test_labs_interface.c`, `tests/labs_test.h` | The interface's redesigned sounds and the frame hooks (`labs.labs_interface`); what the test files share |
