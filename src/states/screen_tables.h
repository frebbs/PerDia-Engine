/* =============================================================================
 * states/screen_tables.h: the engine's screens as tables of parts: each
 * screen's default table, its lines of words and its own kinds of part
 *
 * Every screen round a game is drawn from a ScreenLayout
 * (ui/screen_layout.h): a table of parts in drawing order, made when the
 * screen opens. The title's is ui/title_layout.h's; the other nine are
 * here. Each <screen>_layout_default fills the table with that screen as
 * it has always been, from the tuned numbers (tune.<screen>_*), and the
 * game's GAME_SCREEN_LAYOUT hook (game/game_info.h) is then handed it to
 * move, restyle, remove and add parts. A game that names no hook has every
 * screen as it was, vertex for vertex (tests/test_screens_menus.c,
 * tests/test_screens_pages.c).
 *
 * WHAT A GAME FINDS IN A TABLE. The shared kinds (BACKDROP, VEIL, PANEL,
 * HEADING, RULE, TEXT, MENU, HINT) are found by kind:
 *     screen_layout_part(layout, SCREEN_PART_MENU, -1)
 * A TEXT part by the id of the line of words it shows (the *_TEXT_* names
 * below; a TEXT part with words of its own has them in part.text). What
 * only one screen has is a part of that screen's OWN KIND (the *_PART_*
 * names below, numbered from SCREEN_PART_OWN in each screen):
 *     screen_layout_part(layout, (ScreenPartKind)HISCORES_PART_TABLE, -1)
 * An own part is drawn by its screen INSIDE THE PART'S BOX: move it
 * (anchor, offset) and it is drawn there; change its width and height and
 * it is drawn smaller or larger to fit, keeping its shape
 * (screen_fit_begin); remove it and it is not drawn. The controls' two own
 * parts are the exception, noted below: they follow the MENU's rows.
 *
 * The screens, in drawing order (the names in capitals are own kinds):
 *   launch        BACKDROP, HEADING, RULE, MENU, CRAFT, TEXT dev, TEXT
 *                 hi-score, TEXT about the mode, HINT
 *   pause         VEIL (over the frozen game), PANEL, HEADING, MENU
 *   settings      BACKDROP, HEADING, MENU, HINT
 *   accessibility BACKDROP, HEADING, MENU, TEXT about the row, HINT
 *   controls      BACKDROP, HEADING, HEADS, MENU, TABLE, HINT, TEXT
 *                 listening, TEXT note
 *   how to play   BACKDROP, VEIL, HEADING, HEAD, ROWS, DOTS, HINT
 *   high scores   BACKDROP, HEADING, RULE, TEXT table, TEXT date, TABLE, HINT
 *   achievements  BACKDROP, HEADING, TEXT count, LIST, STATS, HINT
 *   name entry    BACKDROP, HEADING, TEXT rank, TEXT score, TEXT prompt,
 *                 LETTERS, HINT
 *
 * Pure functions on the caller's ScreenLayout: they read the tuning and the
 * game's lists (how many settings, how many actions), keep nothing and need
 * no App, so a lab or a test makes a table by hand.
 *
 * A GAME LEAVES ROWS OUT of the two option menus with switches in its
 * game/game_info.h (no function: the name alone is the answer):
 *     #define GAME_SETTINGS_NO_GRAPHICS 1     // settings_rows: also _NO_BACKGROUND, _NO_CRT
 *     #define GAME_ACCESS_NO_COLOUR_AID 1     // access_rows: also _NO_AUTOFIRE, _NO_HUD_SIZE
 *
 * Example (from orbit/game/title.c):
 *     static void pause_layout(ScreenLayout *layout)
 *     {
 *         ScreenPart *p = put(layout, SCREEN_PART_VEIL, HUD_MIDDLE_LEFT, PAUSE_VEIL_W * 0.5f, 0.0f);
 *         if (p != NULL) {
 *             p->width = PAUSE_VEIL_W;
 *             p->height = (float)GAME_HEIGHT;
 *             p->words.color.a = PAUSE_VEIL;
 *         }
 *         screen_layout_remove(layout, screen_layout_find(layout, SCREEN_PART_PANEL, -1));   // (no such part: nothing removed)
 *         p = put(layout, SCREEN_PART_HEADING, HUD_TOP_LEFT, COLUMN_X, HEADING_Y);
 *         if (p != NULL) p->size = HEADING_SIZE;
 *         p = put(layout, SCREEN_PART_MENU, HUD_MIDDLE_LEFT, COLUMN_X, 40.0f);
 *         if (p != NULL) p->height = PAUSE_ROW;
 *     }
 * Example (from labs/game/lab_screen_layout.c: a part of a screen's own kind moved, made smaller, a PANEL put under it):
 *     ScreenPart *table = put(l, HISCORES_PART_TABLE, -1, HUD_MIDDLE_RIGHT, -480.0f, 20.0f);
 *     table->width *= 0.7f;    // its drawing is scaled to fit and keeps its shape
 *     table->height *= 0.7f;
 * ============================================================================= */
#pragma once

#include "ui/screen_layout.h"

/* ---- Launch (states/launch.c) ------------------------------------------------ */

/* Its lines of words: the best score of the chosen mode and difficulty,
 * the game's line about the mode, and (Debug builds, F8) the cheat's note. */
enum { LAUNCH_TEXT_HISCORE, LAUNCH_TEXT_ABOUT, LAUNCH_TEXT_DEV };
/* Its own kind: the chosen craft's picture, name and lines of numbers. */
enum { LAUNCH_PART_CRAFT = SCREEN_PART_OWN };
/* The launch screen's table. */
void launch_layout_default(ScreenLayout *l);

/* ---- Pause (states/pause.c) -------------------------------------------------- */

/* The pause menu's table: no backdrop (the frozen game is under it), a VEIL
 * over the whole screen, a PANEL, the heading and the menu. */
void pause_layout_default(ScreenLayout *l);

/* ---- Settings and accessibility (states/settings.c, states/access.c) --------- */

/* The settings' table. The MENU part's row height and words' size are
 * worked out from how many rows this game has (its own settings add some). */
void settings_layout_default(ScreenLayout *l);
/* The settings screen's rows for this game: writes the rows shown, in
 * order, into 'rows' (an array of at least SETTINGS_ROWS_MAX ints the
 * CALLER owns; each 0 GRAPHICS, 1 BACKGROUND, 2 GLOW, 3 CRT EFFECT,
 * 4 VOLUME, 5 MUSIC, 6 FULLSCREEN, 7 RENDER, 8 FRAME RATE, 9 VSYNC,
 * 10 PERFORMANCE, then from SETTINGS_ROW_GAME one for each setting of the
 * game's game/settings.def, then ACCESSIBILITY, CONTROLS and BACK) and
 * returns how many: every one but those the game's
 * GAME_SETTINGS_NO_GRAPHICS / _NO_BACKGROUND / _NO_CRT switches turn off
 * (game/game_info.h; a game with no art files has no pictures for the
 * first two to switch, a lit 3D world no use for the arcade tube's look).
 * BACK is always the last. The setting behind a row left out stays at its
 * default (save_settings_hold, systems/save.h). */
enum { SETTINGS_ROW_GAME = 11, SETTINGS_ROWS_MAX = SETTINGS_ROW_GAME + 8 + 3 };   /* 8: SAVE_GAME_SETTINGS_MAX, the most settings a game lists */
int settings_rows(int rows[]);

/* The accessibility screen's one line of words: what the selected option does. */
enum { ACCESS_TEXT_INFO };
/* The accessibility screen's table. */
void access_layout_default(ScreenLayout *l);
/* The accessibility screen's rows for this game: writes the options shown,
 * in order, into 'rows' (an array of at least ACCESS_ROWS_MAX ints the
 * CALLER owns; each 0 REDUCE FLASHING, 1 COLOUR AID, 2 GAME SPEED,
 * 3 AUTO-FIRE, 4 HUD SIZE, 5 SCREEN SHAKE, 6 BACK) and returns how many:
 * every one but those the game's GAME_ACCESS_NO_AUTOFIRE / _NO_COLOUR_AID /
 * _NO_HUD_SIZE switches turn off; BACK is always the last. */
enum { ACCESS_ROWS_MAX = 7 };
int access_rows(int rows[]);

/* ---- Controls (states/controls.c) -------------------------------------------- */

/* Its lines of words: what to press while a slot is listening (the HINT
 * part is empty meanwhile), and the note about the keys that always work. */
enum { CONTROLS_TEXT_LISTEN, CONTROLS_TEXT_NOTE };
/* Its own kinds: the column headings (KEY 1, KEY 2, MOUSE) and the table
 * (each action's words and slots, and the chevrons round the selected
 * row). Both stand in the MENU's rows: their y is the menu's, wherever a
 * game puts it; a part's own box gives the columns' left edge and width.
 * Their height is not read. */
enum { CONTROLS_PART_HEADS = SCREEN_PART_OWN, CONTROLS_PART_TABLE };
/* The controls' table. The MENU part's row height and words' size come
 * from how many actions the game lists. With a theme that frames a menu or
 * numbers its rows (ui/theme.h: frame, row_numbers) the MENU part is as
 * wide as the key table and the two own parts stand holo_indent inside it,
 * so the frame goes round the table and the numbers beside it; with the
 * arcade look the menu keeps its own narrower width. */
void controls_layout_default(ScreenLayout *l);

/* ---- How to play (states/howto.c) -------------------------------------------- */

/* Its own kinds: the page's head (its title in its colour, the line under
 * it, what it is about, the arrows either side), the page's rows (a
 * picture or a key, and words), and the dots that count the pages. */
enum { HOWTO_PART_HEAD = SCREEN_PART_OWN, HOWTO_PART_ROWS, HOWTO_PART_DOTS };
/* The how-to-play screen's table. */
void howto_layout_default(ScreenLayout *l);

/* ---- High scores (states/hiscores.c) ----------------------------------------- */

/* Its lines of words: which table ("< CLASSIC >  < NORMAL >") and, for the
 * Daily table, whose day it is (no words on the others). */
enum { HISCORES_TEXT_TABLE, HISCORES_TEXT_DATE };
/* Its own kind: the column headings and the ten rows. */
enum { HISCORES_PART_TABLE = SCREEN_PART_OWN };
/* The high scores' table. */
void hiscores_layout_default(ScreenLayout *l);

/* ---- Achievements (states/achievements.c) ------------------------------------ */

/* Its line of words under the heading: how many are unlocked, or the way
 * back from the STATS page. */
enum { ACHIEVEMENTS_TEXT_SUB };
/* Its own kinds: the scrolling list, and the STATS page's two columns.
 * Each draws on its own page only (LEFT / RIGHT switch), so both are in
 * the one table. */
enum { ACHIEVEMENTS_PART_LIST = SCREEN_PART_OWN, ACHIEVEMENTS_PART_STATS };
/* The achievements' table. */
void achievements_layout_default(ScreenLayout *l);

/* ---- Name entry (states/name_entry.c) ---------------------------------------- */

/* Its lines of words: the place taken, and the score and wave. (The prompt
 * is a TEXT part with words of its own, found by id NAME_ENTRY_TEXT_PROMPT.) */
enum { NAME_ENTRY_TEXT_RANK, NAME_ENTRY_TEXT_SCORE, NAME_ENTRY_TEXT_PROMPT };
/* Its own kind: the three letters, their cursor and OK. */
enum { NAME_ENTRY_PART_LETTERS = SCREEN_PART_OWN };
/* The name entry's table. */
void name_entry_layout_default(ScreenLayout *l);

/* ---- The list of save slots (states/slots.c) -------------------------------- */

/* Its line of words under the heading: what the list is for ("CHOOSE WHERE
 * THIS GAME IS KEPT"). */
enum { SLOTS_TEXT_SUB };
/* Its own kind: the rows of slots and, when it is open, the question under
 * them (ui/slot_list.h). The part's box is where the rows are: its top-left
 * and width; the pointer reads the same box. */
enum { SLOTS_PART_LIST = SCREEN_PART_OWN };
/* The list of save slots' table. */
void slots_layout_default(ScreenLayout *l);
