/* =============================================================================
 * systems/kvfile.h: reading and writing small "key = value" text files
 *
 * The save file, the achievement progress file and the achievement
 * definitions (data/achievements.txt) all use the same simple format:
 *
 *     # a comment
 *     [section]          <- optional: starts a named group of keys
 *     key = value
 *
 * kv_parse walks the text line by line and calls a CALLBACK for every
 * "key = value" line, with the spaces around key and value removed. What
 * the keys mean is up to the caller: this module only knows the format.
 * Bad lines (no '=', empty key) are skipped, so a damaged file never stops
 * the game; kv_parse returns how many there were, for a caller that must
 * know its file was whole (a save slot: systems/slots.c).
 *
 * Pure helpers with no state of their own: the caller owns every buffer
 * and the 'ctx' it hands through. Used by the save, scores, stats and
 * achievements files and by the tuning file (core/tuning.c).
 *
 * Example (the pattern of src/systems/stats.c):
 *     static void on_entry(void *ctx, const char *section, const char *key, const char *value)
 *     {
 *         Stats *s = ctx;
 *         long n;
 *         if (kv_parse_int(value, &n)) { ... }   // copy what is kept: 'key' dies after the call
 *     }
 *     (void)kv_parse(text, on_entry, s);   // a file a person may edit forgives bad lines
 *     if (!kv_appendf(buffer, size, &used, "%s = %lld\n", key, value)) return 0;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>   /* SDL_PRINTF_FORMAT_STRING / SDL_PRINTF_VARARG_FUNC */

/* The sizes of kv_parse's buffers ('\0' included). */
enum {
    KV_MAX_KEY   = 64,    /* longer keys/sections are cut to fit */
    KV_MAX_VALUE = 160,   /* longer values are cut to fit */
};

/* Called once per "key = value" line. 'section' is the name inside the
 * last [brackets] seen, or "" before any. The three strings are only valid
 * during the call (they live in kv_parse's local buffers): copy what you keep. */
typedef void (*KvCallback)(void *ctx, const char *section, const char *key, const char *value);

/* Parses 'text' (0-terminated, only read), calling 'fn(ctx, ...)' for every
 * entry, in the order of the file. Lines starting with '#' are comments.
 * 'ctx' is passed through untouched (the caller's own struct).
 *
 * Returns the number of DAMAGED lines, 0 for a clean text: a line that is
 * neither empty, a comment, a "[section]" nor "key = value" (it is skipped);
 * a "[section" with no ']'; an empty key (skipped); and a key, section or
 * value too long for KV_MAX_KEY / KV_MAX_VALUE (it is cut, and a cut entry
 * is still handed to 'fn'). A file a person may edit ignores the count
 * (write '(void)kv_parse(...)'); a file only the program writes can treat
 * any count above 0 as damage. */
int kv_parse(const char *text, KvCallback fn, void *ctx);

/* Parses a whole number (base 10) into '*out'. Returns false (and leaves
 * '*out' alone) unless ALL of 'text' was a number. No range check beyond
 * what a long holds: the caller clamps. */
bool kv_parse_int(const char *text, long *out);

/* Loads the file at 'path' and parses it (the file's buffer is freed before
 * returning). Returns false if it can't be read; 'fn' is then never called. */
bool kv_parse_file(const char *path, KvCallback fn, void *ctx);

/* Writes 'len' bytes of 'text' to 'path' SAFELY: to "<path>.tmp" first,
 * then renames it over the old file, so a crash mid-write can't leave a
 * half-written file (no fsync: a power cut can still lose a fresh save,
 * TECH_DEBT TD-033). False, with a log line, if either step failed. */
bool kv_write_file(const char *path, const char *text, size_t len);

/* Builds the full path of 'file_name' in the game's save folder into 'out'
 * ('size' bytes; the folder is made if needed). False if there is no such
 * folder, or if the path did not fit. This is the ONE place that decides
 * where a game's files (save, scores, stats, achievements) are kept:
 *   - normally where SDL_GetPrefPath puts them for GAME_SAVE_ORG and
 *     GAME_SAVE_APP (game/game_info.h): on Linux
 *     $XDG_DATA_HOME/<org>/<app>/, by default ~/.local/share/<org>/<app>/;
 *     on macOS ~/Library/Application Support/<org>/<app>/; on Windows
 *     %APPDATA%\<org>\<app>\;
 *   - with the environment variable PERDIA_SAVE_DIR set (and not empty):
 *     <PERDIA_SAVE_DIR>/<org>/<app>/, on every system: the variable names a
 *     HOME folder that holds one folder per organisation and application, not
 *     the save folder itself (the folders under it are created as needed).
 *     For a run that must not read or change the player's own files: tools/capture_media.py gives
 *     each recording a throwaway folder this way, and a test or a second
 *     profile can do the same (PERDIA_SAVE_DIR=/tmp/try ./perdia_sample).
 * Per game (systems/kvfile_pref.c reads game/game_info.h): not in the
 * library a host links; a host calls kv_pref_path_in. */
bool kv_pref_path(const char *file_name, char *out, size_t size);

/* kv_pref_path with the folder's organisation 'org' and application 'app'
 * named by the caller (both BORROWED, only read): the same folder rules,
 * PERDIA_SAVE_DIR included, for a program that is not a game (a host:
 * core/host_settings.h). Depends on no game. */
bool kv_pref_path_in(const char *org, const char *app, const char *file_name, char *out, size_t size);

/* M14: builds a file in a buffer, one printf-style piece at a time. Writes
 * at buffer + *used and moves *used on; false if it doesn't fit (the
 * caller gives up: a cut-off file must never be written). Used by every
 * *_format function (save, scores, stats, achievements), which each had
 * their own copy of these lines. The VARARG_FUNC note lets the compiler
 * check the format string against the arguments, as it does for printf. */
bool kv_appendf(char *buffer, size_t size, size_t *used, SDL_PRINTF_FORMAT_STRING const char *fmt, ...)
    SDL_PRINTF_VARARG_FUNC(4);
