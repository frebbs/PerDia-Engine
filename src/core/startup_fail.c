/* =============================================================================
 * core/startup_fail.c: the reason a start failed, recorded (see startup.h)
 *
 * The record alone: the first reason given to startup_fail and its detail.
 * Kept apart from core/startup.c, which writes the messages with the game's
 * name and version and so is compiled for each game: this file depends on
 * no game, so the engine files that record a reason (render/shader.c: a
 * shader file missing) are in the library a host links (perdia) with
 * everything they call. A host that is not a game records reasons here too;
 * it reads them back with startup_failure and startup_failure_detail.
 * ============================================================================= */

#include "core/startup.h"

#include <SDL3/SDL.h>

/* The start-up's failure. 'static' at file level: private to this file, and
 * alive for the whole program (not on any function's stack). */
static StartupFailure g_failure = STARTUP_OK;
static char           g_detail[512];   /* a COPY: SDL's error text changes with the next call */

void startup_fail(StartupFailure what, const char *detail)
{
    if (g_failure != STARTUP_OK || what == STARTUP_OK) return;   /* the first reason is the real one */
    g_failure = what;
    /* SDL_strlcpy copies at most sizeof g_detail - 1 characters and always
     * ends the copy with '\0'. */
    SDL_strlcpy(g_detail, detail ? detail : "", sizeof g_detail);
}

StartupFailure startup_failure(void) { return g_failure; }

const char *startup_failure_detail(void) { return g_detail; }

void startup_failure_clear(void)
{
    g_failure = STARTUP_OK;
    g_detail[0] = '\0';
}
