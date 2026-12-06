/* =============================================================================
 * states/launch_lines.h: the lines of numbers under a craft on the launch screen
 *
 * The launch screen (states/launch.c) shows the chosen craft: its picture,
 * its name, its line about it, and under that LINES of numbers. Which lines
 * is the game's choice. A game that names no hook gets the engine's one line,
 * the numbers of the shooters it grew out of:
 *     SPEED 100%   SHOT SPEED 100%   SHOTS 1
 * from ShipDef's speed, shot_speed and extra_shots (game/ship.h) and the
 * tuned tune.player_shots. A game without shots, or with other numbers to
 * show, names its own function in game/game_info.h:
 *     #include "states/launch_lines.h"   (LAUNCH_LINE_LEN)
 *     int my_launch_lines(int ship, char lines[][LAUNCH_LINE_LEN], int max);
 *     #define GAME_LAUNCH_LINES my_launch_lines
 * It writes up to 'max' lines for craft 'ship' (a ShipType, passed as an int
 * so this header needs no game header) and returns how many: 0 for none, and
 * the launch screen then shows the name and the line about it alone. The
 * word the screens use for a craft is the game's too: GAME_WORD_CRAFT
 * (core/words.h).
 *
 * Pattern: the lines are built by a PURE function (launch_lines_for: no
 * drawing, no state) into an array the caller owns, so tests and the labs
 * can see exactly what the launch screen will print, and the screen only
 * draws them.
 *
 * Ownership: 'lines' is the CALLER's array (often a local one on the
 * stack), BORROWED by the hook for the call; nothing here keeps a pointer.
 * Each line holds at most LAUNCH_LINE_LEN - 1 characters and its '\0'
 * (snprintf cuts a longer one). Use the vector font's characters only.
 *
 * Example (as the removed LAUNCH LINES lab did it):
 *     char lines[LAUNCH_LINES_MAX][LAUNCH_LINE_LEN];
 *     const int n = launch_lines_for(SHIP_BALANCED, lines, LAUNCH_LINES_MAX);
 *     for (int i = 0; i < n; i++) font_draw_text(r, lines[i], ...);
 * ============================================================================= */
#pragma once

enum {
    LAUNCH_LINE_LEN  = 64,   /* one line, with its '\0' */
    LAUNCH_LINES_MAX = 4,    /* lines the launch screen shows at most */
};

/* A function that writes a craft's lines: the shape of GAME_LAUNCH_LINES.
 * 'char lines[][LAUNCH_LINE_LEN]' is a pointer to rows of LAUNCH_LINE_LEN
 * chars (an array parameter is really a pointer to its first row), so
 * lines[i] is row i. Returns how many rows it wrote. */
typedef int (*LaunchLinesFn)(int ship, char lines[][LAUNCH_LINE_LEN], int max);

/* The engine's default line: "SPEED 100%   SHOT SPEED 100%   SHOTS 1" from a
 * speed and a shot speed (1 = 100%) and the shots in flight at once. Writes
 * it as lines[0] and returns 1 (0, writing nothing, when 'max' < 1). */
int launch_lines_stats(char lines[][LAUNCH_LINE_LEN], int max, float speed, float shot_speed, int shots);

/* Asks 'fn' for craft 'ship''s lines and keeps the answer safe to draw: the
 * count is clamped to 0..max, every returned line is ended with '\0' even
 * if the function forgot, and the rows after the count are emptied. Returns
 * the count. 'fn' may not be NULL. */
int launch_lines_from(LaunchLinesFn fn, int ship, char lines[][LAUNCH_LINE_LEN], int max);

/* The lines the launch screen shows for craft 'ship': the game's own when it
 * names GAME_LAUNCH_LINES (through launch_lines_from), otherwise the default
 * line from ship_def(ship) and tune.player_shots. Returns how many (0..max). */
int launch_lines_for(int ship, char lines[][LAUNCH_LINE_LEN], int max);
