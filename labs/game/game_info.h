/* =============================================================================
 * game/game_info.h: the program's name, where its files live, and its hooks
 *
 * The one place the engine asks "what are you called". The title screen,
 * the window title and the folder the saves go in all read it. The HOOKS
 * below are functions of the program's own that the engine calls because
 * they are named here (ARCHITECTURE.md lists every hook).
 *
 * The save names are the labs' own (perdia / perdia-labs): no other program
 * may use them, or the two would read each other's settings.
 * ============================================================================= */
#pragma once

#define GAME_NAME         "PERDIA LABS"                  /* the title screen's logo (the vector font: printable ASCII) */
#define GAME_TAGLINE      "EVERY ENGINE FEATURE ON ITS OWN"
#define GAME_WINDOW_NAME  "PerDia Labs"                  /* the window's title */
#define GAME_SAVE_ORG     "perdia"                    /* SDL pref path: the maker's folder ... */
#define GAME_SAVE_APP     "perdia-labs"                  /* ... and the program's: ~/.local/share/<org>/<app>/ */

/* The labs keep the game flow (core/project.h): the title's PLAY, the
 * achievements and the attract-mode demo, so every front screen can be
 * looked at here. Their look is the engine's default, the holographic HUD
 * (ui/theme.h). */
#define GAME_KIND_GAME 1

/* The screens' nouns: a lab is the stage, and there is one "craft". */
#define GAME_WORD_WAVE    "LAB"
#define GAME_WORD_WAVES   "LABS"
#define GAME_WORD_CRAFT   "BENCH"

/* No GAME_MOUSE_LOOK on purpose (the engine asks only whether it is
 * defined): the pointer is free over the labs, and a lab reads its place
 * (Input.mouse_x / mouse_y, in the 1920 x 1080 screen's units) and the
 * wheel (Input.wheel). A lab may capture it for mouse-look while it is open
 * (LabTick.mouse_look): the engine asks GAME_MOUSE_LOOK_ON every tick of
 * play (game/world.c). */
#include <stdbool.h>
struct World;
bool labs_mouse_look(const struct World *w);
#define GAME_MOUSE_LOOK_ON labs_mouse_look

/* Where the open lab is heard from (LabTick.ear): a lab with a world of
 * its own fills a listener every tick; the others have none (game/world.c). */
struct AudioScene;
bool labs_audio_scene(const struct World *w, struct AudioScene *out);
#define GAME_AUDIO_SCENE labs_audio_scene

/* The hook of every drawn frame (states/play.c and states/demo.c call it
 * before world_draw): the labs only count the calls, so that their test
 * can see that the play screen AND the attract demo make them
 * (game/world.c). A game turns its view with the mouse here, between
 * ticks, and looks at a file it watches. */
struct Input;
void labs_frame_input(struct World *w, const struct Input *in);
int  labs_frame_inputs(void);
#define GAME_FRAME_INPUT labs_frame_input

/* The hook between ticks of play (states/play.c): the labs only count the calls, so that their test can see the
 * engine makes them (game/world.c). A game writes its files here. */
void labs_between_ticks(struct World *w);
int  labs_between_tick_calls(void);
#define GAME_BETWEEN_TICKS labs_between_ticks

/* The hook when play is left (app_play_left): the labs only count the calls
 * and keep the last reason, for their test (game/world.c). */
#include "states/play_back.h"   /* GamePlayLeft */
void labs_play_left(struct World *w, GamePlayLeft why);
int  labs_play_left_calls(void);
int  labs_play_left_last(void);
#define GAME_PLAY_LEFT labs_play_left

/* The launch screen's lines under the bench (game/ship.c): the labs fire no
 * shots, so they say what is on the bench instead (states/launch_lines.h). */
#include "states/launch_lines.h"   /* LAUNCH_LINE_LEN */
int labs_launch_lines(int ship, char lines[][LAUNCH_LINE_LEN], int max);
#define GAME_LAUNCH_LINES labs_launch_lines

/* The demo plays the one mode there is. */
#define GAME_DEMO_MODE    MODE_CLASSIC

/* A headless tool of the labs' own, chosen with the engine's own (core/startup.h): the
 * word on the command line, its line in --help, and the function main() calls with
 * the command line (game/dev.c: "--labs" prints the labs, one a line, and exits 0
 * with no window and no GPU device). */
#define GAME_HEADLESS_WORD "--labs"
#define GAME_HEADLESS_HELP "  --labs       print the labs, one a line: name, group, title (tab-separated); the names PERDIA_LAB takes\n"
int labs_headless_main(int argc, char **argv);
#define GAME_HEADLESS_MAIN labs_headless_main

/* Debug builds: PERDIA_LAB=<name> opens that lab and keeps it open (game/dev.c).
 * 'struct World;' only says the type exists: this header need not include
 * world.h to name a pointer to one. */
struct World;
void labs_dev_scene(struct World *w, int stage);
#define GAME_DEV_SCENE labs_dev_scene

/* EVT_LAB_SOUND plays the sound its value names, an SfxId: any lab can play
 * any sound, the engine's or the labs' own (game/sfx.def), with one event
 * and no line of its own in events.def or sounds.def (game/lab.c). The
 * hook is handed the event and the table's sound and volume; it may change
 * them, or return false for silence. The prototype needs SfxId, a whole
 * enum (C cannot announce an enum ahead as it can a struct), so
 * audio/sfx.h is included here. */
#include "audio/sfx.h"
struct GameEvent;
bool labs_sound_for_event(const struct GameEvent *e, SfxId *id, float *volume);
#define GAME_SOUND_FOR_EVENT labs_sound_for_event

/* In play, Backspace / pad B shut the lab list (and the panel of the
 * WANTS BACK lab) instead of pausing: the World answers who gets "back"
 * (states/play_back.h, game/world.c). Esc and Start still pause. */
#include "states/play_back.h"
GameBack world_wants_back(const struct World *w);
#define GAME_WANTS_BACK world_wants_back

/* The labs' one lit 3D pass (game/labs_gpu.h): the engine calls this once
 * the GPU is idle at shutdown, so the labs' meshes and the pass are
 * released before the device goes. 'struct SDL_GPUDevice;' only says the
 * type exists: a pointer to it needs no SDL header here. */
struct SDL_GPUDevice;
void labs_gpu_shutdown(struct SDL_GPUDevice *gpu);
#define GAME_GPU_SHUTDOWN labs_gpu_shutdown
