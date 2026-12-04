/* =============================================================================
 * physics/landgen.c: generated land, chunk by chunk (see landgen.h)
 * ============================================================================= */

#include "physics/landgen.h"

#include "core/rng.h"

/* The stretches at each end of a chunk that are always left flat, so that
 * chunks join and a feature's ramp never spills into its neighbour. */
enum { EDGE = 4 };

long land_chunk_at(const Ground *g, float x)
{
    if (!(g->spacing > 0.0f)) return 0;   /* no spacing (a Ground never set up): no chunks to tell apart, and no dividing by 0 */
    return (long)SDL_floorf(x / (g->spacing * (float)LAND_CHUNK));   /* floor, not a cast: -0.5 is in chunk -1, not 0 */
}

/* The chunk's own random numbers: seeded from the world's seed and the
 * chunk's number, so they depend on nothing else. */
static Rng chunk_rng(const LandRules *rules, long chunk)
{
    Rng rng;
    rng_seed(&rng, rules->seed ^ ((Uint64)chunk * 0x9E3779B97F4A7C15ull), 7u);
    return rng;   /* returned BY VALUE: a small struct, copied to the caller */
}

/* Picks the chunk's feature by the rules' weights. Always the FIRST thing
 * drawn from the chunk's random numbers, so land_chunk_feature and
 * land_chunk agree. */
static LandFeature pick_feature(const LandRules *rules, long chunk, Rng *rng)
{
    const float total = rules->flat_weight + rules->hill_weight + rules->plateau_weight + rules->pool_weight;
    const float roll = rng_float01(rng) * total;
    const bool bridged = rng_float01(rng) < rules->bridge_chance;
    if (chunk <= 0 || total <= 0.0f) return LAND_FLAT;   /* the start of the world is flat */
    /* Lay the weights end to end along a line 'total' long and see which
     * one the roll lands in: a longer piece is landed in more often. */
    const float flat_end = rules->flat_weight, hill_end = flat_end + rules->hill_weight, plateau_end = hill_end + rules->plateau_weight;
    if (roll < flat_end) return LAND_FLAT;
    if (roll < hill_end) return LAND_HILL;
    if (roll < plateau_end) return LAND_PLATEAU;
    return bridged ? LAND_BRIDGED_POOL : LAND_POOL;
}

LandFeature land_chunk_feature(const LandRules *rules, long chunk)
{
    Rng rng = chunk_rng(rules, chunk);
    return pick_feature(rules, chunk, &rng);
}

/* Generates chunk 'chunk' into the window, if it is in it: first back to
 * flat land (ground_raise ADDS, so an old shape must not be left under the
 * new one), then its one feature somewhere in its middle. */
static void land_chunk(Ground *g, const LandRules *rules, long chunk)
{
    if (!(g->spacing > 0.0f)) return;   /* nothing can be laid out on a Ground with no spacing */
    const long first_chunk = land_chunk_at(g, g->origin + g->spacing * 0.5f);
    const long index = chunk - first_chunk;
    if (index < 0 || index >= LAND_WINDOW_CHUNKS) return;
    const int p0 = (int)index * LAND_CHUNK;
    for (int i = p0; i <= p0 + LAND_CHUNK; i++) g->y[i] = rules->base_y;
    for (int i = p0; i < p0 + LAND_CHUNK; i++) g->kind[i] = GROUND_LAND;
    g->water_y = rules->base_y + 30.0f;

    Rng rng = chunk_rng(rules, chunk);
    const LandFeature feature = pick_feature(rules, chunk, &rng);
    /* Whole stretches, so a feature's ends sit exactly on points. */
    const float s = g->spacing, x_start = g->origin + (float)p0 * s;
    const int inner = LAND_CHUNK - 2 * EDGE;                       /* stretches a feature may use */
    switch (feature) {
    case LAND_HILL: {
        const int ramp = 6, top = rng_range(&rng, 2, inner - 2 * ramp + 1);   /* a top of 2 or more stretches, ramps of 6 each side */
        const int from = EDGE + ramp + rng_range(&rng, 0, inner - 2 * ramp - top + 1);
        ground_raise(g, x_start + (float)from * s, x_start + (float)(from + top) * s,
                     rules->hill_height * rng_float_range(&rng, 0.4f, 1.0f), (float)ramp * s);
        break;
    }
    case LAND_PLATEAU: {
        const int ramp = 2, top = rng_range(&rng, 6, inner - 2 * ramp + 1);
        const int from = EDGE + ramp + rng_range(&rng, 0, inner - 2 * ramp - top + 1);
        ground_raise(g, x_start + (float)from * s, x_start + (float)(from + top) * s,
                     rules->plateau_height * rng_float_range(&rng, 0.5f, 1.0f), (float)ramp * s);
        break;
    }
    case LAND_POOL:
    case LAND_BRIDGED_POOL: {
        const int widest = SDL_clamp((int)(rules->gap_width / s), 2, inner);
        const int wide = rng_range(&rng, SDL_max(widest / 2, 2), widest + 1);
        const int from = EDGE + rng_range(&rng, 0, inner - wide + 1);
        /* By stretch number, not by world x: far along the world a float
         * cannot say exactly where a point is, so "does this x lie on that
         * point" has no sure answer; "stretches from..." always has. */
        ground_water_stretches(g, p0 + from, wide, rules->water_depth);
        if (feature == LAND_BRIDGED_POOL) ground_bridge_stretches(g, p0 + from, wide);
        break;
    }
    case LAND_FLAT:
    default:
        break;
    }
}

void land_fill(Ground *g, const LandRules *rules, long first_chunk)
{
    if (first_chunk < 0) first_chunk = 0;
    g->origin = (float)first_chunk * g->spacing * (float)LAND_CHUNK;
    for (long c = 0; c < LAND_WINDOW_CHUNKS; c++) land_chunk(g, rules, first_chunk + c);
}

bool land_follow(Ground *g, const LandRules *rules, float focus_x)
{
    const float chunk_w = g->spacing * (float)LAND_CHUNK;
    if (!(chunk_w > 0.0f)) return false;   /* no spacing: the window could never catch up with the focus (the loops below would not end) */
    bool moved = false;
    /* Keep the focus inside the middle chunks of the window: at least three
     * whole chunks of land on either side of it. */
    const float middle = (float)LAND_WINDOW_CHUNKS * 0.5f;   /* in chunks from the window's start */
    while (focus_x > g->origin + chunk_w * (middle + 1.0f)) {
        ground_shift(g, LAND_CHUNK);
        land_chunk(g, rules, land_chunk_at(g, g->origin + g->spacing * 0.5f) + LAND_WINDOW_CHUNKS - 1);   /* the chunk that came in at the right */
        moved = true;
    }
    while (focus_x < g->origin + chunk_w * (middle - 1.0f) && g->origin >= chunk_w * 0.5f) {
        ground_shift(g, -LAND_CHUNK);
        land_chunk(g, rules, land_chunk_at(g, g->origin + g->spacing * 0.5f));                              /* ...at the left */
        moved = true;
    }
    return moved;
}

LandRules land_rules_default(void)
{
    /* A compound literal with named fields; every field is named here. */
    return (LandRules){
        .seed = 1u, .base_y = 970.0f,
        .hill_height = 110.0f, .plateau_height = 150.0f, .gap_width = 200.0f, .water_depth = 300.0f,
        .flat_weight = 2.0f, .hill_weight = 3.0f, .plateau_weight = 2.0f, .pool_weight = 2.0f,
        .bridge_chance = 0.4f,
    };
}
