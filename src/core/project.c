/* =============================================================================
 * core/project.c: the project's kind, from the game's macros (see project.h)
 *
 * The only file that asks "#ifdef GAME_KIND_GAME" or "GAME_KIND_CAMPAIGN":
 * everything else asks project_kind() or project_is_world(), so the macros
 * are read in one place.
 * ============================================================================= */

#include "core/project.h"

#include "game/game_info.h"   /* GAME_KIND_GAME or GAME_KIND_CAMPAIGN, if the project names one; GAME_WORD_VERSION */
#include "perdia_version.h"   /* PERDIA_GAME_VERSION (written by CMake) */

#if defined(GAME_KIND_GAME) && defined(GAME_KIND_CAMPAIGN)
#error "game/game_info.h names two kinds: define GAME_KIND_GAME or GAME_KIND_CAMPAIGN, not both (core/project.h)"
#endif

/* The corner label's word: the game's, or the kind's. */
#ifdef GAME_WORD_VERSION
#define VERSION_WORD GAME_WORD_VERSION
#elif defined(GAME_KIND_GAME) || defined(GAME_KIND_CAMPAIGN)
#define VERSION_WORD "VER"
#else
#define VERSION_WORD "WORLD"
#endif

ProjectKind project_kind(void)
{
#if defined(GAME_KIND_GAME)
    return PROJECT_GAME;
#elif defined(GAME_KIND_CAMPAIGN)
    return PROJECT_CAMPAIGN;
#else
    return PROJECT_WORLD;   /* worlds first: the default */
#endif
}

bool project_is_world(void)
{
    return project_kind() == PROJECT_WORLD;
}

const char *project_version_label(void)
{
    /* String literals side by side are joined by the compiler into one: no
     * code runs to build them, and they live for the whole program. */
    return VERSION_WORD " " PERDIA_GAME_VERSION;
}
