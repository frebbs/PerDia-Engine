/* =============================================================================
 * states/launch_lines.c: a craft's lines of numbers (see launch_lines.h)
 *
 * Pure text building: no drawing, no state, nothing kept. The launch screen
 * draws what launch_lines_for returns; the tests and the labs call it too.
 * ============================================================================= */

#include "states/launch_lines.h"

#include <SDL3/SDL.h>   /* SDL_snprintf, SDL_memset */
#include "core/tuning.h"      /* tune.player_shots: the default line's shots */
#include "core/words.h"       /* the default line's words (GAME_WORD_LAUNCH_*); GAME_LAUNCH_LINES, if the game names one */
#include "game/ship.h"        /* ship_def: the default line's numbers */

int launch_lines_stats(char lines[][LAUNCH_LINE_LEN], int max, float speed, float shot_speed, int shots)
{
    if (max < 1) return 0;
    /* +0.5 then (int): rounds a share to the nearest whole percent. */
    SDL_snprintf(lines[0], LAUNCH_LINE_LEN, GAME_WORD_LAUNCH_SPEED " %d%%   " GAME_WORD_LAUNCH_SHOT_SPEED " %d%%   " GAME_WORD_LAUNCH_SHOTS " %d", (int)(speed * 100.0f + 0.5f),
                 (int)(shot_speed * 100.0f + 0.5f), shots);
    return 1;
}

int launch_lines_from(LaunchLinesFn fn, int ship, char lines[][LAUNCH_LINE_LEN], int max)
{
    if (max < 1) return 0;
    int n = fn(ship, lines, max);
    n = SDL_clamp(n, 0, max);   /* a count out of range never reads past the array */
    for (int i = 0; i < n; i++) lines[i][LAUNCH_LINE_LEN - 1] = '\0';   /* ended, whatever the function wrote */
    /* sizeof lines[0] is one row's bytes (LAUNCH_LINE_LEN): the rows after
     * the count are emptied, so a caller that draws all 'max' draws nothing more. */
    if (n < max) SDL_memset(lines[n], 0, sizeof lines[0] * (size_t)(max - n));
    return n;
}

int launch_lines_for(int ship, char lines[][LAUNCH_LINE_LEN], int max)
{
#ifdef GAME_LAUNCH_LINES
    return launch_lines_from(GAME_LAUNCH_LINES, ship, lines, max);
#else
    const ShipDef *def = ship_def((ShipType)ship);
    return launch_lines_stats(lines, max, def->speed, def->shot_speed, tune.player_shots + def->extra_shots);
#endif
}
