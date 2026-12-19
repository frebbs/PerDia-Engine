/* =============================================================================
 * core/startup.c: see startup.h
 *
 * The messages are two tables, one for each system the engine runs on
 * (Linux: Vulkan, Wayland or X11, the distributions' packages; macOS:
 * Metal), indexed by the failure (one row each): what went
 * wrong, why that usually happens, what to try. startup_format glues a row,
 * the details and the log's place together with SDL_snprintf into a buffer
 * the caller owns, so nothing here allocates memory. The reason itself is
 * recorded in core/startup_fail.c, which depends on no game: engine files
 * every host links (render/shader.c) record theirs there too.
 * ============================================================================= */

#include "core/startup.h"

#include <stdio.h>          /* printf, fputs */
#include <SDL3/SDL.h>
#include "core/words.h"     /* GAME_WINDOW_NAME (through game/game_info.h) */
#include "core/host.h"      /* host_hidden_active: a hidden run shows no dialog */
#include "perdia_version.h"   /* PERDIA_GAME_VERSION, PERDIA_ENGINE_VERSION, PERDIA_ENGINE_COMMIT (written by CMake) */

/* The start-up's state. 'static' at file level: private to this file, and
 * alive for the whole program (not on any function's stack). */
static int            g_check_frames = 0; /* frames a --check run still has to draw; 0: not a check */
static bool           g_check = false;
static bool           g_check_failed = false;   /* the check gave up: no frame could be drawn */
static bool           g_check_timed = false;    /* g_check_drawn_ns holds a time */
static Uint64         g_check_drawn_ns = 0;     /* when the last frame was drawn (or the check's first turn of the loop) */

enum { CHECK_DEFAULT_FRAMES = 120 };

typedef struct StartupText {
    const char *what;   /* one sentence */
    const char *why;    /* the usual causes */
    const char *todo;   /* what to try, one per line */
} StartupText;

/* Linux. Indexed by (failure - STARTUP_NO_DISPLAY). */
static const StartupText TEXTS[] = {
    [0] = {   /* STARTUP_NO_DISPLAY, the first */
        "No desktop was found to open a window on.",
        "It was started outside a desktop session: over SSH, from a text console, or with neither\n"
        "WAYLAND_DISPLAY nor DISPLAY set.",
        "- Start it from a terminal or a file manager inside your desktop (Wayland or X11).\n"
        "- Over SSH, start it on the computer's own desktop instead." },
    [STARTUP_SDL - STARTUP_NO_DISPLAY] = {
        "SDL, the library that opens the window and plays sound, could not start.",
        "A part of the desktop it needs is missing, or the folder of the download is incomplete.",
        "- Keep the lib/ folder next to the launcher: extract the whole download again.\n"
        "- Try the other display system: SDL_VIDEO_DRIVER=x11 (or =wayland) before the command." },
    [STARTUP_WINDOW - STARTUP_NO_DISPLAY] = {
        "The window could not be opened.",
        "The display system refused it (an unusual compositor, a remote session, no Vulkan surface).",
        "- Try the other display system: SDL_VIDEO_DRIVER=x11 (or =wayland) before the command.\n"
        "- Update the graphics driver." },
    [STARTUP_NO_GPU - STARTUP_NO_DISPLAY] = {
        "No graphics card with Vulkan was found. The game draws with Vulkan.",
        "The Vulkan driver for the graphics card is not installed, the card is too old for Vulkan,\n"
        "or this is a virtual machine without 3D acceleration.",
        "- Install the Vulkan loader and the driver for your card:\n"
        "    Ubuntu, Debian, Mint:  sudo apt install libvulkan1 mesa-vulkan-drivers\n"
        "    Fedora:                sudo dnf install vulkan-loader mesa-vulkan-drivers\n"
        "    Arch, Manjaro:         sudo pacman -S vulkan-icd-loader and vulkan-radeon, vulkan-intel or nvidia-utils\n"
        "    NVIDIA's own driver:   install its Vulkan part with it (nvidia-utils, libnvidia-gl)\n"
        "- Then 'vulkaninfo --summary' (package vulkan-tools) should list the card." },
    [STARTUP_SWAPCHAIN - STARTUP_NO_DISPLAY] = {
        "The graphics card was found but cannot draw into the window.",
        "The driver and the display system do not agree (an old driver, a remote or nested session).",
        "- Update the graphics driver.\n"
        "- Try the other display system: SDL_VIDEO_DRIVER=x11 (or =wayland) before the command." },
    [STARTUP_FILES - STARTUP_NO_DISPLAY] = {
        "A file that comes with the game is missing.",
        "The download was extracted only in part, or files were moved out of its folder.",
        "- Extract the whole download again and start the game from that folder,\n"
        "  keeping its folders (game/, lib/) together." },
    [STARTUP_RENDERER - STARTUP_NO_DISPLAY] = {
        "The graphics card could not set up the game's drawing.",
        "The driver does not support something the game needs, or it ran out of memory.",
        "- Update the graphics driver.\n"
        "- Close other programs that use the graphics card, and try again." },
};

/* macOS, the same rows. There the game draws with Metal, which comes with
 * the system: no driver or package to install, no display system to choose. */
static const StartupText TEXTS_MACOS[] = {
    [0] = {   /* STARTUP_NO_DISPLAY (never recorded on macOS: startup_sdl_init_failure) */
        "No desktop was found to open a window on.",
        "It was started outside a desktop session: over SSH, or with nobody logged in.",
        "- Start it from the Finder, or from Terminal in your own session on the Mac." },
    [STARTUP_SDL - STARTUP_NO_DISPLAY] = {
        "SDL, the library that opens the window and plays sound, could not start.",
        "It was started outside a desktop session (over SSH, with nobody logged in), or the folder\n"
        "of the download is incomplete.",
        "- Start it from the Finder, or from Terminal in your own session on the Mac.\n"
        "- Extract the whole download again and keep its folders together." },
    [STARTUP_WINDOW - STARTUP_NO_DISPLAY] = {
        "The window could not be opened.",
        "macOS refused it (a remote session, no screen attached).",
        "- Start it on the Mac's own desktop, with a screen attached.\n"
        "- Restart the Mac and try again." },
    [STARTUP_NO_GPU - STARTUP_NO_DISPLAY] = {
        "No graphics card with Metal was found. The game draws with Metal.",
        "The Mac's graphics card is too old for Metal, or this is a virtual machine without 3D\n"
        "acceleration.",
        "- Update macOS: Metal and its drivers come with the system.\n"
        "- In a virtual machine, switch 3D acceleration on, or start the game on the Mac itself." },
    [STARTUP_SWAPCHAIN - STARTUP_NO_DISPLAY] = {
        "The graphics card was found but cannot draw into the window.",
        "The screen and the system's graphics do not agree (a remote or screen-sharing session,\n"
        "an unusual screen).",
        "- Update macOS.\n"
        "- Try it on the Mac's own screen." },
    [STARTUP_FILES - STARTUP_NO_DISPLAY] = {
        "A file that comes with the game is missing.",
        "The download was extracted only in part, or files were moved out of its folder.",
        "- Extract the whole download again and start the game from that folder,\n"
        "  keeping its folders together." },
    [STARTUP_RENDERER - STARTUP_NO_DISPLAY] = {
        "The graphics card could not set up the game's drawing.",
        "This version of macOS does not support something the game needs, or it ran out of memory.",
        "- Update macOS.\n"
        "- Close other programs that use the graphics card, and try again." },
};

StartupCommand startup_parse_args(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (SDL_strcmp(arg, "--version") == 0) {
            printf("%s %s (PerDia Engine %s, commit %s)\n", GAME_WINDOW_NAME, PERDIA_GAME_VERSION, PERDIA_ENGINE_VERSION, PERDIA_ENGINE_COMMIT);
            return STARTUP_EXIT_OK;
        }
        if (SDL_strcmp(arg, "--check") == 0) {
            g_check = true;
            g_check_frames = CHECK_DEFAULT_FRAMES;
            /* An optional number after it: how many frames. */
            if (i + 1 < argc && SDL_atoi(argv[i + 1]) > 0) g_check_frames = SDL_atoi(argv[++i]);
            continue;
        }
        /* The headless tools: the first of their words on the line decides
         * which, and the rest of the line is that tool's to read. */
        if (SDL_strcmp(arg, "--playtest") == 0 || SDL_strcmp(arg, "--replay") == 0) return STARTUP_PLAYTEST;   /* the rest is playtest_main's */
        if (SDL_strcmp(arg, "--dump") == 0 || SDL_strcmp(arg, "--why") == 0 || SDL_strcmp(arg, "--diff") == 0 || SDL_strcmp(arg, "--ticks") == 0) {
            return STARTUP_WORLD_OPEN;   /* the rest is world_open_main's */
        }
#ifdef GAME_HEADLESS_WORD
        if (SDL_strcmp(arg, GAME_HEADLESS_WORD) == 0) return STARTUP_GAME_TOOL;   /* the rest is the game's own */
#endif
        const bool help = SDL_strcmp(arg, "--help") == 0 || SDL_strcmp(arg, "-h") == 0;
        if (!help) fprintf(stderr, "Unknown argument: %s\n", arg);
        printf("%s %s\n"
               "  --version    print the version and quit\n"
               "  --check [N]  start, draw N frames (120), quit: exit code 0 means it runs here\n"
               "  --playtest   headless runs by an agent with a goal (--playtest --help: its options)\n"
               "  --replay F   play the tape F headless and compare its fingerprint\n"
               "  --dump DIR --at T1,T2   play headless; the World's dump and its decisions at those ticks\n"
               "  --why RULE WHO TICK, --diff A B, --ticks N   why one decided, two dumps compared, a run's print\n"
               "               (core/world_open.h)\n"
#ifdef GAME_HEADLESS_HELP
               GAME_HEADLESS_HELP
#endif
               "  --help       this text\n", GAME_WINDOW_NAME, PERDIA_GAME_VERSION);
        return help ? STARTUP_EXIT_OK : STARTUP_EXIT_USAGE;
    }
    return STARTUP_RUN;
}

bool startup_check_requested(void) { return g_check; }

bool startup_check_frame(bool drawn, Uint64 now_ns)
{
    if (!g_check) return false;
    if (drawn || !g_check_timed) {   /* the stall is timed from the last drawn frame, or from the first turn */
        g_check_drawn_ns = now_ns;
        g_check_timed = true;
    }
    if (drawn) {
        if (g_check_frames > 0) g_check_frames--;
        return g_check_frames == 0;
    }
    /* Not drawn. A turn or two without a frame is normal (a window not on
     * screen yet); none for this long means the computer cannot draw the game. */
    if (now_ns - g_check_drawn_ns >= STARTUP_CHECK_STALL_NS) {
        SDL_Log("Check: no frame could be drawn for %d s: failed", (int)(STARTUP_CHECK_STALL_NS / SDL_NS_PER_SECOND));
        g_check_failed = true;
        return true;
    }
    return false;
}

bool startup_check_failed(void) { return g_check_failed; }

bool startup_display_missing(const char *wayland, const char *x11)
{
    return (wayland == NULL || wayland[0] == '\0') && (x11 == NULL || x11[0] == '\0');
}

StartupPlatform startup_platform(void)
{
    /* '__APPLE__' is a name the compiler defines by itself on macOS, so the
     * choice is made when the program is built: no test at run time. */
#ifdef __APPLE__
    return STARTUP_ON_MACOS;
#else
    return STARTUP_ON_LINUX;
#endif
}

StartupFailure startup_sdl_init_failure(StartupPlatform platform, const char *wayland, const char *x11)
{
    /* WAYLAND_DISPLAY and DISPLAY say something only on Linux: on macOS
     * neither is ever set, and that must not read as "no desktop". */
    if (platform == STARTUP_ON_LINUX && startup_display_missing(wayland, x11)) return STARTUP_NO_DISPLAY;
    return STARTUP_SDL;
}

void startup_fail_sdl_init(const char *detail)
{
    startup_fail(startup_sdl_init_failure(startup_platform(), SDL_getenv("WAYLAND_DISPLAY"), SDL_getenv("DISPLAY")), detail);
}

size_t startup_format(StartupPlatform platform, StartupFailure what, const char *game, const char *detail,
                      const char *log_file, char *out, size_t size)
{
    if (out == NULL || size == 0) return 0;
    const int row = (int)what - (int)STARTUP_NO_DISPLAY;
    const int rows = (int)(sizeof TEXTS / sizeof TEXTS[0]);   /* elements = bytes of the array / bytes of one */
    /* Both tables have a row for every failure: the compiler checks it. */
    _Static_assert(sizeof TEXTS_MACOS == sizeof TEXTS, "a start-up text for every failure on macOS too");
    const StartupText *texts = platform == STARTUP_ON_MACOS ? TEXTS_MACOS : TEXTS;
    const StartupText general = {
        "It stopped while starting.", "The log says what it was doing.",
        "- Start it from a terminal to read the log, and report the problem with it." };
    const StartupText *t = (row >= 0 && row < rows) ? &texts[row] : &general;
    const bool has_detail = detail != NULL && detail[0] != '\0';
    const bool has_log = log_file != NULL && log_file[0] != '\0';
    int len = SDL_snprintf(out, size, "%s could not start. %s\n\nWhy this happens:\n%s\n\nWhat to try:\n%s\n%s%s%s%s%s",
                           game ? game : "The game", t->what, t->why, t->todo,
                           has_detail ? "\nDetails: " : "", has_detail ? detail : "",
                           has_log ? "\nThe full log: " : "\nStart it from a terminal to read its full log.",
                           has_log ? log_file : "", "\n");
    if (len < 0) {
        out[0] = '\0';
        return 0;
    }
    /* SDL_snprintf returns the length it WANTED: cut to what fitted. */
    return (size_t)len < size ? (size_t)len : size - 1;
}

int startup_report(void)
{
    char text[3072];
    const StartupFailure failure = startup_failure();   /* recorded by startup_fail (core/startup_fail.c) */
    startup_format(startup_platform(), failure, GAME_WINDOW_NAME, startup_failure_detail(), SDL_getenv("PERDIA_LOG_FILE"), text,
                   sizeof text);
    fputs(text, stderr);
    /* A message box needs no GPU, so it works for every reason but the
     * missing desktop (where it simply fails). SDL may show it before
     * SDL_Init or after SDL_Quit. */
    const char *no_dialog = SDL_getenv("PERDIA_NO_DIALOG");
    if (!g_check && (no_dialog == NULL || no_dialog[0] == '\0') && failure != STARTUP_NO_DISPLAY && !host_hidden_active()) {   /* hidden: nothing shown */
        char title[128];
        SDL_snprintf(title, sizeof title, "%s could not start", GAME_WINDOW_NAME);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, text, NULL);
    }
    return failure == STARTUP_OK ? 1 : (int)failure;
}

void startup_reset(void)
{
    startup_failure_clear();
    g_check = false;
    g_check_frames = 0;
    g_check_failed = false;
    g_check_timed = false;
    g_check_drawn_ns = 0;
}
