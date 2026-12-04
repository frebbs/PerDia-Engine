/* =============================================================================
 * game/lab_noise3d.c: the NOISE 3D lab (core/noise3d.h)
 *
 * What it shows: a flat slice through a 3D noise field, drawn as a coarse
 * grid of coloured cells (dark for low, bright for high), the slice sliding
 * slowly through the third axis so the hills and hollows swell, shrink and
 * merge as it passes through them. FIRE switches the field: the plain
 * noise (one octave: soft blobs), fBm (six octaves: ragged land) and
 * ridged (six octaves folded into crests: mountain chains).
 *
 * Copied from lab_hello (the template). The state is three numbers and
 * the seed; the field itself is never stored: draw asks noise3d for each
 * cell every frame, which is the point of a pure noise function.
 *
 * start / update move the slice and switch the field (pure: only the
 * LabTick is read); draw samples the field at every cell's corner of the
 * slice, in doubles, and fills the cell with a colour for that value;
 * bot taps FIRE now and then.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "core/noise3d.h"
#include "render/font.h"

/* Which field the lab shows; FIRE steps through them in this order. */
typedef enum LabNoise3dMode {
    LAB_NOISE3D_PLAIN,   /* noise3d: one octave */
    LAB_NOISE3D_FBM,     /* noise3d_fbm */
    LAB_NOISE3D_RIDGED,  /* noise3d_ridged */
    LAB_NOISE3D_MODES
} LabNoise3dMode;

typedef struct LabNoise3d {
    Uint64 seed;           /* the field's seed, from the lab's */
    double z, prev_z;      /* the slice's place on the third axis, in the noise's units (prev_: last tick's) */
    int    mode;           /* a LabNoise3dMode */
    int    presses;        /* how many times FIRE switched the field (the tests may read it) */
} LabNoise3d;

/* Starts the lab: the plain noise, the slice at 0, the field seeded from 'seed'. */
static void lab_noise3d_start(LabNoise3d *s, Uint64 seed);

/* One tick: the slice moves on through the field; FIRE switches the field. */
static void lab_noise3d_update(LabNoise3d *s, const LabTick *t);

/* The grid of cells, coloured by the field on the slice, and a line of help. */
static void lab_noise3d_draw(const LabNoise3d *s, Renderer *r, float alpha, float time);

/* Taps FIRE every few seconds, so the demo shows all three fields. */
static void lab_noise3d_bot(const LabNoise3d *s, Input *in, Uint64 tick);

/* The lab's numbers: noise units, screen units and seconds. */
static const double Z_RATE      = 0.25;    /* the slice's speed through the field, noise units a second */
static const double CELL_STEP   = 0.12;    /* noise units from one cell to the next */
static const int    OCTAVES     = 6;       /* for fBm and ridged */
static const double LACUNARITY  = 2.0;     /* each octave twice the frequency of the one before */
static const double GAIN        = 0.5;     /* and half its weight */
static const double STRETCH     = 2.2;     /* plain noise and fBm crowd round 0: spread them over the colours */
enum { COLS = 64, ROWS = 30 };             /* the grid's cells */
static const float  CELL_SIZE   = 24.0f;   /* a cell's side, screen units */
static const float  GRID_TOP    = 190.0f;  /* the grid's top edge */
static const float  HELP_Y      = 950.0f;  /* the help line's top */
static const float  HELP_SIZE   = 24.0f;

/* Colours: art direction, so they stay in code. Low, middle and high. */
static const Color LOW   = { 0.02f, 0.03f, 0.12f, 1.0f };
static const Color MID   = { 0.1f, 0.55f, 0.85f, 1.0f };
static const Color HIGH  = { 0.85f, 1.0f, 0.95f, 1.0f };
static const Color HELP  = { 0.55f, 0.7f, 0.85f, 1.0f };

static const char *const MODE_NAMES[LAB_NOISE3D_MODES] = { "PLAIN NOISE", "FBM: 6 OCTAVES", "RIDGED: 6 OCTAVES" };

static void lab_noise3d_start(LabNoise3d *s, Uint64 seed)
{
    s->seed = seed;
    s->mode = LAB_NOISE3D_PLAIN;
}

static void lab_noise3d_update(LabNoise3d *s, const LabTick *t)
{
    s->prev_z = s->z;
    s->z += Z_RATE * (double)t->dt;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->mode = (s->mode + 1) % LAB_NOISE3D_MODES;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->mode, (float)GAME_WIDTH * 0.5f);
    }
}

/* The field at cell (i, j) of the slice at depth z, 0..1 (plain noise and
 * fBm moved from -1..1). The header's Example is these lines. */
static double sample(Uint64 seed, int mode, int i, int j, double z)
{
    const double x = (double)i * CELL_STEP, y = (double)j * CELL_STEP;
    switch (mode) {
    case LAB_NOISE3D_PLAIN:  return 0.5 + 0.5 * noise3d(seed, x, y, z);
    case LAB_NOISE3D_FBM:    return 0.5 + 0.5 * noise3d_fbm(seed, x, y, z, OCTAVES, LACUNARITY, GAIN);
    default:                 return noise3d_ridged(seed, x, y, z, OCTAVES, LACUNARITY, GAIN);
    }
}

/* A value 0..1 as a colour: LOW to MID over the lower half, MID to HIGH
 * over the upper. Plain noise and fBm are stretched about 0.5 first. */
static Color shade(int mode, double v)
{
    if (mode != LAB_NOISE3D_RIDGED) v = 0.5 + (v - 0.5) * STRETCH;
    const float t = clampf((float)v, 0.0f, 1.0f);
    const Color a = t < 0.5f ? LOW : MID, b = t < 0.5f ? MID : HIGH;
    const float k = t < 0.5f ? t * 2.0f : t * 2.0f - 1.0f;
    return (Color){ lerpf(a.r, b.r, k), lerpf(a.g, b.g, k), lerpf(a.b, b.b, k), 1.0f };
}

static void lab_noise3d_draw(const LabNoise3d *s, Renderer *r, float alpha, float time)
{
    (void)time;   /* the state has the slice's place */
    const double z = s->prev_z + (s->z - s->prev_z) * (double)alpha;
    const float left = ((float)GAME_WIDTH - (float)COLS * CELL_SIZE) * 0.5f;
    /* COLS x ROWS rectangles, 6 vertices each: 11 520, well inside the batch. */
    for (int j = 0; j < ROWS; j++) {
        for (int i = 0; i < COLS; i++) {
            const Vec2 at = vec2(left + ((float)i + 0.5f) * CELL_SIZE, GRID_TOP + ((float)j + 0.5f) * CELL_SIZE);
            renderer_rect(r, at, CELL_SIZE, CELL_SIZE, shade(s->mode, sample(s->seed, s->mode, i, j, z)));
        }
    }
    char text[96];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "%s  -  SLICE AT Z %.2f  -  FIRE: NEXT FIELD", MODE_NAMES[s->mode], z);
    font_draw_text(r, text, vec2((float)GAME_WIDTH * 0.5f, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP);
}

static void lab_noise3d_bot(const LabNoise3d *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % 180) < 3;   /* a short tap every 180 ticks */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(noise3d, LabNoise3d, "NOISE 3D", "A SLICE MOVING THROUGH 3D NOISE IN DOUBLES. FIRE: PLAIN - FBM - RIDGED", "lit", NULL);
