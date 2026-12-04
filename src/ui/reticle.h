/* =============================================================================
 * ui/reticle.h: the target-lock sight of a 3D game
 *
 * While a target lock builds (physics/aim3d.h's Aim3Lock), four corner
 * BRACKETS close in on the target's place on the screen; once it is locked
 * they take the locked colour, and a word may show under them ("LOCK").
 * The LEAD RING is where to point the guns so a shot meets the target
 * (the lock's solution, at the target's distance).
 *
 * The game projects the points through its own camera (View3, or View3R
 * for one that rolls) and picks the brackets' size: these draw on the
 * screen. The colours, widths, the word and the ring are its ReticleStyle.
 *   reticle_progress    the share of the lock built, 0..1
 *   reticle_lead_point  the world point the lead ring marks
 *   reticle_brackets    the four corners (and the word once locked)
 *   reticle_lead        the ring
 * The orbit example's lock sight made general: a style says how it looks
 * (tests/test_world3d.c checks two styles against reference copies).
 *
 * Used by orbit/ (game/hud_draw.c). The pattern: a style struct with an
 * engine default (reticle_style_default: orbit's sight), the game changing
 * the fields it wants, and pure drawing functions; nothing is kept.
 *
 * Example (from orbit/game/hud_draw.c):
 *     const ReticleStyle style = { .seeking = HUD_COLOR, .locked = LOCK_COLOR, .width = 2.5f, .arm = 0.45f,
 *                                  .lead = LOCK_COLOR, .lead_radius = 12.0f, .lead_width = 2.0f, .lead_segments = 16 };
 *     Vec2 s, lead;
 *     if (lock->target < 0 || !view3r_project(v, lock->at, &s, NULL)) return;
 *     const float k = lock->locked ? 1.0f : reticle_progress(lock, tune.lock_time);
 *     reticle_brackets(r, s, lerpf(70.0f, 30.0f, k), lock->locked, &style);
 *     if (lock->locked && lock->solved && view3r_project(v, reticle_lead_point(pos, lock->at, lock->aim), &lead, NULL))
 *         reticle_lead(r, lead, &style);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "physics/aim3d.h"
#include "render/renderer.h"

/* The sight's look, filled by the game and read during each call. Fields
 * left 0 (a designated initialiser) give no word and plain lines. */
typedef struct ReticleStyle {
    Color       seeking, locked;   /* the brackets while the lock builds, and once it holds */
    float       width;             /* the brackets' lines */
    float       arm;               /* each bracket's arms, a share of 'half' */
    bool        neon;              /* true: glowing neon lines (render/neon.h); false: plain renderer lines */
    const char *word;              /* under the brackets once locked, or NULL */
    float       word_size, word_gap;   /* its size, and its gap below the brackets */
    Color       lead;              /* the lead ring */
    float       lead_radius, lead_width;
    int         lead_segments;     /* straight lines making the ring */
    bool        lead_neon;         /* neon_ring, else neon_ring_plain */
} ReticleStyle;

/* The orbit example's sight (its game/hud_draw.c), returned by value:
 * brackets in a soft cyan (0.24, 0.72, 0.8) while the lock builds and red
 * (1.0, 0.25, 0.2) once it holds, 2.5 wide, arms 0.45 of 'half'; plain
 * lines, no word; a red lead ring 12 across the middle, 2 wide, of 16
 * lines. A neon look with a word is a few fields away:
 *     ReticleStyle style = reticle_style_default();
 *     style.neon = style.lead_neon = true;
 *     style.word = "LOCK";
 *     style.word_size = 20.0f;
 *     style.word_gap = 8.0f; */
ReticleStyle reticle_style_default(void);

/* How far the lock has built: lock->held / need (need at least 0.01 s),
 * 0..1. 'lock' is only read. */
float reticle_progress(const Aim3Lock *lock, float need);

/* The world point the lead ring marks: from 'from' along the lock's
 * solution 'aim' (length 1) as far as the target at 'at' is. */
Vec3 reticle_lead_point(Vec3 from, Vec3 at, Vec3 aim);

/* Four corner brackets round 'at' (screen), 'half' from it each way, in
 * the locked or the seeking colour, and the style's word under them when
 * locked. 'style' is only read during the call. */
void reticle_brackets(Renderer *r, Vec2 at, float half, bool locked, const ReticleStyle *style);

/* The lead ring at 'at' (screen), in the style's colour and kind. */
void reticle_lead(Renderer *r, Vec2 at, const ReticleStyle *style);
