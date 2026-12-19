/* =============================================================================
 * game/game_info.h: the game's name, where its files live, and its hooks
 *
 * The one place the engine asks the game "what are you called". The title
 * screen, the window title and the folder the saves go in all read it. The
 * HOOKS below are functions of the game's own that the engine calls when
 * they are named here (ARCHITECTURE.md lists them all).
 *
 * EVERY GAME NEEDS ITS OWN SAVE NAMES: two games with the same GAME_SAVE_ORG
 * and GAME_SAVE_APP would read and overwrite each other's settings and
 * progress. Changing them after a game is out hides the players' old files
 * (they stay on disk, under the old folder).
 * ============================================================================= */
#pragma once

/* The logo and tagline use the vector font: printable ASCII. */
#define GAME_NAME         "PERDIA STARTER"        /* the logo on the title screen */
#define GAME_TAGLINE      "A NEW GAME"          /* the line under it */
#define GAME_WINDOW_NAME  "PerDia Starter"        /* the window's title */
#define GAME_SAVE_ORG     "perdia"             /* SDL pref path: the folder of the maker ... */
#define GAME_SAVE_APP     "perdia-starter-game"   /* ... and of the game: ~/.local/share/<org>/<app>/ */

/* While a game is played the engine captures the pointer, and the mouse's
 * motion (Input.mouse_dx / mouse_dy) turns the view. */
#define GAME_MOUSE_LOOK   1

/* No GAME_KIND_GAME on purpose: this is a WORLD the player ENTERS
 * (core/project.h, the engine's default): the title's first row reads ENTER,
 * the pause menu's way out LEAVE; no score tables, no name entry. A game
 * that wants the arcade flow or a campaign declares it here (core/project.h). */

/* The lit pass's GPU objects (render3d/depth3d.h), released at shutdown
 * while the device still exists (game/world_draw.c). */
struct SDL_GPUDevice;
void starter_gpu_shutdown(struct SDL_GPUDevice *gpu);
#define GAME_GPU_SHUTDOWN starter_gpu_shutdown

/* The world is heard from the player's eyes, and walls muffle what is
 * behind them (game/world.c; audio/audio3d.h). */
#include <stdbool.h>
struct World;
struct AudioScene;
bool starter_audio_scene(const struct World *w, struct AudioScene *out);
#define GAME_AUDIO_SCENE starter_audio_scene
