/* =============================================================================
 * game/game_info.h: the game's name, where its files live, and its hooks
 *
 * The one place the engine asks the game "what are you called". The HOOKS
 * below are functions of the game's own that the engine calls when they are
 * named here (ARCHITECTURE.md lists them all).
 *
 * EVERY GAME NEEDS ITS OWN SAVE NAMES: two games with the same GAME_SAVE_ORG
 * and GAME_SAVE_APP would read and overwrite each other's files.
 * ============================================================================= */
#pragma once

#define GAME_NAME         "PERDIA HALLS"                 /* the logo on the title screen (the vector font) */
#define GAME_TAGLINE      "FIND THE KEY. FIND THE WAY OUT"
#define GAME_WINDOW_NAME  "PerDia Halls"
#define GAME_SAVE_ORG     "perdia"
#define GAME_SAVE_APP     "perdia-halls"                 /* ~/.local/share/perdia/perdia-halls/ */
#define GAME_WORD_CRAFT   "ENGINE"                        /* the engine's screens: what the player chooses */

/* While a game is played the engine captures the pointer, and the mouse's
 * motion (Input.mouse_dx / mouse_dy) turns the view. */
#define GAME_MOUSE_LOOK   1

/* No GAME_KIND_GAME on purpose: the halls are a WORLD (core/project.h), the
 * engine's default. The title's first row reads ENTER, the pause menu's
 * way out LEAVE; no high scores, no name entry, no demo, no achievements
 * row (the score hooks below are kept for the run's own record). The look
 * is the engine's default, the holographic HUD (ui/theme.h). */

/* The 3D pass's GPU objects (render3d/depth3d.h), released at shutdown
 * while the device still exists (game/world_draw.c). */
struct SDL_GPUDevice;
void halls_gpu_shutdown(struct SDL_GPUDevice *gpu);
#define GAME_GPU_SHUTDOWN halls_gpu_shutdown

/* The launch screen's line of numbers about an engine (game/ship.c). */
#include "states/launch_lines.h"   /* LAUNCH_LINE_LEN */
int halls_launch_lines(int ship, char lines[][LAUNCH_LINE_LEN], int max);
#define GAME_LAUNCH_LINES halls_launch_lines

/* Debug builds: PERDIA_HALLS_VIEW puts the player somewhere to look at (game/dev.c). */
struct World;
void halls_dev_scene(struct World *w, int stage);
#define GAME_DEV_SCENE halls_dev_scene

/* The game keeps score: the run's high-score entry and whether it counts
 * (GAME_SCORE_RUN), and the table's best for the HUD (GAME_SCORE_BEST),
 * both in game/world.c. Without GAME_SCORE_RUN a game has no high-score
 * tables at all. */
#include <stdbool.h>
struct World;
struct ScoreEntry;
bool world_score_run(const struct World *w, struct ScoreEntry *entry);
void world_score_best(struct World *w, int best);
#define GAME_SCORE_RUN  world_score_run
#define GAME_SCORE_BEST world_score_best

/* The world is heard from the player's eyes: walls muffle, the stone rooms
 * ring and the courtyard is open (game/world.c; audio/audio3d.h). */
struct AudioScene;
bool halls_audio_scene(const struct World *w, struct AudioScene *out);
#define GAME_AUDIO_SCENE halls_audio_scene

/* Playtests by agents (core/playtest.h): the halls' levels, goals and
 * seeker, and what a report reads of a World (game/playtest.c).
 * ./perdia_halls --playtest --list names them. */
struct PlaytestGame;
const struct PlaytestGame *halls_playtest(void);
#define GAME_PLAYTEST halls_playtest

/* The World described field by field (game/world_desc.c; core/describe.h):
 * its dumps at any tick, the "why" of its decisions (--dump, --why,
 * PERDIA_DUMP: core/world_open.h), and a run's fingerprint made from every
 * field of it (core/players.h). */
struct DescType;
extern const struct DescType halls_world_desc;
#define GAME_WORLD_DESC (&halls_world_desc)
