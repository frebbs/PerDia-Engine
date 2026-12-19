/* =============================================================================
 * render3d/material3d.c: the ready-made materials (material3d.h)
 *
 * Every picture repeats with no seam: everything in it is a sum of things
 * periodic over the picture (VALUE NOISE on a lattice that wraps, sines of
 * whole numbers of turns), so its right edge meets its left and its bottom
 * its top. The numbers (colours, how many grain lines a repeat, the sizes of
 * the streaks) are TUNED by eye to look like the woods named, not measured.
 * ============================================================================= */
#include "render3d/material3d.h"
#include "render3d/depth3d_surface.h"

/* A whole-number hash to 0..1. */
static float hash01(Uint32 x, Uint32 y, Uint32 seed)
{
    Uint32 h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xffffffu) / (float)0x1000000;
}

/* Value noise at (u, v) in [0, 1) on a lattice of 'nu' x 'nv' cells that WRAPS (so it repeats over the picture),
 * smoothly interpolated: -1 .. 1. */
static float noise(float u, float v, int nu, int nv, Uint32 seed)
{
    const float x = u * (float)nu, y = v * (float)nv;
    const float fx = SDL_floorf(x), fy = SDL_floorf(y);
    const int ix = (int)fx, iy = (int)fy;
    float tx = x - fx, ty = y - fy;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    const Uint32 x0 = (Uint32)(((ix % nu) + nu) % nu), x1 = (x0 + 1u) % (Uint32)nu;
    const Uint32 y0 = (Uint32)(((iy % nv) + nv) % nv), y1 = (y0 + 1u) % (Uint32)nv;
    const float a = hash01(x0, y0, seed), b = hash01(x1, y0, seed), c = hash01(x0, y1, seed), d = hash01(x1, y1, seed);
    const float top = a + (b - a) * tx, bottom = c + (d - c) * tx;
    return 2.0f * (top + (bottom - top) * ty) - 1.0f;
}

/* Three octaves of it, each twice as fine and half as strong: -1 .. 1 roughly. */
static float fbm(float u, float v, int nu, int nv, Uint32 seed)
{
    return 0.57f * noise(u, v, nu, nv, seed) + 0.29f * noise(u, v, 2 * nu, 2 * nv, seed + 1u) +
           0.14f * noise(u, v, 4 * nu, 4 * nv, seed + 2u);
}

static float smooth(float a, float b, float x)
{
    const float t = SDL_clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static float frac(float x)
{
    return x - SDL_floorf(x);
}

static Uint8 byte(float x)
{
    return (Uint8)SDL_clamp(x * 255.0f + 0.5f, 0.0f, 255.0f);
}

/* A lean (-1 .. 1) as a relief byte: 128 is none. */
static Uint8 lean(float x)
{
    return (Uint8)SDL_clamp(128.0f + 127.0f * x + 0.5f, 1.0f, 255.0f);
}

/* One texel of a material: colour (r, g, b), its height (for the relief, 0 .. 1) and its shine (0 .. 1). */
typedef struct Texel {
    float r, g, b, height, shine;
} Texel;

/* SPRUCE: the grain runs along u. Each repeat holds RINGS years; a year is a wide pale EARLY band and a narrow dark
 * LATE line, whose line wanders a little across the plank (a ring is never quite straight) and whose fibres streak
 * along it. Lacquered: an even, fairly sharp shine. */
static Texel spruce(float u, float v)
{
    enum { RINGS = 34 };
    const float w = v + 0.004f * fbm(u, v, 2, 3, 11u) + 0.0012f * SDL_sinf(2.0f * SDL_PI_F * (2.0f * u + v));
    const float year = w * (float)RINGS, f = frac(year);
    /* Each year's late wood a little different: narrower or wider, darker or paler. */
    const Uint32 ring = (Uint32)(((int)SDL_floorf(year) % RINGS + RINGS) % RINGS);
    const float width = 0.10f + 0.10f * hash01(ring, 0u, 15u), depth = 0.55f + 0.45f * hash01(ring, 1u, 15u);
    const float late = depth * smooth(1.0f - 2.0f * width, 1.0f - width, f) * (1.0f - smooth(0.97f, 1.0f, f));
    const float fibre = 0.5f * noise(u, v, 6, 260, 12u) + 0.5f * noise(u, v, 12, 520, 13u);
    const float tint = 0.06f * fbm(u, v, 1, 2, 14u);
    Texel t;
    t.r = (0.87f + tint) * (1.0f - 0.22f * late) + 0.018f * fibre;
    t.g = (0.71f + tint) * (1.0f - 0.30f * late) + 0.016f * fibre;
    t.b = (0.48f + 0.6f * tint) * (1.0f - 0.42f * late) + 0.012f * fibre;
    t.height = 0.5f + 0.12f * late + 0.03f * fibre;   /* the late wood stands a hair proud of the softer early */
    t.shine = 0.5f;
    return t;
}

/* ROSEWOOD: dark brown, wide wavy streaks darker and redder along u, and open pores: small dark pits strung along the
 * grain. Oiled: a softer shine than the lacquer. */
static Texel rosewood(float u, float v)
{
    const float w = v + 0.045f * fbm(u, v, 2, 2, 21u);
    const float streak = 0.5f + 0.5f * fbm(0.0f, w, 1, 9, 22u) + 0.25f * noise(u, w, 3, 30, 23u);
    const float red = smooth(0.4f, 0.8f, 0.5f + 0.5f * fbm(u, w, 1, 5, 24u));
    const float fibre = noise(u, v, 8, 300, 25u);
    /* Pores: cells four times longer along the grain than across it, here and there one a pit. */
    const float pu = u * 160.0f, pv = v * 640.0f;
    const float pit = hash01((Uint32)pu % 160u, (Uint32)pv % 640u, 26u) < 0.05f ? 1.0f : 0.0f;
    const float dark = SDL_clamp(0.55f * streak, 0.0f, 0.8f);
    Texel t;
    t.r = (0.40f + 0.08f * red) * (1.0f - dark) + 0.015f * fibre;
    t.g = (0.21f + 0.01f * red) * (1.0f - dark) + 0.010f * fibre;
    t.b = (0.12f - 0.01f * red) * (1.0f - dark) + 0.008f * fibre;
    t.r *= 1.0f - 0.45f * pit;
    t.g *= 1.0f - 0.45f * pit;
    t.b *= 1.0f - 0.45f * pit;
    t.height = 0.5f + 0.06f * fibre - 0.4f * pit;
    t.shine = 0.45f - 0.3f * pit;
    return t;
}

/* A PAINTED BOARD: near black with a cool cast, an uneven haze of old chalk rubbed in, a fine grit; matt. */
static Texel board(float u, float v)
{
    const float haze = smooth(-0.2f, 0.8f, fbm(u, v, 3, 2, 31u));
    const float wipe = 0.5f + 0.5f * noise(u, v, 1, 24, 32u);   /* the cloth's strokes, along u */
    const float grit = noise(u, v, 128, 128, 33u);
    const float chalk = 0.035f * haze * wipe + 0.008f * grit;
    Texel t;
    t.r = 0.095f + chalk;
    t.g = 0.105f + chalk;
    t.b = 0.115f + chalk;
    t.height = 0.5f + 0.1f * grit;
    t.shine = 0.06f;
    return t;
}

/* OAK, a work top: honey brown, plain sawn, so its rings show as long, slowly wandering bands (a
 * wider pale early wood and a darker late wood), with the open PORES of the early wood strung along u as fine dark
 * dashes and here and there a pale, glossy ray fleck across them; a satin lacquer worn a little duller in patches. */
static Texel oak(float u, float v)
{
    enum { RINGS = 7 };
    const float w = v + 0.03f * fbm(u, v, 2, 1, 41u) + 0.008f * SDL_sinf(2.0f * SDL_PI_F * (u + 2.0f * v));
    const float year = w * (float)RINGS, f = frac(year);
    const float late = smooth(0.55f, 0.75f, f) * (1.0f - smooth(0.92f, 1.0f, f));
    /* The pores: cells long along the grain, a pit in a few, mostly in the early wood. */
    const float pu = u * 96.0f, pv = v * 900.0f;
    const float pit = hash01((Uint32)pu % 96u, (Uint32)pv % 900u, 42u) < 0.05f * (1.0f - late) + 0.01f ? 1.0f : 0.0f;
    /* The rays: short pale flecks across the grain, a few a repeat. */
    const float ru = u * 40.0f, rv = v * 70.0f;
    const float ray_cell = hash01((Uint32)ru % 40u, (Uint32)rv % 70u, 43u);
    const float ray = ray_cell < 0.06f ? smooth(0.5f, 0.15f, SDL_fabsf(frac(ru) - 0.5f)) * smooth(0.5f, 0.3f, SDL_fabsf(frac(rv) - 0.5f)) : 0.0f;
    const float fibre = noise(u, v, 10, 256, 44u);
    const float tint = 0.07f * fbm(u, v, 1, 3, 45u);
    const float worn = smooth(0.1f, 0.6f, fbm(u, v, 2, 2, 46u));
    Texel t;
    t.r = (0.30f + 0.6f * tint) * (1.0f - 0.2f * late) + 0.015f * fibre + 0.04f * ray;
    t.g = (0.19f + 0.4f * tint) * (1.0f - 0.24f * late) + 0.01f * fibre + 0.03f * ray;
    t.b = (0.10f + 0.2f * tint) * (1.0f - 0.3f * late) + 0.006f * fibre + 0.015f * ray;
    t.r *= 1.0f - 0.25f * pit;
    t.g *= 1.0f - 0.28f * pit;
    t.b *= 1.0f - 0.3f * pit;
    t.height = 0.5f + 0.05f * late + 0.025f * fibre - 0.15f * pit + 0.04f * ray;
    t.shine = (0.55f - 0.25f * worn) * (1.0f - 0.6f * pit) + 0.15f * ray;
    return t;
}

/* BRUSHED ALUMINIUM, anodised clear: a cool light grey, the brush's fine straight streaks along u (each a little
 * brighter or darker, some deeper), a faint cloud where the anodising took unevenly. Metal: its colour is what it
 * mirrors (materials3_load gives it a high shine). */
static Texel aluminium(float u, float v)
{
    const float streak = 0.55f * noise(u, v, 3, 256, 51u) + 0.3f * noise(u, v, 7, 512, 52u) + 0.15f * noise(u, v, 1, 90, 53u);
    const float cloud = 0.03f * fbm(u, v, 2, 2, 54u);
    const float deep = smooth(0.55f, 0.9f, noise(u, v, 2, 128, 55u));   /* a deeper scratch of the brush here and there */
    Texel t;
    const float grey = 0.76f + 0.05f * streak + cloud - 0.05f * deep;
    t.r = grey * 0.985f;
    t.g = grey * 0.995f;
    t.b = grey * 1.02f;
    t.height = 0.5f + 0.08f * streak - 0.12f * deep;
    t.shine = 0.82f + 0.08f * streak - 0.15f * deep;
    return t;
}

/* The distance (in the picture's units, wrapping round) from (u, v) to the nearest of the short straight SCRATCHES
 * strewn over a 'cells' x 'cells' lattice ('per' a cell, each in a direction of its own, 'len' long); 1 when none
 * is near. */
static float scratch_distance(float u, float v, int cells, int per, float len, Uint32 seed)
{
    const float x = u * (float)cells, y = v * (float)cells;
    const int cx = (int)SDL_floorf(x), cy = (int)SDL_floorf(y);
    float best = 1.0f;
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            const int gx = cx + dx, gy = cy + dy;
            const Uint32 wx = (Uint32)(((gx % cells) + cells) % cells), wy = (Uint32)(((gy % cells) + cells) % cells);
            for (int s = 0; s < per; s++) {
                const Uint32 k = seed + 7u * (Uint32)s;
                const float ox = (float)gx + hash01(wx, wy, k), oy = (float)gy + hash01(wx, wy, k + 1u);
                const float angle = 2.0f * SDL_PI_F * hash01(wx, wy, k + 2u), half = 0.5f * len * (0.4f + hash01(wx, wy, k + 3u));
                const float ex = SDL_cosf(angle), ey = SDL_sinf(angle);
                const float px = x - ox, py = y - oy;
                const float along = SDL_clamp(px * ex + py * ey, -half, half);
                const float qx = px - along * ex, qy = py - along * ey;
                best = SDL_min(best, SDL_sqrtf(qx * qx + qy * qy) / (float)cells);
            }
        }
    }
    return best;
}

/* MACHINED STEEL: a mid grey with a faint blue, the lathe's or the grinder's fine marks along u, a haze of handling,
 * and FINE SCRATCHES every way, each a hair darker and duller: the highlights break up on them as on a real part. */
static Texel steel(float u, float v)
{
    const float marks = 0.6f * noise(u, v, 2, 256, 61u) + 0.4f * noise(u, v, 5, 512, 62u);
    const float haze = smooth(0.0f, 0.7f, fbm(u, v, 3, 3, 63u));
    const float d = scratch_distance(u, v, 14, 3, 0.9f, 64u);
    const float scratch = 1.0f - smooth(0.0005f, 0.0022f, d);
    Texel t;
    const float grey = 0.60f + 0.035f * marks - 0.025f * scratch - 0.02f * haze;
    t.r = grey * 0.98f;
    t.g = grey * 0.995f;
    t.b = grey * 1.03f;
    t.height = 0.5f + 0.05f * marks - 0.12f * scratch;
    t.shine = 0.9f - 0.2f * scratch - 0.2f * haze + 0.04f * marks;
    return t;
}

/* PAINTED METAL, satin enamel: near white (the paint's colour is the face's: material3_tinted), the fine
 * ORANGE PEEL of a sprayed coat in the relief, a slight unevenness of tone, and a few small chips and scuffs where
 * the grey primer shows. */
static Texel enamel(float u, float v)
{
    const float peel = 0.6f * noise(u, v, 90, 90, 71u) + 0.4f * noise(u, v, 180, 180, 72u);
    const float tone = 0.035f * fbm(u, v, 2, 2, 73u);
    const float chip = smooth(0.82f, 0.9f, 0.5f + 0.5f * fbm(u, v, 9, 9, 74u)) * smooth(0.6f, 0.75f, 0.5f + 0.5f * noise(u, v, 3, 3, 75u));
    const float scuff = 1.0f - smooth(0.0004f, 0.0016f, scratch_distance(u, v, 6, 1, 0.5f, 76u));
    Texel t;
    const float paint = 0.93f + tone - 0.05f * scuff;
    t.r = paint * (1.0f - chip) + 0.38f * chip;
    t.g = paint * (1.0f - chip) + 0.39f * chip;
    t.b = paint * (1.0f - chip) + 0.40f * chip;
    t.height = 0.5f + 0.06f * peel - 0.2f * chip - 0.1f * scuff;
    t.shine = 0.6f - 0.45f * chip - 0.25f * scuff + 0.05f * peel;
    return t;
}

/* RUBBER: near black, matt, a fine grain from the mould and a faint bloom of grey. */
static Texel rubber(float u, float v)
{
    const float grain = noise(u, v, 160, 160, 81u);
    const float bloom = 0.02f * smooth(-0.2f, 0.8f, fbm(u, v, 3, 3, 82u));
    Texel t;
    t.r = 0.045f + bloom + 0.006f * grain;
    t.g = 0.045f + bloom + 0.006f * grain;
    t.b = 0.05f + bloom + 0.006f * grain;
    t.height = 0.5f + 0.12f * grain;
    t.shine = 0.12f + 0.04f * grain;
    return t;
}

/* KNURLED STEEL, a knob's grip: the diamond pattern two crossed sets of fine grooves cut at 45 degrees make (whole
 * numbers of turns across the picture, so it repeats), bright on the diamonds' tops, dark in the grooves. */
static Texel knurl(float u, float v)
{
    enum { PITCH = 48 };
    const float a = SDL_fabsf(frac((u + v) * (float)PITCH) - 0.5f), b = SDL_fabsf(frac((u - v) * (float)PITCH) - 0.5f);
    const float top = smooth(0.05f, 0.35f, SDL_min(a, b));   /* 0 in a groove, 1 on a diamond's top */
    const float marks = noise(u, v, 4, 256, 91u);
    Texel t;
    const float grey = 0.36f + 0.26f * top + 0.02f * marks;
    t.r = grey * 0.98f;
    t.g = grey;
    t.b = grey * 1.03f;
    t.height = 0.5f + 0.35f * top;
    t.shine = 0.45f + 0.45f * top;
    return t;
}

/* GLASS SEEN EDGE ON: the green of iron in soda-lime glass, deeper towards the middle of the thickness, smooth and
 * glossy, with the faint ripples of a cut and ground edge. */
static Texel glass_edge(float u, float v)
{
    const float ground = noise(u, v, 2, 120, 101u);
    Texel t;
    t.r = 0.30f + 0.03f * ground;
    t.g = 0.52f + 0.03f * ground;
    t.b = 0.46f + 0.03f * ground;
    t.height = 0.5f + 0.04f * ground;
    t.shine = 0.95f;
    return t;
}

static Texel texel(int which, float u, float v)
{
    switch (which) {
    case MATERIAL3_SPRUCE:    return spruce(u, v);
    case MATERIAL3_ROSEWOOD:  return rosewood(u, v);
    case MATERIAL3_BOARD:     return board(u, v);
    case MATERIAL3_OAK:       return oak(u, v);
    case MATERIAL3_ALUMINIUM: return aluminium(u, v);
    case MATERIAL3_STEEL:     return steel(u, v);
    case MATERIAL3_ENAMEL:    return enamel(u, v);
    case MATERIAL3_RUBBER:    return rubber(u, v);
    case MATERIAL3_KNURL:     return knurl(u, v);
    default:              return glass_edge(u, v);
    }
}

bool material3_bake(int which, Uint32 size, Uint8 *colour, Uint8 *surface)
{
    if (which < 1 || which > MATERIAL3_COUNT || size < 4 || colour == NULL || surface == NULL) return false;
    float *height = SDL_malloc(sizeof(float) * size * size);
    if (height == NULL) return false;
    const float step = 1.0f / (float)size;
    for (Uint32 y = 0; y < size; y++) {
        for (Uint32 x = 0; x < size; x++) {
            const Texel t = texel(which, (float)x * step, (float)y * step);
            Uint8 *c = colour + 4u * (y * size + x), *s = surface + 4u * (y * size + x);
            c[0] = byte(t.r);
            c[1] = byte(t.g);
            c[2] = byte(t.b);
            c[3] = 255;
            s[2] = byte(t.shine);
            s[3] = 0;
            height[y * size + x] = t.height;
        }
    }
    /* The relief from the height's slopes, read one texel either way (wrapping round): the lean along u and v. */
    for (Uint32 y = 0; y < size; y++) {
        for (Uint32 x = 0; x < size; x++) {
            const Uint32 xr = (x + 1u) % size, xl = (x + size - 1u) % size, yd = (y + 1u) % size, yu = (y + size - 1u) % size;
            Uint8 *s = surface + 4u * (y * size + x);
            s[0] = lean(-2.0f * (height[y * size + xr] - height[y * size + xl]));
            s[1] = lean(-2.0f * (height[yd * size + x] - height[yu * size + x]));
        }
    }
    SDL_free(height);
    return true;
}

/* One material's pictures, baked on a thread of its own (materials3_load). */
typedef struct BakeJob {
    int    which;
    Uint32 size;
    Uint8 *colour, *surface;   /* BORROWED: the load's memory */
} BakeJob;

static int bake_job(void *data)
{
    const BakeJob *job = data;
    return material3_bake(job->which, job->size, job->colour, job->surface) ? 0 : 1;
}

void materials3_load(Depth3 *d)
{
    if (d == NULL || d->gpu == NULL) return;
    const Uint32 size = MATERIAL3_SIZE, bytes = size * size * 4u;
    Uint8 *mem = SDL_malloc((size_t)bytes * 2u * MATERIAL3_COUNT);
    if (mem == NULL) return;
    /* The pictures, each material on a thread of its own (all of them in about one material's time); one that
     * gets no thread is baked here. */
    const Uint64 start = SDL_GetTicksNS();
    BakeJob jobs[MATERIAL3_COUNT];
    SDL_Thread *threads[MATERIAL3_COUNT];
    for (int i = 0; i < MATERIAL3_COUNT; i++) {
        Uint8 *colour = mem + (size_t)bytes * 2u * (size_t)i;
        jobs[i] = (BakeJob){ .which = i + 1, .size = size, .colour = colour, .surface = colour + bytes };
        threads[i] = SDL_CreateThread(bake_job, "material3", &jobs[i]);
        if (threads[i] == NULL) (void)bake_job(&jobs[i]);
    }
    for (int i = 0; i < MATERIAL3_COUNT; i++) {
        if (threads[i] != NULL) SDL_WaitThread(threads[i], NULL);
    }
    SDL_Log("material3: %d materials made in %.0f ms", MATERIAL3_COUNT, (double)(SDL_GetTicksNS() - start) / 1e6);
    Depth3MaterialPixels pixels[MATERIAL3_COUNT];
    Depth3SurfaceSource src[MATERIAL3_COUNT];
    depth3_surface_sources_default(src, MATERIAL3_COUNT);
    /* World units one repeat covers; how sharp the mirror is; the relief's strength; how much of a full-shine texel
     * is a mirror (wood and paint a little, metal nearly all: its colour is what it mirrors). By material, in order:
     * spruce, rosewood, board, oak, aluminium, steel, enamel, rubber, knurl, glass edge. */
    static const float TILE[MATERIAL3_COUNT] = { 2.0f, 1.5f, 3.0f, 4.0f, 1.5f, 1.2f, 1.5f, 0.8f, 0.3f, 0.5f };
    static const float GLOSS[MATERIAL3_COUNT] = { 0.75f, 0.6f, 0.2f, 0.62f, 0.62f, 0.8f, 0.55f, 0.15f, 0.6f, 0.95f };
    static const float RELIEF[MATERIAL3_COUNT] = { 0.35f, 0.8f, 0.5f, 0.6f, 0.5f, 0.7f, 0.6f, 0.6f, 1.6f, 0.3f };
    static const float SHINE[MATERIAL3_COUNT] = { 0.35f, 0.35f, 0.35f, 0.12f, 0.45f, 0.6f, 0.3f, 0.15f, 0.6f, 0.8f };
    for (int i = 0; i < MATERIAL3_COUNT; i++) {
        Uint8 *colour = mem + (size_t)bytes * 2u * (size_t)i, *surface = colour + bytes;
        pixels[i] = (Depth3MaterialPixels){ .size = size, .colour = colour, .surface = surface };
        src[i].pixels = &pixels[i];
        src[i].look.tile = TILE[i];
        src[i].look.gloss = GLOSS[i];
        src[i].look.relief = RELIEF[i];
        src[i].look.shine = SHINE[i];
    }
    (void)depth3_load_surfaces(d, src, MATERIAL3_COUNT, size);
    SDL_free(mem);
}

Paint material3_tinted(Depth3 *d, int which, Color tint)
{
    if (depth3_surface_usable(d, which)) depth3_set_surface(d, which);
    return (Paint){ tint, 0.0f };
}

Paint material3_begin(Depth3 *d, int which, Color plain)
{
    if (depth3_surface_usable(d, which)) {
        depth3_set_surface(d, which);
        return (Paint){ { 1, 1, 1, 1 }, 0.0f };
    }
    return (Paint){ plain, 0.0f };
}

void material3_end(Depth3 *d)
{
    depth3_set_surface(d, 0);
}
