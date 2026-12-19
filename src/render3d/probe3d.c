/* =============================================================================
 * render3d/probe3d.c: the probes' settings, their hash, the block's own
 * operations, the mix of the layers and the CPU reader (see
 * render3d/probe3d.h)
 *
 * The bake itself is probe3d_bake.c, the level as rows probe3d_scene.c, the
 * file probe3d_file.c, the sums shared with the shaders probe3d_sums.c.
 *
 * THE HASH: FNV-1a 64 (Fowler, Noll, Vo): start from a fixed 64-bit number;
 * for every byte, XOR it in and multiply by a fixed prime. Every field the
 * bake reads is fed in as its bits (a float's four bytes, an int's four),
 * one by one: never a whole struct, whose padding and unused array slots
 * (a Brush3's planes past plane_count) hold whatever was there.
 * ============================================================================= */
#include "render3d/probe3d_internal.h"

#define FNV_OFFSET 0xcbf29ce484222325ULL
#define FNV_PRIME 0x100000001b3ULL

void probe3_settings_default(Probe3Settings *s)
{
    *s = (Probe3Settings){ .spacing = 1.0f, .bounces = 3, .ray_sets = 2, .bias_share = 0.25f, .max_distance = 200.0f,
                           .seed = 1u };
}

bool probe3_settings_add_grid(Probe3Settings *s, Vec3 lo, Vec3 hi, float spacing)
{
    if (s->grid_count < 0 || s->grid_count >= PROBE3_MAX_GRIDS) return false;
    s->grids[s->grid_count++] = (Probe3GridBox){ lo, hi, spacing };
    return true;
}

int probe3_settings_add_areas(Probe3Settings *s, const Level3 *level, const char *name, float spacing)
{
    int added = 0;
    if (s->grid_count == 0 && level3_find_area(level, name, 0) >= 0) {
        (void)probe3_settings_add_grid(s, vec3(0, 0, 0), vec3(0, 0, 0), s->spacing);   /* the level's own grid first */
    }
    for (int i = level3_find_area(level, name, 0); i >= 0; i = level3_find_area(level, name, i + 1)) {
        if (!probe3_settings_add_grid(s, level->areas[i].lo, level->areas[i].hi, spacing)) break;
        added++;
    }
    return added;
}

Probe3Lamp probe3_lamp(const Depth3Lamp *lamp, int layer)
{
    Probe3Lamp out = { .pos = lamp->light.pos, .radius = lamp->light.radius, .color = lamp->light.color,
                       .dir = vec3(0.0f, -1.0f, 0.0f), .cos_inner = -1.5f, .cos_outer = -2.0f, .layer = layer };
    /* The lit pass's rule (depth3d_lights.c): a spot has an outer angle between 0 and pi. */
    if (lamp->cone_outer > 0.0f && lamp->cone_outer < SDL_PI_F) {
        out.dir = vec3_normalise(lamp->dir, vec3(0.0f, -1.0f, 0.0f));
        out.cos_outer = SDL_cosf(lamp->cone_outer);
        out.cos_inner = SDL_max(SDL_cosf(SDL_clamp(lamp->cone_inner, 0.0f, lamp->cone_outer)), out.cos_outer + 1e-4f);
    }
    return out;
}

/* ---- The hash ------------------------------------------------------------------- */

static Uint64 mix_bytes(Uint64 h, const void *p, size_t n)
{
    const unsigned char *b = p;
    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= FNV_PRIME;
    }
    return h;
}

static Uint64 mix_u32(Uint64 h, Uint32 v)
{
    const unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    return mix_bytes(h, b, 4);
}

static Uint64 mix_f(Uint64 h, float f)
{
    Uint32 bits;
    SDL_memcpy(&bits, &f, sizeof bits);   /* a float's bits, whatever they mean */
    return mix_u32(h, bits);
}

static Uint64 mix_v3(Uint64 h, Vec3 v)
{
    return mix_f(mix_f(mix_f(h, v.x), v.y), v.z);
}

static Uint64 mix_rgb(Uint64 h, Color c)
{
    return mix_f(mix_f(mix_f(h, c.r), c.g), c.b);
}

static Uint64 hash_brushes(Uint64 h, const Probe3Level *l)
{
    h = mix_u32(h, (Uint32)l->brush_count);
    for (int i = 0; i < l->brush_count; i++) {
        const Brush3 *b = &l->brushes[i];
        h = mix_u32(h, (Uint32)b->plane_count);
        h = mix_u32(h, (Uint32)b->material);
        for (int k = 0; k < b->plane_count && k < BRUSH3_MAX_PLANES; k++) h = mix_f(mix_v3(h, b->planes[k].normal), b->planes[k].dist);
        h = mix_v3(mix_v3(h, b->mins), b->maxs);
        if (l->surfaces != NULL) h = mix_u32(mix_u32(mix_u32(h, (Uint32)l->surfaces[i].side), (Uint32)l->surfaces[i].top), (Uint32)l->surfaces[i].bottom);
    }
    return h;
}

static Uint64 hash_light(Uint64 h, const Probe3Level *l)
{
    const int materials = l->materials != NULL ? l->material_count : 0;
    h = mix_u32(h, (Uint32)materials);
    for (int i = 0; i < materials; i++) {
        h = mix_u32(mix_rgb(mix_rgb(h, l->materials[i].albedo), l->materials[i].glow), l->materials[i].open ? 1u : 0u);
    }
    const int lamps = l->lamps != NULL ? l->lamp_count : 0;
    h = mix_u32(h, (Uint32)lamps);
    for (int i = 0; i < lamps; i++) {
        const Probe3Lamp *p = &l->lamps[i];
        h = mix_f(mix_rgb(mix_f(mix_v3(h, p->pos), p->radius), p->color), p->cos_inner);
        h = mix_u32(mix_f(mix_v3(h, p->dir), p->cos_outer), (Uint32)p->layer);
    }
    h = mix_rgb(mix_v3(h, l->sun_dir), l->sun);
    return mix_rgb(mix_rgb(h, l->sky_ambient), l->sky_up);
}

Uint64 probe3_hash(const Probe3Level *level, const Probe3Settings *s)
{
    Uint64 h = mix_u32(FNV_OFFSET, (Uint32)PROBE3_FORMAT_VERSION);
    h = mix_f(mix_u32(mix_u32(h, (Uint32)s->bounces), (Uint32)s->ray_sets), s->spacing);
    h = mix_u32(mix_f(mix_f(h, s->bias_share), s->max_distance), s->seed);
    h = mix_u32(h, (Uint32)s->grid_count);
    for (int g = 0; g < s->grid_count && g < PROBE3_MAX_GRIDS; g++) h = mix_f(mix_v3(mix_v3(h, s->grids[g].lo), s->grids[g].hi), s->grids[g].spacing);
    return hash_light(hash_brushes(h, level), level);
}

/* ---- The block ---------------------------------------------------------------- */

void probe3_free(Probe3Block *b)
{
    SDL_free(b->free);
    SDL_free(b->light);
    SDL_zerop(b);
}

bool probe3_copy(Probe3Block *dst, const Probe3Block *src)
{
    *dst = *src;
    dst->free = NULL;
    dst->light = NULL;
    const size_t free_bytes = sizeof(float) * PROBE3_FREE_FLOATS * (size_t)src->probe_count;
    const size_t light_bytes = sizeof(float) * PROBE3_LIGHT_FLOATS * (size_t)src->probe_count * (size_t)src->layer_count;
    if (src->free == NULL || src->light == NULL) return true;   /* an empty block */
    dst->free = SDL_malloc(free_bytes);
    dst->light = SDL_malloc(light_bytes);
    if (dst->free == NULL || dst->light == NULL) {
        probe3_free(dst);
        return false;
    }
    SDL_memcpy(dst->free, src->free, free_bytes);
    SDL_memcpy(dst->light, src->light, light_bytes);
    return true;
}

size_t probe3_mix_floats(const Probe3Block *b)
{
    return (size_t)b->probe_count * PROBE3_LIGHT_FLOATS;
}

void probe3_mix(const Probe3Block *b, const Color *weights, float *out)
{
    const size_t n = probe3_mix_floats(b);
    SDL_memset(out, 0, n * sizeof(float));
    for (int layer = 0; layer < b->layer_count; layer++) {
        const Color w = weights[layer];
        if (w.r == 0.0f && w.g == 0.0f && w.b == 0.0f) continue;
        const float *src = b->light + (size_t)layer * n;
        for (size_t i = 0; i < n; i += PROBE3_LIGHT_FLOATS) {   /* rows R, G, B of one probe */
            for (int k = 0; k < 4; k++) {
                out[i + (size_t)k] += w.r * src[i + (size_t)k];
                out[i + 4u + (size_t)k] += w.g * src[i + 4u + (size_t)k];
                out[i + 8u + (size_t)k] += w.b * src[i + 8u + (size_t)k];
            }
        }
    }
}

PR3Ctx probe3_ctx(const Probe3Block *b, const float *light)
{
    return (PR3Ctx){ .light = light, .free = b->free, .grids = (const float *)b->grids };
}

bool probe3_light_at(const Probe3Block *b, const float *light, Vec3 point, Vec3 normal, Color *out)
{
    if (b->probe_count <= 0 || light == NULL || b->free == NULL) return false;
    const PR3Ctx ctx = probe3_ctx(b, light);
    const PR3Vec4 r = pr3_read(&ctx, b->grid_count, (PR3Vec3){ point.x, point.y, point.z },
                               (PR3Vec3){ normal.x, normal.y, normal.z }, b->bias_share);
    if (r.w == 0.0f) return false;   /* no grid holds the point */
    *out = r.w > 0.0f ? (Color){ r.x, r.y, r.z, 1.0f } : (Color){ 0.0f, 0.0f, 0.0f, 1.0f };   /* held, no corner: black */
    return true;
}

Color probe3_lit_at(const Probe3Block *b, const float *light, Vec3 point, Vec3 normal, Color fallback, float strength, float *share)
{
    if (share != NULL) *share = 0.0f;
    if (b->probe_count <= 0 || light == NULL || b->free == NULL) return fallback;
    const PR3Ctx ctx = probe3_ctx(b, light);
    const PR3Vec4 r = pr3_lit(&ctx, b->grid_count, (PR3Vec3){ point.x, point.y, point.z }, (PR3Vec3){ normal.x, normal.y, normal.z },
                              b->bias_share, (PR3Vec3){ fallback.r, fallback.g, fallback.b }, strength);
    if (share != NULL) *share = r.w;
    return (Color){ r.x, r.y, r.z, fallback.a };
}

bool probe3_probe(const Probe3Block *b, int probe, Vec3 *pos, bool *valid)
{
    if (probe < 0 || probe >= b->probe_count) return false;
    *pos = probe3_grid_place(b->grids, b->grid_count, probe);
    *valid = b->free[(size_t)probe * PROBE3_FREE_FLOATS + 3u] > 0.5f;
    return true;
}

Color probe3_probe_light(const float *light, int probe, Vec3 normal)
{
    const float *r = light + (size_t)probe * PROBE3_LIGHT_FLOATS;
    const PR3Vec3 n = { normal.x, normal.y, normal.z };
    return (Color){ pr3_eval((PR3Vec4){ r[0], r[1], r[2], r[3] }, n), pr3_eval((PR3Vec4){ r[4], r[5], r[6], r[7] }, n),
                    pr3_eval((PR3Vec4){ r[8], r[9], r[10], r[11] }, n), 1.0f };
}

float probe3_probe_spacing(const Probe3Block *b, int probe)
{
    for (int g = b->grid_count - 1; g >= 0; g--) {
        if ((float)probe >= b->grids[g].first) return b->grids[g].spacing;
    }
    return 1.0f;
}

/* ---- Two bakes compared ---------------------------------------------------------- */

/* The brightest a of any channel of probe 'p' in 'light'. */
static float probe_a(const float *light, int p)
{
    const float *r = light + (size_t)p * PROBE3_LIGHT_FLOATS;
    return SDL_max(SDL_max(r[3], r[7]), r[11]);
}

Probe3Compare probe3_compare(const Probe3Block *a, const Probe3Block *b, float tolerance)
{
    Probe3Compare out = { 0 };
    if (a->probe_count != b->probe_count || a->layer_count != b->layer_count || a->probe_count <= 0) return out;
    const size_t n = probe3_mix_floats(a);
    int within = 0;
    for (int layer = 0; layer < a->layer_count; layer++) {
        const float *la = a->light + (size_t)layer * n, *lb = b->light + (size_t)layer * n;
        float top = 0.0f;
        for (int p = 0; p < a->probe_count; p++) top = SDL_max(top, probe_a(la, p));
        for (int p = 0; p < a->probe_count; p++) {
            const float scale = SDL_max(SDL_max(probe_a(la, p), probe_a(lb, p)), SDL_max(top * 0.01f, 1e-6f));
            float diff = 0.0f;
            for (int k = 0; k < PROBE3_LIGHT_FLOATS; k++) {
                const size_t i = (size_t)p * PROBE3_LIGHT_FLOATS + (size_t)k;
                diff = SDL_max(diff, SDL_fabsf(la[i] - lb[i]) / scale);
            }
            out.worst = SDL_max(out.worst, diff);
            within += diff <= tolerance ? 1 : 0;
            out.compared++;
        }
    }
    out.within = (float)within / (float)out.compared;
    return out;
}
