# When the engine needs something new, and moving to a newer engine

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For every kind of game: what to do when a game needs something the
engine does not have (it goes into the engine, for every game), and how a game moves to a newer engine.

## When the engine needs something new
Functionality another game could use belongs in `src/`, not in one game's folder. Keep it free of any game's words; make it a pure
function of its arguments where it can be (the game passes its own numbers); give it a test in `tests/` that needs no game; add it
to `ARCHITECTURE.md` and to the recipes in this guide (a chapter of [the contents](../MAKING_A_GAME.md)). Try it in its
lab (below, "An engine feature's lab") and in the example game that needs it (`halls/`).

**Put each new file in one part.** Name it in one of the `PERDIA_ENGINE_PART_` lists in `CMakeLists.txt` (core, 2d, 3d or fps:
ARCHITECTURE.md, "Parts"); it may include only the headers of the parts its own needs, and `engine.parts`
(`tools/check_parts.py`) fails otherwise. When it does, move the code, not the rule: a function both sides need goes
down into core (as the sky's star hash went to `core/hash.h`), or a header-only file that needs nothing above core is
listed in core where it lies (as `render3d/math3d.h` is, for `physics/wrap.h`). The part is the list's, not the folder's,
so no include changes and no game notices.

**Keep it away from the game's headers where it can be.** A file that includes no game header, directly or through
another engine header (`core/tuning.h`, `core/app.h` and `states/state.h` are the usual way in), is compiled once for
every game (`perdia_shared`, sorted by `tools/engine_split.py` when CMake configures); one that does is compiled again
for each game. A new test goes in `PERDIA_ENGINE_TESTS`, and also in `PERDIA_ENGINE_TESTS_PER_GAME` only when it reads a game's
own lists, hooks or data (its actions, craft, achievements, a World it plays); the rest run once.

**Describe a struct a World holds.** A new engine struct that a game's World keeps (a body, a lamp, a pickup: anything
`GAME_WORLD_DESC` reaches) is described in the same branch: a table of its fields in `systems/describe3d.c` or one of its
neighbours (`core/describe.h`: `DESC_FIELD`, `DESC_STRUCT`, `DESC_SLOTS`, ...), whose `DESC_TYPE` the World's own description
names. A field added to a struct that is already described goes into its table too. `engine.describe_names`
(`tools/check_describe.py`) compares each table's names with the fields the struct declares, in order, and fails for a field
added and not described (as for `Depth3Lamp.shadow` when it was added); a pointer or a union is a `DESC_SKIP` with its reason,
and a field set up at the start or rebuilt from others is marked `DESC_SETUP` or `DESC_CACHE`. The recipe for a game's own
World is [testing](08-testing.md), "Dumps and why".

**The contract may change; keep no shim.** When what a game supplies or what the engine calls should change, change it and
delete the old way (no old function names, no flags that keep old behaviour). In the same branch: a "Must" entry in
[CHANGELOG.md](../../CHANGELOG.md) saying exactly what a game has to change,
and the examples, the starter and the labs changed to match. Other games catch up when they are
next worked on.

## An engine feature's lab
Every new engine feature comes with a lab (decided 2026-12-01, PLAN.md): a small world of its own in `labs/`, the
program `perdia_labs`, where the feature can be seen, played and tested without a game. One program holds every lab;
Tab (or Page Down, or the pad's RB) goes to the next, Page Up to the one before, L opens a list to pick from. A lab
is ONE file, with one macro line at its end, and nothing else to edit, so labs made on many branches at once merge easily:

1. `labs/game/lab_<name>.c`, copied from `lab_hello.c` (the template, commented as such) with `hello` and `Hello`
   renamed. It holds the lab's state struct (fixed size, arrays with `active` flags, no pointer it owns; the framework
   gives it a zeroed block of its arena before the start) and the four functions, static:
   ```c
   static void lab_<name>_start(Lab<Name> *s, Uint64 seed);
   static void lab_<name>_update(Lab<Name> *s, const LabTick *t);   /* t->in, t->dt, t->time, t->events, t->rng */
   static void lab_<name>_draw(const Lab<Name> *s, Renderer *r, float alpha, float time);
   static void lab_<name>_bot(const Lab<Name> *s, Input *in, Uint64 tick);
   ```
   Start and update are pure: they read the `LabTick` (`labs/game/lab_tick.h`: the input, the step, the lab's clock,
   an event queue, a generator) and change the state, nothing else (no SDL clock, no drawing, no environment). A
   sound is an event: `lab_emit(t, EVT_LAB_PING, value, x)` (the labs' own `LAB_CHANGED`, `LAB_PING`, `LAB_BOOM`, or
   any engine event); `EVT_LAB_SOUND` plays the sound its value names (an `SfxId`; the labs' own sounds are in
   `labs/game/sfx.def`). Draw only reads, in the 1920 x 1080 screen's units or through a 3D view of its own. The bot sets
   the controls a player of the lab would (`in->down[ACTION_FIRE]`, `in->axis[AXIS_MOVE_X]`...). The controls every
   lab may read: FIRE, ALT, the MOVE and LOOK axes, and `Input`'s pointer place, wheel (both ways) and pinch. A lab's
   own numbers are named constants at the top of its `.c` file.
2. The macro, last in the file (`labs/game/lab.h`): the name, the state's type, the title, one line about it, the
   group and the self-check (or `NULL`):
   ```c
   LAB_DEFINE(hello, LabHello, "HELLO", "THE LABS THEMSELVES: A 2D SHAPE AND A 3D CUBE", "core", lab_hello_check);
   ```
   The words in the vector font's characters only (printable ASCII). The group is one of `PERDIA_LAB_GROUPS` in
   `labs/game.cmake` (`core`, `ui`, `input`, `save`, `sound`, `2d`, `lit`, `flight`, `world`): it heads the lab in the
   list, and `ctest -R labs.<group>` tests its labs alone. `labs/game.cmake` finds `game/lab_*.c` with a glob and
   writes the table of labs (HELLO first, the others alphabetical): no list, enum or union to edit. The state lives in
   the framework's arena (`LAB_STATE_BYTES`); a state too big for it stops the build with a message to raise it.
3. Optional: checks of its own, as a function in the same file (`lab_<name>_check`, as `lab_hello_check`, named in
   the macro). It plays the lab with `run_lab`, draws it with `draw_lab` and counts failures with `CHECK`
   (`labs/game/labs_run.h`); the group's test calls it after the checks every lab gets. Or checks in the engine's own
   test of the feature. Every lab is covered without them: its group's test starts the lab, plays it ten seconds with
   its bot, plays it again from the same seed and compares the two states byte for byte, and draws a frame into a
   collecting renderer that must not overflow.

**A lab that draws through the lit pass** (`render3d/depth3d.h`: depth-buffered lit triangles, retained meshes,
shadows) asks for the labs' ONE shared `Depth3` in its draw (`labs/game/labs_gpu.h`); the program makes it the first
time a frame with a GPU asks, hands it back with the engine's look and culling on every call (what one lab changes
never shows in the next), and releases it in its GPU shutdown hook (`labs_gpu_shutdown`, `GAME_GPU_SHUTDOWN`). The
3D goes first, the lab's 2D text after `depth3_end` (the 3D picture covers the screen):
```c
Depth3 *d = lab_depth3(r);                    /* NULL with no GPU: the labs tests draw into a collecting renderer */
if (d != NULL && depth3_begin(d, r)) {
    /* depth3_polygon, depth3_mesh_draw ... */
    depth3_end(d, r, &scene);
}
font_draw_text(r, "...", ...);               /* the HUD, on top */
```
GPU objects of the lab's own (meshes, shared indices, a terrain) are drawing state: file-scope `static`s of its `.c`
file, never in its state struct, made the first time `lab_depth3` gives a pass. They borrow the pass's device, so they
go first: when the lab makes them it hands a function that releases them (and clears its "made" flag) to
`lab_gpu_on_release`, and `labs_gpu_shutdown` calls each such function, the last registered first, before it shuts the
pass down. Without a GPU the lab still draws its 2D part, so its group's test covers it; its 3D can be checked in a test of
its own on a collecting pass (`depth3_begin_collect`), as `lab_mesh_refill_check` does. MESH REFILL
(`labs/game/lab_mesh_refill.c`) is the worked example: a pool of refilled meshes drawn through shared indices.

**A lab with an interface, a baked file, or something to release when it is left.** A lab whose feature is read or
acted on through the interface's pieces (`ui/ui.h`) keeps a `Ui` in its state (its renderer pointer is NULL between
passes, so the state still owns no pointer) and writes its pieces as one function called from the update (the
tick's pass, with `ui_input_from_actions(&in, t->in)`) and from the draw (the frame's pass). The draw is handed the
state as `const` and must leave its bytes as they were, so the frame's pass runs on locals that are thrown away: a
copy of the `Ui` and a copy of the one small struct the acting pieces may change, the function of pieces reading the
rest of the state as `const` (`ui/ui.h`, "STATE THE DRAW MUST NOT WRITE"). `lab_ui.c` is the template;
`lab_ui_screen.c`, the one with pins and a screen, copies its whole state, which also lets it move the copy to
where the world is between two ticks. What a lab draws in an interface layer
(`renderer_set_layer`, or the pieces in the clean style) is left out of a snapshot run's frames unless the run says
`PERDIA_SNAP_HUD=ui` (or `all`); the labs' own header strip is in the scene and is always there. A text file a lab
shows or parses is baked into the program: a `<file> <C name>` pair in `PERDIA_GAME_BAKE_TEXT` in `labs/game.cmake`
and `#include "baked/<C name>.h"` (BAKE TEXT; UI SCREEN's three styles). A lab that owns something outside its
state that is not a GPU object (worker threads, a job queue) hands a function that releases it to `lab_on_leave`
(`labs/game/lab.h`): it is called when another lab is opened, when this one is started again and at the program's
end (JOBS and PLANET 3D).

Look at it alone (a Debug build; `PERDIA_LAB` opens the lab and keeps the demo on it, `PERDIA_LAB=list` shows the list):
```sh
cmake -S . -B build-labs -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPERDIA_GAMES=labs
cmake --build build-labs && ctest --test-dir build-labs --output-on-failure
cd build-labs/labs && PERDIA_SCENE=bot PERDIA_LAB=<name> PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=2,6 ./perdia_labs
cd build-labs/labs && PERDIA_SCENE=bot PERDIA_LAB=ui_screen PERDIA_SNAP_HUD=ui PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=2,6 ./perdia_labs   # with the interface's layer
```

## A program that is not a game: a host
The engine files that depend on no game are a library, `perdia` (engine 0.52): the renderer and its layers, both
fonts, the interface's pieces, the lit pass, `render3d`, physics, the job queue, the generators. A viewer, an
exporter or a test bench links it and no game, with one line of CMake in the engine's `CMakeLists.txt` (or in a
project that includes the engine with `add_subdirectory`):
<!-- from: CMakeLists.txt -->
```cmake
    perdia_add_host(perdia_view FOLDER view SHADERS INCLUDES view gen
                  SOURCES view/main.c view/view_camera.c view/view_planet.c view/view_export.c view/view_hud.c view/view_tour.c
                          gen/gen_planet.c)
```
The program lands in `<build>/<FOLDER>/`. `SHADERS` copies the engine's compiled shaders beside it, for a host that
draws; a headless tool leaves it out. `SHADER_SOURCES <file>...` compiles the host's OWN GLSL shaders (`.vert`, `.frag`,
`.comp`; read from the calling folder) into the same `<build>/<FOLDER>/shaders/` as `<name>.spv` (and `.msl` on
macOS), where `shader_load` and `gpu_compute_load` find them by that name; a name starting `engine_`, or one of the
engine's, is refused.

**A host in a project of its own.** A project outside this repository pulls the engine in with `add_subdirectory` and
builds no game: it sets `PERDIA_GAMES` to an empty list before including it, then calls `perdia_add_host`. The engine's
own hosts and tests are not made, and the library is built only for the hosts that link it.
`tests/data/outside_host/` is a whole one (the `engine.outside_host` test, slow tier, configures and builds it):
```cmake
cmake_minimum_required(VERSION 3.26)
project(my_host C)
set(PERDIA_GAMES "" CACHE STRING "No game: this project is a host")
add_subdirectory(../perdia-engine perdia-engine)
perdia_add_host(my_host FOLDER my_host SHADERS SOURCES main.c SHADER_SOURCES shaders/my_step.comp)
```

**Compute shaders** (`render/gpu_compute.h`): a `GpuCompute` is made from a compiled `.comp` file with the counts of what
it binds (`GpuComputeDesc`: samplers, read-only and read-write storage textures and buffers, uniform buffers, the
group's size); `gpu_compute_dispatch(renderer_frame_commands(r), ...)` runs it in a pass of its own on the frame's
command buffer, in the draw, before anything that reads its results draws (before `depth3_begin`; the 2D batch
records its passes at the end of the frame); with no GPU it returns false and does nothing, so the same draw runs in
the tests. `gpu_compute_texture_2d` / `_3d` make textures compute shaders write and any shader samples (a 2D one
drawn as a sprite through `gpu_compute_texture_sprite`), `gpu_compute_buffer` a storage buffer; all made and released
through the GPU ledger. The COMPUTE lab (`labs/game/lab_compute.c`) and `tests/data/outside_host/main.c` are the
worked examples. A windowed host runs on `core/host.h` instead of the arcade App: `host_init(&host, &desc)` opens the window
and the GPU and makes the 2D `Renderer`; `host_run(&host, &callbacks, ctx)` is the fixed-step loop, calling the
host's `update(ctx, host, dt)` once for every tick due and its `draw(ctx, host, alpha)` once a frame, between
`renderer_begin_frame` and `renderer_end_frame`; `host_shutdown` releases the host's GPU objects through its
`gpu_shutdown` callback, then the renderer, the device and the window. Input is raw and per tick (`HostInput`:
`host_key`, `host_pressed`, `host_button`, the mouse in logical pixels, its motion and the wheel): no actions, no
bindings, no gamepad. No menus, saves, scores, tuning file or game lists come with it. What a host shows over its
picture is made of the interface's pieces ([screens and HUD](05-screens-and-hud.md)), filled from the raw input by
`ui_input_from_host`.

**A host's options.** A host gets the options screen a person expects of a game or a simulator from the library:
`core/host_settings.h` keeps a `HostSettings` (fullscreen, vsync ON / OFF / MAILBOX, the monitor, the scene at most
1080p, bloom, a quality preset LOW to ULTRA, large text, reduced flashing) as `settings.cfg` in the program's own
folder (`SDL_GetPrefPath(org, app)`, or under `PERDIA_SAVE_DIR/<org>/<app>/`: the variable is a home folder), and `host_settings_apply` puts it into force: the
window (fullscreen, the monitor; never in an unattended run), the swapchain's present mode, the renderer's bloom,
1080p cap and `RenderStyle`, the mixer's volumes and narration (below), and the `Ui`'s access options.
`ui/ui_settings.h` gives four ready-made pages for a `UiScreen` (DISPLAY, GRAPHICS, SOUND, ACCESS) whose words are a `UiSettingsWords` table (NULL: the engine's English set; a
host may hand its own). The quality is the lit pass's: `depth3_scene_quality(&scene, settings.quality)` before
`depth3_end` (HIGH is the engine's look; LOW a smaller shadow map and cube map and less ground detail; ULTRA bigger
maps). The whole of it in a host (the HOST SETTINGS lab shows the pages over a lit scene):
```c
static const char ORG[] = "my-org", APP[] = "my-host";   /* the program's own folder */
static const UiScreenPage PAGES[] = { { "DISPLAY", ui_settings_display_page },
                                      { "GRAPHICS", ui_settings_graphics_page },
                                      { "ACCESS", ui_settings_access_page } };
typedef struct My { Ui ui; UiScreen options; HostSettings settings; } My;

static void my_pieces(My *m, Host *h)        /* both passes: h NULL in the frame's */
{
    const UiScreenDesc desc = { .title = "OPTIONS", .pages = PAGES, .page_count = 3 };
    UiSettingsPages pages = { .settings = &m->settings, .words = NULL };   /* NULL: English */
    ui_screen(&m->options, &m->ui, &desc, &pages);
    if (pages.changed && h != NULL) {         /* only a tick's pass changes anything */
        host_settings_apply(h, &m->settings, &m->ui);
        host_settings_save(&m->settings, ORG, APP);
    }
}

static void my_update(void *ctx, Host *h, float dt)
{
    My *m = ctx;
    if (host_pressed(&h->input, SDL_SCANCODE_ESCAPE) && !ui_screen_is_open(&m->options)) ui_screen_open(&m->options, -1);
    UiInput in;
    ui_input_from_host(&in, &h->input, false);
    ui_begin(&m->ui, NULL, &in, dt);
    my_pieces(m, h);
    ui_end(&m->ui);
}

static void my_draw(void *ctx, Host *h, float alpha)
{
    My *m = ctx;
    Depth3Scene scene;
    depth3_scene_default(&scene);             /* ... the host's own scene ... */
    depth3_scene_quality(&scene, m->settings.quality);
    /* ... depth3_begin, the world, depth3_end(d, &h->renderer, &scene) ... */
    ui_begin(&m->ui, &h->renderer, NULL, 0.0f);
    my_pieces(m, NULL);
    ui_end(&m->ui);
    (void)alpha;
}

int main(int argc, char **argv)
{
    static Host host;
    static My my;
    host_settings_load(&my.settings, ORG, APP);   /* the defaults when there is no file yet */
    HostDesc desc = { .title = "My host" };       /* and --frames / --snap from argv */
    host_settings_desc(&my.settings, &desc);      /* the monitor, and fullscreen unless unattended */
    if (!host_init(&host, &desc)) return 1;
    ui_init(&my.ui, NULL);
    host_settings_apply(&host, &my.settings, &my.ui);   /* vsync, bloom, 1080p, the access options */
    const HostCallbacks cb = { .update = my_update, .draw = my_draw };
    host_run(&host, &cb, &my);
    host_shutdown(&host, &cb, &my);
    return 0;
}
```
Escape opens the screen here, and the screen's own back (Esc too) shuts it: a screen ignores the back of the very
press that opened it, and the check that it is shut keeps an Escape that shuts it from opening it again. `host_settings_apply` changes only what
differs from the Host's window state, so it may be called on every change; call it from the update, never the draw.

**A host's sound.** `HostDesc.audio = true` opens a mixer into `host.audio` (`audio/host_audio.h`); with no sound
device, and in every unattended run, it is off and each call below is safe and does nothing, so a host never asks first.
`host_audio_voice_play(&h->audio, "voice/intro.ogg")` speaks one Ogg Vorbis clip (decoded on a worker thread, so no
frame waits for it; a new clip replaces the one speaking with a short fade; false and silence when the file is not
there, or narration is switched off); `host_audio_voice_stop`, `_pause`, `_playing`, `_position` and `_length` do the
rest. While the voice speaks everything else is lowered and comes back after (the duck: `host_audio_set_duck` to change
it). Sounds are mono samples handed over or loaded once (`host_audio_sound_add`, `host_audio_sound_load`) and played by
number (`host_audio_sound_play`). Sound made as the program runs comes from a LIVE SOURCE: `host_audio_live_add(&h->audio,
pull, ctx, gain)` registers a callback the mixer pulls mono samples from **on the audio thread** (quick, no allocation,
no log; what it shares with the update is an `SDL_AtomicInt` or a number written whole; the header has the rules). The
volumes (master, narration, sounds, music) and narration on / off are `HostSettings`, put into force by `host_settings_apply`
and changed on the SOUND page. Music is a fourth channel: `host_audio_music_play(&h->audio, &track, fade)` takes a `MixerTrack` (`audio/mixer.h`: an Ogg Vorbis file streamed as it plays, samples in memory, or a generator such as `music_synth.h`'s loop of notes, with loop points in the source's frames and an optional layer), crossfades to it over `fade` seconds, and `host_audio_music_stop`, `_pause`, `_playing` and `_paused` do the rest; the music is ducked while the voice speaks. Its level is `HostSettings.volume_music` (the MUSIC VOLUME slider), the fifth argument of `host_audio_set_volumes`. A host plays at most three copies of one sound started within 50 ms. The HOST AUDIO lab plays a clip over a live tone and a chime; the MUSIC lab crossfades two generated tracks.

**The host kit** (0.136): the pieces a host's world is made of, each tested linked with `perdia` alone (no game) and each
with a lab. The cameras: `orbitcam3_tick` turns an `OrbitCam3` from a `HostInput` (a drag, the arrow keys, the wheel) over
RIGHT-HANDED axes (x right, y up, z towards the eye), and `BallCam3` (`render3d/ballcam3d.h`) flies over a ball in the
ball's radii by pose, with flights between poses and the eye never under the surface; for a planet in metres use
`planet_cam3d.h`. Names in the world: `ui/ui_names.h` takes the places and ranks of what to name, picks which names fit
the picture, and a name may be a button (`ui_pin` is the piece for a single pin). Fast movers: `smear3d.h` draws a body
that moves many of its widths a frame as a streak of points, into a point buffer; `material3d.h` bakes ten materials and
`materials3_load` loads them as the lit pass's surfaces 1 to 10 (a program that uses them loads no surface set of its
own); `glow3d.h` has the shared point, ball and rod meshes (one pass a program; released with the GPU). Sound:
`audio/tone_note.h` is a live source for `host_audio_live_add`: a `TonePlayer` plays the `ToneNote` the update hands it
each tick (pure tones with strikes, fades and glides, no lock). Narration: `narration_name.h` names a clip's file from
its text (the FNV-1a hash), `transcript.h` reads its timed words and finds a phrase among them (cues), `voice_pace.h`
puts a breath after each sentence. The clips themselves are made offline by `tools/narration_bake.py`: it reads a
program's list of texts (`--program`), makes each clip with the speech model (on this machine or a remote worker),
judges it and writes the Ogg files, the transcripts and a manifest under `--root`, in `--group`s. The labs: NAMES,
SMEARS, ORBIT CAMERA, BALL CAMERA, MATERIALS, TONES, NARRATION.

`HostDesc.frames` makes a run unattended (that many frames, an unfocusable window) and `snap_path` saves one of them
as a `.bmp`. `rec_path` records a run of frames as `<rec_path>_00000.bmp` and on, on a FIXED clock: every frame is
exactly 1 / `rec_fps` seconds of ticks whatever it took to draw and write, so a recording is the same on every run
and a slow machine records as smoothly as a fast one. `capture_layers` says which of the interface's layers a saved
frame takes (none by default: the world alone). Limits, on purpose: vsync unless the host asks otherwise
(`host_set_vsync`, or its saved options above), no frame-rate cap, and the picture's
logical size is the renderer's 1920 x 1080. A host that writes a mesh uses `systems/gltf_write.h`, a streaming
writer of glTF 2.0 binary files (`gltf_begin` with the counts, `gltf_vertices` and `gltf_indices` in pieces,
`gltf_end`; a temporary file renamed when complete; the same calls give the same bytes). The two hosts here are
the worked examples: `gen/` (`perdia_gen`, headless: a seeded planet to a `.glb` file) and `view/` (`perdia_view`: the
same planet live, with tours and the recorder). Test `engine.host` runs the host runtime's input and clock with no
window, linked with the library alone.

## Moving a game to a newer engine
1. Read [CHANGELOG.md](../../CHANGELOG.md) from the game's `PERDIA_GAME_NEEDS_ENGINE` up to the engine's version, and do each "Must".
2. Build; run the game's tests; let the bot play a snapshot run and look at the frames.
3. Set `PERDIA_GAME_NEEDS_ENGINE` to the new version (the engine it needs; an older engine is refused). The "May" entries are what
   the game can now use.
