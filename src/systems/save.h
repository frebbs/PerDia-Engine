/* =============================================================================
 * systems/save.h: settings, craft earned and bindings, kept in a small text file
 *
 * Everything the game remembers between runs lives in one SaveData struct,
 * stored in SDL's "pref path" (on Linux ~/.local/share/<org>/
 * <game>/save.cfg, named in game/game_info.h) as plain "key = value" lines:
 *
 *     difficulty = 1
 *     sprites = 1
 *     music_volume = 5
 *     key_fire_1 = 44          (M10: a key binding, as an SDL scancode)
 *
 * A text format is easy to read and fix by hand, and tolerant: unknown keys
 * are ignored, missing keys keep their default, and out-of-range numbers are
 * clamped. A damaged file therefore never stops the game from starting.
 *
 * Parsing and formatting work on strings in memory (save_parse,
 * save_format), so the tests can check them without touching the disk.
 * The high scores have their own file (systems/scores.h).
 *
 * One SaveData lives inside the App for the whole run: a plain struct of
 * numbers, nothing to free. Defaults come from save_defaults; the game's
 * own settings are an X-macro list (game/settings.def, below).
 *
 * Example (from src/core/app.c):
 *     if (save_default_path(app->save_path, sizeof app->save_path)) {
 *         save_read_file(&app->save, app->save_path);   // false on a first run: defaults
 *     } else {
 *         app->save_path[0] = '\0';
 *         save_defaults(&app->save);
 *     }
 *     save_write_file(&app->save, app->save_path);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include "core/difficulty.h"
#include "core/game_mode.h"
#include "game/ship.h"     /* ShipType, SHIP_COUNT: the craft chosen and the ones earned */
#include "input/input.h"   /* Action, INPUT_KEYS_PER_ACTION: for the key bindings */

/* A GAME's OWN SETTINGS (engine 0.11): its list, game/settings.def, one
 * line each:
 *     GAME_SETTING(ID, "save_name", "WORDS", count, default, "VALUE0|VALUE1|...")
 *   ID          the enum value GAME_SETTING_ID (an index into Settings.game)
 *   save_name   its name in the save file (game_<save_name> = N)
 *   WORDS       the settings screen's words for it
 *   count       how many values it has: 0 .. count-1
 *   default     the value a new player starts with
 *   "VALUE0|.." the words for each value, separated by |; "" shows the
 *               value as a bar of count-1 segments (like VOLUME)
 * The engine shows them on the settings screen (before ACCESSIBILITY), saves
 * them, and hands their values to the game's GAME_APPLY_SETTINGS hook
 * (game/game_info.h) after every change and every start of a game. */
typedef enum GameSettingId {
#define GAME_SETTING(id, ...) GAME_SETTING_##id,
#include "game/settings.def"
#undef GAME_SETTING
    GAME_SETTING_COUNT
} GameSettingId;

/* At most this many: the settings screen has room for them. */
enum { SAVE_GAME_SETTINGS_MAX = 8 };
/* A compile-time check: a game listing more stops the build with this message. */
_Static_assert((int)GAME_SETTING_COUNT <= (int)SAVE_GAME_SETTINGS_MAX, "game/settings.def: at most SAVE_GAME_SETTINGS_MAX settings");

/* Player-adjustable settings. Plain ints and bools: the App turns them
 * into renderer/audio/world values (see app_apply_settings). */
typedef struct Settings {
    int  difficulty;      /* a Difficulty value */
    int  mode;            /* a GameMode value: the mode START plays (launch screen) */
    int  ship;            /* a ShipType value: the craft START flies, if it is unlocked (launch screen) */
    /* Which craft have been earned (M7). Not really a "setting", but it
     * lives here so the one small save file holds it: ship_unlocked[1] is
     * "ship_2_unlocked = 1" in the file (by position). The first craft's
     * entry is unused (always open). */
    bool ship_unlocked[SHIP_COUNT];
    bool sprites;         /* true: generated sprites, false: vector graphics */
    bool background;      /* nebula background on/off */
    bool bloom;
    bool crt;
    bool fullscreen;
    bool render_native;   /* M11: render at the screen's own resolution (up to 4K); false = 1080p, scaled up */
    /* Frame pacing (engine 0.32, core/pacing.h). */
    int  frame_cap;       /* a PaceCap: DISPLAY, 30 .. 240 or UNLIMITED; 60 by default */
    bool vsync;           /* wait for the display's refresh (no tearing); off: IMMEDIATE where the window has it */
    bool show_perf;       /* the performance overlay (ui/perf_overlay.h; F12 toggles it) */
    int  shake;           /* screen shake, 0..SAVE_SHAKE_STEPS (0 = off)  */
    int  master_volume;   /* 0..SAVE_VOLUME_STEPS */
    int  music_volume;    /* 0..SAVE_VOLUME_STEPS */
    /* Accessibility (M10 stage 5). */
    bool reduce_flashing; /* softer flashes, no fast blinking */
    bool colour_aid;      /* enemy shots and danger marks by shape, not hue */
    int  game_speed;      /* 0..SAVE_SPEED_STEPS-1: 100 / 85 / 70 % (see save_speed_percent) */
    bool autofire;        /* FIRE is held for you while playing */
    bool hud_large;       /* bigger in-game HUD text */
    /* Keyboard bindings (M10): SDL scancodes, keys[action][slot], 0 = empty.
     * Only the rebindable actions (input_action_rebindable) are saved. */
    int  keys[ACTION_COUNT][INPUT_KEYS_PER_ACTION];
    /* Gamepad bindings (M10): an SDL gamepad button, INPUT_PAD_LT / _RT, or
     * INPUT_PAD_NONE (-1). Saved as "pad_<name>_<slot> = N". */
    int  pads[ACTION_COUNT][INPUT_KEYS_PER_ACTION];
    /* Mouse button bindings (engine 0.10): INPUT_MOUSE_LEFT / _RIGHT /
     * _MIDDLE or INPUT_MOUSE_NONE (-1). Saved as "mouse_<name> = N". */
    int  mice[ACTION_COUNT];
    /* The version of the game's controls these bindings were saved under
     * (GAME_CONTROLS_VERSION, engine 0.28; "controls_version = N"). Reading a
     * save with a smaller one puts back the defaults of every action. */
    int  controls_version;
    /* The game's own settings (game/settings.def), by GameSettingId. (+1: a
     * game may list none.) */
    int  game[GAME_SETTING_COUNT + 1];
} Settings;

/* How many settings the game lists (GAME_SETTING_COUNT, as a function: a
 * screen asking at run time keeps the compiler from warning about a test
 * that is always false for a game with none). */
int         save_game_settings(void);

/* A game setting's save name (NULL for an 'id' out of range), words ("" out
 * of range), number of values (at least 1) and default (clamped to the
 * values). The strings are the list's own constants: never freed. On
 * purpose: the name is NULL, not "", for a bad id because it is a KEY in
 * the save file ("game_<name>"): NULL says "no such setting" where "" would
 * make the key "game_"; the label is only shown, so "" draws nothing. */
const char *save_game_setting_name(int id);
const char *save_game_setting_label(int id);
int         save_game_setting_count(int id);
int         save_game_setting_default(int id);
/* Copies the words for 'value' of setting 'id' into 'out' ('size' bytes,
 * cut to fit; from its "A|B|C"), or false if it has none (it is shown as a
 * bar), or 'value' is past its last word. */
bool        save_game_setting_word(int id, int value, char *out, size_t size);

/* How many steps the stepped settings have. */
enum {
    SAVE_SHAKE_STEPS  = 4,    /* shake in quarters: 0, 25, 50, 75, 100 % */
    SAVE_VOLUME_STEPS = 10,
    SAVE_SPEED_STEPS  = 3,    /* game speed: 100, 85, 70 % */
};

/* The game speed setting 'step' (0..SAVE_SPEED_STEPS-1) as a percentage:
 * 100, 85 or 70. Out-of-range steps are clamped. */
int save_speed_percent(int step);

/* Everything save.cfg holds (only the settings today; a struct of its own
 * so more can be added without changing every signature). */
typedef struct SaveData {
    Settings settings;
} SaveData;

/* Fills 'data' (out: every field written) with the default settings, the
 * default controls and the game's setting defaults. */
void save_defaults(SaveData *data);

/* Holds the settings whose rows the game leaves off the settings screen at
 * their defaults, whatever '*s' held (a file from an older build, a line
 * written by hand): with GAME_SETTINGS_NO_GRAPHICS 'sprites' is true, with
 * GAME_SETTINGS_NO_BACKGROUND 'background' is true, with
 * GAME_SETTINGS_NO_BLOOM 'bloom' is true, with
 * GAME_SETTINGS_NO_CRT 'crt' is false (game/game_info.h;
 * states/screen_tables.h's settings_rows). A player can then never be left
 * with an option on and no row to turn it off. Returns how many it holds
 * (0 for a game with none of the switches: nothing is changed). The App
 * calls it each time the settings are applied. */
int save_settings_hold(Settings *s);

/* The version of the game's controls: GAME_CONTROLS_VERSION from its
 * game/actions.def (or game/game_info.h), 0 when it defines none. */
int save_controls_version(void);

/* Puts back the default keys, pad buttons and mouse buttons of every action
 * (the rest of 'settings' is left as it is). */
void save_default_controls(Settings *settings);

/* Bindings saved under an older version of the game's controls
 * (settings->controls_version < game_version) give way to the defaults;
 * either way the version becomes game_version. True if it put them back.
 * save_parse and save_read_file call it with save_controls_version(). */
bool save_controls_upgrade(Settings *settings, int game_version);

/* HOW LONG A SAVE FILE MAY GROW: the most save_format can write, worked out
 * from the game's lists at compile time (an enum may be any constant
 * expression). 2048 bytes for the engine's own keys and the header, then
 * five lines for each action (two keys, two pad buttons, a mouse button; a
 * line is at most a 48-character name and a number: 64), one for each craft
 * after the first and one for each of the game's settings. About 12 KB for
 * a game with 20 actions. A buffer this big never makes save_format fail. */
enum { SAVE_TEXT_MAX = 2048 + ACTION_COUNT * 5 * 64 + SHIP_COUNT * 32 + (GAME_SETTING_COUNT + 1) * 96 };

/* Reads "key = value" lines from 'text' (a normal 0-terminated string) into
 * 'data'. Keys not in the text keep the value 'data' already had, so call
 * save_defaults first. A text with no "controls_version" line, or an older
 * one than the game's, gets the default bindings (save_default_controls). */
void save_parse(SaveData *data, const char *text);

/* Writes 'data' as "key = value" lines into 'buffer' ('size' bytes).
 * Returns the text length, or 0 if the buffer was too small. */
size_t save_format(const SaveData *data, char *buffer, size_t size);

/* The save file's full path, written into 'out' ('size' bytes).
 * Returns false if SDL can't provide a pref path. */
bool save_default_path(char *out, size_t size);

/* Loads 'path' into 'data' (defaults first). A missing file is not an
 * error (first run): it returns false and 'data' holds the defaults. */
bool save_read_file(SaveData *data, const char *path);

/* Writes 'data' to 'path' SAFELY: to "<path>.tmp" first, then renames it
 * over the old file, so a crash mid-write can't leave a half-written save
 * (kv_write_file). Its buffer is SAVE_TEXT_MAX bytes on the stack. */
bool save_write_file(const SaveData *data, const char *path);
