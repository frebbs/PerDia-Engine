/* =============================================================================
 * render3d/depth3d_lamp_shadow.c: the lamps' shadows, the pure half (see
 * depth3d_lamp_shadow.h)
 *
 * The atlas's layout, the budget (which lamps cast, at what size, how
 * strongly), each face's matrix and the hash the tiles' signatures are made
 * of: plain arithmetic, no GPU, nothing kept, so the tests run it headless.
 * The GPU half (the atlas, the cache, the pass) is depth3d_lamp_shadow_gpu.c.
 *
 * assets/shaders/engine_lamp_shadow3d.glsl is included at the END of this
 * file, after GLSL's abs and clamp are given C meanings, so the face a point
 * falls on, a face's widening and the push along a normal are the shader's
 * own sums (the wrappers below give them C names).
 * ============================================================================= */
#include "render3d/depth3d_lamp_shadow.h"
#include "render3d/depth3d_lamp_shadow_internal.h"   /* the shader file's functions, declared before their definitions (at the end) */

/* Each class's slots: 8 large, 24 middle, 32 small, one after the other. */
static const int CLASS_FIRST[DEPTH3_LAMP_SHADOW_CLASSES] = { 0, 8, 32 };
static const int CLASS_SLOTS[DEPTH3_LAMP_SHADOW_CLASSES] = { 8, 24, 32 };
/* ... their tiles a row (the row is the atlas's width), and the row of the atlas (in its own tiles) each begins at. */
static const int CLASS_ACROSS[DEPTH3_LAMP_SHADOW_CLASSES] = { 4, 8, 16 };
/* The texel row each class begins at, in sixteenths of the atlas: large at 0 (2 rows of a quarter), middle at 8 (3
 * rows of an eighth), small at 14 (2 rows of a sixteenth): 8 + 6 + 2 = 16, the whole atlas. */
static const int CLASS_TOP16[DEPTH3_LAMP_SHADOW_CLASSES] = { 0, 8, 14 };

_Static_assert(8 + 24 + 32 == DEPTH3_LAMP_SHADOW_FACES, "the atlas's tiles, every class");

int depth3_lamp_shadow_atlas(const Depth3LampShadows *settings)
{
    const int asked = settings != NULL && settings->atlas > 0 ? settings->atlas : DEPTH3_LAMP_SHADOW_ATLAS;
    int side = 512;
    while (side < asked && side < 8192) side *= 2;   /* the next power of two up, within 512 .. 8192 */
    return side;
}

int depth3_lamp_shadow_faces(float cone_outer)
{
    const bool spot = cone_outer > 0.0f && cone_outer < SDL_PI_F;
    return spot && cone_outer <= DEPTH3_LAMP_SHADOW_SPOT_MAX ? 1 : 6;
}

int depth3_lamp_shadow_tile_texels(int atlas, int tile_class)
{
    return atlas / CLASS_ACROSS[SDL_clamp(tile_class, 0, DEPTH3_LAMP_SHADOW_CLASSES - 1)];
}

int depth3_lamp_shadow_class_slots(int tile_class, int *first)
{
    const int c = SDL_clamp(tile_class, 0, DEPTH3_LAMP_SHADOW_CLASSES - 1);
    if (first != NULL) *first = CLASS_FIRST[c];
    return CLASS_SLOTS[c];
}

int depth3_lamp_shadow_slot(int atlas, int slot, int *x, int *y)
{
    const int s = SDL_clamp(slot, 0, DEPTH3_LAMP_SHADOW_FACES - 1);
    int c = DEPTH3_LAMP_SHADOW_CLASSES - 1;
    while (c > 0 && s < CLASS_FIRST[c]) c--;
    const int k = s - CLASS_FIRST[c];
    const int size = depth3_lamp_shadow_tile_texels(atlas, c);
    *x = (k % CLASS_ACROSS[c]) * size;
    *y = CLASS_TOP16[c] * (atlas / 16) + (k / CLASS_ACROSS[c]) * size;
    return c;
}

int depth3_lamp_shadow_class_wanted(int atlas, float pixels)
{
    const float wide = 2.0f * SDL_max(pixels, 0.0f);   /* the sphere's width on the screen */
    for (int c = DEPTH3_LAMP_SHADOW_CLASSES - 1; c > 0; c--) {
        if ((float)depth3_lamp_shadow_tile_texels(atlas, c) >= wide) return c;
    }
    return 0;
}

int depth3_lamp_shadow_assign(const Depth3LampShadowAsk *asks, int count, int max_lamps, int atlas,
                              Depth3LampShadowGrant *grants)
{
    int room[DEPTH3_LAMP_SHADOW_CLASSES];
    for (int c = 0; c < DEPTH3_LAMP_SHADOW_CLASSES; c++) room[c] = CLASS_SLOTS[c];
    const int most = SDL_clamp(max_lamps, 0, (int)DEPTH3_LAMP_SHADOW_MAX_LAMPS);
    int given = 0;
    float cut = 0.0f;   /* the first refused lamp's importance (0: none refused) */
    for (int i = 0; i < count; i++) {
        grants[i] = (Depth3LampShadowGrant){ -1, 0.0f };
        if (cut > 0.0f || given >= most) {
            if (cut <= 0.0f) cut = SDL_max(asks[i].importance, 1e-30f);
            continue;
        }
        const int faces = asks[i].faces > 1 ? 6 : 1;
        int c = depth3_lamp_shadow_class_wanted(atlas, asks[i].pixels);
        while (c < DEPTH3_LAMP_SHADOW_CLASSES && room[c] < faces) c++;
        if (c >= DEPTH3_LAMP_SHADOW_CLASSES) {   /* no room left at any size: this one and the rest are refused */
            cut = SDL_max(asks[i].importance, 1e-30f);
            continue;
        }
        room[c] -= faces;
        grants[i].tile_class = c;
        given++;
    }
    for (int i = 0; i < count; i++) {
        if (grants[i].tile_class >= 0) grants[i].strength = ls3_strength(asks[i].importance, cut);
    }
    return given;
}

/* The axis of a cube's face (ls3_cube_face's numbering). */
static Vec3 cube_axis(int face)
{
    static const Vec3 AXES[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    return AXES[SDL_clamp(face, 0, 5)];
}

void depth3_lamp_shadow_face_rows(Vec3 pos, Vec3 dir, float cone_outer, float reach, int face, int texels,
                                  float rows[4][4], float *drawn_tan)
{
    const bool spot = depth3_lamp_shadow_faces(cone_outer) == 1;
    const Vec3 f = spot ? vec3_normalise(dir, vec3(0.0f, -1.0f, 0.0f)) : cube_axis(face);
    /* Any two directions square to the axis and to each other: the shader projects through these same rows. */
    const Vec3 ref = SDL_fabsf(f.y) < 0.99f ? vec3(0.0f, 1.0f, 0.0f) : vec3(0.0f, 0.0f, 1.0f);
    const Vec3 r = vec3_normalise(vec3_cross(ref, f), vec3(1.0f, 0.0f, 0.0f));
    const Vec3 u = vec3_cross(f, r);
    const float tan_inner = spot ? SDL_tanf(cone_outer) : 1.0f;
    const float t = ls3_drawn_tan(tan_inner, (float)SDL_max(texels, 16));
    const float far = SDL_max(reach, 0.05f);
    const float near = SDL_max(far * 0.002f, 0.02f);
    const float a = far / (far - near), b = -far * near / (far - near);   /* depth = a + b / ahead (ls3_depth) */
    const Vec3 side[2] = { r, u };
    for (int k = 0; k < 2; k++) {
        rows[k][0] = side[k].x / t;
        rows[k][1] = side[k].y / t;
        rows[k][2] = side[k].z / t;
        rows[k][3] = -vec3_dot(side[k], pos) / t;
    }
    rows[2][0] = a * f.x; rows[2][1] = a * f.y; rows[2][2] = a * f.z; rows[2][3] = -a * vec3_dot(f, pos) + b;
    rows[3][0] = f.x;     rows[3][1] = f.y;     rows[3][2] = f.z;     rows[3][3] = -vec3_dot(f, pos);
    if (drawn_tan != NULL) *drawn_tan = t;
}

void depth3_lamp_shadow_rows_to_matrix(const float *rows, float out[16])
{
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) out[col * 4 + row] = rows[row * 4 + col];
    }
}

int depth3_lamp_shadow_cube_face(Vec3 dir)
{
    return ls3_cube_face(dir.x, dir.y, dir.z);
}

float depth3_lamp_shadow_strength(float importance, float cut)
{
    return ls3_strength(importance, cut);
}

Uint64 depth3_lamp_shadow_hash(const void *p, size_t bytes, Uint64 seed)
{
    const unsigned char *b = p;
    Uint64 h = 0xcbf29ce484222325ull ^ seed;
    for (size_t i = 0; i < bytes; i++) h = (h ^ b[i]) * 0x100000001b3ull;   /* FNV-1a */
    /* A final scramble (splitmix64's): nearby inputs give unrelated answers, so a sum of them rarely cancels. */
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ull;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 31;
    return h != 0u ? h : 1u;
}

/* ---- The shader's sums, as C ------------------------------------------------------- */

#define abs(v) SDL_fabsf(v)
#define clamp(v, lo, hi) SDL_clamp(v, lo, hi)
#include "../../assets/shaders/engine_lamp_shadow3d.glsl"
#undef abs
#undef clamp

const float LS3_GUARD_TEXELS = LS3_GUARD;
