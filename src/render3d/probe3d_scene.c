/* =============================================================================
 * render3d/probe3d_scene.c: the level as the probe bake sees it (see
 * render3d/probe3d.h)
 *
 * Flattens a Probe3Level into rows of floats (probe3d_internal.h): every
 * face plane of every brush that blocks light with its albedo and glow,
 * every brush's box, every lamp. The CPU bake loops over these rows; the
 * GPU bake uploads them as they are. Here too: a ray against the brushes
 * (nearest face, or any block for a shadow), a surface's direct light from
 * one layer's lamps and the sun, where the grids' probes go, and each
 * probe's free distances along the six axes.
 *
 * A RAY AGAINST A BRUSH (pr3_clip in the .glsl): a convex solid is where
 * every plane's inside overlaps, so a ray is inside it from the LAST plane
 * it enters by to the FIRST it leaves by; it misses when those come in the
 * wrong order. The brush's box is tested first (the same sum with six
 * planes), so most brushes cost six cuts. Every brush is tried: right for
 * levels of a few hundred brushes (a level of thousands wants a grid or a
 * tree of boxes first; see the header's limits).
 *
 * Ownership: the scene's arrays are its own (SDL_malloc); the level is only
 * read while it is made.
 * ============================================================================= */
#include "render3d/probe3d_internal.h"

/* The material of the face of brush 'i' whose outward normal is 'n'. */
static Probe3Material face_material(const Probe3Level *level, int i, Vec3 n)
{
    int m = level->brushes[i].material;
    if (level->surfaces != NULL) {
        const Level3Surface *s = &level->surfaces[i];
        m = n.y > 0.7f ? s->top : (n.y < -0.7f ? s->bottom : s->side);
    }
    if (level->materials == NULL || m < 0 || m >= level->material_count) {
        return (Probe3Material){ .albedo = { 0.5f, 0.5f, 0.5f, 1.0f } };
    }
    return level->materials[m];
}

/* Does brush 'i' block light? (Its side material is not 'open'.) */
static bool blocks(const Probe3Level *level, int i)
{
    const Brush3 *b = &level->brushes[i];
    return b->plane_count > 0 && !face_material(level, i, vec3(1.0f, 0.0f, 0.0f)).open;
}

static float clamp_albedo(float a)
{
    return a < 0.0f ? 0.0f : (a > PROBE3_MAX_ALBEDO ? PROBE3_MAX_ALBEDO : a);
}

/* Writes brush 'i''s planes from row 'first' and its box row 'box'. */
static void put_brush(Probe3Scene *sc, const Probe3Level *level, int i, int box, int first)
{
    const Brush3 *b = &level->brushes[i];
    for (int k = 0; k < b->plane_count; k++) {
        const Plane3 *p = &b->planes[k];
        const Probe3Material m = face_material(level, i, p->normal);
        float *row = &sc->planes[(size_t)(first + k) * PROBE3_PLANE_FLOATS];
        row[0] = p->normal.x; row[1] = p->normal.y; row[2] = p->normal.z; row[3] = p->dist;
        row[4] = clamp_albedo(m.albedo.r); row[5] = clamp_albedo(m.albedo.g); row[6] = clamp_albedo(m.albedo.b);
        row[7] = (float)box;
        row[8] = m.glow.r; row[9] = m.glow.g; row[10] = m.glow.b; row[11] = 0.0f;
    }
    float *bx = &sc->boxes[(size_t)box * PROBE3_BOX_FLOATS];
    bx[0] = b->mins.x; bx[1] = b->mins.y; bx[2] = b->mins.z; bx[3] = (float)first;
    bx[4] = b->maxs.x; bx[5] = b->maxs.y; bx[6] = b->maxs.z; bx[7] = (float)b->plane_count;
    if (box == 0) {
        sc->lo = b->mins;
        sc->hi = b->maxs;
    } else {
        sc->lo = vec3(SDL_min(sc->lo.x, b->mins.x), SDL_min(sc->lo.y, b->mins.y), SDL_min(sc->lo.z, b->mins.z));
        sc->hi = vec3(SDL_max(sc->hi.x, b->maxs.x), SDL_max(sc->hi.y, b->maxs.y), SDL_max(sc->hi.z, b->maxs.z));
    }
}

/* The lamps' rows, sorted by layer (each layer's in the level's order), and the layer count. */
static void put_lamps(Probe3Scene *sc, const Probe3Level *level)
{
    sc->layer_count = PROBE3_LAYER_STATIC + 1;
    int row = 0;
    for (int layer = 0; layer < PROBE3_MAX_LAYERS; layer++) {
        sc->lamp_first[layer] = row;
        for (int i = 0; i < sc->lamp_count; i++) {
            const Probe3Lamp *l = &level->lamps[i];
            if (SDL_clamp(l->layer, PROBE3_LAYER_STATIC, PROBE3_MAX_LAYERS - 1) != layer) continue;
            float *r = &sc->lamps[(size_t)row++ * PROBE3_LAMP_FLOATS];
            const Vec3 dir = vec3_normalise(l->dir, vec3(0.0f, -1.0f, 0.0f));
            r[0] = l->pos.x; r[1] = l->pos.y; r[2] = l->pos.z; r[3] = SDL_max(l->radius, 0.001f);
            r[4] = l->color.r; r[5] = l->color.g; r[6] = l->color.b; r[7] = l->cos_inner;
            r[8] = dir.x; r[9] = dir.y; r[10] = dir.z; r[11] = l->cos_outer;
            sc->layer_count = SDL_max(sc->layer_count, layer + 1);
        }
        sc->lamp_count_of[layer] = row - sc->lamp_first[layer];
    }
}

bool probe3_scene_make(Probe3Scene *sc, const Probe3Level *level)
{
    SDL_zerop(sc);
    int brushes = 0, planes = 0;
    for (int i = 0; i < level->brush_count; i++) {
        if (!blocks(level, i)) continue;
        brushes++;
        planes += level->brushes[i].plane_count;
    }
    sc->brush_count = brushes;
    sc->plane_count = planes;
    sc->lamp_count = level->lamps != NULL ? SDL_max(level->lamp_count, 0) : 0;
    /* SDL_malloc(0) may give NULL: ask for at least one row of each. */
    sc->planes = SDL_malloc(sizeof(float) * PROBE3_PLANE_FLOATS * (size_t)SDL_max(planes, 1));
    sc->boxes = SDL_malloc(sizeof(float) * PROBE3_BOX_FLOATS * (size_t)SDL_max(brushes, 1));
    sc->lamps = SDL_malloc(sizeof(float) * PROBE3_LAMP_FLOATS * (size_t)SDL_max(sc->lamp_count, 1));
    if (sc->planes == NULL || sc->boxes == NULL || sc->lamps == NULL) {
        probe3_scene_free(sc);
        return false;
    }
    int box = 0, first = 0;
    for (int i = 0; i < level->brush_count; i++) {
        if (!blocks(level, i)) continue;
        put_brush(sc, level, i, box++, first);
        first += level->brushes[i].plane_count;
    }
    put_lamps(sc, level);
    const Vec3 sun = vec3_normalise(level->sun_dir, vec3(0.0f, 1.0f, 0.0f));
    sc->sun_dir = sun;
    sc->sun = level->sun;
    sc->sky_ambient = level->sky_ambient;
    sc->sky_up = level->sky_up;
    return true;
}

void probe3_scene_free(Probe3Scene *sc)
{
    SDL_free(sc->planes);
    SDL_free(sc->boxes);
    SDL_free(sc->lamps);
    SDL_zerop(sc);
}

PR3Ctx probe3_scene_ctx(const Probe3Scene *sc)
{
    return (PR3Ctx){ .planes = sc->planes, .boxes = sc->boxes, .lamps = sc->lamps };
}

PR3Vec4 probe3_layer_kind(int layer, int pass, float bias_share)
{
    return (PR3Vec4){ layer == PROBE3_LAYER_SKY ? 1.0f : 0.0f, layer == PROBE3_LAYER_STATIC ? 1.0f : 0.0f,
                      pass > 0 ? 1.0f : 0.0f, bias_share };
}

PR3Vec4 probe3_layer_sun(const Probe3Scene *sc, int layer)
{
    const bool on = layer == PROBE3_LAYER_SUN && (sc->sun.r > 0.0f || sc->sun.g > 0.0f || sc->sun.b > 0.0f);
    return (PR3Vec4){ sc->sun.r, sc->sun.g, sc->sun.b, on ? 1.0f : 0.0f };
}

/* ---- The grids and the probes' places ----------------------------------------- */

/* One grid over lo..hi, 'spacing' apart, its probes half a spacing in from
 * its corner (so a level built on whole metres has none on its faces). */
static Probe3Grid grid_over(Vec3 lo, Vec3 hi, float spacing, int first)
{
    const float s = SDL_max(spacing, 0.05f);
    const float nx = SDL_max(1.0f, SDL_ceilf((hi.x - lo.x) / s));
    const float ny = SDL_max(1.0f, SDL_ceilf((hi.y - lo.y) / s));
    const float nz = SDL_max(1.0f, SDL_ceilf((hi.z - lo.z) / s));
    return (Probe3Grid){ vec3(lo.x + 0.5f * s, lo.y + 0.5f * s, lo.z + 0.5f * s), s, nx, ny, nz, (float)first };
}

int probe3_layout(const Probe3Settings *s, const Probe3Scene *sc, Probe3Grid *grids, int *probes)
{
    int count = 0;
    double total = 0.0;
    if (s->grid_count <= 0) {
        grids[count++] = grid_over(sc->lo, sc->hi, s->spacing, 0);
        total = (double)grids[0].nx * grids[0].ny * grids[0].nz;
    }
    for (int g = 0; g < s->grid_count && count < PROBE3_MAX_GRIDS; g++) {
        const Probe3GridBox *box = &s->grids[g];
        const bool round_brushes = box->lo.x == box->hi.x && box->lo.y == box->hi.y && box->lo.z == box->hi.z;
        const Vec3 lo = round_brushes ? sc->lo : box->lo, hi = round_brushes ? sc->hi : box->hi;
        if (!(hi.x > lo.x && hi.y > lo.y && hi.z > lo.z)) continue;
        if (total > (double)PROBE3_MAX_PROBES) break;
        grids[count] = grid_over(lo, hi, box->spacing > 0.0f ? box->spacing : s->spacing, (int)total);
        total += (double)grids[count].nx * grids[count].ny * grids[count].nz;
        count++;
    }
    if (count == 0 || total < 1.0 || total > (double)PROBE3_MAX_PROBES) {
        *probes = 0;
        return 0;
    }
    *probes = (int)total;
    return count;
}

Vec3 probe3_grid_place(const Probe3Grid *grids, int grid_count, int probe)
{
    for (int g = grid_count - 1; g >= 0; g--) {
        const Probe3Grid *gr = &grids[g];
        const int local = probe - (int)gr->first;
        if (local < 0) continue;
        const int nx = (int)gr->nx, ny = (int)gr->ny;
        const int i = local % nx, j = (local / nx) % ny, k = local / (nx * ny);
        return vec3(gr->origin.x + (float)i * gr->spacing, gr->origin.y + (float)j * gr->spacing,
                    gr->origin.z + (float)k * gr->spacing);
    }
    return vec3(0.0f, 0.0f, 0.0f);
}

/* Is 'p' inside a blocking brush, or nearer one than PROBE3_CLEARANCE? */
static bool in_solid(const Probe3Scene *sc, Vec3 p)
{
    for (int k = 0; k < sc->brush_count; k++) {
        const float *bx = &sc->boxes[(size_t)k * PROBE3_BOX_FLOATS];
        const float c = PROBE3_CLEARANCE;
        if (p.x < bx[0] - c || p.y < bx[1] - c || p.z < bx[2] - c || p.x > bx[4] + c || p.y > bx[5] + c || p.z > bx[6] + c) {
            continue;
        }
        bool inside = true;
        for (int i = (int)bx[3]; i < (int)bx[3] + (int)bx[7] && inside; i++) {
            const float *row = &sc->planes[(size_t)i * PROBE3_PLANE_FLOATS];
            inside = row[0] * p.x + row[1] * p.y + row[2] * p.z - row[3] <= c;
        }
        if (inside) return true;
    }
    return false;
}

void probe3_probe_free(const Probe3Scene *sc, Vec3 pos, float spacing, float *out)
{
    static const float AXES[6][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 } };
    const float cap = 1.5f * spacing;
    const bool valid = !in_solid(sc, pos);
    const PR3Ctx ctx = probe3_scene_ctx(sc);
    for (int a = 0; a < 6; a++) {
        float t = 0.0f;
        if (valid) t = pr3_trace(&ctx, sc->brush_count, (PR3Vec3){ pos.x, pos.y, pos.z }, (PR3Vec3){ AXES[a][0], AXES[a][1], AXES[a][2] }, cap).x;
        out[a < 3 ? a : a + 1] = t;
    }
    out[3] = valid ? 1.0f : 0.0f;
    out[7] = 0.0f;
}
