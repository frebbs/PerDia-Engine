/* =============================================================================
 * states/howto.h: what a HOW TO PLAY page is made of
 *
 * The screen (states/howto.c) is the engine's; the PAGES are the game's: it
 * supplies them with game_howto_pages() (in its own game/howto_pages.c).
 * Each page is a coloured heading and up to eight ROWS. A row is a sprite
 * (the same one the game draws), a name in its own colour, and a line saying
 * what it is and does; a row with no sprite (icon = ART_COUNT) is a "key and
 * what it does" row for the controls page.
 *
 * Engine 0.30 (all optional; a table written before works unchanged):
 *   - A KEYS row: icon = HOWTO_KEYS_OF(ACTION_FIRE) prints the keys the
 *     player has bound to that action NOW (after any rebinding on the
 *     controls screen), "LEFT CTRL OR Z", in the key column; the row's
 *     name, if not "", goes in front ("HOLD LEFT CTRL OR Z").
 *   - A picture of the game's own: where a row's image is not loaded (no
 *     file, or GRAPHICS = VECTORS), the screen asks the game's
 *     GAME_HOWTO_PICTURE hook (game/game_info.h) to draw the thing's vector
 *     shape; without the hook, or when it answers false, a bright dot.
 *     The hook, named in game_info.h:
 *         #define GAME_HOWTO_PICTURE my_howto_picture
 *         bool my_howto_picture(struct Renderer *r, const struct HowtoRow *row,
 *                               float x, float y, float size, float time);
 *     draws 'row' (switch on row->icon) centred on (x, y), about 'size'
 *     tall, 'time' the screen's clock in seconds; it returns true if it
 *     drew. A thing with only a vector shape gets an art.def line all the
 *     same (the file never needs to exist) so its row can name it.
 *   - The key column is as wide as the page's widest key words (plus
 *     HOWTO_KEY_GAP), not a fixed 420.
 *
 * Every example game supplies pages (sample, arena, rooms, orbit, halls:
 * each game/howto_pages.c). The pattern: a hook the game defines and the
 * engine calls, returning a pointer into a static const table that the
 * game owns for the whole run; the screen only borrows and reads it.
 * The read-only accessors (howto_title, howto_line...) are below; states/
 * state.h includes this file, so its includers see them too.
 *
 * Example (from sample/game/howto_pages.c):
 *     static const HowtoPage PAGES[] = {
 *         { "CONTROLS", "KEYS AND WHAT THEY DO", { 0.3f, 0.9f, 1.0f, 1.0f }, 2, {
 *             { HOWTO_KEYS_OF(ACTION_FIRE), WHITE, GOLD, false, "HOLD", "FIRE" },
 *             { HOWTO_KEYS_OF(ACTION_MENU), WHITE, GOLD, false, "", "PAUSE" },
 *         } },
 *     };
 *     const HowtoPage *game_howto_pages(int *count)
 *     {
 *         *count = (int)(sizeof PAGES / sizeof PAGES[0]);
 *         return PAGES;
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include "render/renderer.h"
#include "render/art.h"   /* ArtId: the game's list of images */
#include "input/input.h"  /* Action, Input: a KEYS row prints an action's keys */

/* The most rows a page holds (the size of HowtoPage.rows). */
enum { HOWTO_ROWS_MAX = 8 };

/* One row of a page. The strings are BORROWED: string literals in the
 * game's table, which live for the whole run. The vector font draws
 * printable ASCII (render/vecfont.h); the engine's screens write their
 * words in capitals. */
typedef struct HowtoRow {
    ArtId       icon;      /* its sprite; ART_COUNT = a text row (the controls page); HOWTO_KEYS_OF(..) = a KEYS row */
    Color       tint;      /* multiplies the sprite */
    Color       color;     /* the name's colour and the row's accent */
    bool        ring;      /* a ring round the sprite (something special) */
    const char *name;      /* the row's name (a controls row: the key) */
    const char *text;      /* the line saying what it is or does */
} HowtoRow;

/* A KEYS row's icon (engine 0.30): a value past ART_COUNT that carries the
 * action, so a table names it with the compiler checking the name, and no
 * field is added to HowtoRow (an older table, written without that field,
 * would warn about a missing initializer). Such an icon is never an image:
 * the screen turns it back into the action with howto_keys_action and
 * never hands it to art_get. */
#define HOWTO_KEYS_OF(action) ((ArtId)((int)ART_COUNT + 1 + (int)(action)))

/* One page: a heading, a line under it and its rows. Only the first
 * 'row_count' of rows[] are shown. */
typedef struct HowtoPage {
    const char *title;
    const char *subtitle;  /* the smaller line under the heading */
    Color       color;     /* the heading's colour */
    int         row_count; /* rows used, 0 .. HOWTO_ROWS_MAX (a number outside that is held to it: howto_line_count) */
    HowtoRow    rows[HOWTO_ROWS_MAX];
} HowtoPage;

/* THE GAME SUPPLIES THIS: its pages, and how many through '*count' (at
 * least one). The pointer is into a static table: never free it. */
const HowtoPage *game_howto_pages(int *count);

/* The screen's layout of a row, also read by the tests. */
enum {
    HOWTO_KEY_GAP    = 48,    /* a text row: the room between the widest key words and the text, px */
    HOWTO_TEXT_X     = 240,   /* a row with a sprite: where its name and text start, px */
};

/* Read-only views of the game's pages (defined in states/howto.c), for the
 * screen and the tests. An out-of-range page or line gives "" (or 0, or
 * false). The strings are BORROWED from the game's static table: never
 * free them. */
int         howto_page_count(void);           /* how many pages the game supplies */
const char *howto_title(int page);
int         howto_line_count(int page);
const char *howto_line(int page, int line);   /* a row's text */
const char *howto_name(int page, int line);   /* a row's name (a controls row's key) */
bool        howto_has_icon(int page, int line);   /* false: a controls row (a text or KEYS row) */

/* Whether a row is a KEYS row, and the action whose keys it prints
 * (written to '*action'; nothing is written for any other row). */
bool        howto_keys_action(int page, int line, Action *action);

/* The keys bound to 'action' in 'in' right now, as the screen prints them:
 * up to two keys and the mouse button, joined by " OR " ("LEFT CTRL OR
 * MOUSE LEFT"), in capitals; "-" when nothing is bound. Written into the
 * caller's buffer 'out' of 'size' bytes (cut short to fit, always ended
 * with '\0'); returns 'out'. 'in' is only read. */
const char *howto_keys_words(const Input *in, Action action, char *out, size_t size);

/* What a text row prints in its key column: its name, or for a KEYS row
 * the name (if any), a space and howto_keys_words. Into 'out' as above;
 * returns 'out' ("" for a row with a sprite, or out of range). */
const char *howto_key_words(const Input *in, int page, int line, char *out, size_t size);

/* The width of a page's key column, px: its widest key words (at
 * tune.howto_name_size) plus HOWTO_KEY_GAP. A text row's line starts this
 * far right of its key. 0 for a page without text rows. */
float       howto_key_column(const Input *in, int page);
