/* =============================================================================
 * core/startup.h: the command line, and saying plainly why a start failed
 *
 * A game is often started from a file manager, with no terminal to show its
 * log. If the window, the GPU or a file is missing, the player must still be
 * told what went wrong and what to try. This module:
 *
 *  - reads the command line (startup_parse_args):
 *        --version        prints "<name> <game version> (PerDia Engine <version>, commit <hash>)"
 *        --check [N]      starts, draws N frames (default 120) and quits:
 *                         exit code 0 means this computer runs the game.
 *                         Only frames really drawn count: if none can be
 *                         drawn for STARTUP_CHECK_STALL_NS the check fails
 *                         (exit code STARTUP_CHECK_EXIT_NO_FRAMES).
 *                         Unattended like a snapshot run: no input read,
 *                         no player files written.
 *        --playtest, --replay   a headless tool run (no window): main()
 *                         hands the whole command line to playtest_main
 *                         (core/playtest.h)
 *        a game's own word  (GAME_HEADLESS_WORD, GAME_HEADLESS_HELP and
 *                         GAME_HEADLESS_MAIN in its game/game_info.h, all
 *                         optional): a headless tool of the game's, run by
 *                         main() with the command line; the labs' --labs
 *        --help           the list above
 *  - remembers the FIRST thing that failed while the game started
 *    (startup_fail; later failures are consequences of the first and are
 *    ignored), with a copy of SDL's error text;
 *  - turns it into a message (startup_format): what failed, why that can
 *    happen, what to try, the details and where the full log is, in the
 *    words of the system it runs on (StartupPlatform: Vulkan, Wayland / X11
 *    and the distributions' packages on Linux; Metal on macOS);
 *  - prints that to stderr and shows it in a message box (startup_report),
 *    and gives the exit code for it (StartupFailure's values: 10 to 16), so
 *    a launcher script can tell "the game explained itself" from a crash.
 *
 * The message box is skipped in a --check run (a test must never wait for
 * a click) and when PERDIA_NO_DIALOG is set. PERDIA_LOG_FILE (set by the release
 * launcher, tools/release/launcher.sh) is named in the message as the full log.
 *
 * The state is a few static variables: one program starts once.
 * (Unlike most engine modules there is no struct for the caller to own;
 * startup_reset clears it for the tests.)
 *
 * Example (from src/main.c and src/core/app.c):
 *     const StartupCommand command = startup_parse_args(argc, argv);
 *     if (command == STARTUP_EXIT_OK) return 0;
 *     if (command == STARTUP_EXIT_USAGE) return 2;
 *     // inside app_init, at the step that failed:
 *     startup_fail(STARTUP_NO_GPU, SDL_GetError());
 *     // back in main, when app_init returned false:
 *     return startup_report();
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include <SDL3/SDL_stdinc.h>   /* Uint64 */

/* What failed, in the order the start-up does things. The numbers are the
 * program's exit codes (0 is success; 1 is left for "failed, no reason"). */
typedef enum StartupFailure {
    STARTUP_OK         = 0,
    STARTUP_NO_DISPLAY = 10,   /* no Wayland or X11 session to open a window in (Linux only) */
    STARTUP_SDL        = 11,   /* SDL_Init failed for another reason */
    STARTUP_WINDOW     = 12,   /* the window could not be made */
    STARTUP_NO_GPU     = 13,   /* no Vulkan device (driver missing, card too old); on macOS, no Metal device */
    STARTUP_SWAPCHAIN  = 14,   /* a device, but it cannot draw into the window */
    STARTUP_FILES      = 15,   /* a file that ships with the game is missing */
    STARTUP_RENDERER   = 16,   /* the GPU refused the game's pipelines or buffers */
} StartupFailure;

/* The system the program was built for: it decides which of the two sets
 * of messages is used, and whether WAYLAND_DISPLAY / DISPLAY mean anything. */
typedef enum StartupPlatform {
    STARTUP_ON_LINUX,   /* Vulkan; Wayland or X11 (also any other system that is not macOS) */
    STARTUP_ON_MACOS,   /* Metal */
} StartupPlatform;

/* The --check run's patience and its exit code when it runs out. */
#define STARTUP_CHECK_STALL_NS (10ull * 1000000000ull)   /* this long with no frame drawn: the check fails (10 s, in nanoseconds) */
enum { STARTUP_CHECK_EXIT_NO_FRAMES = 6 };               /* the program's exit code then (0: passed; 3 to 5 are other runs' failures) */

/* What main() should do after reading the command line. */
typedef enum StartupCommand {
    STARTUP_RUN,          /* start the game (maybe as a --check) */
    STARTUP_EXIT_OK,      /* --version or --help was printed: exit 0 */
    STARTUP_EXIT_USAGE,   /* an unknown argument: the help was printed, exit 2 */
    STARTUP_PLAYTEST,     /* --playtest or --replay: a headless tool run, no window (core/playtest.h, playtest_main) */
    STARTUP_WORLD_OPEN,   /* --dump, --why, --diff or --ticks: the World laid open, headless (core/world_open.h, world_open_main) */
    STARTUP_GAME_TOOL,    /* the game's own headless word (GAME_HEADLESS_WORD in game/game_info.h): main() calls GAME_HEADLESS_MAIN(argc, argv) */
} StartupCommand;

/* Reads argv (borrowed; nothing is kept). Prints --version and --help. */
StartupCommand startup_parse_args(int argc, char **argv);

/* True in a --check run. */
bool startup_check_requested(void);

/* Called once per turn of the main loop: 'drawn' says whether that turn
 * drew a frame, 'now_ns' is the clock (SDL_GetTicksNS; a test hands its
 * own). True when a --check run should stop: it has drawn all its frames,
 * or no frame was drawn for STARTUP_CHECK_STALL_NS (then
 * startup_check_failed is true). Always false outside a check. */
bool startup_check_frame(bool drawn, Uint64 now_ns);

/* True when a --check run gave up because no frame could be drawn: main()
 * then exits with STARTUP_CHECK_EXIT_NO_FRAMES instead of "check passed". */
bool startup_check_failed(void);

/* Records 'what' as the reason the start failed, unless one is recorded
 * already (STARTUP_OK itself is ignored). 'detail' (may be NULL; usually
 * SDL_GetError()) is copied into a fixed buffer, cut short if long. */
void startup_fail(StartupFailure what, const char *detail);

/* SDL_Init failed: records what startup_sdl_init_failure says for this
 * system and the environment's WAYLAND_DISPLAY and DISPLAY. */
void startup_fail_sdl_init(const char *detail);

/* The system this program was built for. */
StartupPlatform startup_platform(void);

/* Why SDL_Init failed, as far as can be told: STARTUP_NO_DISPLAY on Linux
 * when neither 'wayland' nor 'x11' (the values of WAYLAND_DISPLAY and
 * DISPLAY; either may be NULL) is set, STARTUP_SDL otherwise. On macOS
 * those variables never exist, so it is always STARTUP_SDL there (and the
 * message box, which STARTUP_NO_DISPLAY skips, is shown). A pure function. */
StartupFailure startup_sdl_init_failure(StartupPlatform platform, const char *wayland, const char *x11);

/* True when both strings are NULL or empty: no desktop session to open a
 * window in. (The values of WAYLAND_DISPLAY and DISPLAY; a pure function.) */
bool startup_display_missing(const char *wayland, const char *x11);

/* The recorded reason (STARTUP_OK if none). */
StartupFailure startup_failure(void);

/* The recorded reason's detail ("" if none): BORROWED, valid until the next
 * startup_fail or startup_failure_clear. */
const char *startup_failure_detail(void);

/* Forgets the recorded reason and its detail (startup_reset calls it). */
void startup_failure_clear(void);

/* Writes the message for 'what', in the words of 'platform', into 'out'
 * (the caller's buffer of 'size' bytes): 'game' is the game's name,
 * 'detail' and 'log_file' may be NULL. Returns the length written; a
 * message too long is cut short, never overrun. A pure function: tested
 * without a window, for both systems on either. */
size_t startup_format(StartupPlatform platform, StartupFailure what, const char *game, const char *detail,
                      const char *log_file, char *out, size_t size);

/* Prints the recorded reason's message to stderr, shows it in a message box
 * (see the top of this file; also skipped for STARTUP_NO_DISPLAY, where it
 * could not open) and returns the exit code for main(). With no reason
 * recorded, the code is 1 and the message a general one. */
int startup_report(void);

/* Forgets the reason and the check (for the tests). */
void startup_reset(void);
