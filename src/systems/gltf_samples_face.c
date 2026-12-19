/* =============================================================================
 * systems/gltf_samples_face.c: the face with morph targets (see gltf_samples.h)
 *
 * A head of one box on a neck, with eyes, a mouth and a wound on its
 * front, each a primitive of its own colour, so a morph target that moves
 * a few of their vertices shows: the eyes close, the mouth opens, the
 * wound swells out of the cheek. Every part follows the "head" joint alone
 * (weight 1), so the face nods as one while it morphs. It faces +z.
 *
 * THE TARGETS, each moving few vertices and every number known:
 *   0 "blink"  each eye's top edge (y = EYE_TOP) comes down by
 *              GLTF_SAMPLE_FACE_BLINK to its bottom edge: at 1 the eyes are
 *              shut, a line;
 *   1 "open"   the mouth's bottom edge (y = MOUTH_LOW) goes down by
 *              GLTF_SAMPLE_FACE_OPEN;
 *   2 "swell"  the wound's centre comes out (+z) by GLTF_SAMPLE_FACE_SWELL,
 *              its four edge midpoints by half that, its corners not at
 *              all; the normals of the midpoints lean outwards from the
 *              centre as a dome's do (a normal delta), the centre's stays.
 * The head's own box has none (its deltas NULL: written as zeros).
 *
 * THE CLIPS: "talk" moves the weights alone (open 0, 1, 0 at 0, half and
 * the whole GLTF_SAMPLE_CLIP: linear, so open is 0.5 at a quarter); "nod"
 * turns the head about x (0, GLTF_SAMPLE_NOD radians, 0 at the same times).
 * ============================================================================= */

#include "systems/gltf_samples.h"

#include <SDL3/SDL.h>
#include "systems/gltf_write.h"

static const char *const GENERATOR = "PerDia Engine glTF samples";

/* The parts: the head, the eyes, the mouth, the wound. */
enum { PART_HEAD, PART_EYES, PART_MOUTH, PART_WOUND, PARTS };
static const Uint32 VERTICES[PARTS] = { 24, 8, 4, 9 };
static const Uint32 INDICES[PARTS] = { 36, 12, 6, 24 };
static const float COLOURS[PARTS][4] = {
    { 0.86f, 0.68f, 0.56f, 1.0f }, { 0.07f, 0.07f, 0.09f, 1.0f }, { 0.45f, 0.08f, 0.1f, 1.0f }, { 0.62f, 0.12f, 0.16f, 1.0f },
};
_Static_assert(24 + 8 + 4 + 9 == GLTF_SAMPLE_FACE_VERTICES, "the face's vertices");
_Static_assert(36 + 12 + 6 + 24 == GLTF_SAMPLE_FACE_INDICES, "the face's vertex numbers");

static const float NECK_TO_HEAD = 0.2f;   /* the head joint above the neck joint (the origin) */
static const float FRONT = 0.252f;        /* the features' plane, a hair in front of the head's face (z = 0.25) */
static const float EYE_LOW = GLTF_SAMPLE_FACE_EYE_LOW, EYE_TOP = GLTF_SAMPLE_FACE_EYE_LOW + GLTF_SAMPLE_FACE_BLINK;
static const float MOUTH_LOW = GLTF_SAMPLE_FACE_MOUTH_LOW, MOUTH_TOP = GLTF_SAMPLE_FACE_MOUTH_LOW + 0.04f;

/* ---- The geometry ------------------------------------------------------------------ */

/* Vertex 'v' at (x, y, z) facing 'n', on the head joint alone. */
static void put_vertex(GltfVertex *v, float x, float y, float z, const float n[3])
{
    SDL_memset(v, 0, sizeof *v);
    v->position[0] = x; v->position[1] = y; v->position[2] = z;
    SDL_memcpy(v->normal, n, sizeof v->normal);
    v->joints[0] = 1;   /* "head" */
    v->weights[0] = 1.0f;
}

/* The head: a box 0.5 m wide and deep, 0.6 m tall from y = 0.2 (each face's own normal). */
static void head_geometry(GltfVertex *v, Uint32 *ix)
{
    static const float FACES[6][9] = {   /* normal, then the two axes across (s x t = n) */
        { 1, 0, 0, 0, 0, -1, 0, 1, 0 }, { -1, 0, 0, 0, 0, 1, 0, 1, 0 }, { 0, 1, 0, 1, 0, 0, 0, 0, -1 },
        { 0, -1, 0, 1, 0, 0, 0, 0, 1 }, { 0, 0, 1, 1, 0, 0, 0, 1, 0 },  { 0, 0, -1, -1, 0, 0, 0, 1, 0 },
    };
    static const float A[4] = { -1, 1, 1, -1 }, B[4] = { -1, -1, 1, 1 }, HALF[3] = { 0.25f, 0.3f, 0.25f },
                       CENTRE[3] = { 0.0f, 0.5f, 0.0f };
    for (int f = 0; f < 6; f++) {
        const float *n = FACES[f], *s = &FACES[f][3], *t = &FACES[f][6];
        for (int c = 0; c < 4; c++) {
            float p[3];
            for (int k = 0; k < 3; k++) p[k] = CENTRE[k] + (n[k] + A[c] * s[k] + B[c] * t[k]) * HALF[k];
            put_vertex(&v[f * 4 + c], p[0], p[1], p[2], n);
        }
        const Uint32 o = (Uint32)f * 4u;
        const Uint32 tri[6] = { o, o + 1, o + 2, o, o + 2, o + 3 };
        SDL_memcpy(&ix[f * 6], tri, sizeof tri);
    }
}

/* A flat quad on the front from x0 to x1, y0 to y1: corners low-left, low-right, top-right, top-left. */
static void front_quad(GltfVertex *v, Uint32 *ix, Uint32 first, float x0, float x1, float y0, float y1)
{
    static const float OUT[3] = { 0, 0, 1 };
    put_vertex(&v[first], x0, y0, FRONT, OUT);
    put_vertex(&v[first + 1], x1, y0, FRONT, OUT);
    put_vertex(&v[first + 2], x1, y1, FRONT, OUT);
    put_vertex(&v[first + 3], x0, y1, FRONT, OUT);
    const Uint32 tri[6] = { first, first + 1, first + 2, first, first + 2, first + 3 };
    SDL_memcpy(ix, tri, sizeof tri);
}

/* The wound: a 3 x 3 grid of vertices on the right cheek (as the face sees it: -x) from vertex 'first' of
 * 'v', two triangles a cell (numbered from vertex 0 of 'v', as the other parts are). */
static void wound_geometry(GltfVertex *v, Uint32 *ix, Uint32 first)
{
    v += first;
    static const float OUT[3] = { 0, 0, 1 };
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            put_vertex(&v[r * 3 + c], GLTF_SAMPLE_FACE_WOUND_X + 0.05f * (float)(c - 1), GLTF_SAMPLE_FACE_WOUND_Y + 0.05f * (float)(r - 1),
                       FRONT, OUT);
        }
    }
    int n = 0;
    for (int r = 0; r < 2; r++) {
        for (int c = 0; c < 2; c++) {
            const Uint32 a = first + (Uint32)(r * 3 + c), b = a + 1, d = a + 3, e = a + 4;
            const Uint32 tri[6] = { a, b, e, a, e, d };   /* counter-clockwise seen from +z */
            SDL_memcpy(&ix[n], tri, sizeof tri);
            n += 6;
        }
    }
}

/* ---- The targets ------------------------------------------------------------------- */

static float g_blink[8 * GLTF_TARGET_FLOATS];   /* the eyes' "blink" */
static float g_open[4 * GLTF_TARGET_FLOATS];    /* the mouth's "open" */
static float g_swell[9 * GLTF_TARGET_FLOATS];   /* the wound's "swell" */

static void face_targets(GltfDesc *d)
{
    SDL_memset(g_blink, 0, sizeof g_blink);
    SDL_memset(g_open, 0, sizeof g_open);
    SDL_memset(g_swell, 0, sizeof g_swell);
    for (int eye = 0; eye < 2; eye++) {   /* corners 2 and 3 of each eye: its top edge, down to its bottom */
        g_blink[(eye * 4 + 2) * GLTF_TARGET_FLOATS + 1] = -GLTF_SAMPLE_FACE_BLINK;
        g_blink[(eye * 4 + 3) * GLTF_TARGET_FLOATS + 1] = -GLTF_SAMPLE_FACE_BLINK;
    }
    g_open[0 * GLTF_TARGET_FLOATS + 1] = -GLTF_SAMPLE_FACE_OPEN;   /* corners 0 and 1: the bottom edge */
    g_open[1 * GLTF_TARGET_FLOATS + 1] = -GLTF_SAMPLE_FACE_OPEN;
    g_swell[4 * GLTF_TARGET_FLOATS + 2] = GLTF_SAMPLE_FACE_SWELL;   /* the centre, straight out */
    static const int MIDS[4] = { 1, 3, 5, 7 };                      /* below, left, right, above the centre */
    static const float LEAN[4][2] = { { 0, -1 }, { -1, 0 }, { 1, 0 }, { 0, 1 } };
    for (int k = 0; k < 4; k++) {
        float *t = &g_swell[MIDS[k] * GLTF_TARGET_FLOATS];
        t[2] = 0.5f * GLTF_SAMPLE_FACE_SWELL;
        t[3] = 0.6f * LEAN[k][0];   /* the normal leans away from the centre, as a dome's */
        t[4] = 0.6f * LEAN[k][1];
    }
    d->targets = GLTF_SAMPLE_FACE_TARGETS;
    SDL_strlcpy(d->target_name[0], "blink", sizeof d->target_name[0]);
    SDL_strlcpy(d->target_name[1], "open", sizeof d->target_name[1]);
    SDL_strlcpy(d->target_name[2], "swell", sizeof d->target_name[2]);
    d->target_delta[PART_EYES][0] = g_blink;
    d->target_delta[PART_MOUTH][1] = g_open;
    d->target_delta[PART_WOUND][2] = g_swell;   /* every other part's target: NULL, zeros */
}

/* ---- The skeleton and the clips ------------------------------------------------------- */

static void face_joints(GltfDesc *d)
{
    static const char *const NAMES[2] = { "neck", "head" };
    d->joints = 2;
    for (int j = 0; j < 2; j++) {
        GltfJoint *jt = &d->joint[j];
        SDL_strlcpy(jt->name, NAMES[j], sizeof jt->name);
        jt->parent = j - 1;
        jt->translation[1] = j == 1 ? NECK_TO_HEAD : 0.0f;
        jt->rotation[3] = 1.0f;
        for (int k = 0; k < 3; k++) jt->scale[k] = 1.0f;
        for (int k = 0; k < 16; k++) jt->inverse_bind[k] = (k % 5 == 0) ? 1.0f : 0.0f;
        jt->inverse_bind[13] = j == 1 ? -NECK_TO_HEAD : 0.0f;   /* back down by its place */
    }
}

static const float CLIP_TIMES[3] = { 0.0f, 0.5f * GLTF_SAMPLE_CLIP, GLTF_SAMPLE_CLIP };
static const float TALK[9] = { 0, 0, 0, 0, 1, 0, 0, 0, 0 };   /* blink, open, swell at each key */
static float g_nod[12];

static void face_clips(GltfDesc *d)
{
    const float half = 0.5f * GLTF_SAMPLE_NOD;
    const float turned[4] = { SDL_sinf(half), 0.0f, 0.0f, SDL_cosf(half) };   /* about x: the face looks down */
    SDL_memset(g_nod, 0, sizeof g_nod);
    g_nod[3] = g_nod[11] = 1.0f;
    SDL_memcpy(&g_nod[4], turned, sizeof turned);
    d->clips = 2;
    SDL_strlcpy(d->clip_name[0], "talk", sizeof d->clip_name[0]);
    SDL_strlcpy(d->clip_name[1], "nod", sizeof d->clip_name[1]);
    d->channel[0] = (GltfChannel){ 0, 0, GLTF_TARGET_WEIGHTS, GLTF_INTERP_LINEAR, 3, CLIP_TIMES, TALK };
    d->channel[1] = (GltfChannel){ 1, 1, GLTF_TARGET_ROTATION, GLTF_INTERP_LINEAR, 3, CLIP_TIMES, g_nod };
    d->channels = 2;
}

bool gltf_sample_face(const char *path)
{
    static GltfVertex v[GLTF_SAMPLE_FACE_VERTICES];   /* statics, not the stack */
    static Uint32 ix[GLTF_SAMPLE_FACE_INDICES];
    static GltfDesc d;
    static GltfWriter w;   /* about 90 KB */
    head_geometry(v, ix);
    front_quad(v, &ix[36], 24, 0.06f, 0.16f, EYE_LOW, EYE_TOP);           /* the left eye (+x) ... */
    front_quad(v, &ix[42], 28, -0.16f, -0.06f, EYE_LOW, EYE_TOP);         /* ... and the right */
    front_quad(v, &ix[48], 32, -0.1f, 0.1f, MOUTH_LOW, MOUTH_TOP);
    wound_geometry(v, &ix[54], 36);
    SDL_memset(&d, 0, sizeof d);
    d.generator = GENERATOR;
    d.primitives = PARTS;
    d.materials = true;
    d.skin = true;
    for (int p = 0; p < PARTS; p++) {
        d.vertices[p] = VERTICES[p];
        d.indices[p] = INDICES[p];
        SDL_memcpy(d.material[p].base_color, COLOURS[p], sizeof d.material[p].base_color);
        d.material[p].roughness = 1.0f;
    }
    face_joints(&d);
    face_targets(&d);
    face_clips(&d);
    if (!gltf_begin(&w, path, &d)) return false;
    /* Each part's vertex numbers counted from its own first vertex (as the writer wants them). */
    Uint32 first = 0, at = 0;
    bool ok = true;
    for (int p = 0; ok && p < PARTS; p++) {
        Uint32 local[36];
        for (Uint32 i = 0; i < INDICES[p]; i++) local[i] = ix[at + i] - first;
        ok = gltf_vertices(&w, &v[first], VERTICES[p]) && gltf_indices(&w, local, INDICES[p]);
        first += VERTICES[p];
        at += INDICES[p];
    }
    if (!ok) {
        gltf_abandon(&w);
        return false;
    }
    return gltf_end(&w);
}
