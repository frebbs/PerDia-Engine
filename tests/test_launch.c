/* =============================================================================
 * tests/test_launch.c: the launch screen's lines under a craft, with no window
 *
 * states/launch_lines.h builds the lines of numbers the launch screen shows
 * under the chosen craft, as a pure function, so they are checked here as
 * text: the engine's default line is exactly the one the screen has always
 * printed; a function's lines are used as they are, clamped and ended
 * safely; a function may answer none; and the game this test is built with
 * gets its own lines (GAME_LAUNCH_LINES) or the default from its ShipDefs.
 *
 * Names carry an ll_ prefix: this test is built with every game, and
 * test_common.h brings in that game's own headers.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"
#include "game/game_info.h"
#include "game/ship.h"
#include "states/launch_lines.h"

/* Two lines, as a game without shots might write them. */
static int ll_two(int ship, char lines[][LAUNCH_LINE_LEN], int max)
{
    int n = 0;
    if (n < max) SDL_snprintf(lines[n++], LAUNCH_LINE_LEN, "CRAFT %d", ship);
    if (n < max) SDL_snprintf(lines[n++], LAUNCH_LINE_LEN, "NO SHOTS AT ALL");
    return n;
}

/* None: the launch screen then shows the name and the line about it alone. */
static int ll_none(int ship, char lines[][LAUNCH_LINE_LEN], int max)
{
    (void)ship;
    (void)lines;
    (void)max;
    return 0;
}

/* A careless function: fills every row to the brim with no '\0' and claims
 * more lines than there is room for. */
static int ll_careless(int ship, char lines[][LAUNCH_LINE_LEN], int max)
{
    (void)ship;
    for (int i = 0; i < max; i++) SDL_memset(lines[i], 'X', LAUNCH_LINE_LEN);
    return max + 5;
}

/* A function that answers a negative count. */
static int ll_negative(int ship, char lines[][LAUNCH_LINE_LEN], int max)
{
    (void)ship;
    (void)lines;
    (void)max;
    return -3;
}

/* The default line is the one the launch screen printed before the hook:
 * three numbers, three spaces apart, rounded to whole percents. */
static void test_default_line(void)
{
    char lines[LAUNCH_LINES_MAX][LAUNCH_LINE_LEN];
    CHECK(launch_lines_stats(lines, LAUNCH_LINES_MAX, 1.0f, 1.0f, 1) == 1);
    CHECK(strcmp(lines[0], "SPEED 100%   SHOT SPEED 100%   SHOTS 1") == 0);
    CHECK(launch_lines_stats(lines, 1, 1.25f, 0.849f, 3) == 1);
    CHECK(strcmp(lines[0], "SPEED 125%   SHOT SPEED 85%   SHOTS 3") == 0);
    CHECK(launch_lines_stats(lines, 0, 1.0f, 1.0f, 1) == 0);   /* no room: nothing */
}

/* A function's lines are used as written; none is an answer too. */
static void test_function_lines(void)
{
    char lines[LAUNCH_LINES_MAX][LAUNCH_LINE_LEN];
    SDL_memset(lines, 'Q', sizeof lines);   /* sizeof an array: all its bytes */
    CHECK(launch_lines_from(ll_two, 2, lines, LAUNCH_LINES_MAX) == 2);
    CHECK(strcmp(lines[0], "CRAFT 2") == 0 && strcmp(lines[1], "NO SHOTS AT ALL") == 0);
    CHECK(lines[2][0] == '\0' && lines[3][0] == '\0');   /* the rows after the count are emptied */
    CHECK(launch_lines_from(ll_two, 0, lines, 1) == 1 && strcmp(lines[0], "CRAFT 0") == 0);   /* room for one */

    CHECK(launch_lines_from(ll_none, 0, lines, LAUNCH_LINES_MAX) == 0);
    CHECK(lines[0][0] == '\0');
    CHECK(launch_lines_from(ll_none, 0, lines, 0) == 0);
}

/* A count out of range is clamped and every line comes back ended. */
static void test_careless_function(void)
{
    char lines[LAUNCH_LINES_MAX][LAUNCH_LINE_LEN];
    CHECK(launch_lines_from(ll_careless, 0, lines, LAUNCH_LINES_MAX) == LAUNCH_LINES_MAX);
    for (int i = 0; i < LAUNCH_LINES_MAX; i++) CHECK(strlen(lines[i]) == LAUNCH_LINE_LEN - 1);
    CHECK(launch_lines_from(ll_careless, 0, lines, 2) == 2);
    CHECK(launch_lines_from(ll_negative, 0, lines, LAUNCH_LINES_MAX) == 0);
}

/* The game this test is built with: its own lines, or the default line made
 * from its ShipDefs. Either way every craft gets at most the room there is,
 * each line ended. */
static void test_this_game(void)
{
    for (int s = 0; s < SHIP_COUNT; s++) {
        char lines[LAUNCH_LINES_MAX][LAUNCH_LINE_LEN];
        const int n = launch_lines_for(s, lines, LAUNCH_LINES_MAX);
        CHECK(n >= 0 && n <= LAUNCH_LINES_MAX);
        for (int i = 0; i < n; i++) CHECK(SDL_strnlen(lines[i], LAUNCH_LINE_LEN) < LAUNCH_LINE_LEN);
        char want[LAUNCH_LINES_MAX][LAUNCH_LINE_LEN];
#ifdef GAME_LAUNCH_LINES
        const int wanted = launch_lines_from(GAME_LAUNCH_LINES, s, want, LAUNCH_LINES_MAX);
#else
        const ShipDef *def = ship_def((ShipType)s);
        const int wanted = launch_lines_stats(want, LAUNCH_LINES_MAX, def->speed, def->shot_speed, tune.player_shots + def->extra_shots);
        CHECK(n == 1);
#endif
        CHECK(n == wanted);
        for (int i = 0; i < n && i < wanted; i++) CHECK(strcmp(lines[i], want[i]) == 0);
    }
}

int main(void)
{
    printf("test_launch\n");
    test_default_line();
    test_function_lines();
    test_careless_function();
    test_this_game();
    return test_finish();
}
