# The rules, the lists and the numbers

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For every kind of game; [the cookbook for every kind](cookbook-shared.md)
is the short route with code to copy. Recipes for what every game has: its tuned numbers, events, sounds, stats, achievements, score, craft, missions and
its own files.

**The engine's numbers.** Where the engine's menus and screens put things, the difficulty rows and the like are listed in
`src/core/tuning_engine_list.h` with defaults in `src/core/tuning_engine.cfg`. A game needs no line for them. To change one for a game,
write `name = value` in that game's `data/tuning.cfg` (a game's own file may name any engine number). The engine's
difficulty rows are the five every game has (lives, respawn time, score multiplier, the wave curve's two numbers); a game's
own per-level numbers are rows in its own list, read through a struct of its own.

**The engine's words.** Its screens say WAVE and CRAFT unless `game/game_info.h` defines `GAME_WORD_WAVE`, `GAME_WORD_WAVES` and
`GAME_WORD_CRAFT` (a game of rooms: ROOM, ROOMS, HERO); every other word they print is a `GAME_WORD_*` too
([screens and HUD](05-screens-and-hud.md), "The screens' words, rows and kind"). The modes' names and their one-line descriptions are `game/modes.def`.

**A bigger game: its own sounds, music and big pictures.** All optional. `game/sfx.def` adds sounds to the synth, each a design
written as data (`GAME_SFX`), a `GAME_SFX_REDESIGN` line gives one of the ENGINE's sounds (the menus') a new design the same
way, and `#define GAME_SFX_SET "<folder>"` replaces any of them with a WAV file of the game's
own ([the cookbook](cookbook-shared.md#the-interfaces-sounds-a-set-of-your-own)); `game/music.def` lists the music tracks; `GAME_ART_STREAMED` lines in `game/art.def` are images too
big to keep loaded, which the engine streams in when the game's `GAME_ART_WANTED` hook asks for them. A hook is a function of
the game's own, named by a `#define` in `game/game_info.h`; ARCHITECTURE.md lists them all.

**A game in its own repository.** Give it the same folders (`game/`, `data/`, `tests/`, `game.cmake`) and a `CMakeLists.txt` of a
few lines that sets `PERDIA_GAMES` to its own folder and calls `add_subdirectory(<the engine's folder> engine)`: the game then builds
from its own folder (`cmake -S . -B build`), its programs land in `build/engine/<id>/`, and `ctest` runs
its own tests (`-DPERDIA_TESTS=full` adds the engine's, built with the game, as a release does). Or build it from the engine: `-DPERDIA_GAMES=/path/to/the/game`. In `game.cmake`, `PERDIA_GAME_DIR` is the game's folder;
`PERDIA_GAME_GENERATED`, `PERDIA_GAME_ASSET_FOLDERS`, `PERDIA_GAME_DEFINITIONS` and `PERDIA_GAME_TOOLS` add its own build steps, asset
folders, definitions and command-line tools; `PERDIA_GAME_SHADERS` its own GLSL shaders (the recipe "A GPU pass of your own" in [3D recipes](07-3d-recipes.md)); `PERDIA_GAME_SLOW_TESTS` names the tests of `PERDIA_GAME_TESTS` that take over a second (they get the ctest label `slow`; [testing](08-testing.md), "Test tiers"); `PERDIA_GAME_TIDY_TESTS ON` lets clang-tidy read its tests too ([testing](08-testing.md), "Done means"); `PERDIA_GAME_TEST_SOURCES` lists helper files linked into every one of its tests
(a level file loaded once, "get to the first boss"). The engine's `tests/test_common.h`
already gives every test `CHECK`, `REQUIRE`, `start_game`, `fake_input`, `run_ticks` and `saw_event`: name a game's helpers something else,
and do not name a game test `systems`, `achievements`, `physics`, `render3d`, `run`, `helpers`, `parts`, `names` or any other name in
`PERDIA_ENGINE_TESTS` (CMakeLists.txt: the engine's own; those that read a game's lists run for every game, the rest with the first game built). Those tests are built with the game's headers, so the
engine names its types after their module (`GroundBody`, `AudioVoice`): a game is free to call its own things `Body`,
`Voice`, `Player`, `Shot`. It still owns the names that ARE its modules' (`Camera`, `Particle`, `Shape`, `Block`, `Menu`,
`Input`, `Vertex`...: docs/reference/ lists every one), which a game leaves alone.
The engine's tests also assume none of a game's actions (they use the engine's, such as `ACTION_CONFIRM`),
except where `PERDIA_DEFAULT_ACTIONS` says the game uses the default list.

**A tuned number.** Add `TF(name, min, max, "what it means")` (or `TI` for a whole number) to `game/tuning_list.h` and
`name = value` to `data/tuning.cfg`. The build stops if one is missing or out of range. Read it as `tune.name`. In a Debug build
F7 re-reads the file while playing. **A list near the 800-line limit** is split into parts: move sections into
`game/tuning_list_<part>.h` files (the same lines, no `#pragma once`) and leave `#include "game/tuning_list_<part>.h"` lines in
`game/tuning_list.h`; the bake and the compiler read them in place.

**An event.** Add `GAME_EVENT(THING_HAPPENED, "thing_happened")` to `game/events.def`; emit it from the rules with the world's
`emit` helper. Its `value` is yours to define: say what it means in the comment.

**A sound for it.** Add `GAME_EVENT_SOUND(THING_HAPPENED, POP, 0.9f)` to `game/sounds.def`. The sounds available are in
`src/audio/sfx.h`, plus the game's own (`game/sfx.def`, above). The engine's ten events have their rows in the engine; a
game that wants another sound for one of them (its own shot) picks it in its `GAME_SOUND_FOR_EVENT` hook.

**A sound struck twice, or a layer that starts late.** A design's layer (`src/audio/sfx_internal.h`) has two fields for
it: `.delay` (seconds of silence before the layer starts; the sound lasts until its last layer ends) and `.restrike`
(with `.steps` above 1, every note gets the whole envelope again: its attack, then its decay over the note's length). A
two-tone door chime is two layers, the second delayed; a bell rung three times is one layer of three restruck steps;
an echo is a layer repeated later, quieter and duller. Both default to off, so every other design sounds as it did.
The labs' SYNTH lab plays and draws three such sounds beside the same sounds without the fields
(`labs/game/sfx.def`, `labs/game/lab_synth.c`):
```c
GAME_SFX(DOOR_CHIME, "door_chime", { .layer_count = 2, .layers = {
    { .wave = WAVE_TRIANGLE, .freq_start = 659, .freq_end = 659, .duration = 0.9f,
      .attack = 0.004f, .decay_power = 1.8f, .volume = 0.42f, .filter_start = 1.0f, .filter_end = 1.0f },
    { .wave = WAVE_TRIANGLE, .freq_start = 523, .freq_end = 523, .duration = 1.1f,
      .attack = 0.004f, .decay_power = 1.8f, .volume = 0.42f, .filter_start = 1.0f, .filter_end = 1.0f,
      .delay = 0.32f } } })   /* "dong", struck 0.32 s after "ding" */
```
To see a sound's shape without hearing it, `sfx_render(id, rate, buffer, capacity)` (`src/audio/sfx.h`) renders it into
a buffer of the caller's, allocating nothing.

**Score, extra lives and a combo** (`systems/run.h`). Keep `score`, `lives` and `next_extra_life` as ints in the World
and embed a `RunCombo combo`; `run_combo_reset(&w->combo)` in `world_start`. The engine keeps the rules and returns what
changed; the game emits its own events, so each carries its own snapshot:
```c
if (run_combo_hit(&w->combo, tune.combo_window, tune.combo_max)) emit(w, EVT_COMBO_CHANGED, w->combo.level, x);
const int gained = run_points(points * w->combo.level, difficulty_profile(w->difficulty)->score_multiplier);
if (gained > 0) {
    w->score += gained;
    emit(w, EVT_SCORE_CHANGED, gained, x);
    for (int due = run_lives_due(w->score, &w->next_extra_life, tune.extra_life_every); due > 0; due--)
        if (run_life_won(&w->lives, tune.lives_max)) emit(w, EVT_EXTRA_LIFE, 0, x);   /* one event per life */
}
```
Each tick: `if (run_combo_tick(&w->combo, dt)) emit(... 1 ...)`; a life lost: `if (run_combo_break(&w->combo)) emit(... 1 ...)`.
A game's own twist stays in the game: a longer window from an upgrade is just another `window`; a second multiplier is
rounded the same way, `(int)((float)points * a * b + 0.5f)`; a combo by kill counts uses `run_combo_hit_table`. The
contract's small rules have helpers too: `run_speed_percent` in `world_set_speed`, `run_cheat_switch` in the cheats and
`input_autofire(in, ACTION_FIRE, false)` in `world_apply_autofire` (`true`: pressed every tick, for a gun that fires per press).

**A lifetime stat.** Add `GAME_STAT(THINGS, "things", "THINGS DONE", STAT_ADD, THING_HAPPENED, 1)` to `game/stats.def`. It shows on
the stats page and is saved.

**An achievement.** Add a section to `data/achievements.txt` naming the event, a count and optional filters (the file's header lists
them). No code.

**An enemy kind.** Add it to the game's enemy enum, give it its numbers in the tuning list, move it in the enemies' update, draw it
in `world_draw.c`, and test it by placing one with the game's spawn function (see `halls/tests/test_halls.c`).

**Timed effects** (`systems/effects.h`). A shield for 20 seconds, haste, a filter: give each kind a number of your own
(an enum below `EFFECTS_MAX`, 8), keep an `Effects` in the World, `effects_start(&fx, id, seconds)` when it is picked up (a running one is
refilled to the full time, not added to; `effects_at_least` never shortens one), and `effects_tick(&fx, dt, ended, max)` once a tick: it
counts every effect down and writes the numbers that ran out, so the game emits its "worn off" events. The rules ask
`effects_on(&fx, id)`; the HUD's meter is `effects_left(&fx, id) / duration`. What an effect DOES stays in the game's rules.
The lab `effects` shows it.

**Collected weapons** (`systems/rack.h`). `rack_init(&rack, count, max_level, fallback)`, mark the slot that never
runs out (`rack.unlimited[0] = true`), set each `capacity`, then `rack_add` from crates, `rack_upgrade`,
`rack_cycle(&rack, +1)` on NEXT, and `rack_spend` on each trigger pull (true: it ran out, the fallback is in hand).

**Keeping score.** A game with high-score tables names two functions in `game/game_info.h`:
`#define GAME_SCORE_RUN my_score_run` takes `(const World *w, ScoreEntry *entry)` when a run ends, fills the entry's
`score`, `wave`, `ship` and `mark` and returns whether the run may enter the tables (no cheat, full speed, not the demo);
`#define GAME_SCORE_BEST my_score_best` takes `(World *w, int best)` at every start, the table's best for the HUD. A
game without `GAME_SCORE_RUN` keeps no score: no HIGH SCORES row, no hi-score line, no name entry, and its World needs
no score fields at all (`world_score_run` in `halls/game/world.c` is the form with one).

**Marked scores** (0.18). One table for every way of playing, with a note on the runs played with help: the entry's
`mark`, set by `GAME_SCORE_RUN`, a number 0..99 (0: none), stored with the entry (`ScoreEntry.mark`, the fifth number of its
line in scores.cfg; older files read as 0). `#define GAME_SCORE_MARK_WORD my_score_mark_word` takes a mark and returns
the word the high-score table prints, smaller, after the craft's name (or NULL for none). A game that marks runs played with
an assist option makes the mark the most helpful option used at any tick of the run, so switching back to the plain
option for the end does not clear it.

**A craft opened by an achievement.** The engine opens a craft when an event earns it (`ship_unlocked_by`, remembered in
the save file). A game that would rather say "the achievement `first_boss` opens this one" names a function in
`game/game_info.h` (`#define GAME_SHIP_ACHIEVEMENT my_ship_achievement`) taking the craft's number and returning the
achievement's id, or NULL for none: the craft is open from the moment that achievement is unlocked, and
`ship_unlocked_by` can simply return false. A game with its own craft table does it.

**A campaign** (engine 0.17). Add a fourth line to `game/modes.def`, `GAME_MODE(CAMPAIGN, "CAMPAIGN", "...")`: the
launch screen offers it, it has its own score tables, and `World.mode` is `MODE_CAMPAIGN`. The missions are the game's
(a list such as `game/missions.def`, a briefing drawn by its `world_draw`, the goals judged in its `world_update`).
To remember which missions are won, emit an event when one is (its value can carry the mission's number and score)
and count it with RECORDS: `game/stats.def` lines whose label is `""` (`STAT_BEST` keeps the best), saved in
`stats.cfg` but never shown. Name a function in `game/game_info.h` (`#define GAME_READ_STATS my_read_stats`, taking
`(struct World *w, const struct Stats *stats)`): the engine calls it after `world_start` in every played game, and it
copies the records into the World. A cheated run emits nothing that counts, so a cheat opens nothing.

**A text file of your own** (`systems/lineparse.h`: levels, waves, rooms). `lineparse_init(&lp, error, sizeof error)`;
`while (!lp.failed && lineparse_next_line(&lp, &at, line, sizeof line, &too_long))`, then cut the line with
`lineparse_word` and lists with `lineparse_item`, read numbers with `lineparse_whole` / `lineparse_decimal` and words
with `lineparse_key`, and report with `return lineparse_fail(&lp, "...", ...)`: the error reads "line 12: ...". The
grammar is yours.

**A text file baked into the program** (scripts, levels, dialogue read by the World's rules). List it in `game.cmake`, a
file and a C name a pair, the file relative to the game's folder:
```cmake
set(PERDIA_GAME_BAKE_TEXT
        data/script/act1.txt story_act1_text
)
```
The build (`perdia_bake_text` in the engine's `CMakeLists.txt`, running `tools/bake_text.cmake`: CMake alone, no other
tool) writes `baked/story_act1_text.h` and `.c` into the game's build folder, and runs again whenever the file changes.
`#include "baked/story_act1_text.h"` gives `const char story_act1_text[]`, the file's bytes and a `'\0'` (an ordinary C
string), and `const size_t story_act1_text_size`, its bytes without the `'\0'`. The program never opens the file, so
the World stays a pure function of its inputs and a test reads the very text the game plays, as with the tuning. Any
byte comes through (quotes, backslashes, CR LF, UTF-8): the bytes are written as an array of numbers, not a `"..."`
literal, so no escaping is needed and no compiler's limit on a literal's length applies (`engine.bake_text` bakes a file
past 64 KB). A 0 byte in the file would end the C string early: read it with `_size` then. Parse it in place with
`systems/lineparse.h` (above). Shown in the labs' BAKE TEXT lab (`labs/game/lab_bake_text.c`). A target of the game's
own (a tool) takes one too: `perdia_bake_text(<target> <file> <C name>)` adds the files and the include folder to it.

**Small shared helpers: use them instead of writing your own.** Each is one include; all are pure functions or plain data,
with nothing to set up or free.
- *A repeatable "random" number for looks-only things* (where a star sits, a firefly's speed): `hash_01(i, channel)`, 0..1
  (`core/hash.h`; `parallax_hash01` is the same). The same header has `hash_mix_u32` / `hash_mix01` (one 32-bit
  number in) and the grid hash `hash_lattice01(seed, salt, i, j)`.
- *Smooth noise on a grid that wraps* (a height map, where forests grow): `noise_wrap_fractal(seed, octaves, base_period,
  roughness, size, i, j)` for land, `noise_wrap(seed, salt, period, size, i, j)` for one layer (`core/noise.h`; `size` a
  power of two).
- *Smooth noise in 3D, in doubles* (a planet's ground, clouds, anything sampled at points in space; engine 0.45):
  `noise3d(seed, x, y, z)` (-1..1, hills and hollows about one unit across: scale the point first to choose their
  size), `noise3d_fbm(seed, x, y, z, octaves, lacunarity, gain)` (octaves added, -1..1: land, roughness) and
  `noise3d_ridged` (each octave folded into a crest, 0..1: mountain ridges) (`core/noise3d.h`). Pure functions of the
  seed and the point, the same on every machine. A generator for a globe asks at a direction times the radius, so
  the surface has no seam and no pinch at the poles. The NOISE 3D lab shows a slice moving through the field.
- *Work a frame cannot afford, on worker threads* (building meshes, terrain, paths; engine 0.46): a `Jobs` queue
  (`core/jobs.h`), one fixed struct the game owns (a static), `jobs_init(&q, workers, "name")` once and
  `jobs_shutdown(&q)` at the end. `jobs_add(&q, fn, data)` puts a function and the caller's data in one of 64 slots
  (-1: full) for up to 8 workers; `jobs_state(&q, slot)` says when it is DONE, the caller reads the result through
  its own `data` and calls `jobs_release`; `jobs_cancel` takes a waiting job back, `jobs_wait` sleeps until nothing
  is waiting or running. One thread, the owner, calls the queue. Threads finish in an order nobody can predict, so
  the queue must decide nothing the WORLD can see: either add the jobs, `jobs_wait`, and take the results in slot
  order, or use jobs only for work whose result does not depend on when it arrives (a mesh to draw). A job reads
  only its own data, never a shared counter or a clock. With 0 workers every job runs inside `jobs_add`, in order:
  tests and headless runs use that, and see the same world as with 8. The JOBS lab builds a field in row jobs,
  the same with 0, 2, 4 or 8 workers.
- *Easing:* `smoothstepf(t)` (an S-curve, 0..1 in, 0..1 out: clamp first), `approachf(from, to, step)`, and
  `x += (target - x) * ease_share(rate, dt)` for something that follows and catches up (`core/math.h`).
- *A world that wraps round* (`physics/wrap.h`): `wrap_floor` to put a place back inside, `wrap_once` for a mover and its
  last place, `wrap_delta_round` for the short way from a to b, `wrap_near_round_xz` for the copy of a thing nearest the
  camera (draw and aim at that one), `wrap_int_pow2` / `wrap_int_delta_pow2` for grid cells. A game moving its own copies
  in picks the function with ITS formula (the header lists them), so its numbers stay the same.
- *Circles of straight pieces* (`render/neon.h`): `neon_ring` (and `neon_ring_plain`, not brightened), `neon_ngon` (a
  hexagon, a turning star), `neon_arc` (a timer ring that drains from the top), `neon_dome` (a half or whole blast).
  `color_lerp(a, b, t)` blends two colours (`render/color.h`).
- *The large HUD:* draw HUD text at `hud_size(r, size, tune.hud_large_scale)`; a piece that should grow away from an edge
  goes to `hud_grow(v, edge, hud_size_scale(r, tune.hud_large_scale))` (`ui/hud.h`).
- *A bar for a share* (health, fuel, a boss): a `HudBarStyle` (fill, optional box under it, optional frame, an optional low
  colour that blinks, steady with REDUCE FLASHING) and `hud_bar(r, at, width, height, share, time, &style)` (`ui/hud.h`;
  a game's shield and boost).
- *Slots of specials the player cycles through and uses:* `inventory_setup(&inv, 3, true)` (three slots, the first caught
  in hand), `inventory_cycle(&inv, +1 or -1)`, `inventory_selected_item`, `inventory_remove_selected`, and
  `inventory_set_capacity` for an upgrade (`ui/inventory.h`). Without `keep_in_hand` the hand is empty (-1) until chosen.

**The craft, and what the engine reads of them** (`game/ship.h`, optional: a game with no craft to choose leaves
it out and the engine's default, `src/defaults/game/ship.h`, one unnamed craft drawn as nothing, takes its place; with
`GAME_FRONT_NO_LAUNCH` the engine fills no `GameSetup.ship` or `cheat_ship`). The launch screen offers the craft of the game's
`ShipType` list (`SHIP_COUNT` of them, the first always open). The engine reads `ship_def(type)`'s `name`, `about`,
`unlock_text` and `color`, and, for the launch screen's line of numbers, `speed`, `shot_speed` and `extra_shots`
unless the game writes its own lines with `GAME_LAUNCH_LINES` (docs/guide/05-screens-and-hud.md); it calls `ship_unlocked_by` with every event and
`ship_draw` on the menus. The save file keeps the craft earned by POSITION (engine 0.28): `ship_2_unlocked`,
`ship_3_unlocked` and so on, so the craft's names are the game's own and `SHIP_FAST` / `SHIP_HEAVY` are no longer
needed (a game that has them keeps them; they change nothing). A save written before 0.28 has `ship_fast_unlocked` and
`ship_heavy_unlocked`: they are no longer read (the craft are earned again).

**How long a save file may grow.** `save.cfg` holds the engine's settings (about 25 lines), one line for each craft
after the first, the controls' version, five lines for each action (two keys, two pad buttons, a mouse button) and one
for each of the game's settings. A line is at most 64 bytes, so a game with 20 actions writes about 3 KB.
`SAVE_TEXT_MAX` (`systems/save.h`) is the most `save_format` can write for the game's own lists, worked out when it is
compiled: the engine's writer and its tests use a buffer that big, so a game may add actions freely (and a test of a
game's own that formats a save should do the same: `static char text[SAVE_TEXT_MAX];`).

**Streamed pictures by what is on screen.** A game with `GAME_ART_STREAMED` pictures names `GAME_ART_WANTED_ON` in
`game/game_info.h` (`int my_art_wanted(const World *w, const ScreenView *view, ArtId *want, int max)`) and is told each
frame what the screens show (`states/state.h`): `game_shown` (play or the demo is drawn, under the pause menu too),
`game_waiting` (a game is on the stack even when covered: paused under SETTINGS or the name entry), `backdrop_shown` (the
menus' backdrop is drawn), `title_loop_shown` (the title's picture is drawn), and the `top`, `bottom` and `shown` screens.
Every picture left out of the list is let go, so keep a wave's background while `game_waiting`, not only while
`game_shown`: otherwise opening SETTINGS from the pause menu drops it and it loads again on the way back.
```c
int my_art_wanted(const World *w, const ScreenView *view, ArtId *want, int max)
{
    int n = 0;
    if (view->game_waiting && n < max) want[n++] = art_background(w->wave);   /* kept under SETTINGS too */
    if (view->backdrop_shown && n < max) want[n++] = ART_MENU_SKY;
    return n;
}
```
The older `GAME_ART_WANTED(world, in_menus, ...)` still works (`in_menus` is `title_loop_shown`); a game names one of the two.

**A one-time step at start-up.** `GAME_STARTED_UP` names `void my_started_up(const char *save_folder, bool writable)`, called once by
`app_init` after the window opens and before the engine reads `save.cfg`, `scores.cfg`, `stats.cfg` and
`achievements.cfg`. `save_folder` is the game's pref folder, ending in `/` (borrowed for the call), and `writable` says the
game may write there. In an unattended run (a snapshot, a benchmark, `--check`: no player file is written) it is NULL and
false, or when SDL has no folder NULL; one exception: an unattended run given a throwaway profile (`PERDIA_SAVE_DIR`, a home folder: saves go in `<dir>/<org>/<app>/`; see
`systems/kvfile.h`) is handed that profile's folder with `writable` false, so a game can read the saves a test put there (to
picture its title with a CONTINUE row) and still write nothing. This is where a game
brings over files from an older version of itself: the saves of the folder it used before it was renamed, or old best
scores turned into `scores.cfg` lines. Files written there are read as the game's own a moment later. Copy, never move:
a player who goes back to the old version keeps its files.

**Sound at a point in the world.** `GAME_AUDIO_SCENE` names `bool my_audio_scene(const World *w, struct AudioScene *out)` (declare
`struct AudioScene;` first), called once a fixed tick before the tick's events play. It fills the scene (`audio/audio3d.h`, zeroed
first): the listener (position, forward, up, near and far distances: the camera), an optional occluder (`bool (*)(user, from, to)`:
is a wall between?) and the level's reverb zones, and returns true; false (no camera now) leaves world sounds centred. An event
placed with `.place = EVENT_PLACE_WORLD, .at = point` is then faded with distance, panned from its bearing, muffled behind a wall
and sent to the room's reverb; one with `.place = EVENT_PLACE_SCREEN, .screen_x = x` pans by the screen. With no hook every sound
is heard centred. Halls: `halls_audio_scene`; lab SOUND 3D.

**Files between ticks.** `GAME_BETWEEN_TICKS` names `void my_between_ticks(World *w)`, called by the play screen and the attract demo after
the World's ticks of every App tick (a drawn frame or not: `GAME_FRAME_INPUT` is only called when a frame is drawn, and is
named for the mouse). It is where a game writes the file its rules asked for (the World only sets a flag: a save wanted),
so a save is written at a steady point. No rules here: the World's tick is over.

**Leaving play.** `GAME_PLAY_LEFT` names `void my_play_left(World *w, GamePlayLeft why)` (`states/play_back.h`), called once per
play when play ends, so the last state is kept before the World is thrown away: with `GAME_PLAY_LEFT_TITLE` when the player goes
back to the title (the pause menu's QUIT TO TITLE, the game-over screen's menu key), and with `GAME_PLAY_LEFT_QUIT` when the program
closes with play (or its pause menu) on screen: the window closed, a signal, or the game's own `app_quit`. A game that wrote
its save in `GAME_BETWEEN_TICKS` on leaving names this hook as well. Lab: the labs count its calls (`labs_play_left`).

**The Daily run's day.** The Daily's date (`app_today`) is UTC's by default, so the run turns over for everyone at the
same moment and the screens say `UTC` beside the date. A game that shipped with local days writes
`#define GAME_DAILY_LOCAL_DAY 1` in `game/game_info.h`: the day is then the player's own date, and the screens print the
date alone. `game_mode_daily_date(time, local)` (`core/game_mode.h`) is the conversion, for a test of the game's own.

**Save slots: a story's progress** (`systems/slots.h`). `systems/save.h` keeps the player's settings; a game's
progress (flags, counters, choices, the act, scene and checkpoint, the time played) goes in save slots. The World keeps
a `SlotData` (or fills one when it reaches a checkpoint): `slot_data_clear(&d, GAME_PROGRESS_VERSION)`, then
`slot_data_set(&d, "door_open", 1)`, `slot_data_add(&d, "coins", 1)`, `slot_data_get(&d, "coins", 0)` and
`slot_data_set_text(d.label, sizeof d.label, "1.3 THE WARNING")` (the label's words; the scene and the checkpoint are ids, set with `slot_data_set_id`); `d.play_time` is the World's count of seconds. The files
are the hooks' business, never the World's: in `GAME_STARTED_UP(folder)` call `save_slots_init(&g_slots, folder, "story",
1, 3, GAME_PROGRESS_VERSION)` (the first slot's number, how many: the files are `story_1.cfg` to `story_3.cfg`) and `save_slots_scan(&g_slots)` (folder is NULL in an unattended run: nothing is then read or
written; follow it with `save_slots_set_writable(&g_slots, writable)`, the hook's own `writable`, so that a folder handed to read only is never written or deleted from); between frames, `d.saved_at` set from the clock (`SDL_GetCurrentTime`), `save_slots_save(&g_slots, slot, &d)`
(atomic) and `save_slots_load(&g_slots, slot, &d)`, which returns `SLOT_OK`, `SLOT_EMPTY`, `SLOT_DAMAGED` or `SLOT_TOO_NEW`
(and changes `d` only on `SLOT_OK`). The slot list reads `g_slots.summary[i]` (status, label, act, scene, `slot_time_text`
of the play time); Continue is `save_slots_continue(&g_slots, accept, user)` (the number of the newest sound slot `accept` says yes to, NULL for any, or -1;
`save_slots_summary_keys` puts two of the game's own values, a difficulty or a "finished" mark, into each summary for such a filter).
Words that are not numbers (an item's name) are saved with `slot_data_set_str(&d, "item.3.name", "POWER CELL")` and read with
`slot_data_get_str`. The screen to choose a slot on is the engine's (`ui/slot_list.h`): the title's NEW GAME or LOAD row answers
`FRONT_ROUTE_SLOTS`, `GAME_SLOTS_OPEN(action, list)` fills its rows (`slot_list_row` from each summary, then the game's own lines)
and `GAME_SLOTS_CHOSEN(action, number, overwrite, setup)` says how play starts; the lab `slot_list` shows it. Values are saved by name,
so names may be added or reordered freely; raise the game's version when a name changes meaning and move old names on
after a load (`d.version` says which it was). The lab `save_slots` shows it with the text kept in memory.

**Snapshots: checkpoints and saving mid-level** (`systems/snapshot.h`). Slots keep a story's progress by name; a
snapshot keeps the WORLD as it is, for a checkpoint (a death goes back to it) and for a save in the middle of a level
(Continue picks up where the player stopped). Register the World's plain data (arrays and structs with no pointer in
them) by name, in a set built on the stack for each call: `snap_set_begin(&set, GAME_WORLD_VERSION, key)` (`key`:
`snap_key(level_name, len)`, chained with `snap_key_add` over the level's text, so another level or an edited one is
refused), then `snap_set_add(&set, "enemies", w->enemies, sizeof w->enemies)` for each block. A checkpoint is
`len = snap_encode(&set, w->checkpoint, sizeof w->checkpoint)` into a buffer of `snap_set_bound(&set)` bytes (a static
array in the World: no malloc) and, on a death, `snap_decode(&set, w->checkpoint, len) == SNAP_OK`. A mid-level save is
the same bytes in a file, written from the hook between frames (never the World): `snap_save_file(path, bytes, len)` (atomic;
NULL path in an unattended run does nothing) and `snap_load_file(path, buf, cap)` then `snap_decode`. Decoding is
all or nothing: on `SNAP_DAMAGED`, `SNAP_TOO_NEW` or `SNAP_MISMATCH` (another key, or a block added, removed,
renamed or resized) no block byte has changed, so start the level from its beginning. Raise `GAME_WORLD_VERSION` when
the bytes keep their size but change meaning. A mostly empty pool costs little (zero runs), and the bytes are this
build's layout, not for another kind of machine. A pool filled from the front gives its LIVE size:
`snap_set_add_live(&set, "shots", w->shots, sizeof w->shots, (size_t)w->shot_count * sizeof w->shots[0])` writes
only the slots in use, the bound counts only those (so the buffer follows what the world holds), and a decode puts
them back and zeros the rest. A walking map saves its search state alone the same way (`nav3d_search_add`, in
[walkers and their way](3d-walkers-nav.md)), and is built again from the level. The lab `snapshot` shows it.

**Dialogue, choices and cut-scenes as text** (`systems/script.h`). Write the scenes in the script format
([docs/script_format.md](../script_format.md)): `say`, `choose` / `opt`, `wait`, `set` / `add`, `if` / `else` /
`endif`, `label` / `goto`, `goal`, `checkpoint`, `end`. List the game's own verbs (walk, face, a sound, an objective)
as a `static const ScriptVerb VERBS[]` with the shape of their arguments (`{ "walk", "actor mark", false }`), in the
order of an enum of the game's. Parse once into a static `Script` (about 150 KB): `script_parse(&script, text, VERBS,
VERB_COUNT, &err)`; a mistake is `err.message`, "line 12: ...". Keep a `ScriptRun` and an `int flags[SCRIPT_MAX_NAMES]`
in the World; `script_run_start(&w->run, &script, script_find_scene(&script, "1.3"))`, then each tick
`script_run_update(&w->run, &script, w->flags, SCRIPT_MAX_NAMES, &in, dt)` with a `ScriptInput` (`advance`, `choice`,
`done`), and carry out `w->run.cmds[]`: `cmd.verb` is the enum, `script_arg_name` / `_text` / `_value` its arguments.
Draw from the run: `SAYING` (`script_run_speaker`, `script_run_text`), `CHOOSING` (`script_run_option`), `GOAL`
(`run.waiting`). The runner is pure, so the tests play scenes headless. The SCRIPT lab plays a scene and shows its
source beside it.
