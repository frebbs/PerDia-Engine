/* =============================================================================
 * render3d/depth3d_surface.c: textured surfaces for level geometry (see
 * depth3d_surface.h)
 *
 * THREE PARTS:
 *   1. THE CODE AND THE COORDINATES, pure arithmetic: which surface a
 *      vertex's material code names, where in the pictures a world point is
 *      read, and the frame its relief is turned by. The shader
 *      (engine_depth3d.frag: surface_material) does the same per pixel; the
 *      functions here are its arithmetic in C, so tests can check it and a
 *      game can ask where a picture's edge falls on a wall.
 *   2. PACKING: up to four decoded pictures (or two in memory) into level 0
 *      of a surface's two layers, scaled to the layers' size.
 *   3. THE SET the pass keeps (struct Depth3SurfaceSet, private: depth3d.h
 *      only names it): the two array textures, which layers hold pictures,
 *      each surface's look, and the uniform block 'Surfaces' made from them
 *      whenever one changes, so binding it each frame is one copy.
 *
 * MEMORY. The set is allocated once by depth3_init (about 1.5 kB) and freed
 * by depth3_shutdown. depth3_load_surfaces allocates both arrays' texels
 * with their mipmaps (10.7 bytes a texel of a layer) and frees them before
 * it returns; the GPU has its own copy by then.
 * ============================================================================= */
#include "render3d/depth3d_surface.h"
#include "render/texture_array.h"       /* the array textures, their mipmaps */
#include "render3d/depth3d_internal.h"  /* the hooks depth3d.c calls */
#include "render3d/depth3d_surface_internal.h"   /* Depth3SurfaceLoad: the pictures made ready on worker threads */

#include <stddef.h>   /* offsetof */

/* The block 'Surfaces' (set 3, binding 1) of engine_depth3d.frag, member
 * for member (std140: every member a vec4; render3d/depth3d_internal.h
 * says why it is checked when the code compiles). */
typedef struct Depth3SurfaceUniforms {
    float place[DEPTH3_MAX_SURFACES][4];      /* a surface: x repeats a metre (<= 0: not loaded), y relief, z shine, w gloss */
    float glow[DEPTH3_MAX_SURFACES / 4][4];   /* the glow of surface 1, 2..., four to a row */
} Depth3SurfaceUniforms;
_Static_assert(sizeof(Depth3SurfaceUniforms) == 640, "engine_depth3d.frag, block Surfaces: 640 bytes");
_Static_assert(offsetof(Depth3SurfaceUniforms, glow) == 512, "engine_depth3d.frag, block Surfaces: surface_glow");

/* The pass's surfaces. */
struct Depth3SurfaceSet {
    TextureArray          colour;    /* OWNED: a layer a surface (1 x 1 and white until some are loaded) */
    TextureArray          surface;   /* OWNED: the same layers' lean, shine and glow (flat until then) */
    Uint32                loaded;    /* bit i set: surface i + 1 has its pictures */
    Depth3SurfaceLook     look[DEPTH3_MAX_SURFACES];
    Depth3SurfaceUniforms uniforms;  /* made from the three above (refresh_uniforms) */
    Depth3SurfaceLoad    *pending;   /* OWNED: a load begun and not yet on the GPU (NULL: none) */
};

static const float DEFAULT_TILE = 2.0f;     /* metres a repeat when a look gives none */
static const float MAX_RELIEF   = 4.0f;
static const Uint8 FLAT_COLOUR[4]  = { 255, 255, 255, 255 };   /* no picture: the vertex's colour as it is */
static const Uint8 FLAT_SURFACE[4] = { 128, 128, 0, 0 };       /* no lean, no shine, no glow */

/* ---- 1. The code and the coordinates ---------------------------------------- */

float depth3_material_surface(float code, int surface)
{
    if (surface < 1 || surface > DEPTH3_MAX_SURFACES || code < 0.0f) return code;
    /* In doubles: a code is a whole number below 2^22, exact in either, and
     * floor of a double has no rounding to think about. */
    const double whole = SDL_floor((double)code + 0.5);
    const double shine = (double)DEPTH3_CODE_SHINE, night_flag = (double)DEPTH3_CODE_NIGHT;
    const double night = whole >= night_flag ? night_flag : 0.0;   /* the night flag is kept */
    const double rest = whole - SDL_floor(whole / shine) * shine;   /* the shine's part taken off */
    return (float)(rest + night + (double)DEPTH3_CODE_SURFACE + shine * surface);
}

int depth3_material_surface_of(float code)
{
    double whole = SDL_floor((double)code + 0.5);
    const double night_flag = (double)DEPTH3_CODE_NIGHT;
    if (whole >= night_flag) whole -= night_flag;   /* the night flag (depth3d_air.h) is not the surface's */
    const double top = SDL_floor(whole / (double)DEPTH3_CODE_SHINE);
    const double flag = (double)DEPTH3_CODE_SURFACE / (double)DEPTH3_CODE_SHINE;   /* 64 exactly: past every shine and gloss */
    if (top < flag + 1.0 || top > flag + (double)DEPTH3_MAX_SURFACES) return 0;
    return (int)(top - flag);
}

void depth3_set_surface(Depth3 *d, int surface)
{
    d->surface = surface >= 1 && surface <= DEPTH3_MAX_SURFACES ? surface : 0;
}

int depth3_surface_axis(Vec3 normal)
{
    const float ax = SDL_fabsf(normal.x), ay = SDL_fabsf(normal.y), az = SDL_fabsf(normal.z);
    if (ay >= ax && ay >= az) return 1;
    return ax >= az ? 0 : 2;
}

/* +1 or -1: the side of its axis a normal's part points to (0 counts as +). */
static float side(float part)
{
    return part < 0.0f ? -1.0f : 1.0f;
}

Vec2 depth3_surface_uv(Vec3 point, Vec3 normal, float tile)
{
    const float k = 1.0f / (tile > 0.0f ? tile : DEFAULT_TILE);
    switch (depth3_surface_axis(normal)) {
    case 0:  return vec2(side(normal.x) * point.z * k, -point.y * k);
    case 1:  return vec2(point.x * k, -side(normal.y) * point.z * k);
    default: return vec2(-side(normal.z) * point.x * k, -point.y * k);
    }
}

void depth3_surface_frame(Vec3 normal, Vec3 *tangent, Vec3 *bitangent)
{
    /* The derivatives of depth3_surface_uv: the way u grows, the way v grows. */
    switch (depth3_surface_axis(normal)) {
    case 0:
        *tangent = vec3(0.0f, 0.0f, side(normal.x));
        *bitangent = vec3(0.0f, -1.0f, 0.0f);
        break;
    case 1:
        *tangent = vec3(1.0f, 0.0f, 0.0f);
        *bitangent = vec3(0.0f, 0.0f, -side(normal.y));
        break;
    default:
        *tangent = vec3(-side(normal.z), 0.0f, 0.0f);
        *bitangent = vec3(0.0f, -1.0f, 0.0f);
        break;
    }
}

Vec3 depth3_surface_relief(Vec3 normal, float lean_u, float lean_v, float relief)
{
    Vec3 t, b;
    depth3_surface_frame(normal, &t, &b);
    const Vec3 lean = vec3_add(vec3_scale(t, lean_u * relief), vec3_scale(b, lean_v * relief));
    /* Only the lean ALONG the face tilts it (on a slanted face the frame
     * is not quite in the face: what points along the normal is taken off). */
    const Vec3 along = vec3_sub(lean, vec3_scale(normal, vec3_dot(lean, normal)));
    const float up = SDL_sqrtf(SDL_max(1.0f - vec3_dot(along, along), 0.0f));
    return vec3_normalise(vec3_add(vec3_scale(normal, SDL_max(up, 0.05f)), along), normal);
}

/* ---- 2. Packing ---------------------------------------------------------------- */

/* The texel of picture 'px' (w x h, RGBA) nearest to texel (x, y) of a
 * square 'size' wide: a pointer to its four bytes, inside px's pixels. */
static const Uint8 *nearest(const Uint8 *pixels, int w, int h, Uint32 x, Uint32 y, Uint32 size)
{
    const size_t sx = (size_t)((Uint64)x * (Uint64)w / size), sy = (size_t)((Uint64)y * (Uint64)h / size);
    return &pixels[(sy * (size_t)w + sx) * 4u];
}

static bool has_pixels(const TexturePixels *px)
{
    return px->pixels != NULL && px->width > 0 && px->height > 0;
}

/* A texel's grey (its luminance), 0..255. */
static Uint8 grey_of(const Uint8 *t)
{
    return (Uint8)(0.299f * (float)t[0] + 0.587f * (float)t[1] + 0.114f * (float)t[2] + 0.5f);
}

bool depth3_surface_pack(const Depth3SurfacePictures *in, Uint32 size, Uint8 *colour_out, Uint8 *surface_out)
{
    if (in == NULL || size == 0 || !has_pixels(&in->colour)) return false;
    const bool relief = has_pixels(&in->relief), shine = has_pixels(&in->shine), glow = has_pixels(&in->glow);
    for (Uint32 y = 0; y < size; y++) {
        for (Uint32 x = 0; x < size; x++) {
            Uint8 *c = &colour_out[((size_t)y * size + x) * 4u], *s = &surface_out[((size_t)y * size + x) * 4u];
            SDL_memcpy(c, nearest(in->colour.pixels, in->colour.width, in->colour.height, x, y, size), 3);
            c[3] = 255;
            SDL_memcpy(s, FLAT_SURFACE, 4);
            if (relief) {
                const Uint8 *t = nearest(in->relief.pixels, in->relief.width, in->relief.height, x, y, size);
                s[0] = t[0];
                /* Turned over round 128, the byte that means "no lean" (0 would become 256: kept at 255). */
                s[1] = in->relief_green_up ? (Uint8)SDL_min(256 - (int)t[1], 255) : t[1];
            }
            if (shine) {
                const Uint8 g = grey_of(nearest(in->shine.pixels, in->shine.width, in->shine.height, x, y, size));
                s[2] = in->shine_is_roughness ? (Uint8)(255 - g) : g;
            }
            if (glow) s[3] = grey_of(nearest(in->glow.pixels, in->glow.width, in->glow.height, x, y, size));
        }
    }
    return true;
}

bool depth3_surface_pack_pixels(const Depth3MaterialPixels *px, Uint32 size, Uint8 *colour_out, Uint8 *surface_out)
{
    if (px == NULL || px->colour == NULL || px->size == 0 || size == 0) return false;
    const int from = (int)px->size;
    for (Uint32 y = 0; y < size; y++) {
        for (Uint32 x = 0; x < size; x++) {
            const size_t at = ((size_t)y * size + x) * 4u;
            SDL_memcpy(&colour_out[at], nearest(px->colour, from, from, x, y, size), 3);
            colour_out[at + 3] = 255;
            SDL_memcpy(&surface_out[at], px->surface != NULL ? nearest(px->surface, from, from, x, y, size) : FLAT_SURFACE, 4);
        }
    }
    return true;
}

/* ---- 3. The pass's set ---------------------------------------------------------- */

void depth3_surface_look_default(Depth3SurfaceLook *look)
{
    *look = (Depth3SurfaceLook){ .tile = DEFAULT_TILE, .relief = 1.0f, .shine = 1.0f, .gloss = 0.5f, .glow = 1.0f };
}

void depth3_surface_sources_default(Depth3SurfaceSource *sources, int count)
{
    for (int i = 0; i < count; i++) {
        SDL_memset(&sources[i], 0, sizeof sources[i]);   /* sizeof an element: one source's bytes */
        depth3_surface_look_default(&sources[i].look);
    }
}

/* The block 'Surfaces' from the looks and the loaded bits. */
static void refresh_uniforms(struct Depth3SurfaceSet *s)
{
    for (int i = 0; i < DEPTH3_MAX_SURFACES; i++) {
        const Depth3SurfaceLook *k = &s->look[i];
        const bool on = (s->loaded & (1u << i)) != 0;
        float *place = s->uniforms.place[i];   /* an array decays to a pointer to its first float */
        place[0] = on ? 1.0f / (k->tile > 0.0f ? k->tile : DEFAULT_TILE) : -1.0f;
        place[1] = SDL_clamp(k->relief, 0.0f, MAX_RELIEF);
        place[2] = SDL_clamp(k->shine, 0.0f, 1.0f);
        place[3] = SDL_clamp(k->gloss, 0.0f, 1.0f);
        s->uniforms.glow[i / 4][i % 4] = SDL_max(k->glow, 0.0f);
    }
}

/* Drops a load still on its way, if any (its threads finish what they run). */
static void drop_pending(struct Depth3SurfaceSet *set)
{
    if (set->pending == NULL) return;
    depth3_surface_load_free(set->pending);
    SDL_free(set->pending);
    set->pending = NULL;
}

/* Releases both arrays and makes the 1-texel stand-ins: nothing loaded. */
static bool make_flat(Depth3 *d)
{
    struct Depth3SurfaceSet *s = d->surface_set;
    texture_array_release(&s->colour, d->gpu);
    texture_array_release(&s->surface, d->gpu);
    s->loaded = 0;
    refresh_uniforms(s);
    return texture_array_flat(&s->colour, d->gpu, FLAT_COLOUR) && texture_array_flat(&s->surface, d->gpu, FLAT_SURFACE);
}

bool depth3_surface_init(Depth3 *d)
{
    d->surface_set = SDL_calloc(1, sizeof *d->surface_set);   /* OWNED by the pass: depth3_surface_release frees it */
    if (d->surface_set == NULL) return false;
    for (int i = 0; i < DEPTH3_MAX_SURFACES; i++) depth3_surface_look_default(&d->surface_set->look[i]);
    if (!make_flat(d)) {
        SDL_Log("depth3: the flat surface textures failed: %s", SDL_GetError());
        return false;
    }
    return true;
}

void depth3_surface_release(Depth3 *d)
{
    if (d->surface_set == NULL) return;
    drop_pending(d->surface_set);   /* waits for the jobs running: none may write into freed memory */
    texture_array_release(&d->surface_set->colour, d->gpu);
    texture_array_release(&d->surface_set->surface, d->gpu);
    SDL_free(d->surface_set);
    d->surface_set = NULL;
}

void depth3_surface_bind(Depth3 *d, SDL_GPUTextureSamplerBinding out[2], SDL_GPUCommandBuffer *cmd)
{
    const struct Depth3SurfaceSet *s = d->surface_set;
    out[0] = (SDL_GPUTextureSamplerBinding){ .texture = s->colour.gpu_texture, .sampler = d->detail_sampler };
    out[1] = (SDL_GPUTextureSamplerBinding){ .texture = s->surface.gpu_texture, .sampler = d->detail_sampler };
    SDL_PushGPUFragmentUniformData(cmd, 1, &s->uniforms, sizeof s->uniforms);
}

void depth3_unload_surfaces(Depth3 *d)
{
    if (d->surface_set == NULL || d->gpu == NULL) return;
    drop_pending(d->surface_set);   /* a load on its way would put pictures back */
    if (!make_flat(d)) SDL_Log("depth3: the flat surface textures failed: %s", SDL_GetError());
}

bool depth3_surface_loaded(const Depth3 *d, int surface)
{
    if (d->surface_set == NULL || surface < 1 || surface > DEPTH3_MAX_SURFACES) return false;
    return (d->surface_set->loaded & (1u << (surface - 1))) != 0;
}

bool depth3_surface_usable(const Depth3 *d, int surface)
{
    if (surface < 1 || surface > DEPTH3_MAX_SURFACES) return false;
    return d->collecting || depth3_surface_loaded(d, surface);
}

void depth3_surface_set_look(Depth3 *d, int surface, const Depth3SurfaceLook *look)
{
    if (d->surface_set == NULL || look == NULL || surface < 1 || surface > DEPTH3_MAX_SURFACES) return;
    d->surface_set->look[surface - 1] = *look;   /* a copy: the caller's may go */
    refresh_uniforms(d->surface_set);
}

Depth3SurfaceLook depth3_surface_look(const Depth3 *d, int surface)
{
    Depth3SurfaceLook look;
    depth3_surface_look_default(&look);
    if (d->surface_set != NULL && surface >= 1 && surface <= DEPTH3_MAX_SURFACES) look = d->surface_set->look[surface - 1];
    return look;
}

/* Checks a load's arguments (logged when refused). */
static bool load_refused(const Depth3 *d, const Depth3SurfaceSource *sources, int count, Uint32 size)
{
    if (d->gpu == NULL || d->collecting || d->surface_set == NULL || sources == NULL) return true;
    if (count < 1 || count > DEPTH3_MAX_SURFACES || size < DEPTH3_SURFACE_MIN_SIZE || size > DEPTH3_SURFACE_MAX_SIZE ||
        (size & (size - 1)) != 0) {   /* a power of two has one bit set: taking 1 off clears it and sets those below */
        SDL_Log("depth3: %d surfaces of %u texels a side refused (1..%d surfaces; a power of two, %d..%d)", count,
                (unsigned)size, DEPTH3_MAX_SURFACES, DEPTH3_SURFACE_MIN_SIZE, DEPTH3_SURFACE_MAX_SIZE);
        return true;
    }
    return false;
}

/* A READY load's layers to the GPU as the two arrays, replacing the ones
 * before; its looks and loaded bits become the set's. Returns how many
 * surfaces have pictures (0: none had, or the GPU refused: nothing changed).
 * Logged, with the time since the load started and this call's own. */
static int install(Depth3 *d, const Depth3SurfaceLoad *load)
{
    const Uint64 sending = SDL_GetTicksNS();
    const Uint32 loaded = depth3_surface_load_bits(load);
    int found = 0;
    for (int i = 0; i < load->count; i++) found += (loaded >> i) & 1u;
    TextureArray new_colour = { 0 }, new_surface = { 0 };
    if (found > 0 && texture_array_from_texels(&new_colour, d->gpu, load->colour, load->size, load->count, loaded) &&
        texture_array_from_texels(&new_surface, d->gpu, load->surface, load->size, load->count, loaded)) {
        struct Depth3SurfaceSet *set = d->surface_set;
        texture_array_release(&set->colour, d->gpu);   /* the ones before (SDL keeps them until no frame reads them) */
        texture_array_release(&set->surface, d->gpu);
        set->colour = new_colour;                      /* the structs are copied; the textures move with them */
        set->surface = new_surface;
        set->loaded = loaded;
        for (int i = 0; i < DEPTH3_MAX_SURFACES; i++) {
            if (i < load->count) set->look[i] = load->look[i];
            else depth3_surface_look_default(&set->look[i]);
        }
        refresh_uniforms(set);
    } else {
        texture_array_release(&new_colour, d->gpu);    /* one of the two may have been made */
        found = 0;
    }
    const Uint64 now = SDL_GetTicksNS();
    SDL_Log("depth3: %d of %d surfaces loaded at %u texels in %.0f ms (on %d threads; sent to the GPU in %.0f ms), "
            "%.0f MB on the GPU (the rest keep their colour and pattern)",
            found, load->count, (unsigned)load->size, (double)(now - load->start_ns) / 1e6, jobs_workers(&load->jobs),
            (double)(now - sending) / 1e6, found > 0 ? 2.0 * (double)(load->per_layer * (size_t)load->count) / (1024.0 * 1024.0) : 0.0);
    return found;
}

bool depth3_load_surfaces_begin(Depth3 *d, const Depth3SurfaceSource *sources, int count, Uint32 size)
{
    if (load_refused(d, sources, count, size)) return false;
    struct Depth3SurfaceSet *set = d->surface_set;
    drop_pending(set);   /* a newer load replaces one still on its way */
    /* OWNED by the set until it is installed or dropped. Allocated, not a
     * field of the set: the queue's threads hold its address, and it is
     * 50 kB that a pass with no load in flight need not carry. */
    set->pending = SDL_calloc(1, sizeof *set->pending);
    if (set->pending == NULL) return false;
    if (!depth3_surface_load_start(set->pending, sources, count, size, depth3_surface_load_workers(count))) {
        drop_pending(set);
        return false;
    }
    return true;
}

int depth3_load_surfaces(Depth3 *d, const Depth3SurfaceSource *sources, int count, Uint32 size)
{
    if (!depth3_load_surfaces_begin(d, sources, count, size)) return 0;
    struct Depth3SurfaceSet *set = d->surface_set;
    depth3_surface_load_wait(set->pending);   /* the same work on the same threads, waited for here */
    const int found = install(d, set->pending);
    drop_pending(set);
    return found;
}

bool depth3_surfaces_loading(const Depth3 *d)
{
    return d->surface_set != NULL && d->surface_set->pending != NULL;
}

void depth3_surface_poll(Depth3 *d)
{
    struct Depth3SurfaceSet *set = d->surface_set;
    if (set == NULL || set->pending == NULL || !depth3_surface_load_ready(set->pending)) return;
    (void)install(d, set->pending);
    drop_pending(set);
}
