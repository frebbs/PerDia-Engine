/* =============================================================================
 * core/pacing.c: frame pacing and the frame-rate cap (see pacing.h)
 *
 * The first half is pure arithmetic (the plan, the schedule, the snap): no
 * SDL call, so the tests check it with made-up clocks and displays. The
 * second half is the Pacer, the only part that asks SDL anything: the
 * window's state, the display's refresh rate, the present modes.
 * ============================================================================= */

#include "core/pacing.h"

#include "core/tuning.h"   /* tune.pace_unfocused_fps, tune.pace_hidden_fps */
#include "core/words.h"    /* the two caps with a word, not a number (GAME_WORD_SET_RATE_*) */

/* The caps' frames a second, by PaceCap (0: DISPLAY and UNLIMITED have no
 * number of their own). 'static const': one read-only table, not rebuilt
 * on every call. */
static const int CAP_HZ[PACE_CAP_COUNT] = { 0, 30, 60, 75, 90, 120, 144, 165, 240, 0 };
static const char *const CAP_WORDS[PACE_CAP_COUNT] = {
    GAME_WORD_SET_RATE_DISPLAY, "30", "60", "75", "90", "120", "144", "165", "240", GAME_WORD_SET_RATE_UNLIMITED,
};

#define REFRESH_FALLBACK_HZ 60.0f   /* a display that does not say its refresh rate */
#define REFRESH_SLACK_HZ    0.5f    /* a 60 cap on a 59.95 Hz display is "at the refresh": vsync paces */
#define SNAP_TOLERANCE      0.04    /* pacing_snap: within 4 % of the nominal length */
#define SNAP_TICK_TOLERANCE 0.01    /* ...and a nominal length within 1 % of whole ticks is whole ticks */
#define SNAP_MAX_MULTIPLE   4       /* a frame of up to 4 nominal lengths (vsync missing a few) is snapped too */
#define BACKSTOP_FASTER     1.03    /* the backstop timer under vsync runs 3 % faster than the refresh */

int pacing_cap_hz(int cap)
{
    return (cap >= 0 && cap < PACE_CAP_COUNT) ? CAP_HZ[cap] : 0;
}

const char *pacing_cap_word(int cap)
{
    return (cap >= 0 && cap < PACE_CAP_COUNT) ? CAP_WORDS[cap] : "?";
}

/* The present mode with vsync off: IMMEDIATE (tears, no waiting), else
 * MAILBOX (no waiting, no tearing), else VSYNC (always there). */
static SDL_GPUPresentMode unsynced_mode(const PaceInput *in)
{
    if (in->immediate_ok) return SDL_GPU_PRESENTMODE_IMMEDIATE;
    return in->mailbox_ok ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
}

PacePlan pacing_plan(const PaceInput *in)
{
    PacePlan plan = { .present = SDL_GPU_PRESENTMODE_VSYNC, .draw = true };
    const float refresh = in->refresh_hz > 0.0f ? in->refresh_hz : REFRESH_FALLBACK_HZ;

    /* The rate aimed at: the cap's, the display's, or none (0). Unfocused,
     * the lower cap applies too. */
    float target = in->cap == PACE_CAP_DISPLAY ? refresh : (float)pacing_cap_hz(in->cap);
    if (in->unfocused && in->unfocused_hz > 0) {
        target = target > 0.0f ? SDL_min(target, (float)in->unfocused_hz) : (float)in->unfocused_hz;
    }

    if (in->vsync) {
        if (target <= 0.0f) {
            /* UNLIMITED with vsync: MAILBOX draws as fast as it goes and shows
             * the newest picture at each refresh, never tearing. */
            plan.present = in->mailbox_ok ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
        } else if (target >= refresh - REFRESH_SLACK_HZ) {
            /* The display paces. A timer a little FASTER than the refresh
             * stays behind as a backstop: it never sleeps while vsync holds
             * each frame to the refresh, but caps a compositor that stops
             * pacing (a covered window on some desktops returns at once). */
            plan.present = SDL_GPU_PRESENTMODE_VSYNC;
            target = refresh;
            plan.period_ns = (Uint64)((double)SDL_NS_PER_SECOND / ((double)refresh * BACKSTOP_FASTER));
            plan.backstop = true;
        } else {
            /* Under the refresh: the timer paces. MAILBOX never blocks the
             * present, so the frame starts on time; VSYNC also works (it
             * waits for the next refresh after the deadline). */
            plan.present = in->mailbox_ok ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
            plan.period_ns = (Uint64)((double)SDL_NS_PER_SECOND / (double)target);
        }
    } else {
        plan.present = unsynced_mode(in);
        if (target > 0.0f) plan.period_ns = (Uint64)((double)SDL_NS_PER_SECOND / (double)target);
        if (plan.present == SDL_GPU_PRESENTMODE_VSYNC && target >= refresh - REFRESH_SLACK_HZ) {
            target = refresh;     /* nothing but VSYNC on offer: it paces, the timer is the backstop */
            plan.period_ns = (Uint64)((double)SDL_NS_PER_SECOND / ((double)refresh * BACKSTOP_FASTER));
            plan.backstop = true;
        }
    }
    plan.target_hz = target;
    plan.snap_seconds = target > 0.0f ? 1.0 / (double)target : 0.0;

    if (in->hidden) {
        /* Nobody sees a frame: draw none, and wake only to keep the loop
         * (events, sound, the pause screen) going. The present mode stays as
         * it was, so showing the window again needs no new swapchain. */
        plan.draw = false;
        plan.backstop = false;
        plan.period_ns = (Uint64)SDL_NS_PER_SECOND / (Uint64)SDL_max(in->hidden_hz, 1);
        plan.snap_seconds = 0.0;
        plan.target_hz = (float)SDL_max(in->hidden_hz, 1);
    }
    return plan;
}

PaceStep pacing_step(Uint64 now_ns, Uint64 last_deadline_ns, Uint64 period_ns)
{
    PaceStep step = { .sleep_ns = 0, .deadline_ns = now_ns, .resynced = false };
    if (period_ns == 0 || last_deadline_ns == 0) return step;   /* no timer, or the first frame */
    const Uint64 next = last_deadline_ns + period_ns;
    if (now_ns < next) {   /* early: sleep until it */
        step.sleep_ns = next - now_ns;
        step.deadline_ns = next;
    } else if (now_ns - next <= period_ns) {   /* a little late: start now, keep the schedule */
        step.deadline_ns = next;
    } else {               /* more than a period late (a hitch, a drag): start again from now */
        step.resynced = true;
    }
    return step;
}

/* A nominal frame length within SNAP_TICK_TOLERANCE of whole ticks (60, 30,
 * 20 a second at 60 ticks) or of a whole fraction of a tick (120, 240) is
 * made exactly that. */
static double snap_to_ticks(double nominal, double tick)
{
    if (tick <= 0.0) return nominal;
    const double ticks = SDL_round(nominal / tick);
    if (ticks >= 1.0 && SDL_fabs(nominal - ticks * tick) <= SNAP_TICK_TOLERANCE * nominal) return ticks * tick;
    const double parts = SDL_round(tick / nominal);
    if (parts >= 1.0 && SDL_fabs(nominal - tick / parts) <= SNAP_TICK_TOLERANCE * nominal) return tick / parts;
    return nominal;
}

double pacing_snap(double seconds, double nominal_seconds, double tick_seconds)
{
    if (nominal_seconds <= 0.0 || seconds <= 0.0) return seconds;
    const double nominal = snap_to_ticks(nominal_seconds, tick_seconds);
    for (int k = 1; k <= SNAP_MAX_MULTIPLE; k++) {
        if (SDL_fabs(seconds - (double)k * nominal) <= SNAP_TOLERANCE * nominal) return (double)k * nominal;
    }
    return seconds;
}

Uint64 pacing_spin_margin(Uint64 late_avg_ns)
{
    const Uint64 margin = late_avg_ns * 2 + 50000;
    return SDL_clamp(margin, (Uint64)PACE_SPIN_MIN_NS, (Uint64)PACE_SPIN_MAX_NS);
}

Uint64 pacing_sleep_until(Uint64 deadline_ns, Uint64 spin_ns)
{
    Uint64 late = 0;
    const Uint64 start = SDL_GetTicksNS();
    if (start + spin_ns < deadline_ns) {
        const Uint64 wake = deadline_ns - spin_ns;
        SDL_DelayNS(wake - start);   /* the OS sleep: may wake a little late, hence the margin */
        const Uint64 woke = SDL_GetTicksNS();
        late = woke > wake ? woke - wake : 0;
    }
    while (SDL_GetTicksNS() < deadline_ns) {
        SDL_CPUPauseInstruction();   /* the spin: tells the CPU it is a wait loop */
    }
    return late;
}

/* ---------------------------------------------------------------------------
 * The Pacer: the plan applied to a real window
 * --------------------------------------------------------------------------- */

void pacer_init(Pacer *p, bool enabled)
{
    SDL_zerop(p);   /* every field 0 / false / NULL */
    p->enabled = enabled;
    p->refresh_dirty = true;
    p->plan.draw = true;
    p->late_avg_ns = PACE_LATE_START_NS;
}

void pacer_display_changed(Pacer *p)
{
    p->refresh_dirty = true;
    p->present_stuck = false;   /* another display may take the modes this one refused: ask again */
}

/* The refresh rate of the display the window is on (0 when SDL does not
 * know it). SDL_GetCurrentDisplayMode returns a pointer SDL owns: read, never freed. */
static float window_refresh(SDL_Window *window)
{
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    const SDL_DisplayMode *mode = display != 0 ? SDL_GetCurrentDisplayMode(display) : NULL;
    return mode != NULL ? mode->refresh_rate : 0.0f;
}

void pacer_apply_present(Pacer *p, PaceSetPresentFn set, void *ctx)
{
    if (p->present_stuck || (p->applied_valid && p->applied == p->plan.present)) {
        if (p->present_stuck && p->applied_valid) p->plan.present = p->applied;   /* the plan says what is really in force */
        return;
    }
    const SDL_GPUPresentMode want = p->plan.present;
    if (set(ctx, want)) {
        p->applied = want;
        p->applied_valid = true;
        return;
    }
    /* Refused after all. The swapchain is still in the mode it HAD, which
     * need not be VSYNC: so VSYNC, which every window has, is asked for by
     * name, and 'applied' records only a mode that was really set. */
    SDL_Log("Pacing: present mode %d refused (%s): vsync instead", (int)want, SDL_GetError());
    if (want == SDL_GPU_PRESENTMODE_MAILBOX) p->mailbox_ok = false;      /* never planned again */
    if (want == SDL_GPU_PRESENTMODE_IMMEDIATE) p->immediate_ok = false;
    if (want != SDL_GPU_PRESENTMODE_VSYNC && set(ctx, SDL_GPU_PRESENTMODE_VSYNC)) {
        p->applied = p->plan.present = SDL_GPU_PRESENTMODE_VSYNC;
        p->applied_valid = true;
        return;
    }
    /* Even VSYNC was refused: nothing more is asked of this swapchain (it
     * would be asked, and logged, every frame) until the display changes. */
    SDL_Log("Pacing: vsync refused too: the present mode is left as it is");
    p->present_stuck = true;
    if (p->applied_valid) p->plan.present = p->applied;
}

/* pacer_apply_present's way to a real swapchain: 'ctx' is the SetCtx below. */
typedef struct SetCtx { SDL_GPUDevice *gpu; SDL_Window *window; } SetCtx;

static bool set_swapchain_present(void *ctx, SDL_GPUPresentMode mode)
{
    const SetCtx *c = ctx;   /* a void pointer turns back into what it was without a cast */
    return SDL_SetGPUSwapchainParameters(c->gpu, c->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
}

void pacer_begin_frame(Pacer *p, SDL_GPUDevice *gpu, SDL_Window *window, int cap, bool vsync)
{
    p->wait_ms = 0.0;
    if (!p->enabled || gpu == NULL || window == NULL) {
        p->plan.draw = true;
        return;
    }
    if (!p->probed) {
        p->mailbox_ok   = SDL_WindowSupportsGPUPresentMode(gpu, window, SDL_GPU_PRESENTMODE_MAILBOX);
        p->immediate_ok = SDL_WindowSupportsGPUPresentMode(gpu, window, SDL_GPU_PRESENTMODE_IMMEDIATE);
        p->probed = true;
    }
    if (p->refresh_dirty) {
        p->refresh_hz = window_refresh(window);
        p->refresh_dirty = false;
        SDL_Log("Pacing: display refresh %.2f Hz (mailbox %s, immediate %s)", (double)p->refresh_hz,
                p->mailbox_ok ? "yes" : "no", p->immediate_ok ? "yes" : "no");
    }
    /* One cheap call for the window's state: a bit mask of SDL_WINDOW_* flags. */
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    const PaceInput in = {
        .cap = cap, .vsync = vsync, .refresh_hz = p->refresh_hz,
        .hidden = (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED)) != 0,
        .unfocused = (flags & SDL_WINDOW_INPUT_FOCUS) == 0,
        .unfocused_hz = tune.pace_unfocused_fps, .hidden_hz = tune.pace_hidden_fps,
        .mailbox_ok = p->mailbox_ok, .immediate_ok = p->immediate_ok,
    };
    const PacePlan before = p->plan;
    p->plan = pacing_plan(&in);
    if (p->plan.draw) {   /* (hidden: left as it is, see pacing_plan) */
        SetCtx to = { gpu, window };   /* on the stack: only needed for this call */
        pacer_apply_present(p, set_swapchain_present, &to);
    }
    if (p->plan.draw != before.draw || p->plan.present != before.present || p->plan.period_ns != before.period_ns) {
        SDL_Log("Pacing: %s, aim %.0f fps, present mode %d%s", p->plan.draw ? (in.unfocused ? "unfocused" : "focused") : "hidden",
                (double)p->plan.target_hz, (int)p->plan.present, p->plan.backstop ? " + backstop timer" : p->plan.period_ns > 0 ? " + timer" : "");
    }

    const Uint64 now = SDL_GetTicksNS();
    const PaceStep step = pacing_step(now, p->deadline_ns, p->plan.period_ns);
    p->deadline_ns = p->plan.period_ns > 0 ? step.deadline_ns : 0;   /* no timer: the next one starts afresh */
    if (step.sleep_ns > 0) {
        const Uint64 late = pacing_sleep_until(step.deadline_ns, pacing_spin_margin(p->late_avg_ns));
        /* An exponential average (1/8 of the newest): a stray long wake-up
         * moves the margin a little, a slower machine moves it for good.
         * (The cast: the difference may be negative; Sint64 holds it.) */
        p->late_avg_ns = (Uint64)((Sint64)p->late_avg_ns + ((Sint64)SDL_min(late, (Uint64)PACE_SPIN_MAX_NS) - (Sint64)p->late_avg_ns) / 8);
        p->wait_ms = (double)(SDL_GetTicksNS() - now) / 1e6;
    }
}
