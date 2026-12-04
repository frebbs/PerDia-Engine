/* =============================================================================
 * game/dev.c: the game's own Debug-build scene variables (the engine's
 * GAME_DEV_SCENE hook, named in game/game_info.h)
 *
 *   PERDIA_HALLS_VIEW=store      in the store room, looking at its barrels and walkers
 *   PERDIA_HALLS_VIEW=door       before the red door, without its key
 *   PERDIA_HALLS_VIEW=courtyard  through the red door, looking over the courtyard
 *   PERDIA_HALLS_VIEW=alcove     at the alcove's opening, the key ahead
 * Each marks the run cheated (it never counts).
 * ============================================================================= */
#include "game/world.h"

#include <SDL3/SDL.h>

static void put(World *w, float x, float z, float yaw, float pitch)
{
    world_place_player(w, vec3(x, 0.0f, z), yaw);
    w->player.body.pitch = w->player.body.prev_pitch = pitch;
    w->cheated = true;
}

void halls_dev_scene(World *w, int stage)
{
    if (stage != 1) return;
    const char *view = SDL_getenv("PERDIA_HALLS_VIEW");   /* borrowed: owned by the environment */
    if (view == NULL) return;
    if (SDL_strcmp(view, "store") == 0) {
        put(w, 2.0f, -10.5f, -0.6f, 0.05f);
    } else if (SDL_strcmp(view, "door") == 0) {
        put(w, 0.0f, -2.5f, 0.0f, -0.05f);
    } else if (SDL_strcmp(view, "courtyard") == 0) {
        w->player.keys = keys3_with(w->player.keys, LEVEL_RED_KEY);
        put(w, -1.0f, 3.5f, 0.1f, -0.08f);
    } else if (SDL_strcmp(view, "alcove") == 0) {
        put(w, 6.0f, -6.0f, SDL_PI_F * 0.5f, 0.05f);
    }
}
