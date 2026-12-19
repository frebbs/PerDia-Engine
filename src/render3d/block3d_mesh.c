/* =============================================================================
 * render3d/block3d_mesh.c: the mesher (see block3d_mesh.h)
 *
 * One pass over the padded section notes each cell's sight (and whether it
 * is a plant); then, for each of the three runs that has any cell, each of
 * the six directions and each of the sixteen layers along it: the layer's
 * faces of that run are worked out into a 16 x 16 picture of KEYS (everything
 * a face's look depends on, packed into one 64-bit number, so "equal" is one
 * comparison), and the picture is merged greedily into quads. Plants follow
 * the cubes of the cutout run.
 *
 * A KEY: bits 0-11 the kind, 12-15 the state, 16 mergeable (its four corners
 * alike), 17-20 its height less one (16ths: a lowered liquid's top), 21-28
 * the four corners' ao (2 bits each), 29-44 their sky light, 45-60 their
 * block light (4 bits each), 61 a face is there. 0: no face.
 * ============================================================================= */
#include "render3d/block3d_mesh.h"

/* The padded section's index of (x, y, z), each -1..16. */
static inline int pad_at(int x, int y, int z)
{
    return ((y + 1) * BLOCK3_PADDED_EDGE + (z + 1)) * BLOCK3_PADDED_EDGE + (x + 1);
}

/* Each direction's step (-x +x -y +y -z +z, block3_neighbours' order). */
static const int STEP[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };

enum { SIGHT_PLANT = 4 };   /* scratch->sight's value for a plant: a CUTOUT kind that is not SOLID */

/* The key's fields. */
#define KEY_MERGE    (1ull << 16)
#define KEY_PRESENT  (1ull << 61)
static inline Uint32 key_kind(Uint64 k) { return (Uint32)(k & 0xFFFu); }
static inline Uint32 key_state(Uint64 k) { return (Uint32)((k >> 12) & 15u); }
static inline Uint32 key_height(Uint64 k) { return (Uint32)((k >> 17) & 15u) + 1u; }
static inline Uint32 key_ao(Uint64 k, int c) { return (Uint32)((k >> (21 + 2 * c)) & 3u); }
static inline Uint32 key_sky(Uint64 k, int c) { return (Uint32)((k >> (29 + 4 * c)) & 15u); }
static inline Uint32 key_light(Uint64 k, int c) { return (Uint32)((k >> (45 + 4 * c)) & 15u); }

/* ---- Small public helpers ------------------------------------------------------------------------- */

bool block3_mesh_is_plant(const Block3Kind *kind)
{
    return kind->sight == BLOCK3_SIGHT_CUTOUT && (kind->flags & BLOCK3_SOLID) == 0;
}

int block3_mesh_output_of(const Block3Kind *kind)
{
    switch (kind->sight) {
    case BLOCK3_SIGHT_OPAQUE: return BLOCK3_MESH_OPAQUE;
    case BLOCK3_SIGHT_CUTOUT: return BLOCK3_MESH_CUTOUT;
    case BLOCK3_SIGHT_CLEAR: return BLOCK3_MESH_CLEAR;
    default: return -1;
    }
}

Uint32 block3_mesh_liquid_top(Uint32 state)
{
    const Uint32 level = state & 7u;
    return level >= 6u ? 2u : 14u - 2u * level;
}

Uint32 block3_mesh_total(const Block3MeshCounts *n)
{
    return n->quads[0] + n->quads[1] + n->quads[2];
}

Block3MeshVertex block3_mesh_pack(const Block3MeshCorner *c)
{
    Block3MeshVertex v;
    v.a = (c->x & 511u) | ((c->y & 511u) << 9) | ((c->z & 511u) << 18) | ((c->face & 7u) << 27) | ((c->ao & 3u) << 30);
    v.b = (c->kind & 0xFFFu) | ((c->state & 15u) << 12) | ((c->sky & 15u) << 16) | ((c->light & 15u) << 20) |
          ((c->picture & 255u) << 24);
    return v;
}

Block3MeshCorner block3_mesh_unpack(Block3MeshVertex v)
{
    Block3MeshCorner c;
    c.x = v.a & 511u;
    c.y = (v.a >> 9) & 511u;
    c.z = (v.a >> 18) & 511u;
    c.face = (v.a >> 27) & 7u;
    c.ao = v.a >> 30;
    c.kind = v.b & 0xFFFu;
    c.state = (v.b >> 12) & 15u;
    c.sky = (v.b >> 16) & 15u;
    c.light = (v.b >> 20) & 15u;
    c.picture = v.b >> 24;
    return c;
}

/* ---- One face's key -------------------------------------------------------------------------------- */

/* What the mesher keeps while it runs: the input, the scratch, the output and where it has got to. */
typedef struct Mesher {
    const Block3MeshInput *in;
    Block3MeshScratch     *s;
    Block3MeshVertex      *out;
    Uint32                 quads;   /* quads written so far, all runs */
} Mesher;

static inline Block3Cell cell_at(const Mesher *m, int i) { return m->in->cells[i]; }
static inline bool opaque_at(const Mesher *m, int i) { return m->s->sight[i] == BLOCK3_SIGHT_OPAQUE; }

/* How far apart neighbours are in the padded section along x, y and z, and each direction's step there. */
static const int STRIDE[3] = { 1, BLOCK3_PADDED_EDGE * BLOCK3_PADDED_EDGE, BLOCK3_PADDED_EDGE };
static const int DELTA[6] = { -1, 1, -BLOCK3_PADDED_EDGE * BLOCK3_PADDED_EDGE, BLOCK3_PADDED_EDGE * BLOCK3_PADDED_EDGE,
                              -BLOCK3_PADDED_EDGE, BLOCK3_PADDED_EDGE };

/* The sky and block light of padded cell 'i' from the light's byte (sky in the high four bits, block light in the
 * low four: physics/blocklight3d.h); with no light given, 15 and 'own' (the face's kind's light). */
static inline Uint32 sky_at(const Mesher *m, int i) { return m->in->light != NULL ? (Uint32)(m->in->light[i] >> 4) : 15u; }
static inline Uint32 light_at(const Mesher *m, int i, Uint32 own)
{
    return m->in->light != NULL ? (Uint32)(m->in->light[i] & 15u) : own;
}

/* One corner's sky and block light: the average of the cells outside it that are not opaque ('cells', 'open');
 * none open (a lowered top under rock): the face's own cell 'self'. Packed into the key at corner 'c'. */
static Uint64 corner_light(const Mesher *m, const int cells[4], const bool open[4], int self, Uint32 own, int c)
{
    Uint32 sky = 0, light = 0, n = 0;
    for (int j = 0; j < 4; j++) {
        if (!open[j]) continue;
        sky += sky_at(m, cells[j]);
        light += light_at(m, cells[j], own);
        n++;
    }
    if (n == 0) {
        sky = sky_at(m, self);
        light = light_at(m, self, own);
        n = 1;
    }
    return ((Uint64)((sky + n / 2) / n) << (29 + 4 * c)) | ((Uint64)((light + n / 2) / n) << (45 + 4 * c));
}

/* The corners' shading and light of the face of padded cell 'self' in direction 'f' (the outside layer is the
 * cells across the face: each corner's two sides and the cell across the corner), as key bits. */
static Uint64 corners(const Mesher *m, int self, int f, Uint32 own_light)
{
    const int a = f / 2, u = (a + 1) % 3, v = (a + 2) % 3;
    const int oi = self + DELTA[f];
    const bool lit = m->in->light != NULL;
    const bool shade = (m->in->flags & BLOCK3_MESH_NO_SHADE) == 0;
    Uint64 k = 0;
    for (int c = 0; c < 4; c++) {
        const int i1 = oi + ((c == 1 || c == 2) ? STRIDE[u] : -STRIDE[u]);
        const int i2 = oi + (c >= 2 ? STRIDE[v] : -STRIDE[v]);
        const int ic = i1 + i2 - oi;
        const Uint32 s1 = opaque_at(m, i1), s2 = opaque_at(m, i2), sc = opaque_at(m, ic);
        const Uint32 ao = !shade ? 3u : (s1 && s2) ? 0u : 3u - (s1 + s2 + sc);
        k |= (Uint64)ao << (21 + 2 * c);
        if (lit) {   /* smooth light (the cell across the corner only when a side lets it through) */
            const int cells[4] = { oi, i1, i2, ic };
            const bool open[4] = { !opaque_at(m, oi), !s1, !s2, !sc && !(s1 && s2) };
            k |= corner_light(m, cells, open, self, own_light, c);
        } else {
            k |= ((Uint64)15u << (29 + 4 * c)) | ((Uint64)(own_light & 15u) << (45 + 4 * c));
        }
    }
    return k;
}

/* True when the four corners of key 'k' are alike (the face may merge). */
static bool corners_alike(Uint64 k)
{
    for (int c = 1; c < 4; c++) {
        if (key_ao(k, c) != key_ao(k, 0) || key_sky(k, c) != key_sky(k, 0) || key_light(k, c) != key_light(k, 0)) return false;
    }
    return true;
}

/* The run of a sight (-1: none, as air and plants make no cube faces). */
static int run_of_sight(Uint32 sight)
{
    return sight == BLOCK3_SIGHT_OPAQUE ? BLOCK3_MESH_OPAQUE : sight == BLOCK3_SIGHT_CUTOUT ? BLOCK3_MESH_CUTOUT
         : sight == BLOCK3_SIGHT_CLEAR  ? BLOCK3_MESH_CLEAR  : -1;
}

/* Notes which faces of section cell (x, y, z) are seen (bits of scratch->faces), its run and its height (a
 * lowered liquid's top), and the layers each run's directions have faces in. */
static void note_cell(Mesher *m, int x, int y, int z)
{
    const int i = block3_index((Uint32)x, (Uint32)y, (Uint32)z), c = pad_at(x, y, z);
    const Uint32 sight = m->s->sight[c];
    const int run = run_of_sight(sight);
    m->s->faces[i] = 0;
    if (run < 0) return;
    const Block3Cell cell = cell_at(m, c);
    const Block3Kind *kind = block3_kind(m->in->kinds, m->in->kind_count, cell);
    /* A liquid at a level, with not the same liquid above: its top lowered, its sides as tall. */
    Uint32 height = 16u;
    if ((kind->flags & BLOCK3_LIQUID) != 0 && kind->state_use == BLOCK3_STATE_LEVEL &&
        block3_kind_of(cell_at(m, c + DELTA[3])) != block3_kind_of(cell)) {
        height = block3_mesh_liquid_top(block3_state_of(cell));
    }
    m->s->height[i] = (Uint8)height;
    m->s->run[i] = (Uint8)run;
    const int at[3] = { x, y, z };
    Uint8 bits = 0;
    for (int f = 0; f < 6; f++) {
        const int n = c + DELTA[f];
        bool seen = m->s->sight[n] != BLOCK3_SIGHT_OPAQUE;
        if (seen && sight == BLOCK3_SIGHT_CLEAR) seen = block3_kind_of(cell_at(m, n)) != block3_kind_of(cell);
        if (f == 3 && height < 16u) seen = true;   /* a lowered top shows even under rock */
        if (!seen) continue;
        bits |= (Uint8)(1u << f);
        m->s->layers[run][f] |= (Uint16)(1u << at[f / 2]);
    }
    m->s->faces[i] = bits;
}

/* The key of the face of section cell (x, y, z) in direction 'f' (noted as seen, of the run being made). */
static Uint64 face_key(const Mesher *m, int x, int y, int z, int f)
{
    const int i = block3_index((Uint32)x, (Uint32)y, (Uint32)z), c = pad_at(x, y, z);
    const Block3Cell cell = cell_at(m, c);
    const Block3Kind *kind = block3_kind(m->in->kinds, m->in->kind_count, cell);
    Uint32 height = m->s->height[i];
    if (f == 2) height = 16u;   /* the bottom is where it always is */
    Uint64 k = KEY_PRESENT | (Uint64)block3_kind_of(cell) | ((Uint64)block3_state_of(cell) << 12) | ((Uint64)(height - 1u) << 17);
    k |= corners(m, c, f, kind->light);
    if ((m->in->flags & BLOCK3_MESH_NO_MERGE) == 0 && corners_alike(k)) k |= KEY_MERGE;
    return k;
}

/* ---- Quads out ------------------------------------------------------------------------------------- */

/* A quad's four corners in sixteenths, in the order the face winds seen from outside. */
typedef struct Quad16 {
    Uint32 p[4][3];
} Quad16;

/* Writes one quad of face 'f' with corners 'q' and per-corner values from key 'k' ('corner[i]': which of the
 * key's corners q->p[i] is), split along the diagonal joining the brighter pair. */
static void emit(Mesher *m, int f, const Quad16 *q, const int corner[4], Uint64 k)
{
    int order[4] = { 0, 1, 2, 3 };
    const Uint32 d02 = key_ao(k, corner[0]) + key_ao(k, corner[2]), d13 = key_ao(k, corner[1]) + key_ao(k, corner[3]);
    if (d13 > d02) {   /* the other diagonal: turned by one place, so 0 1 2, 0 2 3 joins the old 1 and 3 */
        for (int i = 0; i < 4; i++) order[i] = (i + 1) & 3;
    }
    Block3MeshVertex *v = &m->out[m->quads * 4u];
    for (int i = 0; i < 4; i++) {
        const int j = order[i], c = corner[j];
        const Block3MeshCorner corner_out = {
            .x = q->p[j][0], .y = q->p[j][1], .z = q->p[j][2], .face = (Uint32)f, .ao = key_ao(k, c),
            .kind = key_kind(k), .state = key_state(k), .sky = key_sky(k, c), .light = key_light(k, c), .picture = 0,
        };
        v[i] = block3_mesh_pack(&corner_out);
    }
    m->quads++;
}

/* The quad of direction 'f' in layer 'l' covering iu .. iu + w along its u axis and iv .. iv + h along v. */
static void emit_rect(Mesher *m, int f, int l, int iu, int iv, int w, int h, Uint64 k)
{
    const int a = f / 2, u = (a + 1) % 3, v = (a + 2) % 3;
    const bool positive = (f & 1) != 0;
    const Uint32 height = key_height(k);
    Uint32 lo[3], hi[3];
    lo[a] = hi[a] = (Uint32)(l + (positive ? 1 : 0)) * BLOCK3_MESH_UNIT;
    if (f == 3) lo[a] = hi[a] = (Uint32)l * BLOCK3_MESH_UNIT + height;   /* a lowered top */
    lo[u] = (Uint32)iu * BLOCK3_MESH_UNIT;
    hi[u] = (Uint32)(iu + w) * BLOCK3_MESH_UNIT;
    lo[v] = (Uint32)iv * BLOCK3_MESH_UNIT;
    hi[v] = (Uint32)(iv + h) * BLOCK3_MESH_UNIT;
    if (a != 1 && height < 16u) hi[1] = lo[1] + height;   /* a lowered liquid's side: one cell tall (never merged up) */
    Quad16 q;
    int corner[4];
    for (int c = 0; c < 4; c++) {
        const int at = positive ? c : 3 - c;   /* the winding turned on the low faces: each faces out */
        q.p[at][a] = lo[a];
        q.p[at][u] = (c == 1 || c == 2) ? hi[u] : lo[u];
        q.p[at][v] = c >= 2 ? hi[v] : lo[v];
        corner[at] = c;
    }
    emit(m, f, &q, corner, k);
}

/* Merges one layer's keys (m->s->key, row iv, column iu) into quads: see the header's picture. */
static Uint32 merge_layer(Mesher *m, int f, int l)
{
    Uint64 *key = m->s->key;
    const int a = f / 2, u = (a + 1) % 3, v = (a + 2) % 3;
    Uint32 faces = 0;
    for (int iv = 0; iv < BLOCK3_EDGE; iv++) {
        for (int iu = 0; iu < BLOCK3_EDGE; iu++) {
            const Uint64 k = key[iv * BLOCK3_EDGE + iu];
            if (k == 0) continue;
            int w = 1, h = 1;
            const bool low = key_height(k) < 16u;   /* a lowered liquid never grows along y */
            if ((k & KEY_MERGE) != 0) {
                while (iu + w < BLOCK3_EDGE && key[iv * BLOCK3_EDGE + iu + w] == k && !(low && u == 1)) w++;
                while (iv + h < BLOCK3_EDGE && !(low && v == 1)) {
                    bool row = true;
                    for (int i = 0; i < w && row; i++) row = key[(iv + h) * BLOCK3_EDGE + iu + i] == k;
                    if (!row) break;
                    h++;
                }
            }
            for (int j = 0; j < h; j++) {
                for (int i = 0; i < w; i++) key[(iv + j) * BLOCK3_EDGE + iu + i] = 0;
            }
            emit_rect(m, f, l, iu, iv, w, h, k);
            faces += (Uint32)(w * h);
        }
    }
    return faces;
}

/* Every cube face of run 'run': direction by direction, layer by layer. The unit faces covered. */
static Uint32 mesh_cubes(Mesher *m, int run)
{
    Uint32 faces = 0;
    for (int f = 0; f < 6; f++) {
        const int a = f / 2, u = (a + 1) % 3, v = (a + 2) % 3;
        for (int l = 0; l < BLOCK3_EDGE; l++) {
            if ((m->s->layers[run][f] & (1u << l)) == 0) continue;   /* no face of this run here */
            for (int iv = 0; iv < BLOCK3_EDGE; iv++) {
                for (int iu = 0; iu < BLOCK3_EDGE; iu++) {
                    int c[3];
                    c[a] = l;
                    c[u] = iu;
                    c[v] = iv;
                    const int i = block3_index((Uint32)c[0], (Uint32)c[1], (Uint32)c[2]);
                    const bool here = (m->s->faces[i] & (1u << f)) != 0 && m->s->run[i] == run;
                    m->s->key[iv * BLOCK3_EDGE + iu] = here ? face_key(m, c[0], c[1], c[2], f) : 0;
                }
            }
            faces += merge_layer(m, f, l);
        }
    }
    return faces;
}

/* ---- Plants ---------------------------------------------------------------------------------------- */

/* The two crossed planes of the plant at (x, y, z), each made for both sides. The quads made. */
static Uint32 emit_plant(Mesher *m, int x, int y, int z)
{
    const int c = pad_at(x, y, z);
    const Block3Cell cell = cell_at(m, c);
    const Block3Kind *kind = block3_kind(m->in->kinds, m->in->kind_count, cell);
    const Uint32 sky = sky_at(m, c), light = light_at(m, c, kind->light);
    /* A key with the plant's own cell's light at every corner, and in the ao bits (a plant is not corner shaded)
     * which corners are its FOOT (3) and its TOP (2): the shader reads its height on the quad from them. */
    Uint64 k = KEY_PRESENT | (Uint64)block3_kind_of(cell) | ((Uint64)block3_state_of(cell) << 12) | ((Uint64)15u << 17);
    for (int i = 0; i < 4; i++) {
        k |= ((i < 2 ? 3ull : 2ull) << (21 + 2 * i)) | ((Uint64)sky << (29 + 4 * i)) | ((Uint64)light << (45 + 4 * i));
    }
    const Uint32 X = (Uint32)x * BLOCK3_MESH_UNIT, Y = (Uint32)y * BLOCK3_MESH_UNIT, Z = (Uint32)z * BLOCK3_MESH_UNIT;
    const Uint32 S = BLOCK3_MESH_UNIT;
    /* Plane A from (0, 0) to (1, 1) in x, z; plane B from (1, 0) to (0, 1); y from 0 to 1. */
    const Quad16 planes[2] = {
        { { { X, Y, Z }, { X + S, Y, Z + S }, { X + S, Y + S, Z + S }, { X, Y + S, Z } } },
        { { { X + S, Y, Z }, { X, Y, Z + S }, { X, Y + S, Z + S }, { X + S, Y + S, Z } } },
    };
    const int fwd[4] = { 0, 1, 2, 3 }, rev[4] = { 3, 2, 1, 0 };   /* corners 0, 1 the foot; 2, 3 the top */
    for (int p = 0; p < 2; p++) {
        Quad16 back;   /* the same plane seen from its other side: the corners in the other order */
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 3; j++) back.p[i][j] = planes[p].p[3 - i][j];
        }
        emit(m, BLOCK3_MESH_FACE_PLANT_A + p, &planes[p], fwd, k);
        emit(m, BLOCK3_MESH_FACE_PLANT_A + p, &back, rev, k);
    }
    return 4;
}

/* Every plant not shut in by opaque cells on all six sides, in cell order. The quads made. */
static Uint32 mesh_plants(Mesher *m)
{
    Uint32 quads = 0;
    for (int y = 0; y < BLOCK3_EDGE; y++) {
        for (int z = 0; z < BLOCK3_EDGE; z++) {
            for (int x = 0; x < BLOCK3_EDGE; x++) {
                if (m->s->sight[pad_at(x, y, z)] != SIGHT_PLANT) continue;
                bool shut = true;
                for (int f = 0; f < 6 && shut; f++) shut = opaque_at(m, pad_at(x + STEP[f][0], y + STEP[f][1], z + STEP[f][2]));
                if (!shut) quads += emit_plant(m, x, y, z);
            }
        }
    }
    return quads;
}

/* ---- The section ----------------------------------------------------------------------------------- */

/* Notes every padded cell's sight (and plants) and every section cell's seen faces; returns which runs the
 * section's own cells use (a bit each). */
static Uint32 note_sights(Mesher *m)
{
    Uint32 runs = 0;
    for (int i = 0; i < BLOCK3_PADDED_CELLS; i++) {
        const Block3Cell cell = m->in->cells[i];
        if (cell == 0) {
            m->s->sight[i] = BLOCK3_SIGHT_EMPTY;
            continue;
        }
        const Block3Kind *kind = block3_kind(m->in->kinds, m->in->kind_count, cell);
        m->s->sight[i] = block3_mesh_is_plant(kind) ? (Uint8)SIGHT_PLANT : (Uint8)(kind->sight & 3u);
    }
    SDL_zeroa(m->s->layers);
    for (int y = 0; y < BLOCK3_EDGE; y++) {
        for (int z = 0; z < BLOCK3_EDGE; z++) {
            for (int x = 0; x < BLOCK3_EDGE; x++) {
                const Uint8 s = m->s->sight[pad_at(x, y, z)];
                if (s == BLOCK3_SIGHT_EMPTY) {
                    m->s->faces[block3_index((Uint32)x, (Uint32)y, (Uint32)z)] = 0;
                    continue;
                }
                runs |= 1u << (s == SIGHT_PLANT ? BLOCK3_MESH_CUTOUT : (Uint32)run_of_sight(s));
                note_cell(m, x, y, z);
            }
        }
    }
    return runs;
}

Block3MeshCounts block3_mesh_section(const Block3MeshInput *in, Block3MeshVertex *out, Block3MeshScratch *scratch)
{
    Block3MeshCounts n;
    SDL_zero(n);
    if (in == NULL || in->cells == NULL || out == NULL || scratch == NULL) return n;
    Mesher m = { .in = in, .s = scratch, .out = out, .quads = 0 };
    const Uint32 runs = note_sights(&m);
    for (int run = 0; run < BLOCK3_MESH_OUTPUTS; run++) {
        if ((runs & (1u << run)) == 0) continue;
        const Uint32 first = m.quads;
        n.faces[run] = mesh_cubes(&m, run);
        if (run == BLOCK3_MESH_CUTOUT) {
            const Uint32 plants = mesh_plants(&m);
            n.faces[run] += plants;
        }
        n.quads[run] = m.quads - first;
    }
    return n;
}
