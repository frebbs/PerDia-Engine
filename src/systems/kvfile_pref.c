/* =============================================================================
 * systems/kvfile_pref.c: the game's save folder (kv_pref_path, see kvfile.h)
 *
 * The one part of the "key = value" files that names a game: its save
 * folder's organisation and application (GAME_SAVE_ORG, GAME_SAVE_APP in
 * game/game_info.h). Kept apart from kvfile.c so that file depends on no
 * game and is in the library 'perdia' (tools/engine_split.py sorts them):
 * a host, which has no game_info.h, calls kv_pref_path_in with names of
 * its own (core/host_settings.h does).
 * ============================================================================= */

#include "systems/kvfile.h"
#include "game/game_info.h"   /* GAME_SAVE_ORG, GAME_SAVE_APP: the game's save folder */

bool kv_pref_path(const char *file_name, char *out, size_t size)
{
    return kv_pref_path_in(GAME_SAVE_ORG, GAME_SAVE_APP, file_name, out, size);
}
