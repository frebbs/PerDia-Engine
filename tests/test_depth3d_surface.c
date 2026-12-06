/* =============================================================================
 * tests/test_depth3d_surface.c: textured surfaces (render3d/depth3d_surface.h),
 * with no window
 *
 * What can be checked without a GPU:
 *   - the material code: a surface's number goes in and comes back, the
 *     pattern and the detail under it stay, a shine set before is taken
 *     off, the largest code is a whole number a float holds exactly, and
 *     depth3_set_surface reaches depth3_polygon's vertices and is gone in
 *     the next frame;
 *   - the coordinates: u and v grow along depth3_surface_frame's two
 *     directions by 1 / tile a metre on all six kinds of face, both lie in
 *     the face, u runs to the right seen from outside (tangent x bitangent
 *     is the normal), and a point one tile along reads the same place again;
 *   - the relief: no lean is the normal itself, a lean tilts it towards
 *     the frame's direction and keeps it at length 1, relief 0 is flat;
 *   - the packing: files' pictures scaled by the nearest texel, the relief's
 *     green turned over round 128, a roughness map turned over, missing
 *     pictures flat, no colour refused; pictures in memory the same;
 *   - a pass with no GPU: nothing loads, nothing is loaded, the look is
 *     the default; a load begun is refused and none is on its way;
 *   - the LOAD on worker threads (depth3d_surface_internal.h): two files,
 *     a missing file and pictures in memory give the same layers with no
 *     worker and with four; the files' texels reach level 0; a missing
 *     colour picture leaves flat layers; the pictures in memory are copied
 *     (changed after the start, the result is the same); a load freed while
 *     its jobs run is freed cleanly (the sanitizers watch the memory).
 * How a surface LOOKS is the SURFACE lab's to show (labs/game/lab_surface.c).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_surface.h"
#include "render3d/depth3d_surface_internal.h"   /* the load on worker threads, with no GPU */
#include "core/png_write.h"                      /* the files the load reads */

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

/* A code's pattern and detail, taken apart as engine_depth3d.frag does. */
static int pattern_of(float code_f)
{
    const double code = SDL_floor((double)code_f + 0.5);
    const double rest = code - SDL_floor(code / (double)DEPTH3_CODE_SHINE) * (double)DEPTH3_CODE_SHINE;
    return (int)SDL_fmod(rest, DEPTH3_CODE_DETAIL);
}

static int detail_of(float code_f)
{
    const double code = SDL_floor((double)code_f + 0.5);
    const double rest = code - SDL_floor(code / (double)DEPTH3_CODE_SHINE) * (double)DEPTH3_CODE_SHINE;
    return (int)SDL_fmod(SDL_floor(rest / (double)DEPTH3_CODE_DETAIL), (double)DEPTH3_CODE_DETAIL);
}

static void test_code(void)
{
    const float plain = depth3_material_code(DEPTH3_PATTERN_HULL, 5, 1.3f);
    CHECK(depth3_material_surface_of(plain) == 0);
    CHECK(depth3_material_surface(plain, 0) == plain);                       /* no surface: the code as it was */
    CHECK(depth3_material_surface(plain, DEPTH3_MAX_SURFACES + 1) == plain); /* out of range: none */
    CHECK(depth3_material_surface(plain, -3) == plain);
    for (int surface = 1; surface <= DEPTH3_MAX_SURFACES; surface++) {
        const float code = depth3_material_surface(plain, surface);
        CHECK(depth3_material_surface_of(code) == surface);
        CHECK(pattern_of(code) == DEPTH3_PATTERN_HULL && detail_of(code) == 5);
        CHECK(code == SDL_floorf(code) && code < 16777216.0f);              /* whole, and a float holds it exactly */
        /* Naming another surface over it replaces the first. */
        CHECK(depth3_material_surface_of(depth3_material_surface(code, 1)) == 1);
    }
    /* A shine set before is taken off: the surface's own look says how it shines. */
    const float shiny = depth3_material_shine(plain, 1.0f, 1.0f);
    CHECK(depth3_material_surface_of(shiny) == 0);                           /* the brightest shine is not a surface */
    CHECK(depth3_material_surface(shiny, 7) == depth3_material_surface(plain, 7));
    /* The largest code of all: pattern 15, detail 15, strength 63, surface 32. */
    const float largest = depth3_material_surface((float)(DEPTH3_CODE_SHINE - 1), DEPTH3_MAX_SURFACES);
    CHECK(largest < 2097152.0f && depth3_material_surface_of(largest) == DEPTH3_MAX_SURFACES);
}

static void test_polygon(void)
{
    static Depth3Vertex buffer[32];   /* static: zeroed, and not on the stack */
    Depth3 d;
    depth3_begin_collect(&d, buffer, 32);
    CHECK(depth3_begin(&d, NULL));
    const Vec3 quad[4] = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 } };
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    depth3_set_detail(&d, 2, 1.0f);
    depth3_set_shine(&d, 0.5f, 0.5f);
    depth3_set_surface(&d, 9);
    depth3_polygon(&d, quad, 4, vec3(0, 0, -1), white, 0.0f, DEPTH3_PATTERN_PANELS);
    depth3_set_surface(&d, 0);
    depth3_polygon(&d, quad, 4, vec3(0, 0, -1), white, 0.0f, DEPTH3_PATTERN_PANELS);
    depth3_set_surface(&d, 99);   /* out of range: none */
    depth3_polygon(&d, quad, 4, vec3(0, 0, -1), white, 0.0f, DEPTH3_PATTERN_PANELS);
    CHECK(d.count == 18);
    for (int i = 0; i < 6; i++) {
        CHECK(depth3_material_surface_of(buffer[i].pattern) == 9);
        CHECK(pattern_of(buffer[i].pattern) == DEPTH3_PATTERN_PANELS && detail_of(buffer[i].pattern) == 2);
    }
    const float unsurfaced = depth3_material_shine(depth3_material_code(DEPTH3_PATTERN_PANELS, 2, 1.0f), 0.5f, 0.5f);
    for (int i = 6; i < 18; i++) CHECK(buffer[i].pattern == unsurfaced);   /* as before surfaces, shine and all */
    depth3_end(&d, NULL, NULL);
    depth3_set_surface(&d, 4);
    CHECK(depth3_begin(&d, NULL) && d.surface == 0);   /* a new frame starts with none */
    depth3_end(&d, NULL, NULL);
    /* No GPU: nothing loads, nothing is loaded, the look is the default. */
    Depth3SurfaceSource source;
    depth3_surface_sources_default(&source, 1);
    CHECK(source.pixels == NULL && source.colour == NULL && near(source.look.tile, 2.0f) && near(source.look.relief, 1.0f));
    CHECK(depth3_load_surfaces(&d, &source, 1, 256) == 0);
    CHECK(!depth3_surface_loaded(&d, 1) && !depth3_surface_loaded(&d, 0) && !depth3_surface_loaded(&d, 33));
    depth3_surface_set_look(&d, 1, &source.look);   /* nothing to set on such a pass: safe */
    depth3_unload_surfaces(&d);
    CHECK(near(depth3_surface_look(&d, 1).gloss, 0.5f));
    CHECK(!depth3_load_surfaces_begin(&d, &source, 1, 256) && !depth3_surfaces_loading(&d));
}

/* The six kinds of face square to an axis, and a ramp. */
static const Vec3 NORMALS[7] = {
    { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0.5f, 0.8660254f, 0 },
};

static void test_coordinates(void)
{
    const float tile = 1.5f;
    const Vec3 at = vec3(3.25f, -1.5f, 7.75f);
    CHECK(depth3_surface_axis(NORMALS[0]) == 0 && depth3_surface_axis(NORMALS[3]) == 1 && depth3_surface_axis(NORMALS[5]) == 2);
    CHECK(depth3_surface_axis(NORMALS[6]) == 1);   /* a 30 degree ramp is read as a floor */
    for (int i = 0; i < 7; i++) {
        const Vec3 n = NORMALS[i];
        Vec3 t, b;
        depth3_surface_frame(n, &t, &b);
        CHECK(near(vec3_length(t), 1.0f) && near(vec3_length(b), 1.0f) && near(vec3_dot(t, b), 0.0f));
        const Vec2 here = depth3_surface_uv(at, n, tile);
        const Vec2 along_t = depth3_surface_uv(vec3_add(at, t), n, tile), along_b = depth3_surface_uv(vec3_add(at, b), n, tile);
        /* A metre along the tangent: u grows by 1 / tile and v stays; along the bitangent, the other way round. */
        CHECK(near(along_t.x - here.x, 1.0f / tile) && near(along_t.y - here.y, 0.0f));
        CHECK(near(along_b.x - here.x, 0.0f) && near(along_b.y - here.y, 1.0f / tile));
        if (i < 6) {
            /* Square to an axis: both lie in the face, and moving along the normal changes nothing. */
            CHECK(near(vec3_dot(t, n), 0.0f) && near(vec3_dot(b, n), 0.0f));
            const Vec2 out = depth3_surface_uv(vec3_add(at, n), n, tile);
            CHECK(near(out.x, here.x) && near(out.y, here.y));
            /* Seen from outside, u runs to the right and v down: tangent x "down" points out of
             * the face (the world's axes are left-handed: x east, y up, z north). */
            CHECK(near(vec3_dot(vec3_cross(t, b), n), 1.0f));
        }
    }
    /* A wall's picture stands upright: v falls as the point rises. */
    CHECK(depth3_surface_uv(vec3(0, 2, 0), NORMALS[0], 1.0f).y < depth3_surface_uv(vec3(0, 1, 0), NORMALS[0], 1.0f).y);
    CHECK(depth3_surface_uv(vec3(0, 2, 0), NORMALS[5], 1.0f).y < depth3_surface_uv(vec3(0, 1, 0), NORMALS[5], 1.0f).y);
    /* The place read depends on the world point alone, never on the polygon it is in: two
     * wall pieces meeting at x = 1.3 read the same texel there. One tile along the wall,
     * the same place in the picture comes round again (a whole repeat). */
    const Vec3 join = vec3(1.3f, 0.7f, 4.0f), south = vec3(0, 0, -1);
    const Vec2 here = depth3_surface_uv(join, south, tile);
    const Vec2 next = depth3_surface_uv(vec3(1.3f + tile, 0.7f, 4.0f), south, tile);
    CHECK(near(SDL_fabsf(next.x - here.x), 1.0f) && near(next.y, here.y));
    /* A tile of 0 or less counts as 2 m. */
    CHECK(near(depth3_surface_uv(vec3(2, 0, 0), vec3(0, 1, 0), 0.0f).x, 1.0f));
}

static void test_relief(void)
{
    for (int i = 0; i < 7; i++) {
        const Vec3 n = NORMALS[i];
        Vec3 t, b;
        depth3_surface_frame(n, &t, &b);
        const Vec3 flat = depth3_surface_relief(n, 0.0f, 0.0f, 1.0f);
        CHECK(near(flat.x, n.x) && near(flat.y, n.y) && near(flat.z, n.z));
        const Vec3 off = depth3_surface_relief(n, 0.6f, -0.3f, 0.0f);   /* relief 0: the pictures' lean is not used */
        CHECK(near(off.x, n.x) && near(off.y, n.y) && near(off.z, n.z));
        /* A lean along u tilts the normal towards the way u grows, along v towards the way v grows. */
        const Vec3 u_lean = depth3_surface_relief(n, 0.5f, 0.0f, 1.0f), v_lean = depth3_surface_relief(n, 0.0f, 0.5f, 1.0f);
        CHECK(near(vec3_length(u_lean), 1.0f) && near(vec3_length(v_lean), 1.0f));
        CHECK(vec3_dot(u_lean, t) > 0.3f && vec3_dot(v_lean, b) > 0.3f);
        CHECK(vec3_dot(u_lean, n) > 0.5f && vec3_dot(u_lean, n) < 0.999f);
        if (i < 6) {
            /* Square to an axis the lean is exact: the normal's part along the tangent IS the lean. */
            CHECK(near(vec3_dot(u_lean, t), 0.5f) && near(vec3_dot(u_lean, b), 0.0f));
            CHECK(near(vec3_dot(v_lean, b), 0.5f) && near(vec3_dot(v_lean, t), 0.0f));
        }
        /* Twice the relief leans further; a lean past 1 still gives a normal of length 1 on the lit side. */
        CHECK(vec3_dot(depth3_surface_relief(n, 0.4f, 0.0f, 2.0f), t) > vec3_dot(depth3_surface_relief(n, 0.4f, 0.0f, 1.0f), t));
        const Vec3 steep = depth3_surface_relief(n, 1.0f, 1.0f, 4.0f);
        CHECK(near(vec3_length(steep), 1.0f) && vec3_dot(steep, n) > 0.0f);
    }
    /* A light to the east of a dent in a floor lights the dent's west bank (the side that
     * faces east), whichever way the floor's picture is laid: the lean is in world terms. */
    const Vec3 floor_n = vec3(0, 1, 0), light = vec3_normalise(vec3(1, 1, 0), vec3(0, 1, 0));
    const float faces_east = vec3_dot(depth3_surface_relief(floor_n, 0.5f, 0.0f, 1.0f), light);   /* on a floor u is x: east */
    const float faces_west = vec3_dot(depth3_surface_relief(floor_n, -0.5f, 0.0f, 1.0f), light);
    CHECK(faces_east > faces_west);
}

/* A 2 x 2 picture: texel (x, y) holds { base + x, base + 10 y, base, 255 }. */
static void fill_picture(Uint8 px[16], Uint8 base)
{
    for (int y = 0; y < 2; y++) {
        for (int x = 0; x < 2; x++) {
            Uint8 *t = &px[(y * 2 + x) * 4];
            t[0] = (Uint8)(base + x); t[1] = (Uint8)(base + 10 * y); t[2] = base; t[3] = 255;
        }
    }
}

static void test_packing(void)
{
    Uint8 colour_px[16], relief_px[16], grey_px[16];
    fill_picture(colour_px, 40);
    fill_picture(relief_px, 128);
    for (int i = 0; i < 4; i++) {   /* a grey picture: 0, 85, 170, 255 */
        grey_px[i * 4] = grey_px[i * 4 + 1] = grey_px[i * 4 + 2] = (Uint8)(i * 85);
        grey_px[i * 4 + 3] = 255;
    }
    Uint8 colour[4 * 4 * 4], surface[4 * 4 * 4];   /* layers 4 texels square: every source texel becomes 2 x 2 */
    Depth3SurfacePictures in;
    SDL_memset(&in, 0, sizeof in);
    CHECK(!depth3_surface_pack(&in, 4, colour, surface));   /* no colour picture: refused */
    in.colour = (TexturePixels){ .pixels = colour_px, .width = 2, .height = 2 };
    CHECK(depth3_surface_pack(&in, 4, colour, surface));
    /* Colour scaled by the nearest texel; no relief, shine or glow: flat, matt, dark. */
    CHECK(colour[0] == 40 && colour[(0 * 4 + 3) * 4] == 41 && colour[(3 * 4 + 0) * 4 + 1] == 50 && colour[3] == 255);
    for (int i = 0; i < 16; i++) {
        CHECK(surface[i * 4] == 128 && surface[i * 4 + 1] == 128 && surface[i * 4 + 2] == 0 && surface[i * 4 + 3] == 0);
    }
    in.relief = (TexturePixels){ .pixels = relief_px, .width = 2, .height = 2 };
    in.shine = (TexturePixels){ .pixels = grey_px, .width = 2, .height = 2 };
    in.glow = in.shine;
    CHECK(depth3_surface_pack(&in, 4, colour, surface));
    const Uint8 *far_corner = &surface[(3 * 4 + 3) * 4];   /* from source texel (1, 1) */
    CHECK(far_corner[0] == 129 && far_corner[1] == 138 && far_corner[2] == 255 && far_corner[3] == 255);
    CHECK(surface[2] == 0 && surface[(0 * 4 + 2) * 4 + 2] == 85);
    /* The green the other way up: turned over round 128; a roughness map: turned over. */
    in.relief_green_up = true;
    in.shine_is_roughness = true;
    CHECK(depth3_surface_pack(&in, 4, colour, surface));
    CHECK(far_corner[0] == 129 && far_corner[1] == 118 && far_corner[2] == 0 && far_corner[3] == 255);
    CHECK(surface[1] == 128 && surface[2] == 255);   /* 128 stays "no lean" */
    /* Pictures in memory: the same layers; no surface picture: flat. */
    Depth3MaterialPixels px = { .size = 2, .colour = colour_px, .surface = NULL };
    CHECK(depth3_surface_pack_pixels(&px, 4, colour, surface));
    CHECK(colour[(3 * 4 + 3) * 4] == 41 && colour[(3 * 4 + 3) * 4 + 1] == 50 && surface[0] == 128 && surface[2] == 0);
    px.surface = relief_px;
    CHECK(depth3_surface_pack_pixels(&px, 4, colour, surface) && far_corner[0] == 129 && far_corner[1] == 138);
    px.colour = NULL;
    CHECK(!depth3_surface_pack_pixels(&px, 4, colour, surface));
    /* The array texture such layers go into is refused with no GPU, and left zeroed. */
    TextureArray none;
    CHECK(!texture_array_from_texels(&none, NULL, colour, 4, 1, 1u) && none.gpu_texture == NULL && none.layers == 0);
}

/* A 4 x 4 picture written beside the test program as 'name' (texture_decode
 * reads paths relative to the program). */
static bool write_beside(const char *name, const Uint8 *rgba)
{
    char path[1024];
    const char *base = SDL_GetBasePath();   /* SDL owns the string */
    if (base == NULL || SDL_snprintf(path, sizeof path, "%s%s", base, name) >= (int)sizeof path) return false;
    return png_write_file(path, rgba, 4, 4, 16u, PNG_RGBA);
}

static void remove_beside(const char *name)
{
    char path[1024];
    const char *base = SDL_GetBasePath();
    if (base != NULL && SDL_snprintf(path, sizeof path, "%s%s", base, name) < (int)sizeof path) (void)SDL_RemovePath(path);
}

static void test_loading(void)
{
    enum { SIZE = 8, COUNT = 3 };
    Uint8 colour_px[4 * 4 * 4], relief_px[4 * 4 * 4], memory_px[2 * 2 * 4];
    for (int i = 0; i < 16; i++) {
        const Uint8 c[4] = { (Uint8)(10 * i), (Uint8)(200 - 10 * i), 77, 255 }, r[4] = { (Uint8)(100 + i), 140, 128, 255 };
        SDL_memcpy(&colour_px[i * 4], c, 4);
        SDL_memcpy(&relief_px[i * 4], r, 4);
    }
    fill_picture(memory_px, 90);
    CHECK(write_beside("test_surface_load_colour.png", colour_px) && write_beside("test_surface_load_relief.png", relief_px));
    Depth3MaterialPixels memory = { .size = 2, .colour = memory_px, .surface = NULL };
    Depth3SurfaceSource src[COUNT];
    depth3_surface_sources_default(src, COUNT);
    src[0].colour = "test_surface_load_colour.png";
    src[0].relief = "test_surface_load_relief.png";
    src[1].colour = "test_surface_load_none.png";   /* missing: logged, flat */
    src[2].pixels = &memory;
    src[2].look.tile = 3.0f;
    CHECK(depth3_surface_load_workers(0) == 0);
    CHECK(depth3_surface_load_workers(COUNT) >= 1 && depth3_surface_load_workers(COUNT) <= JOBS_WORKERS_MAX);

    /* Heap, not stack: a load holds its queue and 32 jobs (about 50 kB). */
    Depth3SurfaceLoad *alone = SDL_calloc(1, sizeof *alone), *threads = SDL_calloc(1, sizeof *threads);
    CHECK(alone != NULL && threads != NULL);
    if (alone == NULL || threads == NULL) return;
    CHECK(depth3_surface_load_start(alone, src, COUNT, SIZE, 0));
    CHECK(depth3_surface_load_ready(alone));   /* no worker: every job ran inside the start */
    CHECK(depth3_surface_load_bits(alone) == 0x5u && near(alone->look[2].tile, 3.0f));
    CHECK(depth3_surface_load_start(threads, src, COUNT, SIZE, 4));
    SDL_memset(memory_px, 0, sizeof memory_px);   /* the load has its own copy: this changes nothing */
    depth3_surface_load_wait(threads);
    CHECK(depth3_surface_load_ready(threads) && depth3_surface_load_bits(threads) == 0x5u);
    const size_t bytes = alone->per_layer * COUNT;
    CHECK(threads->per_layer == alone->per_layer);
    CHECK(SDL_memcmp(alone->colour, threads->colour, bytes) == 0 && SDL_memcmp(alone->surface, threads->surface, bytes) == 0);
    /* Level 0 of the first layer: the file's texels, each 2 x 2 (4 to 8 texels a side); the relief's lean. */
    const Uint8 *first = alone->colour, *lean = alone->surface;
    CHECK(first[0] == 0 && first[1] == 200 && first[2] == 77 && first[3] == 255);
    CHECK(first[(1 * SIZE + 2) * 4] == 10 && first[(7 * SIZE + 7) * 4] == 150);
    CHECK(lean[0] == 100 && lean[1] == 140 && lean[(7 * SIZE + 7) * 4] == 115);
    /* The missing file's layer: flat in every level. */
    const Uint8 *missing = alone->colour + alone->per_layer, *missing_s = alone->surface + alone->per_layer;
    CHECK(missing[0] == 255 && missing[alone->per_layer - 4] == 255 && missing_s[0] == 128 && missing_s[2] == 0);
    /* The picture in memory, as it was at the start. */
    const Uint8 *from_memory = alone->colour + 2 * alone->per_layer;
    CHECK(from_memory[0] == 90 && from_memory[3] == 255);
    depth3_surface_load_free(alone);
    depth3_surface_load_free(threads);
    CHECK(alone->count == 0 && alone->colour == NULL && !depth3_surface_load_ready(alone));

    /* Freed while its jobs run: the running ones finish, the rest are dropped, nothing leaks. */
    CHECK(depth3_surface_load_start(threads, src, COUNT, SIZE, 4));
    depth3_surface_load_free(threads);
    CHECK(threads->count == 0);
    SDL_free(alone);
    SDL_free(threads);
    remove_beside("test_surface_load_colour.png");
    remove_beside("test_surface_load_relief.png");
}

int main(void)
{
    printf("test_depth3d_surface\n");
    test_code();
    test_polygon();
    test_coordinates();
    test_relief();
    test_packing();
    test_loading();
    return test_finish();
}
