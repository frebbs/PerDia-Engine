/* =============================================================================
 * tests/test_gltf_write.c: the glTF binary writer (systems/gltf_write.h)
 *
 * One triangle written, then the file read back byte by byte: the header
 * (magic, version 2, the file's length), the JSON chunk (a multiple of 4,
 * padded with spaces, holding the counts and the true min and max), the
 * BIN chunk (a multiple of 4, the three vertices as written, little-endian,
 * then the three numbers). Written twice, it is the same bytes. Refused:
 * a vertex number past the vertices (the old file is left whole, no .tmp
 * stays), numbers before the vertices, missing data, bad counts, and a
 * file past 4 GiB. The files go to the test's working folder (the build's).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/gltf_write.h"

static GltfWriter g_w;   /* about 82 KB: static */
static const char *PATH = "test_gltf_write.glb";

static Uint32 u32_at(const Uint8 *b, size_t at)
{
    return (Uint32)b[at] | (Uint32)b[at + 1] << 8 | (Uint32)b[at + 2] << 16 | (Uint32)b[at + 3] << 24;
}

static float f32_at(const Uint8 *b, size_t at)
{
    const Uint32 bits = u32_at(b, at);
    float f;
    SDL_memcpy(&f, &bits, sizeof f);
    return f;
}

static GltfDesc one_triangle(bool color)
{
    GltfDesc d = { .generator = "test \"quoted\"", .color = color, .primitives = 1 };
    d.vertices[0] = 3;
    d.indices[0] = 3;
    return d;
}

static const GltfVertex TRI[3] = {
    { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }, { 0, 0 }, { 0 }, { 0 }, { 0 } },
    { { 2.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f, 1.0f }, { 0, 0 }, { 0 }, { 0 }, { 0 } },
    { { 0.0f, -1.5f, 0.25f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 0.5f }, { 0, 0 }, { 0 }, { 0 }, { 0 } },
};
static const Uint32 NUMBERS[3] = { 0, 1, 2 };

static bool write_triangle(bool color)
{
    const GltfDesc d = one_triangle(color);
    if (!gltf_begin(&g_w, PATH, &d)) return false;
    return gltf_vertices(&g_w, TRI, 3) && gltf_indices(&g_w, NUMBERS, 3) && gltf_end(&g_w);
}

/* The JSON chunk's text (a copy, '\0'-ended; SDL_free it) and its length. */
static char *json_of(const Uint8 *b, Uint32 *len)
{
    *len = u32_at(b, 12);
    char *text = SDL_malloc((size_t)*len + 1);
    if (text == NULL) return NULL;
    SDL_memcpy(text, b + 20, *len);
    text[*len] = '\0';
    return text;
}

static void test_triangle(void)
{
    REQUIRE(write_triangle(true));
    size_t size = 0;
    Uint8 *b = SDL_LoadFile(PATH, &size);
    REQUIRE(b != NULL && size > 40);
    CHECK(SDL_memcmp(b, "glTF", 4) == 0 && u32_at(b, 4) == 2 && u32_at(b, 8) == size);
    Uint32 jlen = 0;
    char *json = json_of(b, &jlen);
    CHECK(jlen % 4 == 0 && SDL_memcmp(b + 16, "JSON", 4) == 0);
    if (json != NULL) {
        size_t end = SDL_strlen(json);
        while (end > 0 && json[end - 1] == ' ') end--;
        CHECK(end > 0 && json[end - 1] == '}');                       /* the padding is spaces only */
        CHECK(SDL_strstr(json, "\"version\":\"2.0\"") != NULL);
        CHECK(SDL_strstr(json, "\"generator\":\"test ?quoted?\"") != NULL);   /* quotes made safe */
        CHECK(SDL_strstr(json, "\"min\":[0,-1.5,0],\"max\":[2,0,0.25]") != NULL);
        CHECK(SDL_strstr(json, "\"COLOR_0\":2") != NULL && SDL_strstr(json, "\"indices\":3") != NULL);
        CHECK(SDL_strstr(json, "\"byteStride\":28") != NULL);
        SDL_free(json);
    }
    const size_t bin = 20 + jlen;
    REQUIRE(bin + 8 <= size);
    const Uint32 blen = u32_at(b, bin);
    CHECK(blen == 3 * 28 + 3 * 4 && blen % 4 == 0 && SDL_memcmp(b + bin + 4, "BIN\0", 4) == 0);
    CHECK(bin + 8 + blen == size);
    const size_t data = bin + 8;
    CHECK(f32_at(b, data + 28) == 2.0f && f32_at(b, data + 2 * 28 + 4) == -1.5f && f32_at(b, data + 2 * 28 + 8) == 0.25f);
    CHECK(f32_at(b, data + 20) == 1.0f);                               /* the first normal's z */
    CHECK(b[data + 24] == 255 && b[data + 25] == 0 && b[data + 2 * 28 + 27] == 128);   /* colours as bytes, rounded */
    CHECK(u32_at(b, data + 84) == 0 && u32_at(b, data + 88) == 1 && u32_at(b, data + 92) == 2);
    CHECK(gltf_file_size(&(GltfDesc){ 0 }) == 0);
    const GltfDesc d = one_triangle(true);
    CHECK(gltf_file_size(&d) == size);
    /* The same calls, the same bytes. */
    REQUIRE(write_triangle(true));
    size_t size2 = 0;
    Uint8 *b2 = SDL_LoadFile(PATH, &size2);
    CHECK(b2 != NULL && size2 == size && SDL_memcmp(b, b2, size) == 0);
    SDL_free(b2);
    SDL_free(b);
}

static void test_no_color(void)
{
    REQUIRE(write_triangle(false));
    size_t size = 0;
    Uint8 *b = SDL_LoadFile(PATH, &size);
    REQUIRE(b != NULL && size > 40);
    Uint32 jlen = 0;
    char *json = json_of(b, &jlen);
    CHECK(json != NULL && SDL_strstr(json, "COLOR_0") == NULL && SDL_strstr(json, "\"byteStride\":24") != NULL);
    CHECK(json != NULL && SDL_strstr(json, "\"indices\":2") != NULL);
    SDL_free(json);
    CHECK(u32_at(b, 20 + jlen) == 3 * 24 + 3 * 4);
    SDL_free(b);
}

static void test_refusals(void)
{
    REQUIRE(write_triangle(true));
    size_t before = 0;
    Uint8 *old = SDL_LoadFile(PATH, &before);
    REQUIRE(old != NULL);
    /* A number past the vertices: refused, the old file whole, no .tmp left. */
    GltfDesc d = one_triangle(true);
    REQUIRE(gltf_begin(&g_w, PATH, &d));
    CHECK(gltf_vertices(&g_w, TRI, 3));
    const Uint32 bad[3] = { 0, 1, 3 };
    CHECK(!gltf_indices(&g_w, bad, 3));
    CHECK(!gltf_end(&g_w));
    size_t after = 0;
    Uint8 *now = SDL_LoadFile(PATH, &after);
    CHECK(now != NULL && after == before && SDL_memcmp(old, now, before) == 0);
    SDL_free(now);
    SDL_PathInfo info;
    CHECK(!SDL_GetPathInfo("test_gltf_write.glb.tmp", &info));
    /* Numbers before the vertices; missing data; too many vertices. */
    REQUIRE(gltf_begin(&g_w, PATH, &d));
    CHECK(!gltf_indices(&g_w, NUMBERS, 3));
    gltf_abandon(&g_w);
    REQUIRE(gltf_begin(&g_w, PATH, &d));
    CHECK(gltf_vertices(&g_w, TRI, 2));
    CHECK(!gltf_end(&g_w));
    REQUIRE(gltf_begin(&g_w, PATH, &d));
    CHECK(!gltf_vertices(&g_w, TRI, 4));   /* the count is checked before a vertex is read */
    gltf_abandon(&g_w);
    /* Bad counts and a file past 4 GiB. */
    d.indices[0] = 4;
    CHECK(!gltf_begin(&g_w, PATH, &d) && g_w.io == NULL);
    d.indices[0] = 3;
    d.vertices[0] = 200000000u;   /* 5.6 GB of vertices */
    CHECK(gltf_file_size(&d) == 0 && !gltf_begin(&g_w, PATH, &d));
    SDL_free(old);
    (void)SDL_RemovePath(PATH);
}

int main(void)
{
    printf("test_gltf_write\n");
    test_triangle();
    test_no_color();
    test_refusals();
    return test_finish();
}
