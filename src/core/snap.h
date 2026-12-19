/* =============================================================================
 * core/snap.h: still frames of the game itself, for checking by eye
 *
 * Debug builds (and a Release build configured with -DPERDIA_MEDIA=ON, which
 * keeps the scenes: core/app.h): start the game with
 *
 *   PERDIA_SNAP=/some/folder/name  PERDIA_SNAP_AT=3,8,15   (seconds after start)
 *
 * and it saves the frame it rendered at each of those moments as a picture,
 * name_<seconds>.png (1920 x 1080 unless PERDIA_SNAP_SIZE says another, RGB:
 * core/png_write.h, uncompressed, about 6 MB), then quits. Combine with PERDIA_SCENE=bot to watch the demo bot play.
 *
 *   PERDIA_SNAP_FORMAT=raw          name_<seconds>.raw instead: the frame's
 *                                 bytes as the GPU gave them (4 a pixel, no
 *                                 header; the log prints the byte order), for
 *                                 a tool that wants them, e.g.
 *                                 magick -size 1920x1080 -depth 8 bgra:name_3.raw name_3.png
 *   PERDIA_SNAP_REC=start,seconds   record every frame instead, into name.raw
 *                                 (always raw: one file of frames, for a tool
 *                                 such as tools/capture_media.py)
 *   PERDIA_SNAP_FPS=25              the recording's frames per second of game
 *                                 time (default 30, SNAP_REC_FPS; 1..120)
 *
 *   PERDIA_SNAP_STEADY=1            the stills on the GAME clock, as a
 *                                 recording is: every frame exactly
 *                                 1/PERDIA_SNAP_FPS s of game time, and
 *                                 PERDIA_SNAP_AT counts game seconds, so the
 *                                 same run saves the same frames on a fast
 *                                 machine and a slow one (a picture check,
 *                                 tools: core/picture_check.h). Without it
 *                                 the stills follow the wall clock.
 *
 *   PERDIA_SNAP_SIZE=1280x720       the saved frames' size in pixels (default
 *                                 1920x1080; stills and recordings alike).
 *                                 The game is drawn with exactly that many
 *                                 pixels, as in a window of that size, so a
 *                                 screen's small words can be judged as a
 *                                 player with a small window sees them. A
 *                                 size that is not 16:9 has bars. Each side
 *                                 SNAP_SIZE_MIN .. SNAP_SIZE_MAX
 *                                 (snap_parse_size); the window is not resized.
 *
 *   PERDIA_SNAP_HUD=none|show|ui|all   which INTERFACE LAYERS the saved frames
 *                                 take (render/layer.h). Default none: the
 *                                 world alone, with whatever a game draws in
 *                                 the scene itself. show: the layer made for
 *                                 showing; ui: the working interface; all: both.
 *                                 The window shows every layer all the same.
 *
 * WAITING FOR THE GAME'S MOMENT: a game that defines GAME_SNAP_READY(world)
 * in game/game_info.h (true when the moment worth filming has come: a boss
 * on screen, a bonus stage begun) holds the clock of a snapshot run until
 * then: PERDIA_SNAP_AT and PERDIA_SNAP_REC's start count from the first frame
 * the hook said yes, and nothing is saved before it. core/app_dev.c hands
 * the hook to snap_wait. A moment that never comes is given up after
 * SNAP_WAIT_MAX_SECONDS (logged), and the run goes on from there.
 *
 * NAMED VIEWS (PERDIA_VIEW=name): a game may offer cameras of its own for
 * such pictures (the station from outside, the inside of one room) and pick
 * one by the variable's value: snap_view_is("outside"), or
 * snap_view_arg("room:") for "room:CAFE" (gives "CAFE"). Read in the builds
 * that have the scenes only; in any other build there is no view, so a
 * player's environment can never move the camera. The view itself is the
 * game's: depth3_look_at (render3d/depth3d.h) aims the lit pass's camera.
 *
 * WHY not a desktop screenshot: a screenshot tool grabs whatever window is
 * active, which may be someone else's work. This reads the game's own frame
 * from the GPU (renderer_capture_*), so it can only ever see the game.
 *
 * NO WINDOW IS SHOWN: a snapshot run is a HIDDEN RUN (core/host.h, HIDDEN
 * RUNS): SDL's "offscreen" video driver, a window that is never on any
 * screen, the frame drawn straight into the capture's texture with no
 * swapchain, so it can never take the keyboard or cover anybody's work.
 * PERDIA_HIDDEN=0 shows the window (an unfocusable one) to watch the run;
 * PERDIA_HIDDEN=1 hides any run, a benchmark's too (which then times no
 * present).
 *
 * A snapshot run is UNATTENDED (App.unattended): it reads no keyboard and no
 * gamepad, and writes no save, score, achievement or stats file. So a
 * gamepad lying on the desk cannot steer it, and it cannot change a
 * player's settings. It is a snapshot run only when it can save something:
 * PERDIA_SNAP with PERDIA_SNAP_AT or PERDIA_SNAP_REC, in a build that has the
 * scenes (snap_requested). PERDIA_SNAP alone is an ordinary run.
 *
 * A RUN THAT FAILS SAYS SO: one that was asked for but could not start (the
 * recording's file could not be made, no moment could be read), or whose
 * frame could not be written in full (a full disk), is logged and ended, and
 * the program exits with SNAP_EXIT_FAILED (snap_failed, src/main.c).
 *
 * The Snap lives inside the App (App.snap) for the whole program; it owns
 * only the recording's open file (closed by snap_stop). Environment strings
 * are borrowed while reading them; the prefix is copied in.
 *
 * Example of a named view (a game's draw; render3d/depth3d.h):
 *     if (snap_view_is("outside")) depth3_look_at(&scene, far_eye, station_middle, vec3(0.0f, 1.0f, 0.0f));
 *     const char *room = snap_view_arg("room:");   // "CAFE" for PERDIA_VIEW=room:CAFE, else NULL
 *
 * Example (from src/core/app_dev.c and src/core/app.c):
 *     snap_start(&app->snap, &app->renderer);
 *     snap_wait(&app->snap, game_snap_ready, &app->world);   // only a game with GAME_SNAP_READY
 *     // after every rendered frame:
 *     if (!snap_frame(&app->snap, &app->renderer)) app->running = false;
 *     // in app_shutdown:
 *     snap_stop(&app->snap);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render/renderer.h"

/* Sizes: how many PERDIA_SNAP_AT moments are kept (sizeof Snap.at), and a
 * recording's frame rate. */
enum {
    SNAP_MAX = 32,
    SNAP_REC_FPS = 30,   /* a recording's DEFAULT frames per second of game time: 30 = exactly two 60 Hz ticks a frame */
    SNAP_FPS_MAX = 120,  /* the most PERDIA_SNAP_FPS may ask for */
    SNAP_WAIT_MAX_SECONDS = 120,   /* how long a run waits for GAME_SNAP_READY before it starts anyway */
    SNAP_EXIT_FAILED = 5,          /* the program's exit code after a snapshot run that failed (snap_failed) */
    SNAP_SIZE_MIN = 160,           /* the least and the most a side of PERDIA_SNAP_SIZE may be, pixels */
    SNAP_SIZE_MAX = 7680,
};

/* The question a game's moment is asked (snap_wait): true when it has come.
 * 'ctx' is whatever was handed to snap_wait (the App's World), borrowed. */
typedef bool (*SnapReadyFn)(const void *ctx);

/* The snapshot run's state, embedded in the App. All zero (active false)
 * unless snap_start found PERDIA_SNAP and could switch the capture on. */
typedef struct Snap {
    bool   active;
    bool   failed;            /* the run could not start, or a frame could not be written in full (snap_failed) */
    bool   raw;               /* PERDIA_SNAP_FORMAT=raw: stills as the GPU's bytes (.raw), not pictures (.png) */
    /* RECORDING (PERDIA_SNAP_REC=start,seconds): every rendered frame from
     * 'rec_start' for 'rec_seconds' of GAME time goes into <prefix>.raw, frame
     * after frame, with the game's clock FIXED at 1/SNAP_REC_FPS per frame
     * (so the footage is smooth and the same every run). */
    bool          rec;
    float         rec_start, rec_seconds;
    int           rec_fps;        /* PERDIA_SNAP_FPS, or SNAP_REC_FPS (0 in a zeroed Snap: read as SNAP_REC_FPS) */
    int           rec_frame;      /* frames rendered so far (since the moment, when waiting): a recording's or steady stills' clock */
    bool          steady;         /* PERDIA_SNAP_STEADY=1: stills on the game clock (snap_fixed_step), not the wall clock */
    SDL_IOStream *rec_out;        /* OWNED: closed when the recording is over (or by snap_stop) */
    float  at[SNAP_MAX];      /* seconds after start, in order */
    int    count, next;       /* moments in 'at', and the next one to save */
    char   prefix[512];       /* PERDIA_SNAP's value, copied: the files are prefix_<seconds>.png (or .raw) */
    int    width, height;     /* the saved frames' size in pixels: PERDIA_SNAP_SIZE, or 1920 x 1080 (set by snap_start) */
    Uint64 start_ns;
    /* WAITING (snap_wait): no frame counts until ready(ready_ctx) is true. */
    bool        waiting;
    SnapReadyFn ready;
    const void *ready_ctx;    /* BORROWED: must outlive the run (the App's World does) */
    int         wait_frames;  /* frames drawn while waiting (a recording's give-up clock) */
    Uint64      wait_start_ns;
} Snap;

/* True if the environment asks for a snapshot run that this build can make:
 * snap_asked of PERDIA_SNAP, PERDIA_SNAP_AT and PERDIA_SNAP_REC, in a build with
 * the scenes (a Debug build, or PERDIA_MEDIA); false in any other build,
 * where the variables do nothing. The run is then unattended and its window
 * does not take the focus. */
bool snap_requested(void);

/* Whether the three variables' values ask for a snapshot run: a prefix
 * (PERDIA_SNAP) AND something to save (PERDIA_SNAP_AT's moments or
 * PERDIA_SNAP_REC's recording). Each may be NULL (not set). PERDIA_SNAP alone
 * asks for nothing: such a run would save no frame and never end. Pure. */
bool snap_asked(const char *prefix, const char *at, const char *rec);

/* True once the run has failed: it was asked for and could not start, or a
 * frame could not be written in full. main() then exits with
 * SNAP_EXIT_FAILED. */
bool snap_failed(const Snap *s);

/* Writes 'size' bytes at 'bytes' (borrowed) to 'out' (borrowed; NULL counts
 * as a failed write) and checks that ALL of them were written. True if so;
 * otherwise logs it with 'name' (what was being written) and marks the run
 * failed. Used for every frame; public so a test can hand it a stream that
 * is too small. */
bool snap_write(Snap *s, SDL_IOStream *out, const void *bytes, size_t size, const char *name);

/* Reads PERDIA_SNAP, PERDIA_SNAP_AT, PERDIA_SNAP_REC, PERDIA_SNAP_FPS and
 * PERDIA_SNAP_SIZE into '*s' (out) and
 * switches the capture of 'r' (borrowed) on, at that size. Leaves 'active' false when no
 * run is asked for; when one is and it can't start, 'active' stays false,
 * 'failed' is set and the reason logged. Called once, by app_dev_scene. */
void snap_start(Snap *s, Renderer *r);

/* Call after every rendered frame. Saves the frame if a moment has come
 * (or, when recording, appends it to the file). Returns false once every
 * moment has been saved or the recording is over, or when a frame could
 * not be written in full (snap_failed is then true): time to quit. Returns
 * true (and does nothing) when no snapshot run is active. */
bool snap_frame(Snap *s, Renderer *r);

/* PERDIA_SNAP_FPS's text as a frame rate: a whole number from 1 to
 * SNAP_FPS_MAX, or SNAP_REC_FPS when 'text' is NULL or anything else (a
 * wrong value is logged). Pure apart from the log: tested headless. */
int snap_parse_fps(const char *text);

/* PERDIA_SNAP_FORMAT's text: true for "raw" (stills saved as the GPU's
 * bytes), false for NULL (not set) or "png", the default. Anything else is
 * logged and read as png. Pure apart from the log: tested headless. */
bool snap_parse_raw(const char *text);

/* PERDIA_SNAP_SIZE's text as a size in pixels: "1280x720" (a number, an 'x'
 * or 'X', a number, nothing after) with each side SNAP_SIZE_MIN ..
 * SNAP_SIZE_MAX writes '*width' and '*height' (out) and returns true. NULL
 * (not set) returns false and writes nothing; so does anything else, which
 * is logged: the run then keeps 1920 x 1080. Pure apart from the log:
 * tested headless. */
bool snap_parse_size(const char *text, int *width, int *height);

/* PERDIA_VIEW's value: the name of the camera a game should show (its own
 * names: "outside", "room:CAFE" ...), or NULL when it is not set or empty,
 * and always NULL in a build without the scenes (Release, unless
 * PERDIA_MEDIA). Borrowed from the environment: do not keep it past a change
 * of the variable. Read again on every call (cheap): a test may set it. */
const char *snap_view_name(void);

/* True when PERDIA_VIEW is exactly 'name' (case matters), in a build with
 * the scenes. */
bool snap_view_is(const char *name);

/* For a view with an argument: what follows 'prefix' in PERDIA_VIEW when the
 * value starts with it ("CAFE" for prefix "room:" and PERDIA_VIEW=room:CAFE;
 * "" for PERDIA_VIEW=room:), else NULL (and always NULL in a build without
 * the scenes). Borrowed, as snap_view_name. */
const char *snap_view_arg(const char *prefix);

/* Holds an active run (does nothing to an inactive one) until 'ready(ctx)'
 * returns true, asked after every rendered frame by snap_frame; the frame
 * it first says yes on is the run's first (time 0). 'ctx' is borrowed and
 * must outlive the run. Called once, after snap_start, by app_dev_scene
 * when the game defines GAME_SNAP_READY. */
void snap_wait(Snap *s, SnapReadyFn ready, const void *ctx);

/* True while a run is held by snap_wait and its moment has not come. */
bool snap_waiting(const Snap *s);

/* Seconds of game time one frame lasts while RECORDING or saving STEADY
 * stills (1 / the frame rate), or 0 otherwise: the main loop then uses real
 * time as usual. */
float snap_fixed_step(const Snap *s);

/* Closes the recording's file (safe if there is none); a close that fails
 * marks the run failed, as a short write does. */
void snap_stop(Snap *s);
