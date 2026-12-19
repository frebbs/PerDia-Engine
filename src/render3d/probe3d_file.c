/* =============================================================================
 * render3d/probe3d_file.c: a bake of the probes kept in a file beside its
 * level (see render3d/probe3d.h, "The file")
 *
 * THE LAYOUT, little-endian whatever the machine (SDL_WriteU32LE...), each
 * float written as its 32 bits:
 *     "PRB3"                          4 bytes: what the file is
 *     version                         u32: PROBE3_FORMAT_VERSION
 *     hash                            u64: probe3_hash of what the bake read
 *     grids, probes, layers           u32 each
 *     bias_share                      f32
 *     grids x 8 f32                   each grid's two rows (Probe3Grid)
 *     probes x 8 f32                  the free rows
 *     layers x probes x 12 f32        the light rows, layer by layer
 * and nothing after: a file of another length is damaged. A loader checks
 * the version before the hash (an older layout's hash means nothing) and
 * refuses a file whose hash is not the one asked for: STALE, the level or
 * the settings changed since it was baked.
 *
 * Ownership: the block read is the caller's (probe3_free); the stream is
 * opened and closed inside each call.
 * ============================================================================= */
#include "render3d/probe3d_internal.h"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>

static const char MAGIC[4] = { 'P', 'R', 'B', '3' };
enum { HEADER_BYTES = 4 + 4 + 8 + 4 * 3 + 4 };

static bool write_floats(SDL_IOStream *io, const float *f, size_t n)
{
    bool ok = true;
    for (size_t i = 0; i < n && ok; i++) {
        Uint32 bits;
        SDL_memcpy(&bits, &f[i], sizeof bits);
        ok = SDL_WriteU32LE(io, bits);
    }
    return ok;
}

static bool read_floats(SDL_IOStream *io, float *f, size_t n)
{
    bool ok = true;
    for (size_t i = 0; i < n && ok; i++) {
        Uint32 bits = 0;
        ok = SDL_ReadU32LE(io, &bits);
        SDL_memcpy(&f[i], &bits, sizeof bits);
    }
    return ok;
}

bool probe3_save(const Probe3Block *b, const char *path)
{
    if (b->probe_count <= 0 || b->free == NULL || b->light == NULL) return false;
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    if (io == NULL) return false;
    const size_t n = (size_t)b->probe_count;
    bool ok = SDL_WriteIO(io, MAGIC, sizeof MAGIC) == sizeof MAGIC && SDL_WriteU32LE(io, (Uint32)PROBE3_FORMAT_VERSION) &&
              SDL_WriteU64LE(io, b->hash) && SDL_WriteU32LE(io, (Uint32)b->grid_count) &&
              SDL_WriteU32LE(io, (Uint32)b->probe_count) && SDL_WriteU32LE(io, (Uint32)b->layer_count) &&
              write_floats(io, &b->bias_share, 1);
    ok = ok && write_floats(io, (const float *)b->grids, 8u * (size_t)b->grid_count);
    ok = ok && write_floats(io, b->free, PROBE3_FREE_FLOATS * n);
    ok = ok && write_floats(io, b->light, PROBE3_LIGHT_FLOATS * n * (size_t)b->layer_count);
    return SDL_CloseIO(io) && ok;
}

/* Do the grids read hold exactly 'probes' probes, each grid after the one before? */
static bool grids_fit(const Probe3Block *b)
{
    double total = 0.0;
    for (int g = 0; g < b->grid_count; g++) {
        const Probe3Grid *gr = &b->grids[g];
        if (!(gr->spacing > 0.0f) || !(gr->nx >= 1.0f) || !(gr->ny >= 1.0f) || !(gr->nz >= 1.0f)) return false;
        if ((double)gr->first != total) return false;
        total += (double)gr->nx * gr->ny * gr->nz;
    }
    return total == (double)b->probe_count;
}

/* The header into '*out' (counts, hash): the reason it is refused, or PROBE3_LOADED. */
static Probe3Load read_header(SDL_IOStream *io, Probe3Block *out, Uint64 want_hash)
{
    char magic[4] = { 0 };
    Uint32 version = 0, grids = 0, probes = 0, layers = 0;
    Uint64 hash = 0;
    if (SDL_ReadIO(io, magic, sizeof magic) != sizeof magic || SDL_memcmp(magic, MAGIC, sizeof magic) != 0) return PROBE3_DAMAGED;
    if (!SDL_ReadU32LE(io, &version)) return PROBE3_DAMAGED;
    if (version != (Uint32)PROBE3_FORMAT_VERSION) return PROBE3_OLD;
    if (!SDL_ReadU64LE(io, &hash) || !SDL_ReadU32LE(io, &grids) || !SDL_ReadU32LE(io, &probes) || !SDL_ReadU32LE(io, &layers) ||
        !read_floats(io, &out->bias_share, 1)) {
        return PROBE3_DAMAGED;
    }
    if (hash != want_hash) return PROBE3_STALE;
    if (grids < 1 || grids > PROBE3_MAX_GRIDS || probes < 1 || probes > PROBE3_MAX_PROBES || layers < 1 ||
        layers > PROBE3_MAX_LAYERS) {
        return PROBE3_DAMAGED;
    }
    out->hash = hash;
    out->grid_count = (int)grids;
    out->probe_count = (int)probes;
    out->layer_count = (int)layers;
    return PROBE3_LOADED;
}

Probe3Load probe3_load(Probe3Block *out, const char *path, Uint64 want_hash)
{
    SDL_zerop(out);
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (io == NULL) return PROBE3_MISSING;
    Probe3Load result = read_header(io, out, want_hash);
    if (result == PROBE3_LOADED) {
        const size_t n = (size_t)out->probe_count, layers = (size_t)out->layer_count;
        const Sint64 expect = (Sint64)HEADER_BYTES + (Sint64)sizeof(float) *
                              (Sint64)(8u * (size_t)out->grid_count + PROBE3_FREE_FLOATS * n + PROBE3_LIGHT_FLOATS * n * layers);
        out->free = SDL_malloc(sizeof(float) * PROBE3_FREE_FLOATS * n);
        out->light = SDL_malloc(sizeof(float) * PROBE3_LIGHT_FLOATS * n * layers);
        const bool ok = SDL_GetIOSize(io) == expect && out->free != NULL && out->light != NULL &&
                        read_floats(io, (float *)out->grids, 8u * (size_t)out->grid_count) && grids_fit(out) &&
                        read_floats(io, out->free, PROBE3_FREE_FLOATS * n) &&
                        read_floats(io, out->light, PROBE3_LIGHT_FLOATS * n * layers);
        if (!ok) result = PROBE3_DAMAGED;
    }
    SDL_CloseIO(io);
    if (result != PROBE3_LOADED) probe3_free(out);
    return result;
}
