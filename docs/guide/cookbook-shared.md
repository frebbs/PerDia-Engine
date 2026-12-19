# Cookbook: what every game has

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). Recipes for every kind of game,
2D, projected or depth: the lists a game hands the engine (its events, sounds, stats, numbers, actions, settings and
names), the run's rules, the World's contract with the engine, the demo bot and the tests. The starter
([`starter/`](../../starter/)) has each of these in its smallest form; the snippets below
are copied from the example games and checked by `tools/check_docs.py`. The details are in [the rules, the lists and
the numbers](03-rules-and-lists.md), [controls and settings](04-controls-and-settings.md), [the screens and the
HUD](05-screens-and-hud.md) and [testing](08-testing.md). The cookbook for the lit 3D kind: [3D depth](cookbook-depth.md).

## I want ... (the table)
| I want | Header or list | Functions, types and macros | Where a game does it |
|---|---|---|---|
| the engine to run my rules | `game/world.h` (the contract) | `world_start`, `world_update`, `world_draw`, `GameSetup`, `WorldPhase` | `halls/game/world.h` |
| an event of my own | `game/events.def`, `core/events.h` | `GAME_EVENT`, `GameEvent`, `events_push`, `events_clear` | `halls/game/events.def`, `halls/game/world.c` |
| a sound for an event | `game/sounds.def`, `audio/sfx.h` | `GAME_EVENT_SOUND`, `SfxId` | `halls/game/sounds.def` |
| a sound of my own, designed as data | `game/sfx.def`, `audio/sfx.h` | `GAME_SFX`, `GAME_SFX_IMPORTANT` | [rules and lists](03-rules-and-lists.md) |
| a sound that depends on the event | `game/game_info.h` | `GAME_SOUND_FOR_EVENT` | [rules and lists](03-rules-and-lists.md) |
| the interface's sounds from files of my own | `game/game_info.h`, `assets/sfx/<set>/` | `GAME_SFX_SET`, `sfx_name` | [below](#the-interfaces-sounds-a-set-of-your-own) |
| a tuned number | `game/tuning_list.h`, `data/tuning.cfg`, `core/tuning.h` | `TF`, `TI`, `TFA`, `TIA`, `tune.name` | `halls/game/tuning_list.h` |
| a lifetime stat | `game/stats.def`, `systems/stats.h` | `GAME_STAT`, `STAT_ADD`, `STAT_BEST` | `halls/game/stats.def` |
| an achievement | `data/achievements.txt` | `[id]`, `event`, `count`, filters | `halls/data/achievements.txt` |
| score, extra lives and a combo | `systems/run.h` | `run_points`, `run_lives_due`, `run_life_won`, `run_combo_hit`, `run_combo_tick` | `halls/game/combat.c` |
| a cheat that marks the run | `systems/run.h` | `run_cheat_switch`, `run_speed_percent` | `halls/game/world.c` |
| my own actions and keys | `game/actions.def`, `input/input.h` | `GAME_ACTION`, `GAME_AXIS`, `input_down`, `input_pressed`, `input_amount`, `GAME_CONTROLS_VERSION` | `halls/game/actions.def` |
| my own settings | `game/settings.def`, `systems/save.h` | `GAME_SETTING`, `GAME_APPLY_SETTINGS` | `states/settings.c` |
| the game's name and save folder | `game/game_info.h` | `GAME_NAME`, `GAME_TAGLINE`, `GAME_WINDOW_NAME`, `GAME_SAVE_ORG`, `GAME_SAVE_APP` | `halls/game/game_info.h` |
| the screens' nouns | `game/game_info.h`, `core/words.h` | `GAME_WORD_WAVE`, `GAME_WORD_WAVES`, `GAME_WORD_CRAFT` | `halls/game/game_info.h` |
| the screens' colours | `game/game_info.h`, `ui/theme.h` | `GAME_UI_THEME`, `UiTheme`, `ui_theme_defaults` | [screens and HUD](05-screens-and-hud.md) |
| my own title layout | `game/game_info.h`, `ui/screen_layout.h`, `ui/title_layout.h` | `GAME_SCREEN_LAYOUT` (look at `screen`: `SCREEN_TITLE`), `ScreenLayout`, `ScreenPart`, `screen_layout_part`, `title_layout_left`, `title_layout_low`, `title_layout_poster`, `TITLE_TEXT_TAGLINE`, `TITLE_TEXT_HISCORE` | `labs/game/lab_title_layout.c`; [screens and HUD](05-screens-and-hud.md), "A screen as a table of parts" |
| a restyled pause or settings screen (or any other screen) | `game/game_info.h`, `ui/screen_layout.h`, `states/screen_tables.h` | `GAME_SCREEN_LAYOUT`, `SCREEN_PAUSE`, `SCREEN_SETTINGS`, `screen_layout_part`, `screen_layout_find`, `screen_layout_remove`, `screen_layout_add`, `screen_layout_move`, `screen_part`, `ScreenWords`, `SCREEN_FACE_REAL`, `SCREEN_ROLE_OWN`, `SCREEN_BACKDROP_CODE`, `HISCORES_PART_TABLE` and the other own kinds | `labs/game/lab_screen_layout.c` |
| a menu in a screen's own style (its chosen colour and marker, a mark behind the chosen row, the rows' words drawn by the game) | `game/game_info.h`, `ui/screen_layout.h`, `ui/menu.h` | `ScreenPart.look`, `MenuLook`, `MENU_MARKER_NONE`, `screen_menu_rows`, `MenuRow`, `SCREEN_ROWS_MAX`, `GAME_SCREEN_ROW_DRAW` | `labs/game/lab_menu_rows.c`; [screens and HUD](05-screens-and-hud.md), "A menu in the screen's own style" |
| sounds of my own on the title or another screen (a heartbeat in time with its picture, a whisper now and then) | `game/game_info.h`, `ui/screen_layout.h`, `game/sfx.def` | `GAME_SCREEN_TICK`, `ScreenSounds`, `screen_sounds_add`, `SCREEN_SOUNDS_MAX` | `tests/test_title.c`; [screens and HUD](05-screens-and-hud.md), "Sounds of the screen's own" |
| a model or picture of my own on a screen | `game/game_info.h`, `ui/screen_layout.h` | `SCREEN_PART_GAME`, `GAME_SCREEN_DRAW`, `ScreenBox` | `labs/game/lab_title_layout.c` |
| a menu of my own on the left, or in the real font | `ui/menu.h` | `Menu.x`, `MenuAlign`, `MenuFace`, `MENU_FACE_REAL` | [screens and HUD](05-screens-and-hud.md) |
| the craft the player chooses (optional: without it, one unnamed craft) | `game/ship.h` | `ShipType`, `SHIP_COUNT`, `ShipDef`, `ship_def`, `ship_unlocked_by`, `ship_draw` | `halls/game/ship.h` |
| HOW TO PLAY | `states/howto.h`, `game/game_info.h` | `HowtoPage`, `game_howto_pages`, `HOWTO_KEYS_OF`, `GAME_HOWTO_PICTURE` | `halls/game/howto_pages.c` |
| pictures with a vector fallback | `game/art.def`, `render/art.h` | `GAME_ART`, `art_get` | `halls/game/art.def` |
| music | `game/music.def` | `GAME_MUSIC`, `GAME_MUSIC_WANTED` | `src/defaults/game/music.def` |
| a text file of my own | `systems/lineparse.h` | `lineparse_init`, `lineparse_next_line`, `lineparse_word`, `lineparse_whole`, `lineparse_decimal` | [rules and lists](03-rules-and-lists.md) |
| a test of the rules | `tests/test_common.h` | `CHECK`, `REQUIRE` (check, then leave the test), `start_game`, `run_ticks`, `saw_event` | `halls/tests/test_halls.c` |
| a Debug scene to look at | `game/game_info.h` | `GAME_DEV_SCENE` | `halls/game/dev.c`; the starter's `game/dev.c` (`PERDIA_GAME_VIEW`) |
| a journal or logbook kept in the save | `systems/journal.h`, `ui/journal_draw.h` | `journal_add`, `journal_complete`, `journal_list`, `journal_unread`, `journal_encode`, `journal_decode`, `journal_panel_draw`, `journal_view_move` | `labs/game/lab_journal.c` |
| items, stacks and containers (a pack, a chest, a furnace's slots) | `systems/items.h` | `ItemKind`, `ItemKinds`, `ItemStack`, `Container`, `container_init`, `container_add`, `container_take`, `container_put`, `container_swap`, `container_move`, `container_wear`, `ItemLedger` | `labs/game/lab_items.c` |
| recipes from a text file, a crafting grid, a timed station | `systems/recipes.h` | `Recipes`, `recipes_read`, `recipes_match`, `recipes_take`, `RecipeBurner` | `labs/game/lab_items.c`, `labs/data/lab_items.recipes` |
| a hotbar and a screen to move items by pointer, keys or pad | `ui/hotbar.h`, `ui/item_screen.h`, `ui/item_draw.h` | `Hotbar`, `hotbar_step`, `hotbar_held`, `ItemScreen`, `item_screen_step`, `ItemPress`, `item_press_from_input`, `item_draw_style` | `labs/game/lab_items.c` |
| words in a real font, sharp at any size | `render/sdffont.h` | `sdffont_draw`, `SDFFONT_REGULAR`, `SDFFONT_SEMIBOLD`, `SDFFONT_TABULAR`, `sdffont_text_width`, `sdffont_wrap` | [screens and HUD](05-screens-and-hud.md) |
| styled vector words (bold, italic, a gradient, a shadow) | `render/font.h`, `render/vecfont.h` | `FontStyle`, `font_style`, `font_draw_styled`, `VECFONT_DISPLAY`, `VECFONT_READING`, `VECFONT_ROUND` | [screens and HUD](05-screens-and-hud.md) |
| a HUD that is not bloomed, over the finished picture | `render/layer.h` | `renderer_set_layer`, `RENDER_LAYER_UI`, `RENDER_LAYER_SHOW`, `renderer_round_rect` | [screens and HUD](05-screens-and-hud.md) |
| panels, readouts, buttons, sliders, choices and lists | `ui/ui.h` | `Ui`, `ui_init`, `ui_begin`, `ui_end`, `ui_input_from_actions`, `ui_panel_begin`, `ui_value`, `ui_bar`, `ui_note` and `ui_text_at` (a colour by `UiRole`), `ui_button`, `ui_toggle`, `ui_slider`, `ui_stepper`, `ui_choice`, `ui_list`, `UiStyle`, `ui_style_parse`, `assets/styles/round.style` | [screens and HUD](05-screens-and-hud.md); `labs/game/lab_ui.c` |
| a HUD that is shown but takes no input for a while | `ui/ui.h` | `ui_set_enabled`, `ui_enabled` | [screens and HUD](05-screens-and-hud.md), "Shown but not live: a readout" |
| a key prompt that follows the player's bindings | `ui/ui_keys.h`, `input/input.h` | `UiKeyNames`, `ui_key_names_read` (in the update), `ui_prompt_action`, `ui_key_name`, `input_action_keys`, `input_action_buttons` | [screens and HUD](05-screens-and-hud.md), "Key names that follow the bindings" |
| a label pinned to a thing in the world, and picking it | `ui/ui.h`, `render/uiview.h` | `ui_pin`, `ui_pin_button`, `UiView`, `ui_view_project`, `ui_view_ray`, `ui_view_pick_nearest` | [screens and HUD](05-screens-and-hud.md) |
| an options and help screen over the world | `ui/ui_screen.h`, `ui/ui_backdrop.h`, `input/input.h` | `UiScreen`, `UiScreenDesc`, `ui_screen`, `ui_screen_open`, `ui_help`, `ui_backdrop_stars`, `ui_backdrop_dim`, `ui_wants_keys`, `ACTION_MENU_PAGE_PREV` / `_NEXT` (the pages, in the `Input`) | [screens and HUD](05-screens-and-hud.md) |
| a recording with or without the interface | `core/snap.h` | `PERDIA_SNAP_HUD=none\|show\|ui\|all` | [screens and HUD](05-screens-and-hud.md) |

## The World and the engine
The engine calls a handful of functions a game's `game/world.h` declares; ARCHITECTURE.md lists the contract, and the
fields marked `engine` are the ones the engine reads. `world_update` is the rules (no drawing, no sound, no clock; it is given one `Input` for each of the game's players, one by default);
`world_draw` only reads the World (`const`) and draws it, `alpha` of the way to the next tick.
<!-- from: halls/game/world.h -->
```c
/* ---- engine ---------------------------------------------------------------------- */

void  world_start(World *w, const GameSetup *setup);
void  world_update(World *w, const Input *in, int players, float dt);   /* in[0 .. players-1]: one player, in[0] */
void  world_draw(const World *w, Renderer *r, const Art *art, Uint64 ui_tick, float alpha);   /* world_draw.c */
/* The score, for the engine's GAME_SCORE_RUN and GAME_SCORE_BEST hooks
 * (named in game/game_info.h): world_hiscore_counts says whether this run
 * may enter the tables (no cheat, full speed, not the demo);
 * world_score_run fills the run's entry ('entry' is the caller's) and
 * answers the same; world_score_best is handed the table's best, for the HUD. */
bool  world_hiscore_counts(const World *w);
bool  world_score_run(const World *w, ScoreEntry *entry);
void  world_score_best(World *w, int best);
void  world_set_speed(World *w, int percent);
float world_music_intensity(const World *w);
void  world_apply_autofire(const World *w, Input *in);
void  world_cheat_set_infinite_lives(World *w, bool on);
void  world_cheat_set_immortal(World *w, bool on);
int   world_cheat_skip_wave(World *w);
void  world_cheat_clear_wave(World *w);
```

A game that keeps score names the two score functions as hooks in its `game/game_info.h` (without `GAME_SCORE_RUN` it
has no high-score tables at all); a game with no craft to choose has no `game/ship.h` (the engine's default, one unnamed
craft, takes its place). `world_cheat_skip_wave` answers the wave the game is at now (0: it has none). The three `world_cheat_set_immortal / skip_wave / clear_wave` are needed only in a Debug build and only without the two switches `GAME_DEV_NO_WAVES` (no F6 and F10: the engine never calls `skip_wave` or `clear_wave`) and `GAME_DEV_NO_IMMORTAL` (no F9: never calls `set_immortal`, and shows no IMMORTAL), written in `game/game_info.h`; the F1 list names only the keys the game reads (F8 only with a launch screen).
<!-- from: halls/game/game_info.h -->
```c
struct World;
struct ScoreEntry;
bool world_score_run(const struct World *w, struct ScoreEntry *entry);
void world_score_best(struct World *w, int best);
#define GAME_SCORE_RUN  world_score_run
#define GAME_SCORE_BEST world_score_best
```

## An event
A game's own events are one line each in `game/events.def`, an X-macro list the engine includes (so it has no
`#pragma once`). Each says what its `value` means.
<!-- from: halls/game/events.def -->
```c
GAME_EVENT(WALKER_DOWN,    "walker_down")     /* a walker was killed; value = its kind (0 a shambler, 1 a hound) */
GAME_EVENT(WALKER_SPOTTED, "walker_spotted")  /* a walker saw the player and gives chase; value = its kind */
GAME_EVENT(WALKER_SWING,   "walker_swing")    /* a walker began a blow; value = its kind */
GAME_EVENT(PICKUP_TAKEN,   "pickup_taken")    /* health or ammo was picked up; value = 0 health, 1 ammo */
GAME_EVENT(KEY_TAKEN,      "key_taken")       /* the keycard was picked up; value = its kind */
GAME_EVENT(DOOR_OPENED,    "door_opened")     /* a door began to open; value = its key (0: a plain door) */
GAME_EVENT(DOOR_LOCKED,    "door_locked")     /* the player came to a locked door without its key; value = the key */
GAME_EVENT(BARREL_BLAST,   "barrel_blast")    /* a barrel went off; value = metres from the player */
GAME_EVENT(SWITCH_USED,    "switch_used")     /* a switch was thrown; value = 1 on, 0 off, 2 refused (locked) */
GAME_EVENT(LIFT_MOVED,     "lift_moved")      /* a lift set off (value 0) or came to rest (value 1) */
```

The rules emit an event with the snapshot every event carries (wave, lives, score, difficulty...), which achievements and
stats filter on:
<!-- from: halls/game/world.c -->
```c
void world_emit(World *w, EventType type, int value, Vec3 at)
{
    GameEvent e = {
        .type = type, .value = value, .place = EVENT_PLACE_WORLD, .at = at,
        .wave = w->wave, .lives = w->lives, .score = w->score,
        .difficulty = (int)w->difficulty, .mode = (int)w->mode,
        .flawless = !w->wave_life_lost, .perfect = w->wave_misses == 0,
        .cheated = w->cheated || w->demo,
    };
    events_push(&w->events, &e);
}

```

## A sound for an event
`game/sounds.def` says which sound each of the game's events plays and how loud. The sounds are the engine's
(`audio/sfx.h`) and the game's own (`game/sfx.def`: each designed as numbers, `GAME_SFX(ID, "name", { design })`). An
event with no row is silent.
<!-- from: halls/game/sounds.def -->
```c
GAME_EVENT_SOUND(WALKER_DOWN,    ENEMY_EXPLODE, 0.8f)
```

A game's own sound, as the engine's header shows it:
<!-- from: src/audio/sfx.h -->
```c
    /* The GAME's own sounds follow (optional: game/sfx.def). Each line
     *
     *     GAME_SFX(LASER, "laser", { .layer_count = 1, .layers = { { WAVE_SQUARE, 900.0f, 200.0f, ... } } })
     *
     * becomes SFX_LASER here, a name for tools ("laser"), and its design:
     * an SfxDef written out as data (audio/sfx_internal.h says what the
     * numbers are). A line GAME_SFX_IMPORTANT(LASER) marks one that must
     * never be dropped when many sounds play at once. */
```

An ENGINE sound designed again, with numbers and no files (the menus' tick, the pause menu's opening): a
`GAME_SFX_REDESIGN` line in the same list names the engine's id and gives it a new design. It adds no sound;
`sfx_redesigned(id)` says whether a game did.
<!-- from: labs/game/sfx.def -->
```c
GAME_SFX_REDESIGN(MEDAL, { .layer_count = 1, .layers = {
    { .wave = WAVE_SINE, .freq_start = 330, .freq_end = 330, .duration = 0.33f,
      .attack = 0.004f, .decay_power = 1.5f, .volume = 0.3f,
      .filter_start = 1.0f, .filter_end = 1.0f } } })
```

## The interface's sounds: a set of your own
Every sound starts as the synth's. A game with recorded or generated sounds names their folder in `game/game_info.h`:

```c
#define GAME_SFX_SET "holo"   /* reads assets/sfx/holo/<name>.wav at start-up */
```

Each file is named for its sound with `sfx_name` (`audio/sfx.h`): the screens play `menu_move` (the selection moved, a
value changed), `menu_select` (a row confirmed), `menu_back` (a screen left with BACK, Esc or its BACK row),
`pause_open`, `pause_close` (play goes on), `denied` (not possible now) and `achievement`; the game's events play the
rest, its own sounds by the names in `game/sfx.def`. A sound with no file in the folder keeps the synth's, so a set may
hold one file or all of them. The App loads the set when it starts (with a sound device), as this:
<!-- from: src/core/app.c -->
```c
#ifdef GAME_SFX_SET
        audio_load_sfx_set(&app->audio, 1, GAME_SFX_SET);
        audio_set_sfx_set(&app->audio, 1);
#endif
```
The folder goes beside the program with the game's other assets (`assets/sfx/` is copied by the build). Without the
define nothing changes. `tests/test_sfx.c` (`test_sound_set`) checks a set of one file.

## A tuned number
Every number a designer would change goes in `game/tuning_list.h` (its name, its range, what it means) and
`data/tuning.cfg` (its value); the build bakes the file in and stops if one is missing or out of range. The code reads
`tune.name`. A Debug build re-reads the file with F7.
<!-- from: halls/game/tuning_list.h -->
```c
TSECTION("Game flow and scoring")
TF(game_over_input_delay, 0.0f, 10.0f,
   "seconds of GAME OVER before FIRE plays again")
TF(level_clear_time, 0.0f, 20.0f,
   "seconds after reaching the exit before the halls start again")
TF(respawn_time, 0.0f, 10.0f,
   "seconds from a death to the next life at the start")
TI(exit_bonus, 0, 100000,
   "points for reaching the exit, times the wave")
TI(score_walker, 0, 100000,
   "points for a walker")
```

<!-- from: halls/data/tuning.cfg -->
```ini
# ---- Game flow and scoring
# seconds of GAME OVER before FIRE plays again
game_over_input_delay = 1.2
# seconds after reaching the exit before the halls start again
level_clear_time = 3
# seconds from a death to the next life at the start
respawn_time = 2
# points for reaching the exit, times the wave
exit_bonus = 1000
# points for a walker
score_walker = 100
```

## A lifetime stat
One line in `game/stats.def`: its key in the stats file, its label, whether it adds up or keeps the best, and the event
that changes it.
<!-- from: halls/game/stats.def -->
```c
GAME_STAT(WALKERS,  "walkers",  "WALKERS DOWN",   STAT_ADD, WALKER_DOWN,  1)
```

## An achievement
One section in `data/achievements.txt`: a name and a description in the vector font's letters, the event that counts,
how many, and filters. Never rename an id once players have progress.
<!-- from: halls/data/achievements.txt -->
```ini
[first_walk]
name  = FIRST STEPS
desc  = START YOUR FIRST WALK
event = game_started

[red_key]
name  = RED KEY
desc  = FIND THE RED KEY
event = key_taken
icon  = power
```

## Score, extra lives and a combo
`systems/run.h` has the run's rules every arcade game repeats: points times the difficulty's multiplier, rounded; an
extra life every N points up to a most. They return what changed, so the game emits its own events.
<!-- from: halls/game/combat.c -->
```c
void combat_add_score(World *w, int points, Vec3 at)
{
    const int gained = run_points(points, difficulty_profile(w->difficulty)->score_multiplier);
    if (gained <= 0) return;
    w->score += gained;
    world_emit(w, EVT_SCORE_CHANGED, gained, at);
    for (int due = run_lives_due(w->score, &w->next_extra_life, tune.extra_life_every); due > 0; due--) {
        if (run_life_won(&w->lives, tune.lives_max)) world_emit_centred(w, EVT_EXTRA_LIFE, 0);
    }
}
```

A combo: one more for each quick hit (`run_combo_hit`), back to 1 when too slow (`run_combo_tick`).


## Cheats and slowed runs
A run that was helped never counts for scores or achievements: `run_cheat_switch` sets a cheat and marks the run, and the
World's `world_hiscore_counts` says so to the score hook.
<!-- from: halls/game/world.c -->
```c
bool world_hiscore_counts(const World *w)
{
    return !w->cheated && !w->demo && w->speed_percent >= 100;
}

bool world_score_run(const World *w, ScoreEntry *entry)
{
    entry->score = w->score;
    entry->wave  = w->wave;
    entry->ship  = (int)w->ship;
    return world_hiscore_counts(w);
}

void world_score_best(World *w, int best)
{
    w->hi_score = best;   /* shown in the HUD, never raised by the rules */
}

void world_set_speed(World *w, int percent)
{
    w->speed_percent = run_speed_percent(w->speed_percent, percent);
}

float world_music_intensity(const World *w)
{
    if (w->phase != PHASE_PLAYING) return 0.3f;
    int chasing = 0;
    for (int i = 0; i < WALKERS3_MAX; i++) chasing += w->walkers.items[i].state == WALKER3_CHASE ? 1 : 0;
    return SDL_min(1.0f, 0.4f + 0.2f * (float)chasing);
}

void world_apply_autofire(const World *w, Input *in)
{
    if (w->phase == PHASE_GAME_OVER) return;
    input_autofire(in, ACTION_FIRE, false);
}

void world_cheat_set_infinite_lives(World *w, bool on)
{
    run_cheat_switch(&w->cheat_infinite_lives, &w->cheated, on);
}

void world_cheat_set_immortal(World *w, bool on)
{
    run_cheat_switch(&w->cheat_immortal, &w->cheated, on);
}
```

## Actions and keys
`game/actions.def` lists what the player can do: a save name, the controls screen's words, flags, two keys, two pad
buttons and a mouse button; then the axes, each from two actions and a stick. The engine keeps only pause, the menu keys
and the developer keys. When a default changes after players have saves, raise `GAME_CONTROLS_VERSION`.
<!-- from: halls/game/actions.def -->
```c
/*          id             save name       words           flags                  key 1                key 2                  pad 1                            pad 2           mouse */
GAME_ACTION(FIRE,          "fire",         "FIRE",         INPUT_ACTION_CONFIRMS, SDL_SCANCODE_RCTRL,  SDL_SCANCODE_UNKNOWN,  INPUT_PAD_RT,                    INPUT_PAD_NONE, INPUT_MOUSE_LEFT)
GAME_ACTION(FORWARD,       "forward",      "FORWARD",      INPUT_ACTION_MOVES,    SDL_SCANCODE_W,      SDL_SCANCODE_UNKNOWN,  INPUT_PAD_NONE,                  INPUT_PAD_NONE, INPUT_MOUSE_NONE)
GAME_ACTION(BACKWARD,      "backward",     "BACKWARD",     INPUT_ACTION_MOVES,    SDL_SCANCODE_S,      SDL_SCANCODE_UNKNOWN,  INPUT_PAD_NONE,                  INPUT_PAD_NONE, INPUT_MOUSE_NONE)
GAME_ACTION(STRAFE_LEFT,   "strafe_left",  "STRAFE LEFT",  INPUT_ACTION_MOVES,    SDL_SCANCODE_A,      SDL_SCANCODE_UNKNOWN,  INPUT_PAD_NONE,                  INPUT_PAD_NONE, INPUT_MOUSE_NONE)
GAME_ACTION(STRAFE_RIGHT,  "strafe_right", "STRAFE RIGHT", INPUT_ACTION_MOVES,    SDL_SCANCODE_D,      SDL_SCANCODE_UNKNOWN,  INPUT_PAD_NONE,                  INPUT_PAD_NONE, INPUT_MOUSE_NONE)
```

## A setting of the game's own
`game/settings.def` adds rows to the settings screen (a bar or words for each value), saved as `game_<name>`; the engine
hands the values to the game's `GAME_APPLY_SETTINGS` function after every change and every start of a game.
```c
/*           id            save name       words           values default  words for each value */
GAME_SETTING(MOUSE_SPEED,  "mouse_speed",  "MOUSE SPEED",  9,     4,       "")
GAME_SETTING(INVERT,       "invert",       "INVERT PITCH", 2,     0,       "OFF|ON")
GAME_SETTING(VIEW,         "view",         "VIEW",         2,     0,       "CHASE|COCKPIT")
GAME_SETTING(AIM_HELP,     "aim_help",     "AIM HELP",     2,     0,       "ON|OFF")
```

```c
void orbit_apply_settings(World *w, const int *values)
{
    /* MOUSE SPEED's bar of 9 steps: 0.4x .. 2.0x, step 4 (the default) is 1x. */
    w->mouse_speed = 0.4f + 0.15f * (float)values[GAME_SETTING_MOUSE_SPEED];
    w->invert_pitch = values[GAME_SETTING_INVERT] == 1;
    w->cockpit = values[GAME_SETTING_VIEW] == 1;
    w->aim_help = values[GAME_SETTING_AIM_HELP] == 0;
}
```

## The game's names and hooks
`game/game_info.h` names the game, its window and its save folder, and the hooks: functions of the game's own that the
engine calls when they are named here. **Every game needs its own `GAME_SAVE_ORG` and `GAME_SAVE_APP`**: two games with
the same names overwrite each other's saves.
<!-- from: halls/game/game_info.h -->
```c
#define GAME_NAME         "PERDIA HALLS"                 /* the logo on the title screen (the vector font) */
#define GAME_TAGLINE      "FIND THE KEY. FIND THE WAY OUT"
#define GAME_WINDOW_NAME  "PerDia Halls"
#define GAME_SAVE_ORG     "perdia"
#define GAME_SAVE_APP     "perdia-halls"                 /* ~/.local/share/perdia/perdia-halls/ */
#define GAME_WORD_CRAFT   "ENGINE"                        /* the engine's screens: what the player chooses */

/* While a game is played the engine captures the pointer, and the mouse's
 * motion (Input.mouse_dx / mouse_dy) turns the view. */
#define GAME_MOUSE_LOOK   1
```

## The craft the player chooses
`game/ship.h` gives the engine the craft (a ship, a fighter, an engine: `GAME_WORD_CRAFT` names them): how many, a table of
`ShipDef`s, which event opens each, and how to draw one on the launch screen. A game with nothing to choose leaves it out.
<!-- from: halls/game/ship.h -->
```c
typedef enum ShipType {
    SHIP_BALANCED,   /* "RANGER" */
    SHIP_FAST,       /* "RUNNER" */
    SHIP_HEAVY,      /* "WARDEN" */
    SHIP_COUNT
} ShipType;

typedef struct ShipDef {
    const char *name;
    const char *about;
    const char *unlock_text;
    ArtId       art;
    Color       color;
    /* Filled in from the tuning file every time the row is read: */
    float speed;     /* x the walking speed */
    float health;    /* x tune.player_health */
    int   ammo;      /* rounds on top of tune.player_start_ammo */
} ShipDef;
```

## HOW TO PLAY
The screen is the engine's; the pages are the game's, a `static const` table returned by `game_howto_pages`.
<!-- from: starter/game/howto_pages.c -->
```c
const HowtoPage *game_howto_pages(int *count)
{
    *count = (int)(sizeof PAGES / sizeof PAGES[0]);   /* bytes of the table / bytes of one page */
    return PAGES;   /* the array's name turns into a pointer to its first page */
}
```

A row whose `icon` is `HOWTO_KEYS_OF(ACTION_X)` is a KEYS row (engine 0.30): it prints the keys bound to that
action now, after any rebinding on the controls screen, with its name (if not `""`) in front. The key column is as wide
as the page's widest key words.

A row's picture, while its image is not loaded, is the game's to draw: name a function as `GAME_HOWTO_PICTURE` in
`game/game_info.h` and draw the thing's vector shape there (true: drawn; false: the screen's dot).


## Pictures with a vector fallback
`game/art.def` lists the images a game may have; every one is optional. Until its file exists, `art_get` returns NULL and
the thing is drawn as its vector shape (`render/neon.h`).
<!-- from: halls/game/art.def -->
```c
GAME_ART(SHIP_A, "assets/sprites/ranger.png")   /* the three engines (game/ship.h) */
GAME_ART(SHIP_B, "assets/sprites/runner.png")
GAME_ART(SHIP_C, "assets/sprites/warden.png")
```

## Music
`game/music.def` lists the tracks (`GAME_MUSIC(ID, "stem")`); a game without it gets the engine's default, one track for
play. `GAME_MUSIC_WANTED` chooses which plays.
<!-- from: src/defaults/game/music.def -->
```c
GAME_MUSIC(GAME, "game")
```

## A text file of the game's own
`systems/lineparse.h` is the pieces of a reader: lines without comments, words, comma items, whole and decimal numbers,
keywords, the first mistake with its line number.
<!-- from: src/systems/lineparse.h -->
```c
/* Copies the next line of the text at '*at' into 'line' ('size' bytes,
 * '\0'-ended), without its '#' comment and its newline (a '\r' stays: words
 * are cut at it), moves '*at' past it and counts it in lp->line. A '#'
 * inside "double quotes" is text, not a comment (inside them a backslash
 * keeps the next character, so \" does not end them). '*too_long'
 * (out) says whether characters were dropped because the line did not fit.
 * False at the end of the text (nothing read). */
bool lineparse_next_line(LineParse *lp, const char **at, char *line, size_t size, bool *too_long);
    ...
/* The next word of '*rest' (spaces, tabs and '\r' between words), cut off
 * with a '\0', or NULL at the end (also when '*rest' is NULL). '*rest' moves
 * on past it: a pointer to a pointer, so this function can move the
 * caller's pointer. The word points into the caller's line. */
char *lineparse_word(char **rest);
    ...
/* The next comma-separated item of '*rest', cut off in place, or NULL at the
 * end (also for an empty rest). After the last item '*rest' is NULL. */
char *lineparse_item(char **rest);
    ...
/* A whole number filling all of 'text', -100000 .. 100000, into '*out'.
 * False (and '*out' untouched) for anything else. */
bool lineparse_whole(const char *text, int *out);
    ...
/* A decimal number filling all of 'text', -1e6 .. 1e6, not NaN, into
 * '*out'. False (and '*out' untouched) for anything else. */
bool lineparse_decimal(const char *text, float *out);
    ...
/* The index of 'word' in the 'count' strings of 'keys' (an array of
 * pointers to constant strings, usually a static const table), or -1. The
 * match is exact: case counts. */
int lineparse_key(const char *word, const char *const *keys, int count);
```

## A test of the rules
A game's test plays its World headless: start a game, fill an `Input` by hand (or from the demo bot), run ticks, check
the state and the events. A World is big, so tests keep it `static`. The same seed and inputs must give the same game:
<!-- from: halls/tests/test_halls.c -->
```c
static void test_ticks_with_the_bot(void)
{
    static World a, b;
    fresh(&a);
    fresh(&b);
    Input ia, ib;
    memset(&ia, 0, sizeof ia);
    memset(&ib, 0, sizeof ib);
    int shots = 0;
    for (int t = 0; t < GAME_TICK_RATE * 45; t++) {
        demo_bot_input(&a, 0, &ia, (Uint64)t);
        demo_bot_input(&b, 0, &ib, (Uint64)t);
        world_update(&a, &ia, 1, GAME_TICK_DT);
        world_update(&b, &ib, 1, GAME_TICK_DT);
        shots += saw_event(&a, EVT_SHOT_FIRED, -1) ? 1 : 0;    }
    CHECK(same_bytes(&a.player.body.pos, &b.player.body.pos, sizeof(Vec3)));
    CHECK(a.score == b.score && a.kills == b.kills && a.lives == b.lives);
    CHECK(shots > 0 && a.score > 0);    CHECK(a.kills > 0 && a.wave >= 2);   /* it fought its way through and out */
}
```

## A Debug scene to look at
A Debug build's `GAME_DEV_SCENE` hook lets an environment variable put the game somewhere worth a snapshot; it marks the
run cheated. Run with `PERDIA_SCENE=play PERDIA_SNAP=<dir>/shot PERDIA_SNAP_AT=4,12` and the variable ([testing](08-testing.md)).
<!-- from: halls/game/dev.c -->
```c
void halls_dev_scene(World *w, int stage)
{
    if (stage != 1) return;
    const char *view = SDL_getenv("PERDIA_HALLS_VIEW");   /* borrowed: owned by the environment */
    if (view == NULL) return;
    if (SDL_strcmp(view, "store") == 0) {
        put(w, 2.0f, -10.5f, -0.6f, 0.05f);
    } else if (SDL_strcmp(view, "door") == 0) {
        put(w, 0.0f, -2.5f, 0.0f, -0.05f);
    } else if (SDL_strcmp(view, "courtyard") == 0) {
        w->player.keys = keys3_with(w->player.keys, LEVEL_RED_KEY);
        put(w, -1.0f, 3.5f, 0.1f, -0.08f);
    } else if (SDL_strcmp(view, "alcove") == 0) {
        put(w, 6.0f, -6.0f, SDL_PI_F * 0.5f, 0.05f);
    }
}
```

## A journal kept in the save
`systems/journal.h` is a journal (a logbook) of up to 64 entries: a category of the game's own (OBJECTIVES, STORY,
PEOPLE; DISCOVERIES), a short key that adds each entry once (a rule may say "add this" every time it runs), a title, a
few sentences, a time stamp in the game's own clock, read and done marks. `journal_add`, `journal_revise`,
`journal_complete`, `journal_mark_read`; `journal_list` gives a category newest first and `journal_unread` its badge.
When full it refuses or drops the oldest (`journal_init`'s choice). It lives in the World (plain data, no pointers);
`journal_encode` appends it to a save as `key = value` lines under a prefix of the game's choosing (any character
survives, long texts go in pieces) and `journal_decode` reads it back from the whole save text, skipping other lines; a
game that reads its save with `kv_parse` hands each line to `journal_decode_kv` instead, then calls
`journal_decode_end`. The file itself is the game's (`kv_write_file`, `kv_pref_path`). `ui/journal_draw.h` draws it: a
panel of tabs (a `JournalTab` names a category), the list with unread dots and done entries struck through, and the
chosen entry's words; a `JournalView` the game keeps is the reader's place, moved by `journal_view_move`. The JOURNAL
lab shows both, and its ALT does the round trip:
<!-- from: labs/game/lab_journal.c -->
```c
    s->fits = journal_encode(&s->journal, PREFIX, text, sizeof text, &used);
    journal_decode(&s->copy, PREFIX, s->fits ? text : "", JOURNAL_FULL_DROP_OLDEST);
    s->match = s->fits && journal_equal(&s->journal, &s->copy);
```
