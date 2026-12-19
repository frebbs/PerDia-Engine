/* =============================================================================
 * render3d/depth3d_decals_internal.h: what the decals' files share with the pass
 *
 * PRIVATE to the lit pass: depth3d_decals.c (the calls, the presets and the
 * POOL: a ring filled in depth3_end), depth3d_decals_bin.c (each frame's
 * decals in view, their rows and their lists by box of the view),
 * depth3d_decals_sums.c (engine_decals3d_sums.glsl compiled as C), depth3d.c
 * and depth3d_lights.c (which call the hooks below) include it, and the
 * decals' test; a game uses render3d/depth3d_decals.h only.
 *
 * THE FRAME:
 *   depth3_decals_begin_frame   (depth3_begin) no decal given yet, no clock
 *   depth3_decals_advance       (depth3_end, every pass, collecting too) the
 *                               frame's decals put into the ring by their ticks
 *   depth3_decals_bin           (depth3_lights_prepare) which live decals are
 *                               in view, the youngest DEPTH3_DECALS_SHOWN, and
 *                               the (box, decal) pairs: the number shown
 *   depth3_decals_write         (the same, into the lamps' mapped transfer
 *                               buffer) their rows, then their table and lists
 *   depth3_decals_uniforms      (depth3_end's uniforms) where they are and how many
 *
 * THE RING: decal number 'seq' (counted from the pass's first) lives in slot
 * seq % DEPTH3_DECALS_MAX; the pool holds the numbers from 'low' up to (not
 * including) 'made', at most 'limit' of them: a new one past the limit lets
 * the oldest go, so the oldest is always the one replaced.
 *
 * OWNERSHIP: the struct is the Depth3's (d->decals), allocated zeroed by the
 * first clock or decal and freed by depth3_decals_shutdown. It holds no GPU
 * object: the rows and lists ride in the lamps' buffers (depth3d_lights.c).
 *
 * Example (from depth3d_lights.c, in depth3_lights_prepare):
 *     Uint32 decals = depth3_decals_bin(d, &set->grid);   // the decals in view, in the lamps' boxes
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_decals.h"
#include "render3d/depth3d_internal.h"   /* Depth3FragmentUniforms */
#include "render3d/depth3d_lights.h"     /* Depth3LightGrid, DEPTH3_CLUSTER_CELLS */

/* One decal in the ring, or one given this frame. */
typedef struct Depth3DecalSlot {
    Depth3Decal decal;   /* as given, its depth and angle filled */
    Uint64      tick;    /* the tick it was made at */
} Depth3DecalSlot;

struct Depth3DecalPass {
    Depth3DecalSlot ring[DEPTH3_DECALS_MAX];
    Uint64          made;    /* the number the next decal will have */
    Uint64          low;     /* the oldest number still in the pool */
    int             limit;   /* the pool's size, 1..DEPTH3_DECALS_MAX */
    /* The frame: what was given, and the clock. */
    Depth3DecalSlot given[DEPTH3_DECALS_GIVEN];
    int             given_count;
    bool            clocked;   /* a clock this frame */
    bool            started;   /* a clock ever (since a clear) */
    Uint64          now;       /* the clock's tick */
    Uint64          next;      /* the first tick whose decals are not made yet */
    float           alpha;     /* how far into the next tick */
    /* The decals shown this frame, youngest first (depth3_decals_bin). */
    Uint32          shown;
    Uint16          shown_slot[DEPTH3_DECALS_SHOWN];      /* each one's ring slot */
    float           shown_scale[DEPTH3_DECALS_SHOWN];     /* its growth */
    float           shown_strength[DEPTH3_DECALS_SHOWN];  /* its strength now (its colour's a times its life's fade) */
    Uint32          refs;                                 /* (box, decal) pairs this frame */
    Uint32          pairs[DEPTH3_DECALS_MAX_REFS];        /* box << 16 | rank (0: the youngest shown) */
    Uint32          cell_count[DEPTH3_CLUSTER_CELLS];
    Uint32          cell_next[DEPTH3_CLUSTER_CELLS];      /* the counting sort's write place per box */
    Uint16          cells[DEPTH3_CLUSTER_CELLS];          /* one decal's boxes (scratch) */
    /* Where the frame's rows and table went in the lamps' buffers (the uniforms). */
    bool            written;      /* this frame's rows and lists were written (depth3_decals_write) */
    Uint32          row_base;     /* the first decal's first vec4 row in 'lamp' */
    Uint32          table_base;   /* its table's first word in 'cluster' */
    Depth3DecalStats stats;
};

/* ---- The hooks (see the frame above) ----------------------------------------------- */

void   depth3_decals_begin_frame(Depth3 *d);
void   depth3_decals_advance(Depth3 *d);
Uint32 depth3_decals_bin(Depth3 *d, const Depth3LightGrid *g);
/* Writes the shown decals' rows to 'rows' (the transfer buffer, where row
 * 'first_row' of 'lamp' goes) and their table and lists to 'words' (where
 * word 'first_word' of 'cluster' goes); returns the words written. */
Uint32 depth3_decals_write(Depth3 *d, float *rows, Uint32 first_row, Uint32 *words, Uint32 first_word);
void   depth3_decals_uniforms(const Depth3 *d, Depth3FragmentUniforms *u);
void   depth3_decals_shutdown(Depth3 *d);

/* Bytes the decals take at most in the lamps' two buffers (depth3d_lights.c makes that much more room). */
enum {
    DEPTH3_DECAL_ROW_BYTES = DEPTH3_DECALS_SHOWN * DEPTH3_DECAL_ROWS * 16,
    DEPTH3_DECAL_LIST_BYTES = (DEPTH3_CLUSTER_CELLS * 2 + DEPTH3_DECALS_MAX_REFS) * 4,
};

/* ---- Pure ----------------------------------------------------------------------------- */

/* Seconds since 'tick' at the frame's clock (its alpha into the next tick): a decal's age. */
float depth3_decals_age(const struct Depth3DecalPass *p, Uint64 tick);

/* Decal 'decal''s seven rows for the GPU (engine_decals3d.glsl's records) at
 * growth 'scale' and strength 'strength', into 'out' (28 floats). */
void depth3_decals_record(const Depth3Decal *decal, float scale, float strength, float *out);

/* ---- engine_decals3d_sums.glsl, compiled as C (depth3d_decals_sums.c) ------------------ */

Uint32 dc3_pcg(Uint32 v);
Uint32 dc3_hash(Uint32 seed, Uint32 k);
float  dc3_unit(Uint32 h);
float  dc3_corner(int x, int y, Uint32 seed);
float  dc3_ease(float x);
float  dc3_noise(float x, float y, Uint32 seed);
float  dc3_round_noise(float du, float dv, float k, Uint32 seed);
float  dc3_edge(float sd, float aa);
float  dc3_project(float px, float py, float pz, float rx, float ry, float rz, float rw);
float  dc3_angle_fade(float facing, float gone);
float  dc3_depth_fade(float w);
float  dc3_life(float age, float life, float fade);
float  dc3_grow(float age, float grow);
float  dc3_crack(float u, float v, float ox, float oy, float ca, float sa, float len, float width, Uint32 seed, float aa);
float  dc3_splat(float u, float v, float param, Uint32 seed, float aa);
float  dc3_pool(float u, float v, float param, Uint32 seed, float aa);
float  dc3_scorch(float u, float v, float param, Uint32 seed);
float  dc3_cracks(float u, float v, float count, float reach, float width, bool branches, Uint32 seed, float aa);
float  dc3_hole(float u, float v, float param, Uint32 seed, float aa);
float  dc3_glyph_sd(float u, float v, float which);
float  dc3_glyph(float u, float v, float param, Uint32 seed, float aa);
float  dc3_cover(float profile, float u, float v, float param, Uint32 seed, float aa);
float  dc3_tone(float profile, float u, float v, Uint32 seed);
