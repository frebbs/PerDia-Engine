/* =============================================================================
 * tests/test_core.c: the App's start, its unattended runs and its clocks,
 * with no window (core/startup.h, core/snap.h, core/pacing.h, core/app.h,
 * states/demo.c, states/howto.h)
 *
 * Headless: no SDL_Init, no window, no GPU. Each thing tested here is either
 * a pure function or is handed a stand-in for the part that needs a device:
 * a clock the test counts by hand, a stream too small for what is written to
 * it, a "swapchain" that refuses a present mode. The demo test uses a whole
 * App, zeroed (static storage): with no audio device and no window every
 * service the demo screen calls does nothing or works on plain data.
 *
 * What is checked:
 *   the reasons a start fails, their messages on Linux and on macOS, and
 *     which reason a failed SDL_Init is given on each;
 *   --check counts frames really DRAWN, and fails when none can be;
 *   PERDIA_SNAP alone asks for no snapshot run; a frame written short marks
 *     the run failed;
 *   a present mode the swapchain refuses is never recorded as applied;
 *   the menus' clock keeps its small steps for ever, and starts again;
 *   skipping to a wave ends, in a game with waves and in one without;
 *   the demo bot's clock is the demo's own: one seed, one demo game;
 *   HOW TO PLAY's row counts stay inside the rows, and the name entry's
 *     repeat step can never be 0.
 *
 * Names carry a co_ prefix where they could meet a game's own: this test is
 * built with every game, and test_common.h brings in that game's headers.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/app.h"
#include "core/pacing.h"
#include "core/snap.h"
#include "core/startup.h"
#include "core/tuning.h"
#include "states/howto.h"
#include "states/state.h"   /* STATE_DEF_DEMO: the demo screen's functions */

/* core/startup.h: the reasons a start fails, their messages and exit codes.
 * No window: startup_format is a pure function. */
static void test_startup(void)
{
    startup_reset();
    CHECK(startup_display_missing(NULL, NULL));
    CHECK(startup_display_missing("", ""));
    CHECK(!startup_display_missing("wayland-0", NULL));
    CHECK(!startup_display_missing(NULL, ":0"));

    /* The first reason wins: later ones are its consequences. */
    CHECK(startup_failure() == STARTUP_OK);
    startup_fail(STARTUP_NO_GPU, "no vulkan");
    startup_fail(STARTUP_RENDERER, "later");
    CHECK(startup_failure() == STARTUP_NO_GPU);
    CHECK((int)STARTUP_NO_GPU == 13);   /* the launcher script knows the numbers */

    char text[3072];
    size_t len = startup_format(STARTUP_ON_LINUX, STARTUP_NO_GPU, "Test", "no vulkan", "/tmp/log", text, sizeof text);
    CHECK(len == strlen(text));
    CHECK(strstr(text, "Test could not start") != NULL);
    CHECK(strstr(text, "Vulkan") != NULL);
    CHECK(strstr(text, "mesa-vulkan-drivers") != NULL);
    CHECK(strstr(text, "Details: no vulkan") != NULL);
    CHECK(strstr(text, "The full log: /tmp/log") != NULL);
    /* Every reason has its own text; an unknown one the general text. */
    for (int f = STARTUP_NO_DISPLAY; f <= STARTUP_RENDERER; f++) {
        CHECK(startup_format(STARTUP_ON_LINUX, (StartupFailure)f, "Test", NULL, NULL, text, sizeof text) > 0);
        CHECK(strstr(text, "What to try:") != NULL && strstr(text, "Details") == NULL);
    }
    CHECK(startup_format(STARTUP_ON_LINUX, (StartupFailure)99, NULL, NULL, NULL, text, sizeof text) > 0);
    CHECK(strstr(text, "The game could not start. It stopped while starting.") != NULL);
    /* A small buffer is cut short and still ends with '\0'. */
    char small[16];
    CHECK(startup_format(STARTUP_ON_LINUX, STARTUP_FILES, "Test", NULL, NULL, small, sizeof small) == sizeof small - 1);
    CHECK(strlen(small) == sizeof small - 1);

    /* --version prints and exits; an unknown word is a usage error. */
    char prog[] = "game", bad[] = "--nonsense";
    char *wrong[] = { prog, bad };
    CHECK(startup_parse_args(2, wrong) == STARTUP_EXIT_USAGE);
    startup_reset();
    CHECK(startup_failure() == STARTUP_OK);
}

/* macOS draws with Metal and has no Wayland, X11 or package manager: its
 * messages must name none of Linux's remedies, and a failed SDL_Init there
 * is never "no desktop" just because two Linux variables are not set. */
static void test_startup_macos(void)
{
    /* Words that belong to Linux only. 'static const char *const': an array
     * of pointers to string literals, neither the pointers nor the text
     * ever changed. */
    static const char *const LINUX_ONLY[] = { "Vulkan", "vulkan", "apt ", "dnf ", "pacman", "WAYLAND", "Wayland", "X11", "x11", "DISPLAY", "lib/" };
    char text[3072];
    for (int f = STARTUP_NO_DISPLAY; f <= STARTUP_RENDERER; f++) {
        const size_t len = startup_format(STARTUP_ON_MACOS, (StartupFailure)f, "Test", "detail", NULL, text, sizeof text);
        CHECK(len > 0 && len == strlen(text));
        CHECK(strstr(text, "Test could not start") != NULL && strstr(text, "What to try:") != NULL);
        for (size_t w = 0; w < SDL_arraysize(LINUX_ONLY); w++) CHECK(strstr(text, LINUX_ONLY[w]) == NULL);
        /* Each failure has its own row on macOS too, not the general text. */
        CHECK(strstr(text, "It stopped while starting.") == NULL);
    }
    startup_format(STARTUP_ON_MACOS, STARTUP_NO_GPU, "Test", NULL, NULL, text, sizeof text);
    CHECK(strstr(text, "Metal") != NULL);
    /* Linux keeps its own words. */
    startup_format(STARTUP_ON_LINUX, STARTUP_NO_GPU, "Test", NULL, NULL, text, sizeof text);
    CHECK(strstr(text, "Vulkan") != NULL && strstr(text, "sudo apt install") != NULL && strstr(text, "Metal") == NULL);

    /* SDL_Init failed: "no desktop" only on Linux, only with both variables missing. */
    CHECK(startup_sdl_init_failure(STARTUP_ON_LINUX, NULL, NULL) == STARTUP_NO_DISPLAY);
    CHECK(startup_sdl_init_failure(STARTUP_ON_LINUX, "", "") == STARTUP_NO_DISPLAY);
    CHECK(startup_sdl_init_failure(STARTUP_ON_LINUX, "wayland-0", NULL) == STARTUP_SDL);
    CHECK(startup_sdl_init_failure(STARTUP_ON_LINUX, NULL, ":0") == STARTUP_SDL);
    CHECK(startup_sdl_init_failure(STARTUP_ON_MACOS, NULL, NULL) == STARTUP_SDL);
    CHECK(startup_sdl_init_failure(STARTUP_ON_MACOS, "", "") == STARTUP_SDL);
    /* This program was built for one of the two. */
#ifdef __APPLE__
    CHECK(startup_platform() == STARTUP_ON_MACOS);
#else
    CHECK(startup_platform() == STARTUP_ON_LINUX);
#endif
}

/* --check N ends after N frames that were DRAWN. Turns of the loop that drew
 * nothing do not count, and when nothing is drawn for
 * STARTUP_CHECK_STALL_NS the check ends as failed. The clock is the test's. */
static void test_check_frames(void)
{
    const Uint64 ms = 1000000;   /* nanoseconds in a millisecond */
    char prog[] = "game", check[] = "--check", three[] = "3";
    char *args[] = { prog, check, three };
    startup_reset();
    CHECK(!startup_check_frame(true, 0));   /* not a check: never ends the run */
    CHECK(startup_parse_args(3, args) == STARTUP_RUN);
    CHECK(startup_check_requested() && !startup_check_failed());
    Uint64 now = 5 * ms;
    CHECK(!startup_check_frame(true, now));
    /* A hundred turns with no frame: none of them is one of the three. */
    for (int i = 0; i < 100; i++) CHECK(!startup_check_frame(false, now += ms));
    CHECK(!startup_check_frame(true, now += ms));
    CHECK(startup_check_frame(true, now += ms));   /* the third drawn frame */
    CHECK(!startup_check_failed());

    /* No frame at all: the run ends once the stall is over, as failed. */
    startup_reset();
    CHECK(startup_parse_args(3, args) == STARTUP_RUN);
    now = 1000 * ms;
    CHECK(!startup_check_frame(false, now));                                /* the first turn starts the clock */
    CHECK(!startup_check_frame(false, now + STARTUP_CHECK_STALL_NS - 1));
    CHECK(!startup_check_failed());
    CHECK(startup_check_frame(false, now + STARTUP_CHECK_STALL_NS));
    CHECK(startup_check_failed());

    /* A drawn frame starts the stall's clock again. */
    startup_reset();
    CHECK(startup_parse_args(3, args) == STARTUP_RUN);
    CHECK(!startup_check_frame(false, now));
    CHECK(!startup_check_frame(true, now + STARTUP_CHECK_STALL_NS - 1));
    CHECK(!startup_check_frame(false, now + STARTUP_CHECK_STALL_NS + 5 * ms));
    CHECK(!startup_check_failed());
    startup_reset();
    CHECK(!startup_check_requested() && !startup_check_failed() && !startup_check_frame(true, now));
}

/* A snapshot run: what asks for one, and a frame that cannot be written
 * whole. SDL_IOFromMem makes a stream over a fixed block of memory: writing
 * more than the block holds is a short write, as on a full disk. */
static void test_snap(void)
{
    CHECK(snap_asked("/tmp/shot", "3,8", NULL));
    CHECK(snap_asked("/tmp/shot", NULL, "0,6"));
    CHECK(!snap_asked("/tmp/shot", NULL, NULL));   /* PERDIA_SNAP alone: nothing to save, an ordinary run */
    CHECK(!snap_asked(NULL, "3,8", "0,6"));

    static Snap s;   /* static: zeroed, as the App's is before snap_start */
    unsigned char room[8];
    const unsigned char frame[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    SDL_IOStream *out = SDL_IOFromMem(room, sizeof room);   /* we own the stream, not SDL: closed below */
    REQUIRE(out != NULL);
    CHECK(!snap_failed(&s));
    CHECK(snap_write(&s, out, frame, 8, "eight bytes") && !snap_failed(&s));   /* it fits: fine */
    CHECK(room[0] == 1 && room[7] == 8);
    CHECK(SDL_SeekIO(out, 0, SDL_IO_SEEK_SET) == 0);
    CHECK(!snap_write(&s, out, frame, sizeof frame, "sixteen bytes into eight"));
    CHECK(snap_failed(&s));
    SDL_CloseIO(out);

    static Snap none;
    CHECK(!snap_write(&none, NULL, frame, sizeof frame, "a file that could not be made") && snap_failed(&none));
    static Snap idle;
    CHECK(snap_frame(&idle, NULL));   /* no run: nothing to do, never "time to quit" */
}

/* A stand-in swapchain for pacer_apply_present: it takes a mode unless
 * told to refuse it, and remembers the mode it is in and how often it was
 * asked. */
typedef struct CoSwapchain {
    SDL_GPUPresentMode mode;      /* the mode in force */
    bool refuse_immediate;
    bool refuse_all;
    int  asked;
} CoSwapchain;

static bool co_set_present(void *ctx, SDL_GPUPresentMode mode)
{
    CoSwapchain *sc = ctx;
    sc->asked++;
    if (sc->refuse_all || (sc->refuse_immediate && mode == SDL_GPU_PRESENTMODE_IMMEDIATE)) return false;
    sc->mode = mode;
    return true;
}

/* The pacer records a present mode as applied only when the swapchain took
 * it: after a refusal the swapchain is really put into VSYNC (it would stay
 * in the mode it had), and a later plan for VSYNC finds it already there. */
static void test_pacer_present(void)
{
    CoSwapchain sc = { .mode = SDL_GPU_PRESENTMODE_VSYNC, .refuse_immediate = true };
    Pacer p;
    pacer_init(&p, true);
    p.mailbox_ok = p.immediate_ok = true;
    p.plan.present = SDL_GPU_PRESENTMODE_MAILBOX;
    pacer_apply_present(&p, co_set_present, &sc);
    CHECK(sc.mode == SDL_GPU_PRESENTMODE_MAILBOX && p.applied_valid && p.applied == SDL_GPU_PRESENTMODE_MAILBOX && sc.asked == 1);
    pacer_apply_present(&p, co_set_present, &sc);
    CHECK(sc.asked == 1);   /* already in force: not asked again */

    /* IMMEDIATE is refused: the swapchain must not stay in MAILBOX with the pacer believing VSYNC. */
    p.plan.present = SDL_GPU_PRESENTMODE_IMMEDIATE;
    pacer_apply_present(&p, co_set_present, &sc);
    CHECK(!p.immediate_ok && p.mailbox_ok);
    CHECK(sc.mode == SDL_GPU_PRESENTMODE_VSYNC);
    CHECK(p.applied_valid && p.applied == sc.mode && p.plan.present == sc.mode);
    const int asked = sc.asked;
    p.plan.present = SDL_GPU_PRESENTMODE_VSYNC;   /* the next plans: VSYNC is in force */
    pacer_apply_present(&p, co_set_present, &sc);
    CHECK(sc.asked == asked && sc.mode == SDL_GPU_PRESENTMODE_VSYNC);

    /* Everything refused: 'applied' keeps the last mode that was taken, and
     * the swapchain is left alone until the display changes. */
    sc.refuse_all = true;
    p.plan.present = SDL_GPU_PRESENTMODE_MAILBOX;
    pacer_apply_present(&p, co_set_present, &sc);
    CHECK(!p.mailbox_ok && p.applied == SDL_GPU_PRESENTMODE_VSYNC && p.plan.present == SDL_GPU_PRESENTMODE_VSYNC && p.present_stuck);
    const int stuck = sc.asked;
    p.plan.present = SDL_GPU_PRESENTMODE_MAILBOX;
    pacer_apply_present(&p, co_set_present, &sc);
    CHECK(sc.asked == stuck && p.plan.present == SDL_GPU_PRESENTMODE_VSYNC);
    sc.refuse_all = false;
    pacer_display_changed(&p);
    p.plan.present = SDL_GPU_PRESENTMODE_MAILBOX;
    pacer_apply_present(&p, co_set_present, &sc);
    CHECK(sc.mode == SDL_GPU_PRESENTMODE_MAILBOX && p.applied == SDL_GPU_PRESENTMODE_MAILBOX && !p.present_stuck);

    /* A first mode refused with nothing applied yet: VSYNC is set, not assumed. */
    CoSwapchain fresh = { .mode = SDL_GPU_PRESENTMODE_MAILBOX, .refuse_immediate = true };
    pacer_init(&p, true);
    p.plan.present = SDL_GPU_PRESENTMODE_IMMEDIATE;
    pacer_apply_present(&p, co_set_present, &fresh);
    CHECK(fresh.mode == SDL_GPU_PRESENTMODE_VSYNC && p.applied_valid && p.applied == SDL_GPU_PRESENTMODE_VSYNC);
}

/* The menus' clock: one tick is 1/60 s at the start AND after a week of
 * running (a float that only grew would have stopped moving by then), and
 * it starts again from 0 every UI_TIME_WRAP_SECONDS. */
static void test_ui_time(void)
{
    const float step = GAME_TICK_DT;
    CHECK(app_ui_time(0) == 0.0f);
    CHECK(SDL_fabsf(app_ui_time(1) - step) < 1e-7f);
    CHECK(SDL_fabsf(app_ui_time(600) - 10.0f) < 1e-5f);
    const Uint64 wrap = (Uint64)UI_TIME_WRAP_SECONDS * (Uint64)GAME_TICK_RATE;
    CHECK(app_ui_time(wrap) == 0.0f && app_ui_time(wrap - 1) < (float)UI_TIME_WRAP_SECONDS);
    CHECK(app_ui_time(wrap - 1) > (float)UI_TIME_WRAP_SECONDS - 2.0f * step);
    /* A week in (and a year): every tick still moves the clock by about one step. */
    static const Uint64 LONG_RUNS[] = { 7ull * 24 * 3600 * GAME_TICK_RATE + 12345, 365ull * 24 * 3600 * GAME_TICK_RATE + 777 };
    for (size_t r = 0; r < SDL_arraysize(LONG_RUNS); r++) {
        for (Uint64 t = LONG_RUNS[r]; t < LONG_RUNS[r] + 200; t++) {
            if ((t + 1) % wrap == 0) continue;   /* the tick it starts again on */
            const float d = app_ui_time(t + 1) - app_ui_time(t);
            CHECK(d > step * 0.9f && d < step * 1.1f);
        }
    }
}

/* PERDIA_WAVE and a benchmark scene's wave: the skipping always ends. A game
 * whose skip raises the wave gets there, and not past it; one without waves
 * (its skip answers 0, or the wave it is already at) is left where it is,
 * and the answer says which. */
static void test_skip_to_wave(void)
{
    static World w, again;
    start_game(&w, 7, DIFFICULTY_NORMAL);
    CHECK(app_skip_to_wave(&w, 1));   /* a game starts at its first wave: nothing to skip */
    const bool got = app_skip_to_wave(&w, 3);
    /* The same game skipped by hand: what the game's own answers say. */
    start_game(&again, 7, DIFFICULTY_NORMAL);
    const int first = world_cheat_skip_wave(&again);
    const int second = first > 1 ? world_cheat_skip_wave(&again) : first;
    CHECK(got == (second >= 3));
    if (got) CHECK(second == 3);       /* two skips from the first wave: not past it */
}

/* One demo: 'ticks' ticks of the demo screen in 'app', started when the
 * program has been up for 'uptime' ticks. Returns a number made from
 * everything the bot pressed and the World's events, tick by tick (an FNV-1a hash:
 * multiply and mix in each byte), so two demos can be compared. */
static Uint64 co_demo_run(App *app, Uint64 uptime, int ticks)
{
    app->screens.demo.count = 0;   /* the first of the demo seeds again */
    app->states.count = 0;
    app->ui_ticks = uptime;
    app_start_demo(app);
    CHECK(app->players.tick == 0 && app->players.agent[0].act != NULL);   /* the bot seated, its clock at the start */
    const Input *bot = &app->players.input[0];   /* what the bot pressed: player 0's input */
    Uint64 h = 1469598103934665603ull;
    for (int t = 0; t < ticks && app->states.count == 0; t++) {   /* (a demo that ends goes to the title: stop there) */
        app->ui_ticks++;
        STATE_DEF_DEMO.update(app, GAME_TICK_DT);
        /* 'unsigned char *' may look at any object's bytes; the arrays are
         * bools and floats the bot set, with no padding between elements. */
        const unsigned char *parts[] = { (const unsigned char *)bot->down, (const unsigned char *)bot->pressed, (const unsigned char *)bot->axis };
        const size_t sizes[] = { sizeof bot->down, sizeof bot->pressed, sizeof bot->axis };
        for (int p = 0; p < 3; p++) {
            for (size_t i = 0; i < sizes[p]; i++) h = (h ^ parts[p][i]) * 1099511628211ull;
        }
        h = (h ^ (Uint64)app->world.events.count) * 1099511628211ull;   /* what the World did (every game has events, not every one a score) */
    }
    return h;
}

/* The demo bot is handed the DEMO's tick count (the players' clock,
 * core/players.h), not the program's uptime:
 * the same seed plays the same demo whether it starts at once or after the
 * title has idled for an hour. */
static void test_demo_clock(void)
{
    static App app;   /* static: megabytes (it holds the World), and zeroed */
    input_init(&app.input);   /* nothing held: the player does not "wake" the demo */
    app.unattended = true;    /* no player file is written, whatever the demo does */
    enum { TICKS = 240 };
    const Uint64 at_once = co_demo_run(&app, 0, TICKS);
    const int ran = (int)app.players.tick;
    CHECK(ran > 0 && ran <= TICKS);
    const Uint64 later = co_demo_run(&app, 216000 + 17, TICKS);   /* an hour and a bit of uptime */
    CHECK((int)app.players.tick == ran);
    CHECK(at_once == later);
}

/* HOW TO PLAY: a page's row count is read in one place and held inside the
 * rows; a row past it is empty. (The game's table is static, so a wrong
 * count cannot be planted here: this checks the views agree with the limit.) */
static void test_howto_rows(void)
{
    static Input in;
    char words[64];
    for (int p = 0; p < howto_page_count(); p++) {
        const int n = howto_line_count(p);
        CHECK(n >= 0 && n <= HOWTO_ROWS_MAX);
        CHECK(howto_line(p, n)[0] == '\0' && howto_name(p, n)[0] == '\0' && !howto_has_icon(p, n));
        CHECK(howto_line(p, HOWTO_ROWS_MAX)[0] == '\0' && howto_key_words(&in, p, HOWTO_ROWS_MAX, words, sizeof words)[0] == '\0');
        CHECK(howto_line(p, -1)[0] == '\0');
    }
    CHECK(howto_line_count(-1) == 0 && howto_line_count(howto_page_count()) == 0);
}

/* The name entry divides by its repeat step: the tuning list must not let
 * it be 0 (a file's 0 is clamped to the list's lowest value). */
static void test_repeat_step(void)
{
    const TuneInfo *step = NULL;
    for (int k = 0; k < tuning_count(); k++) {
        const TuneInfo *i = tuning_info(k);
        if (i->type != TUNE_SECTION && SDL_strcmp(i->key, "name_entry_repeat_step") == 0) step = i;
    }
    REQUIRE(step != NULL);
    CHECK(step->lo > 0.0);
    static Tuning t;
    tuning_reset(&t);
    CHECK(tuning_parse(&t, "name_entry_repeat_step = 0\n") == 1);
    CHECK(t.name_entry_repeat_step > 0.0f);
}

int main(void)
{
    printf("test_core\n");
    test_startup();
    test_startup_macos();
    test_check_frames();
    test_snap();
    test_pacer_present();
    test_ui_time();
    test_skip_to_wave();
    test_demo_clock();
    test_howto_rows();
    test_repeat_step();
    return test_finish();
}
