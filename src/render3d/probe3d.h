/* =============================================================================
 * render3d/probe3d.h: light that bounces, baked into a grid of probes
 *
 * WHY. The lit pass lights a pixel with the light that comes STRAIGHT from a
 * lamp or the sun, and fills the rest with one flat "ambient" colour. Real
 * light bounces: a lamp lights a wall, the wall lights the floor beside it,
 * a red wall tints what faces it, a room behind a doorway glows with the
 * light that came through. Without that, a room lit by one lamp has black
 * corners, and a cellar is as bright as a courtyard.
 *
 * WHAT A PROBE IS. A point in space that has measured the light arriving
 * at it from every direction. A level gets a GRID of them, one every metre
 * or so; a surface between them reads the eight probes round it, each
 * weighted by how near it is (trilinear weights), and takes the light
 * arriving from the side it faces. Light changes slowly through space away
 * from the lamps themselves, so a coarse grid is enough for the bounced
 * part; the lamps' own sharp light stays the lit pass's.
 *
 * WHAT IT HOLDS, IN WHICH UNIT (the contract with the lit pass). Only what
 * the lit pass does not already add: the SKY'S light with what hides it
 * (replacing the flat ambient and sky_up terms), the light of GLOWING
 * surfaces, and the light of lamps and the sun after at least ONE BOUNCE off
 * a surface. Never a lamp's or the sun's direct light: that is added per
 * pixel by the lit pass, and counting it twice would double it. The unit is
 * the lit pass's "light": what a white surface shows, so a surface of
 * albedo c shows c times it. Per probe and colour channel four numbers: the
 * light reaching a surface facing n is a + b.n (first-order spherical
 * harmonics with the cosine folded in: assets/shaders/engine_probe3d.glsl
 * explains the sums). 48 bytes a probe for each layer (below).
 *
 * THE BAKE: a pure function of the level and the settings (a GENERATOR in
 * PLAN.md's sense). Each probe sends 48 x ray_sets rays into the level's
 * brushes (physics/brush3d.h). A ray that meets nothing sees the sky. A ray
 * that meets a surface sees what that surface sends back:
 *     its albedo x (the lamps' and the sun's light falling on it there,
 *                   shadows included, + the light the probes round it hold)
 *     + its glow.
 * The first PASS has no probes to read yet (they start dark), so it sees
 * each surface lit by the lamps alone: light after ONE bounce. Each pass
 * after it reads the probes the pass before wrote (never the ones it is
 * writing: the order the probes are done in cannot change the answer), so
 * pass k holds light after k + 1 bounces. 'bounces' passes follow the first.
 *
 * A BOUNCE MUST NOT MAKE LIGHT. Each pass adds the light of one more bounce,
 * and what it adds is at most PROBE3_BOUNCE_GAIN x PROBE3_MAX_ALBEDO = 0.98
 * of what the pass before added. Albedos are clamped to PROBE3_MAX_ALBEDO.
 * The gain bounds how far a probe's a + b.n (clamped at 0) can move when
 * the light its rays saw moves by 1: a + b.n is the sum over its N rays of
 * L_i (1 + 2 d_i.n) / N, so it moves by at most the sum of |1 + 2 d_i.n| / N,
 * which is 1.25 for rays spread evenly and below 1.35 for the sets the bake
 * draws (the test measures it). So every pass adds less than the one
 * before, and the total stays below the first pass's light / (1 - 0.98).
 *
 * LAMPS THAT LIVE (systems/lamps3d.h: switched, flickering, pulsing). Light
 * adds up: the light of two lamps is the sum of each one's alone, bounces
 * included. So the bake keeps LAYERS, each the probes for one source alone
 * at full strength: PROBE3_LAYER_SKY, PROBE3_LAYER_SUN, PROBE3_LAYER_STATIC
 * (glowing surfaces and lamps that never change), then one layer for each
 * lamp group the caller numbers (Probe3Lamp.layer). Each frame (or when a
 * brightness changes) probe3_mix adds the layers times their weights (a
 * lamp group's brightness from lamps3_brightness, the sun's colour of the
 * hour) into ONE block of probes the reader reads: probes x layers x 12
 * multiply-adds, nothing traced again. Up to PROBE3_MAX_LAYERS layers.
 * What cannot change without a new bake: where lamps and brushes are (a
 * door that closes, a lamp carried about).
 *
 * LEAKS: a probe in the room beside must not light this one through the
 * wall. Probes inside a solid are INVALID (weight 0; they are not moved, so
 * the grid stays a plain grid). Each valid probe keeps how far it sees
 * along the six axes (its FREE distances, at most 1.5 spacings): a corner
 * probe counts only if the point lies within them, and only if it is not
 * more than the bias (below) behind the surface being lit. Exact for a wall
 * square to an axis between point and probe; light can still creep round
 * an edge the axis rays pass beside (a doorway's side), never through a
 * closed wall. Six distances, 24 bytes a probe, against the octahedral maps
 * of mean distances other engines keep (hundreds of bytes a probe): enough
 * for levels of brushes, whose walls mostly lie square to the axes.
 *
 * THE SAME BYTES EVERY TIME. One level and one set of settings bake to the
 * same bytes on every run, with any number of workers, on every machine
 * whose floats follow IEEE 754 single precision with rounding to nearest
 * (x86-64 SSE, arm64; not -ffast-math), because:
 *   - the bake uses only + - * / sqrt and floor, which IEEE 754 rounds the
 *     same everywhere; no sinf, cosf, powf or expf (whose last bit differs
 *     between maths libraries). The one exception is probe3_lamp's turning
 *     of a spot's cone angles into cosines: make the lamps once, and the
 *     bake of them is the same everywhere;
 *   - the ray directions come from a hash of the seed and the probe's
 *     number (whole-number sums), never from a generator with a state;
 *   - CMake builds with -ffp-contract=off (no fused multiply-adds);
 *   - each worker of the job queue writes only its own probes, and every
 *     sum runs over rays and probes in a fixed order; the passes read only
 *     the pass before;
 *   - the inputs are hashed field by field, never as struct bytes.
 * The GPU bake (render3d/probe3d_gpu.h) is NOT bit for bit the CPU's: a
 * GPU's division and sqrt are a few units in the last place coarser, so a
 * ray grazing an edge may hit the other brush. It is held to the CPU's
 * within a stated tolerance (probe3_compare, PROBE3_GPU_TOLERANCE).
 *
 * THE DATA (Probe3Block): plain arrays a reader takes as they are, the
 * layout fixed for the shaders (the lit pass reads them as they are):
 *   grids:  up to PROBE3_MAX_GRIDS, each two vec4 rows: (first probe's
 *           place xyz, spacing), (probes along x, y, z, number of its first
 *           probe). Probe (i, j, k) of a grid is first + i + nx (j + ny k),
 *           at place + spacing (i, j, k). Grid 0 covers the level; later
 *           ones are finer grids inside it, read first.
 *   free:   two vec4 rows a probe: (free distance along +x, +y, +z, valid
 *           1 or 0), (along -x, -y, -z, 0).
 *   light:  per layer, three vec4 rows a probe, R then G then B, each
 *           (bx, by, bz, a). The mixed block (probe3_mix) is one such layer.
 * THE SAMPLING RULE (pr3_read in the .glsl): move the point bias_share x
 * spacing along the normal; find the eight probes of its cell; each counts
 * with its trilinear weight if valid, in front of the surface, and within
 * its free distances (pr3_corner); the light is the weighted average of
 * their a + b.n (clamped at 0) over the weights that count; no weight: no
 * answer from this grid, and the next coarser grid holding the point is
 * asked. Held by a grid with no answer from any: BLACK (never the lit
 * pass's ambient, which would leak through walls); held by none: the lit
 * pass's ambient terms as today. All in float, the same in C and GLSL.
 *
 * THE FILE: a bake is cached beside its level (probe3_save, probe3_load):
 * a little-endian header (magic "PRB3", PROBE3_FORMAT_VERSION, the HASH of
 * everything the bake read, the counts), the grids, then the arrays as
 * above. A load whose version or hash differs is refused (stale): the
 * level changed, bake again.
 *
 * LIMITS AND MEMORY. The block holds 32 bytes a probe (free rows) and 48
 * a probe for each layer; the bake holds besides 24 bytes a probe's ray
 * (its hit and one layer's direct light) and 96 a probe. A level 36 x 5 x
 * 60 m at 1 m is 15 000 probes: 4.6 MB with six layers, 35 MB while baking
 * at 96 rays. Every ray is tried against every brush (with a box test
 * first): time grows with probes x rays x brushes, right for a few hundred
 * brushes; a level ten times larger (ten times the probes and the brushes)
 * bakes about a hundred times slower on the CPU and wants a tree of boxes
 * over the brushes first (not here), or the GPU (render3d/probe3d_gpu.h).
 *
 * THE LIT PASS READS THEM (render3d/depth3d_probes.h: a block bound to a
 * Depth3, mixed on the GPU as the lamps live) by pr3_lit, the sampling rule
 * with the grids' edges blended (probe3_lit_at is the same on the CPU).
 *
 * WHAT IS LEFT OUT in this version: terrain (depth3d_terrain) and models
 * neither block nor reflect light (brushes only); moving lamps and brushes
 * need a new bake (on the GPU when one is wanted while a game runs); the
 * bake's own reads (pr3_read) take the finest grid that answers, whole,
 * with no edge band; a surface's light changes linearly with direction
 * only (first order: a small, very bright patch seen from close by is
 * softened, and the side facing away from it can read darker than it is).
 *
 * OWNERSHIP. The level and the settings are only read during the bake.
 * The block's arrays are OWNED by the block (SDL_malloc): probe3_free.
 * Pure functions apart from that; no state; not one call shared between
 * two threads (each call is its own).
 *
 * Example (from labs/game/lab_probes.c):
 *     Probe3Settings set;
 *     probe3_settings_default(&set);
 *     set.spacing = PROBE_SPACING;
 *     set.bounces = bounces;
 *     const Depth3Lamp lamp = { .light = { .pos = LAMP_POS, .radius = LAMP_RADIUS, .color = LAMP_COLOR } };
 *     return probe3_lamp(&lamp, LAMP_LAYER);   // a lamp the lab switches: a layer of its own
 *     return (Probe3Level){ .brushes = g_bake.brushes, .brush_count = g_bake.brush_count, .materials = MATERIALS,
 *                           .material_count = MAT_COUNT, .lamps = lamp, .lamp_count = 1, .sun_dir = SUN_DIR, ... };
 *     ok = ok && probe3_bake(level, &bounced, queued ? &jobs : NULL, &g_bake.bounced, &g_bake.stats);
 *     ...   // each frame: the layers as lit now, then read where a face is
 *     weights[LAMP_LAYER] = s->lamp_on ? WHITE : BLACK;
 *     probe3_mix(b, weights, g_bake.mixed);
 *     if (probe3_light_at(b, g_bake.mixed, t->middle, t->normal, &probes)) { ... }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/jobs.h"
#include "physics/brush3d.h"
#include "render/renderer.h"            /* Color */
#include "render3d/depth3d_lights.h"    /* Depth3Lamp, for probe3_lamp */
#include "render3d/math3d.h"
#include "systems/level3d_text.h"       /* Level3Surface, Level3 (probe3_settings_add_areas) */

enum {
    PROBE3_FORMAT_VERSION = 1,    /* the file's version: a change to the bake's sums or layout raises it */
    PROBE3_MAX_GRIDS = 4,         /* grids one bake holds: the level's and up to three finer ones */
    PROBE3_MAX_LAYERS = 16,       /* sky, sun, static and up to 13 lamp groups */
    PROBE3_MAX_PROBES = 1 << 20,  /* probes one bake holds at most (48 MB a layer at this size) */
    PROBE3_MAX_RAY_SETS = 8,      /* base directions a probe: 48 rays each */
    PROBE3_MAX_PASSES = 9,        /* the first pass and up to eight bounces after it */
    PROBE3_SYMMETRIES = 48,       /* rays one base direction gives (its six orders, eight signs) */
    PROBE3_LIGHT_FLOATS = 12,     /* floats of one probe's light in one layer: three vec4 rows */
    PROBE3_FREE_FLOATS = 8,       /* floats of one probe's free distances: two vec4 rows */
};

/* The layers every bake has; a lamp group's layer is PROBE3_LAYER_LAMPS or above. */
enum {
    PROBE3_LAYER_SKY = 0,      /* the sky's light (Probe3Level.sky...), bounces included */
    PROBE3_LAYER_SUN = 1,      /* the sun's light after its first bounce */
    PROBE3_LAYER_STATIC = 2,   /* glowing surfaces and the lamps of layer 2 (or below), which never change */
    PROBE3_LAYER_LAMPS = 3,    /* the first layer a group of lamps that live may have */
};

/* Albedos above this are taken as this (see "A bounce must not make light"). */
#define PROBE3_MAX_ALBEDO 0.7f
/* The most a probe's a + b.n moves when the light of its rays moves by 1 (a bound). */
#define PROBE3_BOUNCE_GAIN 1.4f
/* Metres: a probe this near a solid (or inside it) is invalid. */
#define PROBE3_CLEARANCE 0.05f

/* What a brush's face is made of, for light: indexed by the brush's
 * material number (Brush3.material, or Level3Surface's). */
typedef struct Probe3Material {
    Color albedo;    /* rgb 0..1: the share of light it sends back (above PROBE3_MAX_ALBEDO: that) */
    Color glow;      /* rgb: light of its own, in the lit pass's unit (its albedo x emissive) */
    bool  open;      /* light passes it (an invisible clip brush, a grating): the bake ignores the brush */
} Probe3Material;

/* One lamp as the bake sees it: the lit pass's Depth3Lamp with its cone as
 * cosines (made by probe3_lamp) and the layer it lights. */
typedef struct Probe3Lamp {
    Vec3  pos;
    float radius;        /* metres; its light falls as (1 - d / radius)^2, as the lit pass's does */
    Color color;         /* rgb at full strength (a layer's weight scales it) */
    Vec3  dir;           /* a spot's axis, length 1 (a point lamp: any) */
    float cos_inner;     /* a spot: the cosines of its inner and outer half-angles; */
    float cos_outer;     /* a point lamp: -1.5 and -2 (every direction inside) */
    int   layer;         /* PROBE3_LAYER_STATIC, or a group's layer (PROBE3_LAYER_LAMPS ..) */
} Probe3Lamp;

/* The level the bake reads: all BORROWED for the call. */
typedef struct Probe3Level {
    const Brush3         *brushes;
    int                   brush_count;
    const Level3Surface  *surfaces;        /* or NULL: each brush's faces are its Brush3.material */
    const Probe3Material *materials;       /* indexed by material number; out of range: grey 0.5, solid */
    int                   material_count;
    const Probe3Lamp     *lamps;
    int                   lamp_count;
    Vec3                  sun_dir;         /* TOWARDS the sun (any length but 0 when 'sun' is not black) */
    Color                 sun;             /* its light, as Depth3Scene.sun (black: no sun) */
    Color                 sky_ambient;     /* the sky, as Depth3Scene.ambient and .sky_up: a probe in */
    Color                 sky_up;          /* the open holds ambient + sky_up (0.5 + 0.5 n.y) */
} Probe3Level;

/* One grid the settings ask for: a box and its spacing. A box of no size
 * (lo == hi) stands for the box round all the brushes. */
typedef struct Probe3GridBox {
    Vec3  lo, hi;
    float spacing;
} Probe3GridBox;

/* How to bake (probe3_settings_default fills it). */
typedef struct Probe3Settings {
    float         spacing;          /* metres between probes of the level's grid (default 1) */
    Probe3GridBox grids[PROBE3_MAX_GRIDS];   /* coarsest first; none: one grid round all the brushes at 'spacing' */
    int           grid_count;
    int           bounces;          /* passes after the first (0: light after one bounce only; default 3) */
    int           ray_sets;         /* rays a probe = 48 x this (default 2: 96 rays) */
    float         bias_share;       /* a surface's point moves this share of the spacing out before it reads (0.25) */
    float         max_distance;     /* metres a ray goes before it counts as seeing the sky (default 200) */
    Uint32        seed;             /* the rays' hash (default 1) */
} Probe3Settings;

/* One grid of a bake (two vec4 rows as the sampling rule reads them). */
typedef struct Probe3Grid {
    Vec3   origin;     /* the first probe's place */
    float  spacing;
    float  nx, ny, nz; /* probes along each axis (whole numbers, kept as floats: the rows' layout) */
    float  first;      /* the number of its first probe */
} Probe3Grid;

/* A bake: the grids and the arrays the sampling rule reads. Zeroed: empty. */
typedef struct Probe3Block {
    Uint64     hash;            /* of everything the bake read (probe3_hash) */
    int        grid_count, probe_count, layer_count;
    float      bias_share;      /* the settings', for the readers */
    Probe3Grid grids[PROBE3_MAX_GRIDS];
    float     *free;            /* OWNED: probe_count x PROBE3_FREE_FLOATS */
    float     *light;           /* OWNED: layer_count x probe_count x PROBE3_LIGHT_FLOATS */
} Probe3Block;

/* What a bake did: counts for a readout and the tests. */
typedef struct Probe3Stats {
    int    probes, invalid;       /* probes in all, inside solids */
    int    rays;                  /* rays a probe */
    int    passes;                /* passes run (bounces + 1) */
    Sint64 traced;                /* rays traced in all, shadow rays included */
    float  pass_change[PROBE3_MAX_PASSES];   /* the largest change of any number by each pass */
    size_t bytes;                 /* the block's arrays */
    size_t work_bytes;            /* the most the bake held besides */
} Probe3Stats;

/* Fills '*s' with the defaults above. */
void probe3_settings_default(Probe3Settings *s);

/* Adds a grid over lo..hi, 'spacing' apart; false when PROBE3_MAX_GRIDS are
 * there already. Grids added later are finer ones, read first. */
bool probe3_settings_add_grid(Probe3Settings *s, Vec3 lo, Vec3 hi, float spacing);

/* Adds a finer grid for each of the level's areas named 'name' (systems/
 * level3d_text.h: "area probes x0 y0 z0 x1 y1 z1"), 'spacing' apart, at most
 * PROBE3_MAX_GRIDS in all. With no grid listed yet, the grid round all the
 * brushes (at s->spacing) goes in first, so the level keeps its own.
 * Returns how many areas were added. */
int probe3_settings_add_areas(Probe3Settings *s, const Level3 *level, const char *name, float spacing);

/* The lit pass's lamp as the bake takes it, lighting 'layer'. Uses cosf
 * for a spot's cone (the one maths-library call: make lamps once). */
Probe3Lamp probe3_lamp(const Depth3Lamp *lamp, int layer);

/* The hash of everything the bake of 'level' with 's' reads (FNV-1a 64 over
 * the fields as bits, the format's version first): a cache whose hash
 * differs is stale. */
Uint64 probe3_hash(const Probe3Level *level, const Probe3Settings *s);

/* Bakes the probes of 'level' with 's' into '*out' (zeroed first; any old
 * arrays in it are NOT freed: probe3_free them before). 'jobs' (may be NULL:
 * all on this thread) shares the work out, waiting for it before return;
 * the bytes are the same either way. '*stats' (may be NULL) is filled.
 * False (and '*out' left zeroed) when the grids would hold no probe or more
 * than PROBE3_MAX_PROBES, or memory ran out. */
bool probe3_bake(const Probe3Level *level, const Probe3Settings *s, Jobs *jobs, Probe3Block *out, Probe3Stats *stats);

/* Frees the block's arrays and zeroes it. Safe on a zeroed block. */
void probe3_free(Probe3Block *b);

/* Copies 'src' into '*dst' (its own arrays; '*dst' is overwritten, not
 * freed). False if memory ran out ('*dst' then zeroed). */
bool probe3_copy(Probe3Block *dst, const Probe3Block *src);

/* Floats of the mixed block probe3_mix writes: probe_count x PROBE3_LIGHT_FLOATS. */
size_t probe3_mix_floats(const Probe3Block *b);

/* The sum of each layer times its weight (rgb; 'weights' has layer_count
 * entries, or PROBE3_MAX_LAYERS) into 'out' (the caller's,
 * probe3_mix_floats of them): the probes as they are lit now. */
void probe3_mix(const Probe3Block *b, const Color *weights, float *out);

/* The light reaching a surface at 'point' facing 'normal' (length 1), from
 * the probes in 'light' (one layer: b->light + layer x probe_count x 12, or
 * a mixed block), by the sampling rule above. False (and '*out' left
 * alone) when no grid holds the point: outside the probes, keep the light
 * used without them. True and black when a grid holds it but no probe
 * round it counts (walls all round: falling back to an ambient there would
 * leak through them). A thing that is not a surface (a walker, a held
 * weapon) asks once for each way its sides face. */
bool probe3_light_at(const Probe3Block *b, const float *light, Vec3 point, Vec3 normal, Color *out);

/* The light the LIT PASS gives a surface at 'point' facing 'normal' (length
 * 1) where it reads the probes in 'light' (one layer or a mixed block):
 * engine_probe3d.glsl's pr3_lit, the very sums its pixel shaders run. It is
 * probe3_light_at's answer times 'strength' wherever that answers inside a
 * grid's box, and 'fallback' (the light without probes: the pass's ambient
 * terms) beyond every grid; in a band one spacing wide outside a grid's box
 * the grid's answer gives way smoothly to the next coarser grid's, then to
 * 'fallback', so a face running out of a grid shows no line. Walled in
 * (probe3_light_at's black) it is black, but within half a spacing of a
 * box's face, where a level's grid meets the outside of its outer walls,
 * the black fades towards 'fallback'. '*share' (may be NULL): how much of
 * the answer is the probes' (0 .. 1). An empty block: 'fallback'. */
Color probe3_lit_at(const Probe3Block *b, const float *light, Vec3 point, Vec3 normal, Color fallback, float strength, float *share);

/* Probe 'probe''s place and whether it is valid (false for one out of range). */
bool probe3_probe(const Probe3Block *b, int probe, Vec3 *pos, bool *valid);

/* The light probe 'probe' itself holds for a surface facing 'normal'
 * (a + b.n of its own three rows in 'light'): what the lab draws it with. */
Color probe3_probe_light(const float *light, int probe, Vec3 normal);

/* How two bakes of one level differ (probe3_compare): a GPU bake against
 * the CPU's. Each probe's numbers in each layer are compared as a share of
 * that probe's light there (its brightest channel's a), or of a hundredth
 * of the layer's brightest probe's light when that is more: in a probe a
 * hundred times darker than the brightest, a difference of a few units in
 * its last places is no difference anyone sees. */
typedef struct Probe3Compare {
    int   compared;   /* (probe, layer) pairs compared; 0 when the layouts differ */
    float worst;      /* the largest difference found, as that share */
    float within;     /* the share of pairs whose every number is within the tolerance */
} Probe3Compare;

/* Compares 'b' with 'a' (the reference), counting a pair within when no
 * number of it differs by more than 'tolerance' of its probe's light. Pure. */
Probe3Compare probe3_compare(const Probe3Block *a, const Probe3Block *b, float tolerance);

/* ---- The file ---------------------------------------------------------------- */

/* What probe3_load found. */
typedef enum Probe3Load {
    PROBE3_LOADED,     /* read: the block is filled */
    PROBE3_MISSING,    /* no such file */
    PROBE3_DAMAGED,    /* not a probe file, cut short, or counts out of range */
    PROBE3_OLD,        /* another PROBE3_FORMAT_VERSION */
    PROBE3_STALE,      /* the level or the settings changed since: its hash differs */
} Probe3Load;

/* Writes the block to 'path' (replacing it). False if it could not be written. */
bool probe3_save(const Probe3Block *b, const char *path);

/* Reads 'path' into '*out' (zeroed first; free it with probe3_free) if its
 * version is this one and its hash is 'want_hash' (probe3_hash of the level
 * and settings as they are now). Anything but PROBE3_LOADED leaves '*out'
 * zeroed. */
Probe3Load probe3_load(Probe3Block *out, const char *path, Uint64 want_hash);
