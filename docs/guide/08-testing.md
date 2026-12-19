# Testing, looking and measuring

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For every kind of game: how to test the rules headless, look at the
running game with snapshot runs, test what the drawing code draws, and measure it; and what "done" means for a change.

## Test it, and look at it
- **Rules:** write tests like the examples': start a world, fill an `Input` by hand, call `world_update` (with the players' count, 1 for a one-player game), check the state and the
  events. Tests may set a `tune` value and must put it back with `tuning_reset(&tune)`.
- **A whole game:** let the demo bot play for ninety seconds of game time in a test, with the achievements and stats listening, and
  check that two worlds given the same inputs end the same (the "bot session" test in each example).
- **By eye, without touching the keyboard:** a Debug build opens straight into a scene and saves frames:
  `cd build/mygame && PERDIA_SCENE=bot PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=2,10,30 ./<exe>` writes the pictures `/tmp/shot_<seconds>.png` and quits
  (`PERDIA_SNAP_FORMAT=raw`: the GPU's bytes as `.raw` files instead, `core/snap.h`). A game may offer cameras of its own
  for such pictures, picked by name with `PERDIA_VIEW=<name>` in a Debug build (`snap_view_is("outside")`,
  `snap_view_arg("room:")` for `room:CAFE`; `depth3_look_at` aims the lit pass's camera). Scenes: `play`, `bot`, `launch`, `achievements`, `howto`, `scores`,
  `controls`, `settings`, `access` (the accessibility screen), `pause` (a game, with the pause menu over it at once)
  and `name` (the name entry), so every screen a `GAME_SCREEN_LAYOUT` hook changes can be opened and saved by itself;
  `PERDIA_WAVE=5` jumps to a wave (a game without waves stays where it is, with a log line). A snapshot run needs `PERDIA_SNAP` with `PERDIA_SNAP_AT` or `PERDIA_SNAP_REC`, ends with exit code 5 when it cannot start or cannot write a frame in full, reads no keyboard or gamepad and writes no player files, and never pauses when its window has no focus
  (engine 0.28: before, `PERDIA_SCENE=play` showed only the pause menu).
  `PERDIA_SNAP_REC=start,seconds` records every frame instead (30 a second of game time, into one `.raw` file;
  `PERDIA_SNAP_FPS=25` another rate, 1 to 120),
  `PERDIA_SNAP_HUD=none|show|ui|all` says which of the interface's layers the saved frames take (the default, `none`,
  is the world alone; a HUD drawn in the scene is always in the picture: [screens and HUD](05-screens-and-hud.md),
  "Recording with and without the interface"), and
  `PERDIA_VECTORS=1`, `PERDIA_CRT=1`, `PERDIA_COLOUR_AID=1` show the scene with that picture option whatever the saved settings
  say. A game adds scenes of its own with the `GAME_DEV_SCENE` hook (`halls/game/dev.c` and `labs/game/dev.c` show it); it is called only when `PERDIA_SCENE` is set, unless `game/game_info.h` also
  defines `GAME_DEV_SCENE_ALWAYS`. A game whose best moment comes late defines `GAME_SNAP_READY(world)`: the run's
  times count from the first frame it returns true ([releases](10-releases.md), "Waiting for the moment"). A Release build configured with `-DPERDIA_MEDIA=ON` keeps the scenes and
  the recorder too (faster, no sanitizers; never for a build that is handed out). For the README's pictures and clips,
  list the shots in a file and let `tools/capture_media.py` make them all ([releases](10-releases.md), "The README and its media").
- **Hidden runs: no window on any screen** (decided 2026-12-08: a run nobody watches never takes the focus). A snapshot
  run is hidden by itself: SDL starts with its `offscreen` video driver, the window is made with `SDL_WINDOW_HIDDEN` and
  never claimed by the GPU, and every frame is drawn into a texture (the capture's, which the snapshot reads), with no
  swapchain, no wait for the display and no pause for being hidden, so the loop runs as fast as the GPU draws.
  `PERDIA_HIDDEN=1` hides any run (a lab played by the bot, a benchmark, which then times no present),
  `PERDIA_HIDDEN=0` shows a snapshot run's window to watch it:
  `cd build/labs && PERDIA_HIDDEN=1 PERDIA_SCENE=bot PERDIA_LAB=hello PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=2 ./perdia_labs`.
  A host turns it on for its own unattended runs with `HostDesc.hidden` (`perdia_view` does for `--frames` and `--rec`;
  `core/host.h`, "HIDDEN RUNS"); `PERDIA_HIDDEN` wins over it either way. A hidden run shows no dialog when it cannot
  start (its reason goes to the log and stderr). `engine.hidden_run` draws three frames hidden on the GPU and reads the
  saved picture back (skipped on a machine with no GPU).
- **Developer keys** in a Debug build: F1 lists them (speed, clear the wave, skip a wave, immortal, reload the tuning file).

**Testing what your drawing code draws.**
1. In the test, make a `static Renderer r;` and a `static Vertex buffer[N];`, then call
   `renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));`. There is nothing to shut down.
2. If the code draws pictures, pass `renderer_test_texture(index, w, h)`; different indices are different textures.
   Never give one to a real renderer.
3. Call the drawing function, then check: `renderer_stats(&r)` for vertices, runs and dropped (dropped must be 0, or
   `N` is too small); `renderer_collected(&r, &count)` for the vertices themselves; `renderer_vertex_bounds` for where
   on the screen; `renderer_run_vertices` and `renderer_run_uses(&r, run, &tex)` for which picture, with `NULL` for
   flat shapes; `renderer_run_layer(&r, run)` and `renderer_layer_vertices(&r, RENDER_LAYER_UI)` (`render/layer.h`)
   for which layer a HUD went to. An interface made of the pieces (`ui/ui.h`) is tested without drawing at all: a
   tick's pass (`ui_begin(&ui, NULL, &in, dt)`) with a `UiInput` filled by hand, then the state the pieces changed.
4. To test several things, call `renderer_begin_collect` again, or `renderer_begin_frame(&r)`, which empties the
   batch. The engine's own example is `tests/test_render3d.c`.

**A screen changed, and proven unchanged for everyone else** (`tests/screen_test.h`). The engine's screens became
tables of parts ([screens and HUD](05-screens-and-hud.md)) without a vertex moving in a game that names no hook, and
the method that proved it is kept for the next change to a screen's drawing:
1. *A recorder first.* Before the screen's code is touched, its test opens the state on a zeroed, unattended `App`,
   sets the menus' clock and the selection for a few fixed cases, draws into a collecting renderer and prints, for
   each case, the vertex count, the run count and eight weighted sums of the vertices' numbers (run the test with
   `PERDIA_SCREEN_RECORD=1` to print the lines to paste). The sums are compared with a tolerance, not rounded and
   hashed: a rounded number that lies on a rounding boundary rounds one way under one machine's maths library and
   the other way under the next (it happened, with a sine), while a sum moves by far less than the tolerance. The
   lines for the starter are the test's recorded table.
2. *A reference, bit for bit.* The old draw function is copied into the test word for word (its file-level names
   given a prefix, nothing else) and compared with the state's draw: the same vertices, BIT FOR BIT. While the code
   is still the old code, this proves the copy. The reference is machine-independent (both sides run on the machine
   that tests) and is the stricter proof; the recorded numbers tie it to what was on the screen before.
3. *Then the change.* The test passes when the new draw gives the reference's vertices bit for bit, in every game
   the test is built with (`<id>.title`, `<id>.screens_menus`, `<id>.screens_pages` run once a game), and the
   recorded numbers where there are any. The references are kept as they were written: they are not brought up to
   date with the engine.

For a table the tests also check that it IS one (`st_table_checks`): the state holds the default table unless the
game's hook changed it; moved as a whole, every part is drawn that much further on, so no place is still written
into a drawing function; an own part given half its box somewhere else is drawn inside that box; and the pointer's
rows are where the menu's rows are drawn. A game with a `GAME_SCREEN_LAYOUT` hook is checked the same way through
these tests when it is built with the engine: its title's table still has a menu and stays inside the picture, and
its GAME part draws. Look at the result with the Debug scenes above.

**Measure the game** (`core/bench.h`). `PERDIA_BENCH=1 ./<exe>` (best with a Release build) runs a list of scenes
fullscreen with vsync off and logs what a frame costs in each: frame time with percentiles, update, draw, submit, peak
vertices and draw runs. With no list of its own a game gets its title, its demo and the demo with each picture option.
For its own heaviest moments, name two functions in `game/game_info.h`: `GAME_BENCH_SCENES` returns a table of
`BenchScene` (a name; the title, or a mode, a difficulty and a wave to skip to; glow off, CRT, vectors, 1080p), and
`GAME_BENCH_FRAME(world, scene, seconds)` is called every frame to keep a scene heavy (a boss held in
its last phase, the particle pool kept full). `PERDIA_BENCH_SECONDS=2` shortens it;
`PERDIA_BENCH_WINDOW=1` keeps it in a window. Like a snapshot run it reads no input and saves nothing.

**Is it the CPU or the GPU?** Each scene's report has a line for that:
```
BENCH |   cpu 8.04 ms a frame | swapchain wait avg 0.01 max 0.02 ms (0 % of the frame) | gpu still busy at 0 % of frames ready | bound by: the CPU
BENCH |   depth pass: vertices 106257 / 262144, dropped 0
```
`cpu` is what the CPU worked on (update + draw + submit, less its waits). `swapchain wait` is the CPU idle, waiting
for the GPU (or, with vsync on, the display) to free an image; "gpu still busy" counts frames the CPU had ready while
the GPU still drew an earlier one (a fence on every frame). A wait of a fifth of the frame or more is "the GPU" (or "the
display (vsync on)"), under a twentieth "the CPU", in between "both". SDL3's GPU API has no timestamp queries, so the
GPU's own time in milliseconds needs a second run with `PERDIA_BENCH_GPU=1` too: the CPU then waits for each frame's
fence right after submitting it, and the line reads `gpu ~2.91 ms avg, max 4.90 (submit to done; CPU and GPU
serialised)`, compared with `cpu` for the verdict. That run's fps is lower (the two no longer overlap): read the fps
from the first run. `depth pass` shows only for a scene drawn with the lit depth pass (`depth3_end` reports its
count, capacity and dropped vertices through `renderer_report_pass`); a pass of its own does the same to appear.
`culling` shows with a lit pass too: the mesh copies and ground blocks a frame, and how many went into the main pass and
the shadow maps (`render3d/depth3d_cull.h`, `renderer_report_cull`).

**Which pass takes the time?** `PERDIA_BENCH_PARTS=1` measures each scene whole and then once without each part, and adds
`where the time goes (gpu ms a frame): whole 2.90 | shadow maps 0.80 | meshes 0.41 | ground 0.60 | streamed 0.02 | 3D pass
2.10 | bloom 0.30 | culling saves 0.52`: each part's cost is the whole frame less the run without it. Run it with
`PERDIA_BENCH_GPU=1` for the GPU's own milliseconds (with no timestamp queries, this is how the GPU's time is split), and with
`PERDIA_BENCH_SECONDS` shorter, since each scene runs eight times. `PERDIA_BENCH_SKIP=shadow,bloom` (any of `shadow`,
`meshes`, `terrain`, `stream`, `cull`, `depth`, `bloom`) leaves parts out of a whole run by hand; `lampcache` draws every lamp tile every frame (no cache). The picture is then
not the game's: for measuring only.

**Memory: the GPU ledger, churn and leaks** (`render/gpu_ledger.h`, `core/heapcount.h`). Every GPU object the engine
makes (buffers, textures, transfer buffers, samplers, pipelines, compute pipelines, shaders) goes through a wrapper (`gpu_create_buffer`,
`gpu_release_buffer`...) that writes it in a ledger with a short tag (`depth3.mesh`, `terrain.height`, `postfx.target`).
A game with a pass of its own makes its objects the same way, with tags of its own. Each scene's report ends with:
```
BENCH |   gpu memory: 140.1 MB in 12 buffers / 14 textures / 4 transfer (37.6 MB), peak 140.1 MB | gpu objects created a frame: avg 0.00 max 0 (0 frames) | heap allocations a frame: avg 0.00 max 0
```
`gpu memory` is what is alive (the bytes each object asked for). **Created a frame** must be 0 in a steady scene: a
GPU object made every frame (usually a transfer buffer for an upload) is churn. Send per-frame data through a buffer kept
for it, mapped with SDL's cycle flag: the renderer's and the depth pass's vertex buffers do, and `render/gpu_staging.h`
does it for uploads (`depth3_terrain_upload` of a rectangle a frame makes nothing). **Heap allocations a frame** counts
every `SDL_malloc`, `SDL_calloc` and `SDL_realloc` (SDL's own too: `SDL_qsort` allocates, so the engine sorts with
`core/sort.h`); it should be 0 as well. **At shutdown** anything still in the ledger is logged by tag
(`GPU LEAK | depth3.mesh  1 alive, 0.19 MB (1 buffer)`); a Debug build and every unattended run (`--check`, the benchmark,
a snapshot run) then exits with code 3, so a forgotten `depth3_mesh_release` cannot slip by. An overlay reads the same
numbers: `gpu_ledger_live_bytes()`, `gpu_ledger_totals(&t)` (live counts by kind), `gpu_ledger_format` for one line.

**Soak: does anything grow?** `PERDIA_BENCH=1 PERDIA_BENCH_SOAK=3 ./<exe>` (a Release build: ASan's quarantine grows a Debug
build's memory on purpose) plays the first game scene of the benchmark's list for three minutes and logs every 30 s
(`PERDIA_BENCH_SOAK_EVERY=10` changes it):
```
SOAK |   1:00 | gpu 140.1 MB in 45 objects, 0 made | rss 50.6 MB | heap 2774 blocks, 0.00 allocs a frame (max 0) | frame p50 0.31 p99 5.21 ms | vram 4.75 GB (all programs)
SOAK: STABLE | gpu +0.00 MB, +0 objects; rss +0.0 MB; heap +0 blocks; gpu objects made in 0 of 1203342 steady frames (0 objects)
```
`rss` is the process's resident memory, `heap` the SDL heap blocks alive, `vram` the card's use as the AMD or Intel
driver reports it (every program's: a cross-check). The verdict compares the first sample with the least of the last
third: **GROWING** names the number that grew (GPU over 1 MB or 8 objects, RSS over 32 MB, heap over 1000 blocks), and
a verdict of **CHURNING** means GPU objects were made in more than 1 % of the frames after the first sample; either ends
the program with exit code 4. Run a soak after any change to what is made or uploaded each frame.

**Budgets: a test fails when a scene costs more** (`core/budget.h`, `tools/budgets.cfg`, `tools/budget.py`). A budget file
names scenes (a lab, a game's view) and the most each may cost; a test per scene plays it and compares. The run is
`PERDIA_BUDGET=<ticks>` beside the variables that pick the scene (a Debug or `PERDIA_MEDIA` build, as for a snapshot run):
a hidden, unattended run with a fixed clock (one game tick a frame), 60 frames of warm-up, then `<ticks>` measured frames,
and one line a number, `BUDGET <part> <value>`: `vertices` and `runs` (the 2D batch's draw runs, its draw calls), the lit
pass's `pass_vertices`, `pass_instances` and `lights`, `heap_allocs` (the most in one frame), `gpu_bytes`, `gpu_peak_bytes` and
`gpu.<owner>` (the GPU ledger's live bytes by tag), and the times `frame_ms_avg`, `frame_ms_p95` and `gpu_ms_avg`. Counts and bytes
are the same on every run (a scene that streams its world on worker threads, as the forest lab does, is not: leave it out).
The file's sections: `[scenes]` (`scene <name> <program> <variables>`), `[counts]` (`<scene> <part> <limit>`) and `[times]`
(the same, under `machine = <name>`).
- **Reading a failure.** `ctest -R budget --output-on-failure` prints each crossed limit as `<scene> <part> <measured> <limit>`:
  the part is the thing that grew (`gpu.depth3.mesh` is the lit pass's mesh buffer; `runs` the draw calls; a `gpu.` owner the file
  does not list is new memory, shown with limit 0). The tests are `<game>.budget.<scene>` (quick tier) and
  `<game>.budget_time.<scene>` (slow).
- **Times are judged on the reference machine only:** when `PERDIA_BUDGET_MACHINE` equals the machine name in `[times]`
  (the Ryzen 9 9950X and Radeon RX 7900 XT of [HARDWARE](../HARDWARE.md)); anywhere else they are printed and the test is
  skipped. Counts and bytes are always judged. A machine with no GPU skips every budget test.
- **Recording is a person's decision, never automatic:** `tools/budget.py record build` writes each scene's measured counts
  plus the headroom (`headroom = 15`, percent, or `--headroom`) into the file; `PERDIA_BUDGET_MACHINE=<name>
  tools/budget.py record build --times` does the times, on a quiet machine. Read the diff of the file: a limit that rose is the
  change's cost, and it is accepted by committing it. A new scene is a `scene` line, then `record build <scene>`.
- **The scenes always run hidden:** `tools/budget.py` sets `PERDIA_HIDDEN=1` for each run (`check` and `record`) whatever the caller's environment says, because a shown window has the display's size and the GPU byte counts follow the picture size.
- Lit-pass draw calls are not counted one by one; the pass reports instances, vertices and lights, and those are the budget.

**Picture checks: a test fails when a view no longer looks as approved** (`core/picture_check.h`, `core/png_read.h`,
`tests/picture_run.c`, the approved pictures in `tests/approved/`). A game's `game.cmake` sets `PERDIA_GAME_PICTURES` (a views
file) and optionally `PERDIA_GAME_APPROVED`; the test `<id>.pictures` (labels `slow` and `pictures`) renders each view as a
steady snapshot run at 960 x 540, reduces it to 192 x 108 and compares it with `<approved>/<GPU backend>/<view>.png`, tile by
tile on a 16 x 9 grid, by structure, light and colour under a tolerance, so a shifted edge or driver noise passes and a lost
shadow, a missing object or a wrong colour fails.
- **Reading a failure.** `ctest -R pictures --output-on-failure` names each view that changed, its worst tiles (column, row and
  which of the three measures crossed its limit) and the difference picture, `<name>_difference.png` in the test's output
  folder: three panels side by side, the approved picture, the fresh one with the changed tiles outlined in red, and the
  difference itself (bright where they differ). Look at it: the change is either a bug to fix or the new right look.
- **Approving is a person's decision, never automatic:** after looking at the fresh picture, `PERDIA_APPROVE=<view> ctest -R
  pictures` (`PERDIA_APPROVE=all` for every view) writes it as the new approved picture; commit the PNG. A failure never
  approves by itself.
- **Limits:** a backend with no approved set (Metal, today) skips the test; a missing picture in a set that exists fails; the
  tolerance was tuned on one GPU, and an object smaller than about 10 pixels at 960 x 540 can pass unnoticed.

## Playtests: an agent plays, and a report says what happened
Decided 2026-12-19. A test checks what its author thought of; a playtest lets an agent play the game and reports what
happened: whether a goal was met and when, how the player died, where it got stuck and why. A game offers playtests through
the optional hook `GAME_PLAYTEST` in `game/game_info.h`, a function returning a static `PlaytestGame` (`core/playtest.h`):
its **levels** (a name and the setup that starts it), its **goals** (a name and a predicate on the World, with an optional
place for the stuck check to measure the walk to), its **agents** and a readout of the World for the report. Copy
`halls/game/playtest.c`: halls offers the levels `halls` and `courtyard`, the goals `exit`, `key`, `clear` and `survive`, and
the agent `seeker` (`systems/seeker3d.h`, a first-person agent that walks a map of its own to the goal and shoots what the
game says; it sees only a `Seeker3Sees` the game fills). The engine adds the agents `random` and `idle`, and `bot`.
```sh
./perdia_halls --playtest --list                                            # levels, goals and agents
./perdia_halls --playtest --level halls --goal exit --agent seeker --seeds 5 --out /tmp/pt
./perdia_halls --replay /tmp/pt/exit-seeker-2.tape                          # again, headless, with the report
./perdia_halls --playtest --level halls --goal exit --agent seeker --dumps --out /tmp/pt   # also each run's last World
```
No window opens and no sound plays. With `--dumps` each run also writes its World and the decisions noted up to the tick it ended
(goal met, failed, game over, out of time) into `<out>/<run>-end/` (see "Dumps and why", below). A run writes `<goal>-<agent>-<seed>.txt`, `.json` and `.tape` beside a `summary.txt`.
A **tape** (`input/tape_file.h`) is the run's inputs as a file with a readable head; `--replay` refuses a tape that does not
fit the program (another game, version, tuning, tick shape or description of the World: the head's `world` line) and says why, because a different version may play the same
but nothing says it does. Exit codes: 0 done (a replay: the same World), 1 a replay that ended in another World, 2 usage,
3 files, 4 a tape refused. `PERDIA_TAPE=<file>` records the runs played in the window and `PERDIA_REPLAY=<file>` plays one
back there (a tape that cannot be read exits 3 and a refused one 4, as `--replay` does).
The report is written from a watch that reads the World and its events, never the agent, so a replayed tape gives the same
report byte for byte. Limits: a game's seed may reach little (halls varies hardly at all by seed), "hits" is an
approximation, and a tape cannot see what `GAME_READ_STATS`, `GAME_FRAME_INPUT` or `GAME_DEV_KEYS` change outside the
`Input`. The smoke tests are `halls.playtest`, `halls.playtest_command` and `halls.replay_command` (slow), and the lab's
check (PLAYTEST).

## Dumps and why: what is the World, and why did that happen
Decided 2026-12-19. A game **describes its World once**, in a table beside its structs (`core/describe.h`: `DESC_FIELD`,
`DESC_ENUM`, `DESC_STRUCT`, `DESC_SLOTS`; copy `halls/game/world_desc.c`), and names it with the optional hook
`GAME_WORLD_DESC` in `game/game_info.h`. Two checks keep the table true: `desc_check` (a test of the game's own, as
`halls.describe`) holds it to the struct's layout, and `tools/check_describe.py` (`engine.describe_names`) compares the
field names it gives with the ones the struct declares, so a field added and not described fails a test. Pointers and
unions are skipped, padding is never read, and a part set up at the start or rebuilt from other fields is marked
(`DESC_SETUP`, `DESC_CACHE`). The engine's own parts (bodies, doors, pickups, lamps, walkers, the path map) describe
themselves in `systems/describe3d.c`.
```sh
./perdia_halls --dump /tmp/run --at 600,1200                  # headless: world-600.txt, .json, why-600.txt, and the same for 1200
./perdia_halls --dump /tmp/run --at 1200 --part walkers.items[3]   # one part or slot (--all: free slots, set-up parts, caches)
./perdia_halls --why mind 3 1200                              # why walker 3 is in the state it is in at tick 1200
./perdia_halls --diff /tmp/run/world-600.txt /tmp/run/world-1200.txt   # path: old -> new; exit 0 the same, 1 different
./perdia_halls --ticks 1200                                   # the print only
```
A dump is text, one line a field (`walkers.items[3].state = WALKER3_DEAD`: enums by name, floats printed so that they read
back to the same bits) and a flat JSON file of the same paths. No window opens; the bot plays every player from the attract
mode's setup (`--seed S`). In a Debug window run `PERDIA_DUMP=DIR PERDIA_DUMP_AT=T1,T2` writes the same files. Exit codes:
0 done, 1 a diff that differs, 2 a word not understood, 3 a file not written or read, 4 the game describes no World.

**The print.** `dump_hash` folds every live field, a float by its bits, never free slots, caches, padding or pointers, and
`players_print` (the print of tapes, `--replay`, playtests and the headless runs) folds it when the game has the hook: two runs
that end in the same print ended in the same World, field by field. A tape stores the key of the description, so a tape made
with another one is refused (exit 4) rather than compared with a print that folds other fields.

**Why.** `core/why.h` holds a ring of notes outside the World (nothing reads it, so a run with notes has the same print):
each is a tick, a rule, who, the choice, the reason and three numbers, and one decision repeated raises a count instead of a
new note. The walkers note every change of mind and every way not found; a game's own rules call `why_note` with a static
`WhyRule`. The ring is written out only at the dump ticks, so `--why` about an old tick can miss a note written over. The
tests are `halls.describe`, `<game>.world_open` and `engine.describe_names`, and the WORLD OPEN lab shows both.

## The MCP server: an agent's tools for the same programs
Decided 2026-12-19. `tools/perdia_mcp.py` (with `tools/perdia_mcp_server/`, Python's standard library only) is a Model Context
Protocol server over stdio. A project's `.mcp.json` starts it, in the engine's repository and in a game or viewer made by
`tools/new_game.py` (an older game copies `tools/new_game/mcp.json.in`, replacing `@ENGINE_DIR@`). A client asks a person once
before it trusts a project's server. `python3 tools/perdia_mcp.py --help` lists every tool with an example call and answer;
`python3 tests/check_mcp_server.py call <tool> '<json>'` makes one call by hand.

It drives the programs a person runs, and each answer begins with the exact command line it ran, so nothing an agent does is
hidden:

| Tool | Runs |
|---|---|
| `build`, `test` | `cmake --build`; `tools/check.sh <build> quick` or `full`, or `-R`, `-E`, `-L`: the summary line, then failing lines |
| `list` | programs, labs (from the `LAB_DEFINE` lines), playtest levels, goals and agents, scenes, budgets, pictures, tests |
| `snapshot` | a hidden, steady run with `PERDIA_SNAP`: pictures of a scene or lab at seconds or ticks, with `hud`, `view`, `env`, or of a moment of a tape (`replay=`) |
| `dump`, `why`, `dump_diff` | `--dump`, `--why`, `--diff` (see "Dumps and why") |
| `playtest`, `replay` | `--playtest` with level, goal and agent checked against `--playtest --list`; `--replay` of a tape |
| `picture_check`, `budget_check` | `perdia_picture_check` on the views file; `tools/budget.py check` for a scene |

How it runs them: no shell, so a name or a path is never a command; names are checked against what the repository lists, paths
must lie inside the repository, and every file a tool writes goes under `<build>/mcp/`. A program runs hidden and silent
(`PERDIA_HIDDEN=1`, `SDL_AUDIO_DRIVER=dummy`) with every `PERDIA_` variable of the caller's dropped, so a shell's
`PERDIA_APPROVE` never reaches it; a game's own variables go through the `env` argument. Each tool has a time limit (build
and test 1800 s, playtest and replay 600 s, snapshot 240 s, picture check 900 s); at the limit, or on cancellation, the whole
process group is ended. One GPU run goes at a time. Pictures come back at 480 px on the long side unless `longest` says
otherwise. **No tool approves a picture or records a budget:** the answer says how a person does it.

The tests are `engine.mcp_server` (quick: the protocol's two openings, errors, refused arguments, every tool against a fake game
repository, time-out, cancellation and the clean environment), `engine.mcp_server_halls` (slow: list, dump, why, diff, a playtest
and its replay on halls) and `engine.mcp_server_snapshot` (slow, pictures: a hidden snapshot of a lab). Hosts are not programs
of the server: `build` and `test` cover them, `snapshot` does not. `budget_check` in a game's own repository needs that game's
`tools/budgets.cfg`.

## Test tiers, and a quiet check
Decided 2026-12-04: the tests that take over a second, or only check documents or generated files, carry the ctest label
`slow`. `ctest -LE slow` is the **quick** tier, for while a change is being written; `ctest` is the **full** tier, run
once when the change is finished. A game lists its own slow tests in `game.cmake` (optional, default none):
```cmake
set(PERDIA_GAME_TESTS rules levels saves)
set(PERDIA_GAME_SLOW_TESTS levels saves)   # the bot plays the campaign; the file tests write and read many files
```
`tools/check.sh <build> [quick|full] [ctest arguments]` builds, runs ctest on every core and prints only the build's
warnings and errors, each failing test with its first lines of output, and one line (`check: 152 tests, 0 failed, build
0.0s, tests 4.2s`); exit code 0 or 1. From a game's repository: `../perdia-engine/tools/check.sh build quick`.
`CMakePresets.json` has the same two as test presets (`ctest --preset quick`). With ccache installed the build uses
it (`-DPERDIA_CCACHE=OFF` stops that).

## Done means
1. `cmake --build build` prints no warning (GCC; Clang too for anything non-trivial).
2. `ctest --test-dir build --output-on-failure` passes (`PERDIA_TESTS`: in a game's repository its own tests; in the
   engine's build the engine's tests too; `full`, before a release, everything).
3. `cmake --build build --target tidy` prints no warning. It reads every `.c` under your `game/` (subfolders too) with
   the engine's `.clang-tidy`, or with your repository's own if it has one, and the engine's tests too, and your game's `tests/*.c` when
   `game.cmake` has `set(PERDIA_GAME_TIDY_TESTS ON)` (a game made from the starter has it): a check the next lines rely on, usually a pointer they read through, is a `REQUIRE(cond)`,
   which counts the failure and leaves the test function, not a `CHECK`, which goes on (and would read through `NULL`).
   For a change to the engine itself: `tools/check_games.sh <build> <before>` passes, once, at the end, with `<before>` a
   run on the old code: the engine's tests, the examples and the starter (as it is and as a generated game), in one
   build. `PERDIA_CHECK_GAMES="/path/a;/path/b"` adds games from outside the repository; the replay fingerprints of
   those with a replay tool are compared with `<before>`'s.
4. The game ran under the sanitizers (a Debug build has them on) with the bot playing, and the frames were looked at;
   it quit with exit code 0 (no GPU object left alive). A change to what is made or uploaded every frame: a soak run
   says STABLE.
5. No `.c` or `.h` file over 800 lines (a test file: 1200), no function in `src/` or a game's `game/` over 80 (the `sizes` test).
6. Every file starts with a comment saying its job; comments explain ownership and lifetimes for a reader learning C.
7. The documents are up to date: this guide (its chapters in `docs/guide/`), `ARCHITECTURE.md` and `CHANGELOG.md` when the engine gains something, `TECH_DEBT.md`
   for a shortcut, `HANDOVER.md` for where the work stands; at a milestone, `README.md` with fresh pictures of the games and what
   is new.
