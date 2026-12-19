/* =============================================================================
 * main.c: program entry point
 *
 * main() is deliberately tiny. It reads the command line, creates the App,
 * runs it and shuts it down. All the real work lives in modules under src/.
 * When the start fails, core/startup.h says why to the player (stderr and a
 * message box) and gives the exit code for that reason.
 * ============================================================================= */

#include <stdio.h>            /* printf */
#include "core/app.h"
#include "core/startup.h"
#include "core/playtest.h"      /* playtest_main: --playtest and --replay */
#include "core/world_open.h"    /* world_open_main: --dump, --why, --diff, --ticks */
#include "core/heapcount.h"     /* counts allocations: installed before SDL makes any */
#include "render/gpu_ledger.h"  /* GPU objects still alive at the end */
#include "game/game_info.h"   /* the game's name */

/* SDL_main.h lets SDL adapt the entry point to each platform. On Linux it
 * changes almost nothing, but SDL3 expects it to be included in the file that
 * defines main(). */
#include <SDL3/SDL_main.h>

int main(int argc, char *argv[])
{
    /* First of all: SDL's memory functions that count (core/heapcount.h).
     * SDL must not have allocated anything before. */
    heapcount_install();

    /* --version, --help and --check (core/startup.h). 'argv' is an array of
     * 'argc' pointers to the words of the command line, owned by the C
     * runtime: we only read them. */
    const StartupCommand command = startup_parse_args(argc, argv);
    if (command == STARTUP_EXIT_OK) return 0;
    if (command == STARTUP_EXIT_USAGE) return 2;
    /* --playtest and --replay: the World alone, headless, no window (core/playtest.h). */
    if (command == STARTUP_PLAYTEST) return playtest_main(argc, argv);
    /* --dump, --why, --diff and --ticks: the World laid open, headless (core/world_open.h). */
    if (command == STARTUP_WORLD_OPEN) return world_open_main(argc, argv);

    /* The game's own headless word, if it names one (GAME_HEADLESS_WORD in game/game_info.h). */
#ifdef GAME_HEADLESS_MAIN
    if (command == STARTUP_GAME_TOOL) return GAME_HEADLESS_MAIN(argc, argv);
#endif

    /* 'app' is STATIC: it lives for the whole run in the program's data,
     * not on the stack. The App holds the game's World, which can be many
     * megabytes (a 4 km city with its people), more than a stack's usual
     * 8 MB. We give the other functions its ADDRESS (&app) so they all work
     * on this one App rather than on copies of it. */
    static App app;

    if (!app_init(&app, GAME_WINDOW_NAME)) {
        return startup_report();   /* a non-zero exit code tells the shell something went wrong */
    }

    app_run(&app);
    const int replay_exit = app.tape.replay_exit;   /* read before app_shutdown zeroes the tape */
    const int bench_code = bench_exit_code(&app.bench);   /* a soak run that found memory growing: non-zero */
    /* A leak fails a Debug build and every unattended run (--check, the
     * benchmark, snapshots): there nobody reads the log, so the exit code says it. */
#ifdef NDEBUG
    const bool strict = app.unattended;
#else
    const bool strict = true;
#endif
    app_shutdown(&app);   /* logs any GPU object still alive (render/gpu_ledger.h) */
    GpuLedgerTotals gpu_end;
    gpu_ledger_totals(&gpu_end);   /* bad_releases: an object made past the wrappers, so not counted */
    if (strict && (gpu_ledger_leaked() > 0 || gpu_end.bad_releases > 0)) {
        if (startup_check_requested()) printf("%s: check failed: GPU objects were not released (see the log)\n", GAME_WINDOW_NAME);
        return GPU_LEDGER_EXIT_LEAK;
    }
    /* A --check that could draw no frame has not shown that the game runs here. */
    if (startup_check_failed()) {
        printf("%s: check failed: no frame could be drawn (see the log)\n", GAME_WINDOW_NAME);
        return STARTUP_CHECK_EXIT_NO_FRAMES;
    }
    /* A snapshot run that could not start, or could not write a frame in
     * full (a full disk): its files are missing or cut short (core/snap.h). */
    if (snap_failed(&app.snap)) return SNAP_EXIT_FAILED;
    if (replay_exit != 0) return replay_exit;   /* PERDIA_REPLAY's tape was unreadable (3) or refused (4), as --replay (core/app_tape.h) */
    if (startup_check_requested()) printf("%s: check passed\n", GAME_WINDOW_NAME);
    return bench_code;
}
