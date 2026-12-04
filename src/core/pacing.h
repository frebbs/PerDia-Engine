/* =============================================================================
 * core/pacing.h: frame pacing, the player's frame-rate cap, and not drawing
 * when nobody can see the window
 *
 * WHY: a frame drawn faster than the player chose, or than the display can
 * show, is work thrown away: the title screen alone ran at more than 1300
 * frames a second with vsync off, keeping the GPU busy for nothing. The
 * player picks a cap in SETTINGS (FRAME RATE: DISPLAY, 30 .. 240 or
 * UNLIMITED, 60 by default) and VSYNC on or off; the Pacer keeps to it.
 *
 * HOW, in three parts:
 *   1. The PLAN (pacing_plan, a pure function): from the cap, vsync, the
 *      display's refresh rate and whether the window is seen or focused, it
 *      decides the swapchain's present mode (how the GPU hands a finished
 *      picture to the display) and the timer's period:
 *        - a cap at or above the refresh with vsync on: VSYNC paces (every
 *          present waits for the display); a timer 3 % faster stays as a
 *          backstop, for a compositor that stops pacing a covered window;
 *        - a cap under the refresh: MAILBOX (the newest picture wins, no
 *          waiting) plus the timer; VSYNC plus the timer where MAILBOX is
 *          missing; with vsync off IMMEDIATE (may tear) plus the timer;
 *        - UNLIMITED: no timer; MAILBOX with vsync on, IMMEDIATE without;
 *        - the window minimised, hidden or covered: nothing is drawn and
 *          the loop wakes only tune.pace_hidden_fps times a second;
 *          unfocused: at most tune.pace_unfocused_fps (0 = no lower cap).
 *   2. The SCHEDULE (pacing_step, pure): each frame starts at a deadline,
 *      the one before plus the period, so small lateness never adds up
 *      (no drift); a frame later than a whole period starts the schedule
 *      again from now (a "resync") instead of rushing to catch up.
 *   3. The SLEEP (pacing_sleep_until): the OS sleeps to just before the
 *      deadline, then a short spin lands on it: a sleep alone wakes up to a
 *      few hundred microseconds late. The spin is twice the OS sleep's
 *      measured lateness and a little more (pacing_spin_margin), so a
 *      machine whose sleeps are precise spends almost nothing spinning.
 * pacing_snap then hands the fixed-tick loop (core/app.c) the frame's
 * NOMINAL length when the measured one is within a few percent of it, so a
 * 60 cap runs exactly one tick a frame and a 30 cap exactly two, instead of
 * now and then none or two from timer jitter (a visible hitch). 144 has no
 * whole number of ticks a frame: the loop interpolates as before.
 *
 * Who uses it: the App owns one Pacer (App.pacer) and calls
 * pacer_begin_frame at the top of every frame. An UNATTENDED run (a
 * benchmark, a snapshot, a --check) is not paced at all: the benchmark sets
 * its own present mode (uncapped, core/bench.c) and a snapshot run its own
 * clock (core/snap.h), exactly as before.
 *
 * Example (from src/core/app.c):
 *     pacer_begin_frame(&app->pacer, app->gpu, app->window, app->save.settings.frame_cap, app->save.settings.vsync);
 *     ...
 *     frame_seconds = pacing_snap(frame_seconds, app->pacer.plan.snap_seconds, tick_seconds);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

/* The FRAME RATE setting's choices, in the order the settings screen steps
 * through them (and the number save.cfg keeps: "frame_cap = 2" is 60). */
typedef enum PaceCap {
    PACE_CAP_DISPLAY,     /* the display's own refresh rate */
    PACE_CAP_30, PACE_CAP_60, PACE_CAP_75, PACE_CAP_90, PACE_CAP_120, PACE_CAP_144, PACE_CAP_165, PACE_CAP_240,
    PACE_CAP_UNLIMITED,   /* as fast as it goes (vsync on: MAILBOX, never tearing) */
    PACE_CAP_COUNT
} PaceCap;
enum { PACE_CAP_DEFAULT = PACE_CAP_60 };

enum {
    PACE_SPIN_MIN_NS  = 100000,    /* the spin before a deadline: at least 0.1 ms ... */
    PACE_SPIN_MAX_NS  = 2000000,   /* ... at most 2 ms (pacing_spin_margin) */
    PACE_LATE_START_NS = 100000,   /* the OS sleep's lateness assumed before any was measured */
};

/* The frames a second of a cap: 30 .. 240, or 0 for DISPLAY and UNLIMITED
 * (and for a number out of range). */
int pacing_cap_hz(int cap);
/* The settings screen's word for a cap ("DISPLAY", "60", "UNLIMITED"); a
 * constant string, never freed. Out of range: "?". */
const char *pacing_cap_word(int cap);

/* What pacing_plan decides from. */
typedef struct PaceInput {
    int   cap;            /* a PaceCap */
    bool  vsync;          /* the player's VSYNC setting */
    float refresh_hz;     /* the display's refresh rate; 0 = unknown (60 is assumed) */
    bool  hidden;         /* minimised, hidden or covered: nobody can see a frame */
    bool  unfocused;      /* another window has the keyboard */
    int   unfocused_hz;   /* the cap while unfocused (0 = none) */
    int   hidden_hz;      /* how often the loop wakes while hidden (at least 1) */
    bool  mailbox_ok;     /* the window supports SDL_GPU_PRESENTMODE_MAILBOX */
    bool  immediate_ok;   /* ... and SDL_GPU_PRESENTMODE_IMMEDIATE */
} PaceInput;

/* What it decided. */
typedef struct PacePlan {
    SDL_GPUPresentMode present;   /* the swapchain's present mode */
    Uint64 period_ns;             /* the timer's period; 0 = no timer (unlimited) */
    bool   backstop;              /* vsync paces; the timer, 3 % faster, only catches a display that stops pacing */
    bool   draw;                  /* false: hidden, the frame is not drawn */
    double snap_seconds;          /* a frame's nominal length for pacing_snap; 0 = none */
    float  target_hz;             /* the rate aimed at (0 = as fast as it goes): for the overlay */
} PacePlan;

/* The plan for one frame. Pure: no SDL call, the same answer for the same
 * input (the tests call it). VSYNC is always supported (SDL promises it),
 * so it is the last fallback. */
PacePlan pacing_plan(const PaceInput *in);

/* One step of the deadline schedule. */
typedef struct PaceStep {
    Uint64 sleep_ns;      /* how long to wait from 'now' (0: start at once) */
    Uint64 deadline_ns;   /* this frame's start on the schedule: the next step's 'last_deadline' */
    bool   resynced;      /* late by more than a period: the schedule starts again from now */
} PaceStep;

/* The schedule: the frame after 'last_deadline_ns' starts one 'period_ns'
 * later. Before that, sleep until it; up to one period late, start now but
 * keep the schedule (the next frame is then a little shorter, so the
 * average holds); later than that, start again from now. A period of 0
 * (no timer) or a first frame (last_deadline_ns 0) starts now. Pure. */
PaceStep pacing_step(Uint64 now_ns, Uint64 last_deadline_ns, Uint64 period_ns);

/* The frame time the fixed-tick loop is given: 'nominal_seconds' (or a
 * whole multiple of it, up to 4) when 'seconds' is within 4 % of one, else
 * 'seconds' unchanged. A nominal length within 1 % of a whole number of
 * ticks or of a whole fraction of one ('tick_seconds') becomes exactly that,
 * so a display at 59.95 Hz runs one tick a frame. 0 for 'nominal_seconds':
 * no snapping. Pure.
 * On purpose: a snapped frame drops the few microseconds between the real
 * and the nominal length; with a display at 59.95 Hz the game runs 0.08 %
 * fast against the wall clock, which nobody can see, where a tick doubled
 * now and then is a hitch everybody sees. */
double pacing_snap(double seconds, double nominal_seconds, double tick_seconds);

/* Sleeps until SDL_GetTicksNS() reaches 'deadline_ns': the OS sleep to
 * 'spin_ns' before it, then a spin. Returns how late the OS sleep woke after
 * the time it was asked for (0 if it did not sleep), for the next margin.
 * Returns at once if the deadline has passed. */
Uint64 pacing_sleep_until(Uint64 deadline_ns, Uint64 spin_ns);

/* The spin before a deadline for an OS sleep that wakes 'late_avg_ns' late
 * on average: twice that plus 50 us, kept within PACE_SPIN_MIN_NS ..
 * PACE_SPIN_MAX_NS. Pure. */
Uint64 pacing_spin_margin(Uint64 late_avg_ns);

/* The App's pacer: the plan in force and what it has applied to the
 * window. A plain struct inside App: it owns nothing (the device and the
 * window are BORROWED for each call). */
typedef struct Pacer {
    bool     enabled;        /* false in an unattended run: the frame is left as it always was */
    bool     probed;         /* mailbox_ok / immediate_ok have been asked of the window */
    bool     mailbox_ok, immediate_ok;
    bool     refresh_dirty;  /* the display may have changed: read its refresh rate again */
    float    refresh_hz;     /* the window's display's, 0 = unknown */
    bool     applied_valid;  /* 'applied' holds the present mode set on the swapchain */
    SDL_GPUPresentMode applied;   /* the last mode the swapchain ACCEPTED (never one it refused) */
    bool     present_stuck;  /* the swapchain refused even VSYNC: not asked again until the display changes */
    PacePlan plan;           /* this frame's */
    Uint64   deadline_ns;    /* the schedule's last deadline (0: none yet) */
    Uint64   late_avg_ns;    /* how late the OS sleep wakes, on average (an exponential average) */
    double   wait_ms;        /* how long this frame slept for the cap */
} Pacer;

/* Starts a pacer; 'enabled' false for an unattended run. */
void pacer_init(Pacer *p, bool enabled);

/* The window moved to another display, or a display's mode changed (the
 * App calls it on SDL_EVENT_WINDOW_DISPLAY_CHANGED and
 * SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED): the refresh rate is read again,
 * and a swapchain that had refused every present mode is asked again. */
void pacer_display_changed(Pacer *p);

/* How pacer_apply_present sets a present mode: true if the swapchain took
 * it. 'ctx' is the caller's own (the App's device and window; a test's
 * record of what was asked). */
typedef bool (*PaceSetPresentFn)(void *ctx, SDL_GPUPresentMode mode);

/* Makes the swapchain's present mode the plan's (p->plan.present), through
 * 'set', when it differs from the one in force; pacer_begin_frame calls it
 * with SDL's function. A mode the swapchain refuses is not planned again,
 * and VSYNC is set in its place (the swapchain would otherwise stay in the
 * mode it had, whatever that was); p->applied only ever holds a mode that
 * was accepted, and p->plan.present is changed to the mode in force. If
 * VSYNC is refused too, nothing more is asked until pacer_display_changed.
 * Public so a test can hand it a swapchain that refuses. */
void pacer_apply_present(Pacer *p, PaceSetPresentFn set, void *ctx);

/* The top of a frame: works out the plan from the window's state, the
 * player's 'cap' (a PaceCap) and 'vsync', changes the present mode if the
 * plan's differs from the one applied, and sleeps to the frame's deadline.
 * A disabled pacer only sets plan.draw = true. */
void pacer_begin_frame(Pacer *p, SDL_GPUDevice *gpu, SDL_Window *window, int cap, bool vsync);
