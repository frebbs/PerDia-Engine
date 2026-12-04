/* =============================================================================
 * ui/ui_backdrop.h: what lies behind a screen, drawn in code
 *
 * An options or a help screen stands over the live world, or over a
 * BACKDROP: a picture made by a few lines of arithmetic, still or moving,
 * with no art file (PLAN.md, "The interface"). This is a small set of
 * them, each a PURE FUNCTION of a time, a seed and a few numbers: nothing
 * is stored between frames, so the same moment always looks the same, a
 * recording repeats, and a backdrop costs no memory.
 *
 *   GRADIENT  the picture filled from one colour at the top to another at
 *             the bottom (the same colour twice: a flat colour);
 *   STARS     a field of stars in three depths, the far ones small, dim
 *             and slow, drifting one way and wrapping round the picture,
 *             each twinkling on its own rhythm;
 *   GRID      a floor of lines running to a horizon, sliding towards the
 *             eye, with a glow along the horizon;
 *   NEBULA    large soft glows wandering slowly, with a few stars;
 *   DIM       no picture: a dark veil over the LIVE world behind a
 *             screen, fading in.
 * Every kind but DIM first fills the picture with its sky (the GRADIENT's
 * two colours), so it hides whatever was drawn before it.
 *
 * Pattern: a UiBackdrop is a plain description (a kind and its numbers). One
 * of the makers below gives a ready one; change fields; hand it to
 * ui_backdrop_draw every frame with the time. The pictures go through the 2D
 * batch into the SCENE layer (render/layer.h), so they bloom with the
 * world; the DIM veil goes into the interface's layer, under the panels
 * drawn after it (or into the scene, for an interface drawn there).
 *
 * COST. No kind pushes more than UI_BACKDROP_MAX_VERTICES vertices, whatever
 * its numbers (a test holds each to it); a GRADIENT and a DIM are one
 * rectangle. Nothing is allocated.
 *
 * ACCESSIBILITY. With the renderer's 'reduce_flashing' (render/renderer.h)
 * the stars do not twinkle; they still drift.
 *
 * Not here: a vector picture, a parallax of a game's own layers, or a
 * world on a slow tour. Those are the project's own drawing (it draws its
 * scene, then a DIM over it).
 *
 * Ownership: a UiBackdrop is a small value its maker owns (a static, a field
 * of a screen's description); ui_backdrop_draw only reads it. The Renderer is
 * BORROWED for the call. This header depends on no game.
 *
 * Example (from labs/game/lab_ui_screen.c):
 *     const UiBackdrop sky = ui_backdrop_gradient(SKY_TOP, SKY_BOTTOM);
 *     ui_backdrop_draw(r, &sky, 0.0f);
 *     ...
 *     // Behind a screen (ui/ui_screen.h draws it for the host): one of several.
 *     case 2:  return ui_backdrop_stars(7u);
 *     case 3:  return ui_backdrop_grid();
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"

/* The most vertices one ui_backdrop_draw pushes (a renderer's batch holds
 * RENDERER_MAX_VERTICES, 65536: a backdrop takes under a twentieth). */
enum { UI_BACKDROP_MAX_VERTICES = 3072 };

/* Which picture (see the top of this file). UI_BACKDROP_KIND_COUNT counts them. */
typedef enum UiBackdropKind {
    UI_BACKDROP_NONE,       /* nothing is drawn */
    UI_BACKDROP_GRADIENT,
    UI_BACKDROP_STARS,
    UI_BACKDROP_GRID,
    UI_BACKDROP_NEBULA,
    UI_BACKDROP_DIM,
    UI_BACKDROP_KIND_COUNT
} UiBackdropKind;

/* One backdrop's description. A plain value; a field a kind does not read
 * is ignored. Colours are the scene's (bright ones bloom). */
typedef struct UiBackdrop {
    UiBackdropKind kind;
    Uint32 seed;       /* STARS, NEBULA: which field of stars, which glows (the same seed: the same picture) */
    Color  top;        /* the sky at the top of the picture. DIM: the veil's colour (its alpha is 'strength') */
    Color  bottom;     /* the sky at the bottom */
    Color  ink;        /* STARS: most stars. GRID: the lines. NEBULA: the glows' one colour */
    Color  ink2;       /* STARS: a fifth of the stars. GRID: the horizon's glow. NEBULA: the glows' other colour */
    float  amount;     /* 0..1 (clamped): how many stars, lines or glows */
    float  speed;      /* STARS: the nearest stars' drift, units a second. GRID: rows passing a second.
                        * NEBULA: how fast the glows wander (1: slowly) */
    float  angle;      /* STARS: which way they drift, radians (0: to the right; pi / 2: down the picture) */
    float  strength;   /* 0..1 (clamped): how bright the ink is. DIM: how dark the veil is when fully on */
    float  fade;       /* DIM: seconds from nothing to full strength (0 or less: at once) */
    bool   in_scene;   /* DIM: drawn in the scene's layer, for an interface that is (UiStyle.in_scene); else the interface's */
    bool   spare[3];   /* always false: keeps the struct free of hidden padding */
} UiBackdrop;

/* A sky from 'top' to 'bottom' and nothing else. */
UiBackdrop ui_backdrop_gradient(Color top, Color bottom);

/* Blue-white stars on a near-black sky, drifting slowly to the left. */
UiBackdrop ui_backdrop_stars(Uint32 seed);

/* A cyan floor of lines under a dark violet sky, a magenta glow on the horizon. */
UiBackdrop ui_backdrop_grid(void);

/* Violet and teal glows wandering on a dark sky, with a few stars. */
UiBackdrop ui_backdrop_nebula(Uint32 seed);

/* A black veil of 'strength' (0..1) over the world, on after 'fade' seconds. */
UiBackdrop ui_backdrop_dim(float strength, float fade);

/* Draws 'b' as it looks at 'time' (seconds; for a DIM: seconds since it
 * came on). The renderer's layer is set for the kind and put back, so the
 * caller's drawing after it goes where it went before. Deterministic: the
 * same '*b', time and renderer style give the same vertices. At most
 * UI_BACKDROP_MAX_VERTICES are pushed. */
void ui_backdrop_draw(Renderer *r, const UiBackdrop *b, float time);
