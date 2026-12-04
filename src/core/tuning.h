/* =============================================================================
 * core/tuning.h: the gameplay numbers, as one struct (M15)
 *
 * Every number listed in core/tuning_engine_list.h (the engine's) and in the
 * game's game/tuning_list.h (its own) becomes a field of Tuning, and the
 * game uses ONE Tuning: the global 'tune'. Rules read tune.player_speed
 * where they used to have 900.0f written in the code.
 *
 * Where the values come from: the engine's defaults (core/tuning_engine.cfg)
 * with the game's data/tuning.cfg on top, baked into the game at build
 * time (tools/bake_tuning.py -> <build>/generated/tuning_values.h). 'tune'
 * starts with them already in it (its initial value, built at compile
 * time), so nothing has to be called before using it, and the game, the
 * tests and a Release build all play the same numbers. A Debug build may
 * re-read data/tuning.cfg while running (tuning_load_file, F7) to try a
 * change before rebuilding.
 *
 * Why a global? It's read-only data for the rules, there's exactly one, and
 * passing it to every function would add a parameter everywhere. The
 * World's own state stays in the World; 'tune' is the constants it replaces.
 *
 * Every game on the engine uses it (the engine's own code too: menus, HUD,
 * difficulty). The pattern is an X-macro list expanded twice: here into the
 * fields of Tuning, in tuning.c into the TuneInfo table (name, range, doc)
 * that loading and the tests walk. The table and 'tune' are static data,
 * alive for the whole program; nothing here allocates.
 *
 * Example (from sample/game/world.c, src/core/difficulty.c and, in a Debug
 * build, src/states/play.c on F7):
 *     return SDL_clamp(tune.player_shots + ship_def(w->ship)->extra_shots, 1, SHOT_MAX);
 *     p->lives = tune.difficulty_lives[i];
 *     tuning_load_file(&tune, PERDIA_ENGINE_TUNING_FILE);   // the engine's defaults first...
 *     tuning_load_file(&tune, PERDIA_TUNING_FILE);       // ...then the game's file on top
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* The struct: one field per line of tuning_list.h. '#define TF(...) float
 * name;' makes each TF line a float field; then the list is included, and
 * the macros are removed again so the next use can define them its own way. */
typedef struct Tuning {
#define TF(name, lo, hi, doc) float name;
#define TI(name, lo, hi, doc) int name;
#define TFA(name, count, lo, hi, doc, cols) float name[count];
#define TIA(name, count, lo, hi, doc, cols) int name[count];
#include "core/tuning_engine_list.h"   /* the engine's numbers... */
#include "game/tuning_list.h"       /* ...then the game's own */
#undef TF
#undef TI
#undef TFA
#undef TIA
#undef TSECTION
} Tuning;

/* The numbers in use. Defined in tuning.c; 'extern' here says "it exists,
 * somewhere": every file that includes this sees the same one. */
extern Tuning tune;

/* What kind of row a TuneInfo is: a heading (TSECTION), a float number or
 * row of floats (TF, TFA), or an int number or row of ints (TI, TIA). */
typedef enum TuneType { TUNE_SECTION, TUNE_FLOAT, TUNE_INT } TuneType;

/* One row of the table that describes the numbers (for loading and the
 * tests). A TUNE_SECTION row is a heading: only 'key' (its title) and 'type'
 * are set. The strings point at string literals compiled into the program:
 * never free them, they live as long as the program. */
typedef struct TuneInfo {
    /* Ordered largest-first (pointers, size_t and doubles are 8 bytes, the
     * enum and int 4): the compiler then needs no padding between fields. */
    const char *key;     /* "player_speed" (for a section: its title) */
    size_t      offset;  /* where the field is in a Tuning: offsetof(Tuning, player_speed) */
    double      lo, hi;  /* the allowed range; tuning_parse clamps a value into it */
    const char *doc;     /* the one-line meaning from the list */
    const char *cols;    /* M16, per-type entries: what each column is ("easy normal hard insane") */
    TuneType    type;
    int         count;   /* 1 for a single number; M16: the row length of a per-type entry */
} TuneInfo;

/* The most numbers one per-type entry (TFA, TIA) may have. */
enum { TUNING_MAX_COLS = 16 };   /* the longest per-type row (M16) */

/* The table, read-only: tuning_count rows (sections included), and the row
 * at 'index' (a borrowed pointer into static data; NULL outside
 * 0 .. tuning_count() - 1). Loop k from 0 to tuning_count() to visit all. */
int             tuning_count(void);          /* rows in the table, sections included */
const TuneInfo *tuning_info(int index);      /* NULL outside 0..count-1 */

/* Puts every value of 't' (out) back to the one baked into the build. */
void tuning_reset(Tuning *t);

/* Reads "name = value" lines from 'text' (in, borrowed, a NUL-terminated
 * string) over the current values in 't' (in and out). An entry with an
 * unknown name, a NaN, or not exactly as many numbers as its row has is
 * logged and skipped; values are clamped to min..max and rounded for ints.
 * Returns how many entries were set. */
int  tuning_parse(Tuning *t, const char *text);

/* The same from the file at 'path' (borrowed); false if it can't be read
 * (nothing changes). Logs how many values it set. */
bool tuning_load_file(Tuning *t, const char *path);

/* True if every value in 't' (read only) is the one baked into the build. */
bool tuning_is_baked(const Tuning *t);
