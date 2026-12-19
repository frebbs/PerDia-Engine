/* =============================================================================
 * systems/gltf_samples_materials.c: the materials sample (see gltf_samples.h)
 *
 * glTF's metallic-roughness model, part by part, written from code: a grid
 * of balls by metalness and roughness, a brick panel with a normal picture
 * and an occlusion packed with its roughness, a glowing strip, a cut-out
 * leaf and a pane of glass. Every picture is made here from a few lines of
 * arithmetic, written as a PNG (gltf_sample_png) and put inside the file by
 * the writer (systems/gltf_write.h); every number the tests read back is
 * one of gltf_samples.h's.
 *
 * TANGENTS are written with every vertex in glTF's own handedness (the
 * bitangent, cross(normal, tangent) * w, points UP a picture, the way a
 * normal picture's green leans): on the flat parts u runs along +x and the
 * pictures stand upright (their top at +y), so w is +1; on a ball u runs
 * round its axis eastwards and v from its top pole down, so the bitangent
 * points north and w is +1 too.
 * ============================================================================= */

#include "systems/gltf_samples.h"

#include <SDL3/SDL.h>
#include "systems/gltf_write.h"

static const char *const GENERATOR = "PerDia Engine glTF samples";

enum {
    AROUND = 32, DOWN = 16,                                /* a ball's segments round and from pole to pole (finer: the
                                                            * shadow of a coarse ball's facets cuts across its smooth light) */
    BALL_VERTICES = (AROUND + 1) * (DOWN + 1),             /* a seam of doubled vertices: 561 */
    BALL_INDICES = AROUND * DOWN * 6,                      /* 3072 */
    PIC = GLTF_SAMPLE_MATERIAL_PICTURE,
    PIC_PANEL_COLOUR = 1, PIC_PANEL_PACKED, PIC_PANEL_NORMAL, PIC_STRIP, PIC_LEAF,   /* the pictures, counted from 1 */
};

static const float BALL_SPACING = 0.8f;   /* metres between the balls' centres */
static const float BALL_LEFT = -1.8f;     /* the first column's centre, x */
static const float BALL_LOW = 0.45f;      /* the first row's centre, y */
static const float BRICK_BEVEL = 0.18f;   /* a brick's bevelled edge, as a share of its height */

/* ---- Geometry ------------------------------------------------------------------- */

/* A quad facing +z, centred at (cx, cy, z), 'hw' x 'hh' half extents, its
 * picture upright (u along +x, v down from its top): 4 vertices of 'colour'. */
static void quad(GltfVertex *v, Uint32 *ix, float cx, float cy, float z, float hw, float hh, const float colour[4])
{
    static const float SX[4] = { -1, 1, 1, -1 }, SY[4] = { 1, 1, -1, -1 };   /* top left, top right, bottom right, bottom left */
    for (int i = 0; i < 4; i++) {
        SDL_memset(&v[i], 0, sizeof v[i]);
        v[i].position[0] = cx + SX[i] * hw;
        v[i].position[1] = cy + SY[i] * hh;
        v[i].position[2] = z;
        v[i].normal[2] = 1.0f;
        v[i].uv[0] = (SX[i] + 1.0f) * 0.5f;
        v[i].uv[1] = (1.0f - SY[i]) * 0.5f;
        v[i].tangent[0] = 1.0f;
        v[i].tangent[3] = 1.0f;   /* glTF's handedness: the bitangent up the picture, +y */
        SDL_memcpy(v[i].color, colour, sizeof v[i].color);
    }
    const Uint32 order[6] = { 0, 3, 1, 1, 3, 2 };   /* counter-clockwise seen from +z */
    SDL_memcpy(ix, order, sizeof order);
}

/* A ball of radius 'r' round (cx, cy, 0): BALL_VERTICES vertices, BALL_INDICES numbers. */
static void ball(GltfVertex *v, Uint32 *ix, float cx, float cy, float r)
{
    static const float WHITE[4] = { 1, 1, 1, 1 };
    Uint32 k = 0;
    for (int row = 0; row <= DOWN; row++) {
        for (int col = 0; col <= AROUND; col++) {
            const float u = (float)col / (float)AROUND, w = (float)row / (float)DOWN;
            const float lon = u * 2.0f * SDL_PI_F, lat = w * SDL_PI_F;   /* lat: 0 at the top pole */
            const float n[3] = { SDL_sinf(lat) * SDL_sinf(lon), SDL_cosf(lat), SDL_sinf(lat) * SDL_cosf(lon) };
            GltfVertex *out = &v[k++];
            SDL_memset(out, 0, sizeof *out);
            out->position[0] = cx + n[0] * r;
            out->position[1] = cy + n[1] * r;
            out->position[2] = n[2] * r;
            SDL_memcpy(out->normal, n, sizeof n);
            out->uv[0] = u;
            out->uv[1] = w;
            /* The way u grows: east round the axis (the point's turn about y), whatever the latitude. */
            out->tangent[0] = SDL_cosf(lon);
            out->tangent[2] = -SDL_sinf(lon);
            out->tangent[3] = 1.0f;   /* cross(normal, east) is north: up the picture */
            SDL_memcpy(out->color, WHITE, sizeof WHITE);
        }
    }
    k = 0;
    for (int row = 0; row < DOWN; row++) {
        for (int col = 0; col < AROUND; col++) {
            const Uint32 a = (Uint32)(row * (AROUND + 1) + col), b = a + 1u, c = a + (Uint32)(AROUND + 1), d = c + 1u;
            ix[k++] = a; ix[k++] = c; ix[k++] = b;
            ix[k++] = b; ix[k++] = c; ix[k++] = d;
        }
    }
}

/* ---- Pictures ------------------------------------------------------------------- */

static Uint8 byte_of(float v)
{
    return (Uint8)(SDL_clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* Where texel (x, y) of the panel lies among its bricks: 'fu', 'fv' 0..1
 * across and down its brick (each row of bricks set half a brick along),
 * which brick ('id'), and whether it is mortar. */
static bool brick_at(int x, int y, float *fu, float *fv, int *id)
{
    const float rows = 4.0f, cols = 2.0f;
    const float tv = ((float)y + 0.5f) / (float)PIC * rows;
    const int row = (int)tv;
    const float tu = ((float)x + 0.5f) / (float)PIC * cols + (row % 2 == 0 ? 0.0f : 0.5f);
    *fu = tu - SDL_floorf(tu);
    *fv = tv - (float)row;
    *id = row * 3 + (int)SDL_floorf(tu);
    const float mortar = 0.06f;
    return *fu < mortar * 0.5f || *fu > 1.0f - mortar * 0.5f || *fv < mortar || *fv > 1.0f - mortar;
}

/* The panel's three pictures: colour, packed (R occlusion, G roughness, B metalness) and normal (glTF's). */
static void panel_pictures(Uint8 *colour, Uint8 *packed, Uint8 *normal)
{
    for (int y = 0; y < PIC; y++) {
        for (int x = 0; x < PIC; x++) {
            float fu, fv;
            int id;
            const bool mortar = brick_at(x, y, &fu, &fv, &id);
            const size_t at = ((size_t)y * PIC + (size_t)x) * 4u;
            const float shade = 0.85f + 0.15f * (float)((id * 7) % 5) / 4.0f;   /* each brick a little its own */
            colour[at] = byte_of(mortar ? 0.55f : 0.62f * shade);
            colour[at + 1] = byte_of(mortar ? 0.53f : 0.27f * shade);
            colour[at + 2] = byte_of(mortar ? 0.50f : 0.18f * shade);
            colour[at + 3] = 255;
            /* The brick's edge: how far into its bevel, 0 (flat) .. 1 (at the mortar), and which way it leans. */
            float lx = 0.0f, ly = 0.0f;
            const float bevel_u = BRICK_BEVEL * 0.5f;   /* bricks are twice as long as tall: half the share along */
            if (!mortar && fu < bevel_u) lx = -(1.0f - fu / bevel_u);
            if (!mortar && fu > 1.0f - bevel_u) lx = 1.0f - (1.0f - fu) / bevel_u;
            if (!mortar && fv < BRICK_BEVEL) ly = 1.0f - fv / BRICK_BEVEL;                      /* the top edge leans up */
            if (!mortar && fv > 1.0f - BRICK_BEVEL) ly = -(1.0f - (1.0f - fv) / BRICK_BEVEL);   /* the bottom edge down */
            const float lean = 0.7f;
            float n[3] = { lx * lean, ly * lean, 1.0f };
            const float len = SDL_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            for (int k = 0; k < 3; k++) normal[at + (size_t)k] = byte_of(n[k] / len * 0.5f + 0.5f);
            normal[at + 3] = 255;
            const float edge = SDL_max(SDL_fabsf(lx), SDL_fabsf(ly));
            packed[at] = byte_of(mortar ? 0.35f : 1.0f - 0.25f * edge);   /* occlusion: the grooves are dark */
            packed[at + 1] = byte_of(mortar ? 1.0f : 0.7f);                /* roughness */
            packed[at + 2] = 0;                                            /* no metal */
            packed[at + 3] = 255;
        }
    }
}

/* The strip's glow: bars along it, bright and dim. */
static void strip_picture(Uint8 *glow)
{
    for (int y = 0; y < PIC; y++) {
        for (int x = 0; x < PIC; x++) {
            const size_t at = ((size_t)y * PIC + (size_t)x) * 4u;
            const Uint8 g = (x / 4) % 2 == 0 ? 255 : 40;
            glow[at] = glow[at + 1] = glow[at + 2] = g;
            glow[at + 3] = 255;
        }
    }
}

/* The leaf: a pointed oval along the picture's diagonal, its edge toothed, a
 * paler vein; its coverage (alpha) 255 inside, 0 outside. */
static void leaf_picture(Uint8 *px)
{
    for (int y = 0; y < PIC; y++) {
        for (int x = 0; x < PIC; x++) {
            const float u = ((float)x + 0.5f) / (float)PIC * 2.0f - 1.0f, v = ((float)y + 0.5f) / (float)PIC * 2.0f - 1.0f;
            const float along = (u - v) * 0.7071f, across = (u + v) * 0.7071f;   /* the diagonal, and square to it */
            const float half = 0.42f * (1.0f - along * along) * (1.0f + 0.08f * SDL_sinf(along * 40.0f));   /* toothed */
            const bool inside = SDL_fabsf(along) < 0.98f && SDL_fabsf(across) < half;
            const bool vein = SDL_fabsf(across) < 0.025f;
            const size_t at = ((size_t)y * PIC + (size_t)x) * 4u;
            px[at] = byte_of(vein ? 0.55f : 0.22f);
            px[at + 1] = byte_of(vein ? 0.75f : 0.52f + 0.1f * along);
            px[at + 2] = byte_of(vein ? 0.35f : 0.12f);
            px[at + 3] = inside ? 255 : 0;
        }
    }
}

/* ---- The file --------------------------------------------------------------------- */

/* The description: twenty parts, their materials and the five pictures ('png', 'bytes': each picture's). */
static void describe(GltfDesc *d, Uint8 *const png[GLTF_SAMPLE_MATERIALS_PICTURES], const Uint32 bytes[GLTF_SAMPLE_MATERIALS_PICTURES])
{
    static const float ROUGH[4] = GLTF_SAMPLE_BALL_ROUGH;
    SDL_memset(d, 0, sizeof *d);
    d->generator = GENERATOR;
    d->primitives = GLTF_SAMPLE_MATERIALS_PARTS;
    d->color = d->uv = d->tangent = d->materials = true;
    for (int b = 0; b < GLTF_SAMPLE_BALLS; b++) {
        d->vertices[b] = BALL_VERTICES;
        d->indices[b] = BALL_INDICES;
        d->material[b] = (GltfMaterial){ .base_color = { GLTF_SAMPLE_BALL_COLOUR_R, GLTF_SAMPLE_BALL_COLOUR_G, GLTF_SAMPLE_BALL_COLOUR_B, 1.0f },
                                         .metallic = (float)(b / 4) / 3.0f, .roughness = ROUGH[b % 4] };
    }
    for (int p = GLTF_SAMPLE_PANEL; p < GLTF_SAMPLE_MATERIALS_PARTS; p++) {
        d->vertices[p] = 4;
        d->indices[p] = 6;
    }
    GltfMaterial *panel = &d->material[GLTF_SAMPLE_PANEL];
    *panel = (GltfMaterial){ .base_color = { 1, 1, 1, 1 }, .metallic = 1.0f, .roughness = 1.0f,
                             .normal_scale = GLTF_SAMPLE_NORMAL_SCALE, .occlusion_strength = GLTF_SAMPLE_OCCLUSION };
    panel->picture[GLTF_SLOT_BASE] = PIC_PANEL_COLOUR;
    panel->picture[GLTF_SLOT_METAL_ROUGH] = PIC_PANEL_PACKED;   /* one picture, two slots: glTF's packing */
    panel->picture[GLTF_SLOT_OCCLUSION] = PIC_PANEL_PACKED;
    panel->picture[GLTF_SLOT_NORMAL] = PIC_PANEL_NORMAL;
    GltfMaterial *strip = &d->material[GLTF_SAMPLE_STRIP];
    *strip = (GltfMaterial){ .base_color = { 0.1f, 0.1f, 0.1f, 1 }, .roughness = 0.5f,
                             .emissive = { GLTF_SAMPLE_STRIP_GLOW_R, GLTF_SAMPLE_STRIP_GLOW_G, GLTF_SAMPLE_STRIP_GLOW_B },
                             .emissive_strength = GLTF_SAMPLE_STRIP_STRENGTH };
    strip->picture[GLTF_SLOT_EMISSIVE] = PIC_STRIP;
    GltfMaterial *leaf = &d->material[GLTF_SAMPLE_LEAF];
    *leaf = (GltfMaterial){ .base_color = { 1, 1, 1, 1 }, .roughness = 0.6f, .alpha = GLTF_ALPHA_MASK,
                            .alpha_cutoff = GLTF_SAMPLE_LEAF_CUTOFF, .double_sided = true };
    leaf->picture[GLTF_SLOT_BASE] = PIC_LEAF;
    d->material[GLTF_SAMPLE_PANE] = (GltfMaterial){ .base_color = { 0.8f, 0.9f, 0.95f, GLTF_SAMPLE_PANE_ALPHA }, .roughness = 0.05f,
                                                    .alpha = GLTF_ALPHA_BLEND, .double_sided = true };
    d->pictures = GLTF_SAMPLE_MATERIALS_PICTURES;
    for (int i = 0; i < GLTF_SAMPLE_MATERIALS_PICTURES; i++) d->picture[i] = (GltfPicture){ .png = png[i], .bytes = bytes[i] };
    d->picture[PIC_LEAF - 1].wrap_u = d->picture[PIC_LEAF - 1].wrap_v = GLTF_WRAP_CLAMP;   /* a leaf does not repeat */
}

/* Part 'p''s vertices and numbers (counted from its own first vertex), into 'v' and 'ix'. */
static void part_geometry(int p, GltfVertex *v, Uint32 *ix)
{
    static const float WHITE[4] = { 1, 1, 1, 1 }, BLUE[4] = { 0.8f, 0.9f, 1.0f, 1.0f };
    if (p < GLTF_SAMPLE_BALLS) {
        ball(v, ix, BALL_LEFT + BALL_SPACING * (float)(p % 4), BALL_LOW + BALL_SPACING * (float)(p / 4), GLTF_SAMPLE_BALL_RADIUS);
    } else if (p == GLTF_SAMPLE_PANEL) {
        quad(v, ix, 2.0f, 2.0f, 0.0f, 0.8f, 0.6f, WHITE);
    } else if (p == GLTF_SAMPLE_STRIP) {
        quad(v, ix, 2.0f, 1.25f, 0.0f, 0.8f, 0.07f, WHITE);
    } else if (p == GLTF_SAMPLE_LEAF) {
        quad(v, ix, 1.6f, 0.55f, 0.3f, 0.42f, 0.42f, WHITE);
    } else {
        quad(v, ix, 2.45f, 0.55f, 0.6f, 0.3f, 0.45f, BLUE);
    }
}

/* The five pictures as PNGs (SDL_free each); false when one could not be made. */
static bool make_pngs(Uint8 *png[GLTF_SAMPLE_MATERIALS_PICTURES], Uint32 bytes[GLTF_SAMPLE_MATERIALS_PICTURES])
{
    static Uint8 colour[PIC * PIC * 4], packed[PIC * PIC * 4], normal[PIC * PIC * 4], strip[PIC * PIC * 4], leaf[PIC * PIC * 4];
    panel_pictures(colour, packed, normal);
    strip_picture(strip);
    leaf_picture(leaf);
    const Uint8 *const pixels[GLTF_SAMPLE_MATERIALS_PICTURES] = { colour, packed, normal, strip, leaf };
    bool ok = true;
    for (int i = 0; i < GLTF_SAMPLE_MATERIALS_PICTURES; i++) {
        png[i] = gltf_sample_png(pixels[i], PIC, PIC, &bytes[i]);
        ok = ok && png[i] != NULL;
    }
    return ok;
}

bool gltf_sample_materials(const char *path)
{
    static GltfWriter w;   /* about 90 KB: a static, not the stack */
    static GltfDesc d;
    Uint8 *png[GLTF_SAMPLE_MATERIALS_PICTURES] = { NULL };
    Uint32 bytes[GLTF_SAMPLE_MATERIALS_PICTURES] = { 0 };
    bool ok = make_pngs(png, bytes);
    if (ok) describe(&d, png, bytes);
    ok = ok && gltf_begin(&w, path, &d);
    for (int p = 0; ok && p < GLTF_SAMPLE_MATERIALS_PARTS; p++) {
        static GltfVertex v[BALL_VERTICES];   /* 45 KB: a static, not the stack */
        static Uint32 ix[BALL_INDICES];
        part_geometry(p, v, ix);
        ok = gltf_vertices(&w, v, d.vertices[p]) && gltf_indices(&w, ix, d.indices[p]);
        if (!ok) gltf_abandon(&w);
    }
    ok = ok && gltf_end(&w);   /* the pictures are borrowed until here */
    for (int i = 0; i < GLTF_SAMPLE_MATERIALS_PICTURES; i++) SDL_free(png[i]);
    if (!ok) SDL_Log("glTF samples: the materials could not be written to %s", path != NULL ? path : "(none)");
    return ok;
}
