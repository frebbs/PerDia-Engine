/* =============================================================================
 * core/host.h: the runtime for a program that is not an arcade game
 *
 * A HOST (PLAN.md) is a program that uses the engine: a game is one, a
 * viewer is another. The arcade App (core/app.h) brings menus, saves,
 * scores, a World and a game's lists with it; a host that wants only a
 * window, the GPU, the 2D batch and the lit pass takes this instead. Every
 * file it needs depends on no game, so it is in the library `perdia`
 * (CMakeLists.txt: perdia_add_host) and a host links that alone.
 *
 * WHAT IT GIVES:
 *   host_init      SDL's video, the window and the GPU device (opened the way
 *                  the App opens its own: host_open_window_and_gpu, shared),
 *                  and the 2D Renderer drawing into the window;
 *   host_run       the FIXED-STEP LOOP the App runs: real time is added to an
 *                  accumulator, the caller's update runs once for every whole
 *                  tick in it (host_ticks_due), then its draw once, between
 *                  renderer_begin_frame and renderer_end_frame, with 'alpha',
 *                  how far into the next tick the frame is;
 *   HostInput      raw input: keys and mouse buttons held and newly pressed
 *                  THIS TICK, the mouse in logical pixels, its motion and the
 *                  wheel since the last tick. No actions, no bindings;
 *   host_shutdown  the caller's GPU objects (through its callback), then the
 *                  renderer, the device and the window, in that order.
 *
 * SOUND. HostDesc.audio asks for a mixer (audio/host_audio.h: a narrating
 * voice, sounds, live sources, a duck): host_init opens it into h->audio,
 * host_run does its once-a-frame housekeeping, host_shutdown closes it
 * first (so no callback of the host's runs while the rest is released).
 * With no sound device, and in every UNATTENDED run (below), h->audio is
 * off: each host_audio_ call is then safe and does nothing, so a host
 * calls them without asking. Its volumes are a host's settings
 * (core/host_settings.h).
 *
 * EDGES ARE PER TICK, as the arcade Input does it: events are collected
 * between ticks (a key going down is LATCHED), and each tick turns them into
 * 'held' and 'pressed'. A key pressed and released between two ticks is
 * still held and pressed for one tick; a key held over many ticks is pressed
 * on the first only. So no press is lost or seen twice whatever the frame
 * rate.
 *
 * UNATTENDED RUNS. HostDesc.frames > 0 draws that many frames and quits;
 * the window is then made unfocusable (it never takes the keyboard from
 * whatever the person at the computer is doing) and every frame is drawn.
 *
 * HIDDEN RUNS (decided 2026-12-08: a run nobody watches never takes the
 * focus). HostDesc.hidden, or the environment variable PERDIA_HIDDEN=1,
 * runs with NO WINDOW ON ANY SCREEN: SDL's video is started with its
 * "offscreen" driver (a window there is a record in memory, never on a
 * desktop, whatever is asked of it), the window is made with
 * SDL_WINDOW_HIDDEN and never claimed by the GPU device (no swapchain),
 * and every frame is drawn into a texture of its own
 * (renderer_init_offscreen, render/renderer.h): the window's size in
 * pixels, or, when a snapshot or a recording is made, the capture's
 * texture itself, which is then the frame's only picture. Nothing waits
 * for a display, so the loop runs as fast as the GPU draws; nothing is
 * paused for being hidden; no input is read, a host plays no sound and
 * no dialog is shown (core/startup.c). A host turns it on for its own unattended runs
 * (perdia_view: .hidden = args.frames > 0 || args.rec != NULL);
 * PERDIA_HIDDEN=1 turns it on for any run, PERDIA_HIDDEN=0 off (to watch
 * an unattended run). The App (core/app.h) runs hidden in every snapshot
 * run (PERDIA_SNAP with a moment or a recording) unless PERDIA_HIDDEN=0.
 * The GPU work is the same as in a window, less the present: a snapshot
 * is the picture a window would show.
 * HostDesc.snap_path saves one of them as a .bmp file (the renderer's
 * capture: render/renderer.h), 1920 x 1080.
 *
 * RECORDING. HostDesc.rec_path saves a RUN of frames, each through the same
 * capture, as <rec_path>_00000.bmp, _00001.bmp, ... (host_rec_file), and the
 * run ends after the last. While it records the CLOCK IS FIXED: every drawn
 * frame moves the world on by exactly 1 / rec_fps seconds, however long the
 * frame really took (writing an 8 MB file, a slow GPU). Frame k (0 = the
 * first drawn) shows the world after host_fixed_ticks_before(k) ticks, so
 * the same command gives the same frames on every run, and a slow machine
 * records as smoothly as a fast one. When tick_rate is a whole multiple of
 * rec_fps each frame is the same whole number of ticks (2 at 60 and 30);
 * otherwise the frames take the ticks unevenly (2, 3, 2, 3 ... at 60 and 24)
 * and the draw's 'alpha' carries the part of a tick left over, so a draw
 * that blends by alpha is still evenly spaced in time. An unattended run
 * that sets rec_fps without rec_path runs on the same fixed clock (a
 * snapshot at the very moment a recording's frame shows).
 *
 * WHAT A SAVED FRAME SHOWS. The scene, and the interface layers named in
 * HostDesc.capture_layers (render/layer.h): none by default, so a snapshot
 * or a recording shows the world alone while the window shows the working
 * interface. A host with a show HUD passes RENDER_LAYERS_SHOW.
 *
 * KNOWN LIMITS (on purpose: the frame pacing of core/pacing.h reads a
 * game's tuning, so it is per-game): vsync on unless the host asks
 * otherwise (host_set_vsync; a host's saved settings: core/host_settings.h),
 * no frame-rate cap, no smoothing of the frame's length to whole ticks. A hidden or minimised
 * window draws nothing and sleeps a tick a frame instead (not in a hidden
 * run, which draws every frame offscreen). The logical size
 * is the renderer's, 1920 x 1080 (core/config.h): HostDesc chooses the
 * window's size, not the picture's.
 *
 * Ownership: the Host is the caller's (a static: the Renderer in it is big).
 * It OWNS the window and the device (made by host_init, destroyed by
 * host_shutdown) and the Renderer, embedded. The callbacks' 'ctx' is the
 * caller's, BORROWED for the length of host_run and host_shutdown.
 *
 * Example (from view/main.c):
 *     static Host host;   // static: the Renderer in it is big
 *     const HostDesc desc = { .title = "PerDia View", .frames = args.frames, .snap_path = args.snap,
 *                             .rec_path = args.rec, .rec_start_frame = args.rec_start,
 *                             .rec_frames = args.rec_frames, .rec_fps = fps,
 *                             .capture_layers = args.capture_layers };
 *     if (!host_init(&host, &desc)) return 1;
 *     ...
 *     const HostCallbacks callbacks = { .update = view_update, .draw = view_draw, .event = NULL,
 *                                       .gpu_shutdown = view_gpu_shutdown };
 *     host_run(&host, &callbacks, &viewer);
 *     host_shutdown(&host, &callbacks, &viewer);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include <SDL3/SDL.h>
#include "audio/host_audio.h"
#include "render/renderer.h"

/* ---- Opening the window and the GPU (the App's and every host's) ---------- */

/* What host_open_window_and_gpu made. OWNED by the caller afterwards, even
 * after a failure (what was made before the failing step is in here, so the
 * caller's shutdown releases it). 'display' is the monitor chosen with
 * PERDIA_DISPLAY, 0 for the desktop's choice. */
typedef struct HostWindow {
    SDL_Window    *window;
    SDL_GPUDevice *gpu;
    SDL_DisplayID  display;
} HostWindow;

/* Which step failed (HOST_OPEN_OK: none). A caller that reports failures
 * in its own way (the App: core/startup.h) turns these into its reasons. */
typedef enum HostOpenResult {
    HOST_OPEN_OK,
    HOST_OPEN_NO_WINDOW,      /* SDL_CreateWindow failed */
    HOST_OPEN_NO_GPU,         /* no GPU device (no Vulkan driver; on macOS no Metal device) */
    HOST_OPEN_NO_SWAPCHAIN,   /* a device, but it cannot draw into the window */
} HostOpenResult;

/* The monitor to open on. The environment variable PERDIA_DISPLAY wins (a
 * test run kept off the screen being worked on): the monitor it names, by
 * number (1 = the first SDL lists) or by part of its name. Otherwise
 * monitor 'number' (1 = the first; HostDesc.display, a saved setting), and
 * 0 when 'number' is 0 or names no monitor: the desktop decides. Logs every
 * monitor. Needs SDL's video. */
SDL_DisplayID host_pick_display(int number);

/* Monitor 'number' (1 = the first SDL lists), or 0 when 'number' is 0 or
 * below, or there is no such monitor (or no video). Logs nothing. */
SDL_DisplayID host_display_id(int number);

/* Opens a resizable, high-density window of 'width' x 'height' on the
 * monitor host_pick_display(display) chooses (0: the desktop's choice), a GPU device (SPIR-V or MSL shaders;
 * the debug layer on in a Debug build) and joins them. 'focusable' false:
 * the window never takes the keyboard (an unattended run). Each failure is
 * logged with SDL's reason, which SDL_GetError still holds on return. */
HostOpenResult host_open_window_and_gpu(const char *title, int width, int height, bool focusable, bool hidden,
                                        int display, HostWindow *out);

/* ---- Hidden runs (HIDDEN RUNS above) ------------------------------------------- */

/* The environment variable that asks for a hidden run, or forbids one. */
#define HOST_HIDDEN_ENV "PERDIA_HIDDEN"

/* Is a run hidden, given PERDIA_HIDDEN's 'value' (NULL: not set) and the
 * caller's own choice 'by_default'? Not set or empty: 'by_default'; "0":
 * no; anything else ("1"): yes. Pure. */
bool host_hidden_asked(const char *value, bool by_default);

/* Decides whether this run is hidden (host_hidden_asked of PERDIA_HIDDEN
 * and 'by_default') and, if it is, sets SDL's video driver to "offscreen"
 * (as an override: an SDL_VIDEO_DRIVER in the environment cannot bring a
 * window back). Call it BEFORE SDL_Init: a driver already started is kept
 * (logged), and the window is then only hidden, never claimed and never
 * shown. host_init and app_init call it; a host calls host_init instead. */
bool host_hidden_prepare(bool by_default);

/* What the last host_hidden_prepare decided (false before any). Read by
 * what must never show itself in a hidden run (core/startup.c's dialog). */
bool host_hidden_active(void);

/* ---- Raw input -------------------------------------------------------------- */

/* Bits for every scancode: 64 a word. The most keys one tick remembers in
 * the order they were typed (HostInput.typed). */
enum { HOST_KEY_WORDS = (SDL_SCANCODE_COUNT + 63) / 64, HOST_TYPED_MAX = 16 };

/* In HostInput.typed: the bit that marks a key's auto-repeat (the same as
 * ui/ui_number.h's UI_TYPED_REPEAT, which reads the list). */
#define HOST_TYPED_REPEAT 0x8000u

/* One tick's input (the fields above the line) and what the events since
 * the last tick left for the next one (below it). A value: zeroed, nothing
 * held. Read it through the helpers; host_run fills it. */
typedef struct HostInput {
    Uint64 held[HOST_KEY_WORDS];      /* keys down this tick (a bit a scancode) */
    Uint64 pressed[HOST_KEY_WORDS];   /* keys that went down this tick */
    Uint32 buttons_held;              /* mouse buttons down this tick: SDL_BUTTON_MASK(SDL_BUTTON_LEFT)... */
    Uint32 buttons_pressed;           /* and those that went down this tick */
    float  mouse_x, mouse_y;          /* the pointer: logical pixels in host_run (window units before) */
    float  mouse_dx, mouse_dy;        /* its motion since the last tick, the same units */
    float  wheel;                     /* wheel notches since the last tick: > 0 away from the user */
    Uint16 typed[HOST_TYPED_MAX];     /* the keys that went down this tick IN ORDER, auto-repeats too (with
                                       * HOST_TYPED_REPEAT): what a text field types (ui_input_from_host) */
    int    typed_count;
    /* ---- collected from events, used and cleared by host_input_tick ---- */
    Uint16 typed_now[HOST_TYPED_MAX];
    int    typed_now_count;
    Uint64 down_now[HOST_KEY_WORDS];  /* keys down as the events say */
    Uint64 latched[HOST_KEY_WORDS];   /* keys that went down since the last tick */
    Uint32 buttons_now, buttons_latched;
    float  window_x, window_y;        /* the pointer, window units */
    float  pending_dx, pending_dy, pending_wheel;
} HostInput;

/* Takes one SDL event into 'in': key and mouse button downs and ups, motion,
 * the wheel. A key's auto-repeat is not a press (it is typed: 'typed', past
 * HOST_TYPED_MAX a tick dropped). Losing the keyboard's focus
 * lets every key go (its key-up goes to another window). Other events are
 * ignored. Pure: needs no window. */
void host_input_event(HostInput *in, const SDL_Event *e);

/* Makes one tick's input from what the events left: held = down now or
 * latched; pressed = latched, or held and not held last tick; the motion and
 * wheel summed since the last tick; then the latches and sums are cleared.
 * The pointer and its motion stay in window units (host_run then turns them
 * into logical pixels). Pure. */
void host_input_tick(HostInput *in);

/* Is 'key' down this tick / did it go down this tick? */
bool host_key(const HostInput *in, SDL_Scancode key);
bool host_pressed(const HostInput *in, SDL_Scancode key);

/* The same for mouse button 'button' (SDL_BUTTON_LEFT, _MIDDLE, _RIGHT, _X1, _X2). */
bool host_button(const HostInput *in, int button);
bool host_button_pressed(const HostInput *in, int button);

/* ---- The loop's arithmetic ---------------------------------------------------- */

/* A frame longer than this counts as this long: after a stall (the window
 * dragged) the loop does not try to catch up hundreds of ticks at once,
 * which would stall it longer (the "spiral of death"). At 60 ticks a second
 * at most 15 ticks a frame. */
#define HOST_FRAME_MAX_SECONDS 0.25

/* Adds 'frame_seconds' (capped at HOST_FRAME_MAX_SECONDS) to '*accumulator'
 * and takes out every whole tick of 'tick_seconds' in it, one at a time as
 * the App does. Returns how many ticks are due; what is left (less than a
 * tick) stays in '*accumulator', and *accumulator / tick_seconds is the
 * draw's alpha. Pure. */
int host_ticks_due(double *accumulator, double frame_seconds, double tick_seconds);

/* The fixed clock (RECORDING above): how many ticks the world has run
 * before frame 'frame' (0 = the first drawn) is drawn, at 'tick_rate'
 * ticks and 'fps' frames a second: frame * tick_rate / fps, rounded down,
 * in whole numbers (no rounding adds up over a long run). 0 when either
 * rate is not positive. Pure. */
Uint64 host_fixed_ticks_before(Uint64 frame, int tick_rate, int fps);

/* The draw's alpha for that frame: the part of a tick past those ticks
 * (0 when tick_rate is a multiple of fps). Pure. */
float host_fixed_alpha(Uint64 frame, int tick_rate, int fps);

/* ---- The host ------------------------------------------------------------------ */

/* What host_init makes (a value, copied into the Host). Zeroed fields take
 * the defaults. */
typedef struct HostDesc {
    const char *title;           /* BORROWED for host_init: the window's title (NULL: "PerDia Engine") */
    int         window_width;    /* the window, in window units; 0: half the logical size (960 x 540) */
    int         window_height;
    bool        fullscreen;      /* start fullscreen */
    int         display;         /* the monitor to open on: 0 the desktop's choice, N the Nth SDL lists (1 = the
                                  * first); PERDIA_DISPLAY wins over it (host_pick_display) */
    int         tick_rate;       /* updates a second; 0: 60 */
    int         frames;          /* 0: run until host_quit or the window closes; N: draw N frames and quit */
    const char *snap_path;       /* BORROWED (must outlive the Host): a .bmp to save one frame into; NULL: none */
    int         snap_at_frame;   /* which drawn frame (1 = the first) to save; 0: the last of 'frames' */
    const char *rec_path;        /* BORROWED (must outlive the Host): the recording's prefix, the files are
                                  * <rec_path>_00000.bmp ...; NULL: no recording. Recording makes the run
                                  * unattended, its clock fixed, and sets 'frames' to rec_start_frame + rec_frames */
    int         rec_start_frame; /* the first frame saved, counted from 0 (the first drawn) */
    int         rec_frames;      /* how many frames are saved; 0 (with rec_path): 1 */
    int         rec_fps;         /* the fixed clock's frames a second; 0: 30 while recording. Set in an
                                  * unattended run without rec_path, it fixes the clock all the same */
    Uint32      capture_layers;  /* which interface layers a snapshot or a recording takes: RENDER_LAYERS_ bits
                                  * (render/layer.h). 0: none, the world alone. The window shows every layer */
    bool        audio;           /* open the host's mixer into Host.audio (SOUND above). An unattended run
                                  * ('frames' > 0, a recording) never does: it stays silent */
    bool        hidden;          /* run with no window on any screen (HIDDEN RUNS above); PERDIA_HIDDEN wins
                                  * over it. A host sets it for its own unattended runs */
} HostDesc;

/* Is frame 'frame' (0 = the first drawn) one of the recording's, and which
 * (*number, from 0)? False when 'd' records nothing. Pure. */
bool host_rec_number(const HostDesc *d, Uint64 frame, int *number);

/* The file of recorded frame 'number': "<prefix>_%05d.bmp" into 'out' of
 * 'size' bytes. False when it did not fit ('out' then holds the cut name). Pure. */
bool host_rec_file(char *out, size_t size, const char *prefix, int number);

/* A running host. The caller owns the struct; read its fields, change
 * 'running' only through host_quit. */
typedef struct Host {
    HostDesc       desc;
    SDL_Window    *window;      /* OWNED: destroyed by host_shutdown */
    SDL_GPUDevice *gpu;         /* OWNED: destroyed by host_shutdown */
    SDL_DisplayID  display;     /* the monitor chosen (0: the desktop's choice) */
    Renderer       renderer;    /* OWNED, embedded: the 2D batch into the window */
    HostInput      input;       /* this tick's input */
    HostAudio      audio;       /* OWNED, embedded: the mixer (HostDesc.audio); off when not asked for or no device */
    bool           running;     /* host_run goes on while true */
    bool           hidden;      /* a hidden run (HIDDEN RUNS above): the window is never shown, frames go offscreen */
    bool           fullscreen;  /* the window's state as last set */
    SDL_GPUPresentMode present; /* the swapchain's present mode as last set: VSYNC from the start (host_set_vsync) */
    double         tick_seconds;
    Uint64         ticks;       /* updates run so far */
    Uint64         frames;      /* frames drawn so far */
    bool           snap_failed; /* the frame asked for could not be saved (logged) */
    bool           fixed_clock; /* every frame is 1 / desc.rec_fps seconds of ticks (RECORDING above) */
    bool           rec_failed;  /* a recorded frame could not be saved (logged): the run was stopped there */
} Host;

/* The caller's part of the loop. 'ctx' is the caller's own, handed back. */
typedef struct HostCallbacks {
    void (*update)(void *ctx, Host *h, float dt);                /* one tick: h->input is this tick's */
    void (*draw)(void *ctx, Host *h, float alpha);               /* one frame, into h->renderer */
    void (*event)(void *ctx, Host *h, const SDL_Event *e);       /* optional: every event, after the host's own use */
    void (*gpu_shutdown)(void *ctx, Host *h);                    /* optional: release the caller's GPU objects */
} HostCallbacks;

/* Starts SDL's video, opens the window and the device, makes the renderer
 * (and the capture, for a snapshot or a recording), opens the mixer when
 * the HostDesc asks for audio (no device is not a failure: h->audio is
 * off) and sets 'running'. 'h' is zeroed first. False (logged) if any step fails, a recording's capture
 * included; what was made is released then. */
bool host_init(Host *h, const HostDesc *desc);

/* The loop: until 'running' goes false (host_quit, the window closed, or
 * 'frames' drawn), each frame takes the events, runs the ticks due
 * (input, then update), and draws (begin, draw, end) unless the window is
 * hidden or minimised. A host with no window and a collecting renderer
 * (the tests) runs the same loop with no GPU. */
void host_run(Host *h, const HostCallbacks *cb, void *ctx);

/* Ends the loop after this frame. */
void host_quit(Host *h);

/* Fullscreen on or off (a no-op without a window). */
void host_set_fullscreen(Host *h, bool on);

/* How frames are handed to the display (HostSettings.vsync, core/host_settings.h). */
typedef enum HostVsync {
    HOST_VSYNC_ON,        /* wait for the display's refresh: no tearing, no frame wasted (the default) */
    HOST_VSYNC_OFF,       /* do not wait: IMMEDIATE (may tear), else MAILBOX, else VSYNC */
    HOST_VSYNC_MAILBOX,   /* draw as fast as it goes, show the newest finished frame: no tearing; else VSYNC */
    HOST_VSYNC_COUNT
} HostVsync;

/* The present mode for 'vsync' (a HostVsync; out of range: ON) on a window
 * that supports MAILBOX ('mailbox_ok') and IMMEDIATE ('immediate_ok');
 * VSYNC is always supported. Pure. */
SDL_GPUPresentMode host_present_mode(int vsync, bool mailbox_ok, bool immediate_ok);

/* Sets the swapchain's present mode for 'vsync' (host_present_mode, asked of
 * the window), into h->present. Call it outside the draw (from the update,
 * or before host_run): the swapchain must not be holding a frame. A no-op
 * without a window or a device; a mode the swapchain refuses is logged and
 * VSYNC stays. */
void host_set_vsync(Host *h, int vsync);

/* Moves the window to monitor 'number' (host_display_id; 0: stays where it
 * is, and the desktop decides from then on): centred on it, or fullscreen
 * on it when the window is fullscreen (it leaves fullscreen, moves and goes
 * back). Into h->display. A no-op without a window, for a monitor that is
 * not there, or for the one it is already on. On purpose: some desktops
 * (Wayland's) do not let a program place its window; there only the
 * fullscreen window follows. */
void host_set_display(Host *h, int number);

/* Closes the mixer (after it no live source's callback runs), waits for the
 * GPU to finish, calls cb->gpu_shutdown (the caller's GPU
 * objects go while the device lives), releases the renderer, logs any GPU
 * object still alive (render/gpu_ledger.h), destroys the device and the
 * window and quits SDL. 'cb' may be NULL. Safe after a failed host_init. */
void host_shutdown(Host *h, const HostCallbacks *cb, void *ctx);
