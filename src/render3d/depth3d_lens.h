/* =============================================================================
 * render3d/depth3d_lens.h: THE LENS of a lit scene: how bright it is meant to
 * be seen (its exposure, set or following the picture as an eye does)
 *
 * WHY. The renderer's look (PostLook, render/postfx.h) is the whole
 * program's: one exposure for everything drawn. But a dark hall lit by two lamps and a
 * yard in the noon sun differ by ten stops or more (a stop: twice the
 * light), and a picture exposed for the one is black or white in the
 * other. A camera, or an eye, sets its exposure for what is in front of it.
 * So the scene says it: Depth3Scene.lens, changed every frame if a game
 * likes, as it changes the fog and the sun.
 *
 * WHAT A LENS IS (Depth3Lens, below):
 *   - THE EXPOSURE, in STOPS (EV): the picture times 2^EV. MANUAL: 'ev' as
 *     given (0: as drawn). AUTO: METERED on the GPU from the lit picture
 *     itself, every frame: a histogram of its brightness, its mean taken
 *     without the darkest and the brightest pixels (a spark, a lamp's bulb
 *     or the sun's disc does not swing it), brought to middle grey, held
 *     between 'ev_min' and 'ev_max', with 'ev' added as a compensation
 *     (assets/shaders/engine_lens3d.glsl has the sums);
 *   - ADAPTING over time, by the game's FIXED TICK ('tick', the count of
 *     ticks the game has run), not by the frame: the exposure moves towards
 *     what the meter asks with a time constant for each way ('to_dark' when
 *     it must rise, slower, as an eye takes time to see in the dark;
 *     'to_light' when it must fall). The step is exp(-ticks x tick / tau),
 *     so the same ticks give the same exposure however they fall into
 *     frames, a frame drawn twice in one tick changes nothing, and the
 *     picture tests, which take their frames at fixed ticks, stay stable.
 *     The first frame, and a tick count that goes back (a new run, a lab
 *     opened again), start at the metered exposure at once.
 *
 * WHERE THE WORK IS: in the lit pass, on its own picture, before it is
 * handed to the 2D batch (depth3_end). MANUAL rides on the hand-over
 * sprite's tint (free); AUTO meters the picture (two compute dispatches,
 * over the picture BEFORE any exposure) and multiplies it on the GPU by
 * the adapted value (one blended triangle over the picture). Only the 3D
 * picture is exposed: a HUD, a header or any other 2D drawn after it, in
 * the scene layer or the interface's, keeps its colours. The tone map
 * stays the renderer's (PostLook).
 *
 * THE GLOW ('glow', a Depth3Glow): whose glow the 3D picture has.
 *   - RENDERER (0, a zeroed lens's): the renderer's (PostLook, render/
 *     postfx.h), as before there were lenses: a thresholded glow of the
 *     whole scene layer, set for the whole program, that sees the EXPOSED
 *     picture (so a lamp in a dark room seen by an eye adapted to it glows
 *     as it looks).
 *   - NONE: the 3D picture glows not at all.
 *   - LENS: the lens's OWN glow, of the 3D picture alone, the scene's to
 *     set: computed from the exposed picture and laid on it before it is
 *     handed over, so 2D drawn after it gains none of it. Physically meant
 *     (assets/shaders/engine_lens3d_glow.glsl has the sums): NO threshold,
 *     every pixel gives 'glow_share' of its light to the pixels round it,
 *     spread over a chain of half-size pictures by 'glow_spread', and keeps
 *     the rest; light is moved, never made. Stable under motion: a 13-tap
 *     filter down the chain and, on its first step, a weighting against
 *     fireflies, so a spark or a glowing sign one pixel wide does not flash
 *     or crawl as it moves (that weighting takes a little of a lone spark's
 *     light out of the glow, on purpose).
 *   With NONE and LENS the renderer's glow LEAVES THE 3D PICTURE OUT, pixel
 *   by pixel: the picture is handed over as a run of RENDER_KIND_OWN_GLOW
 *   (render/layer.h), which writes 0 into the scene layer's alpha, and the
 *   renderer's glow takes each pixel's light times its alpha (bloom_down.frag).
 *   2D drawn over it in the scene layer puts its own coverage back there: the
 *   renderer's glow then takes such a pixel's colour times that coverage. So
 *   opaque 2D (a HUD's text) glows by the renderer's glow exactly as it
 *   always did, and the 3D picture under it does not twice. The edges of
 *   that rule, on purpose: over the 3D picture, translucent 2D and the soft
 *   edges of glyphs glow by their coverage (a 2D overlay of 50 % gives half
 *   its own glow), 2D that only ADDS light (an alpha of 0) gets none, and
 *   under translucent 2D (a header's dark panel) the renderer's glow sees
 *   that share of the 3D picture.
 *
 * DEFAULTS: a zeroed lens (depth3_scene_default's) is MANUAL at 0 EV with
 * the renderer's glow: the picture exactly as before there were lenses (a
 * tint of exactly 1, the scene layer's alpha left at 1). depth3_lens_auto
 * fills one that meters, with limits and times that suit a walk from a dark
 * room into daylight; depth3_lens_glow turns the lens's own glow on at its
 * defaults.
 *
 * WHAT IT COSTS. MANUAL: nothing (the sprite's tint). AUTO: made on the
 * first frame that asks (two compute pipelines, a graphics pipeline, a
 * sampler, a 1 x 1 texture and a buffer of 528 bytes, released with the
 * pass), then each frame one thread for every 2 x 2 pixels of the picture
 * (one sample, one shared-memory add), one thread for the mean, and one
 * full-screen multiply over the picture (a read and a write of each pixel by
 * the blend; the shader reads only the 1 x 1 texture). Nothing is read back
 * to the CPU. The lens's GLOW: made on the first frame that asks (two
 * graphics pipelines, a sampler, and up to DEPTH3_GLOW_LEVELS RGBA16F
 * pictures of half, a quarter ... of the lit picture's size: a third of its
 * memory, 5.5 MB for 1920 x 1080, made again when its size changes), then
 * each frame 6 passes down and 6 up (the last a blend over the picture):
 * about three reads and under two writes of the lit picture's bytes in all.
 * NONE costs nothing but the hand-over's own run.
 *
 * WHAT REPEATS. The histogram is integer counts (the same in any thread
 * order) and the adaptation steps by ticks, so a recorded run drawn again
 * on the same GPU meters the same pictures to the same exposures. Two
 * frame rates can differ a little: each frame meters its own picture, and
 * a frame between two ticks shows an interpolated moment.
 *
 * TWO LIT PASSES in one frame: each its own picture, its own lens; two AUTO
 * lenses on ONE Depth3 share its meter's clock and state (use one Depth3 a
 * lens that meters).
 *
 * OWNERSHIP: Depth3Lens is a plain value inside the scene, copied. The
 * metering's GPU objects belong to the Depth3 (made on demand, released by
 * depth3_shutdown).
 *
 * Example (from labs/game/lab_exposure.c):
 *     Depth3Lens lens = s->adapting ? depth3_lens_auto(s->ticks) : (Depth3Lens){ .ev = MANUAL_EV };
 *     if (s->glow == LAB_GLOW_NONE) lens.glow = DEPTH3_GLOW_NONE;
 *     if (s->glow == LAB_GLOW_LENS) lens = depth3_lens_glow(lens);
 *     return lens;   // lens_of(s), which the draw puts in the scene:  scene.lens = lens_of(s);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

/* How the lens sets its exposure (Depth3Lens.exposure). */
typedef enum Depth3Exposure {
    DEPTH3_EXPOSURE_MANUAL,   /* 'ev' stops, as given (a zeroed lens's: 0, the picture as drawn) */
    DEPTH3_EXPOSURE_AUTO,     /* metered from the picture and adapted over ticks, 'ev' added */
} Depth3Exposure;

/* Whose glow the 3D picture has (Depth3Lens.glow). */
typedef enum Depth3Glow {
    DEPTH3_GLOW_RENDERER,   /* the renderer's (PostLook), over the whole scene layer (a zeroed lens's) */
    DEPTH3_GLOW_NONE,       /* none: the renderer's glow leaves the 3D picture out */
    DEPTH3_GLOW_LENS,       /* the lens's own, of the 3D picture alone ('glow_share', 'glow_spread') */
} Depth3Glow;

/* What depth3_lens_glow fills (tuned by eye on the exposure lab, not
 * derived): 8 % of every pixel's light spread round it, most of it a few
 * pixels out, a fair halo round a lamp; and the most half-size levels. */
#define DEPTH3_LENS_GLOW_SHARE 0.08f
#define DEPTH3_LENS_GLOW_SPREAD 0.75f
enum { DEPTH3_GLOW_LEVELS = 6 };

/* The limits and the times depth3_lens_auto fills (tuned by eye on the
 * exposure lab, not derived): from 4 stops down (a sunlit yard, a lamp's
 * glare) to 6 up (a room lit by one lamp); the exposure falls in a third of
 * a second when the picture brightens and rises over a second and a half
 * when it darkens. */
#define DEPTH3_LENS_EV_MIN (-4.0f)
#define DEPTH3_LENS_EV_MAX 6.0f
#define DEPTH3_LENS_TO_LIGHT 0.35f
#define DEPTH3_LENS_TO_DARK 1.5f
/* The histogram's bins (engine_lens3d.glsl's LENS3_BINS; the test checks they agree). */
enum { DEPTH3_LENS_BINS = 128 };
/* Ticks one frame adapts over at most: past ten seconds the exposure is at its target anyway. */
enum { DEPTH3_LENS_MAX_TICKS = 600 };

/* THE LENS of a scene (Depth3Scene.lens). A plain value: zeroed, the
 * picture as drawn. */
typedef struct Depth3Lens {
    int    exposure;       /* a Depth3Exposure */
    float  ev;             /* stops: MANUAL, the exposure itself (the picture times 2^ev); AUTO, added to the
                            * metered one (a compensation: +1 brighter, -1 darker). Kept within -16 .. 16 */
    float  ev_min, ev_max; /* AUTO: the metered exposure stays within these stops (before 'ev' is added) */
    float  to_light;       /* AUTO: seconds (a time constant) for the exposure to fall towards a brighter
                            * picture's: 63 % of the way in this time (0: at once) */
    float  to_dark;        /* AUTO: the same for rising towards a darker picture's (slower for an eye) */
    Uint64 tick;           /* AUTO: the game's fixed ticks run so far (the clock the adaptation steps by) */
    int    glow;           /* a Depth3Glow: whose glow the 3D picture has (0: the renderer's) */
    float  glow_share;     /* LENS: the share of every pixel's light spread round it, 0 .. 1 (0: no glow) */
    float  glow_spread;    /* LENS: 0 .. 0.95, how much of that goes out to the wider halos (0: a tight rim only) */
} Depth3Lens;

/* A lens that meters, at tick 'tick': AUTO, no compensation, the limits
 * DEPTH3_LENS_EV_MIN .. _MAX, the times DEPTH3_LENS_TO_LIGHT and _TO_DARK. */
Depth3Lens depth3_lens_auto(Uint64 tick);

/* 'lens' with the lens's own glow at its defaults: LENS,
 * DEPTH3_LENS_GLOW_SHARE and _SPREAD; the exposure as it was. */
Depth3Lens depth3_lens_glow(Depth3Lens lens);

/* The share of the gap to its target the exposure keeps after 'ticks' of
 * the game's fixed tick (GAME_TICK_DT) with time constant 'seconds':
 * exp(-ticks x GAME_TICK_DT / seconds); 1 for no ticks, 0 for 'seconds'
 * of 0 or less (at once). Pure. */
float depth3_lens_keep(Uint64 ticks, float seconds);

/* THE CLOCK the adaptation steps by: the last tick metered and whether the
 * exposure on the GPU holds a value (primed). A plain value; zeroed: not
 * primed. */
typedef struct Depth3LensClock {
    Uint64 last;
    bool   primed;
} Depth3LensClock;

/* Advances 'clock' to 'tick' and gives in '*ticks' how many ticks this frame
 * adapts over (at most DEPTH3_LENS_MAX_TICKS); false when the exposure must
 * start at its target instead (not primed yet, or 'tick' went back), with
 * '*ticks' 0. Pure: the tests hold it to the rules above. */
bool depth3_lens_clock_step(Depth3LensClock *clock, Uint64 tick, Uint64 *ticks);
