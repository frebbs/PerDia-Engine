/* =============================================================================
 * render3d/building3d_mesh.c: a planned building as triangles: the levels
 * of detail, each mass's walls with their openings, a curtain wall
 *
 * building3_mesh walks the spec: each mass's four walls (a shared one is
 * left out), its roof (building3d_roof.c), then the features
 * (building3d_parts.c). A wall at NEAR is cut round its openings: for each
 * storey, the wall between, under and over every window is written as
 * rectangles, and the opening itself gets its depth (building3d_window.c).
 * At MID the wall is whole and each opening a flat pane laid on it; at FAR
 * the wall is whole and has none.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* A rectangle of wall on side 's': a0..a1, y0..y1, flush (d = 0). Below the
 * plinth it takes the trim's colour; 'over' (alpha above 0) replaces the
 * wall's colour (a shop's stallriser). */
static void wall_rect(B3Out *o, const Building3Mass *m, const B3Side *s, float a0, float a1, float y0, float y1, Color over)
{
    if (a1 - a0 < 0.005f || y1 - y0 < 0.005f) return;
    const bool own = over.a > 0.0f;
    const Color wall = own ? over : m->wall;
    const float code = m->windows == BUILDING3_WINDOWS_HIGH && !own ? o->mat.panels : o->mat.plain;
    const float split = m->base + m->plinth;
    if (!own && m->plinth > 0.0f && y0 < split && y1 > split) {
        wall_rect(o, m, s, a0, a1, y0, split, m->trim);
        y0 = split;
    } else if (!own && m->plinth > 0.0f && y1 <= split) {
        wall_rect(o, m, s, a0, a1, y0, y1, m->trim);
        return;
    }
    b3_quad(o, b3_side_pt(s, a0, y0, 0.0f), b3_side_pt(s, a1, y0, 0.0f), b3_side_pt(s, a1, y1, 0.0f), b3_side_pt(s, a0, y1, 0.0f),
            s->out, wall, code, 0.0f);
}

/* ---- Openings --------------------------------------------------------------------- */

/* True when a..b overlaps any of the 'n' ranges in 'r' (pairs). */
static bool blocked(const float *r, int n, float a, float b)
{
    for (int i = 0; i < n; i++) {
        if (a < r[2 * i + 1] && b > r[2 * i]) return true;
    }
    return false;
}

/* A shopfront's two openings in its storey: the door at one end, the glass. */
static int shop_openings(const Building3Spec *spec, const Building3Feature *f, int fi, float floor, float h, B3Opening *out)
{
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f;
    const float door_w = 1.05f, pier = 0.25f;
    const bool right = (f->style & 1) != 0;
    const float da0 = right ? a1 - door_w : a0, da1 = right ? a1 : a0 + door_w;
    const float ga0 = right ? a0 : a0 + door_w + pier, ga1 = right ? a1 - door_w - pier : a1;
    const float glass_top = floor + SDL_min(3.0f, h - 0.7f);
    const bool lit = b3_hash01(spec->seed, 0x5409u, (Uint32)fi) < 0.85f;
    out[0] = (B3Opening){ da0, da1, floor, floor + SDL_min(2.4f, glass_top - floor), B3_OPEN_DOOR, lit, 2, f->color2, { 0, 0, 0, 0 } };
    out[1] = (B3Opening){ ga0, ga1, floor + 0.5f, glass_top, B3_OPEN_SHOP, lit, 0, f->color2, f->color2 };
    return 2;
}

/* The openings the wall features of side 'side' of mass 'mi' make in storey
 * floor..floor + h, and the ranges they keep windows out of ('blocks',
 * pairs; '*nb' of them). Returns the openings written. */
static int feature_openings(const Building3Spec *spec, int mi, int side, float floor, float h, B3Opening *out,
                            float *blocks, int *nb)
{
    int n = 0;
    for (int i = 0; i < spec->feature_count && n < B3_MAX_OPENINGS - 2 && *nb < B3_MAX_OPENINGS; i++) {
        const Building3Feature *f = &spec->features[i];
        if (f->mass != mi || f->side != side) continue;
        if (f->kind != BUILDING3_DOOR && f->kind != BUILDING3_SHOPFRONT && f->kind != BUILDING3_ROLLER && f->kind != BUILDING3_BAY) continue;
        const float fy1 = f->y + f->size.y;
        if (!(f->y < floor + h - 0.01f && fy1 > floor + 0.01f)) continue;
        const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f;
        blocks[2 * *nb] = a0 - 0.2f;
        blocks[2 * *nb + 1] = a1 + 0.2f;
        (*nb)++;
        const bool starts_here = f->y >= floor - 0.01f && f->y < floor + h - 0.01f;
        if (!starts_here || f->kind == BUILDING3_BAY) continue;
        if (f->kind == BUILDING3_SHOPFRONT) {
            n += shop_openings(spec, f, i, floor, h, &out[n]);
            continue;
        }
        const bool roller = f->kind == BUILDING3_ROLLER;
        const float top = SDL_min(fy1, floor + h - (roller ? 0.4f : 0.12f));
        out[n++] = (B3Opening){ a0, a1, f->y, top, roller ? B3_OPEN_ROLLER : B3_OPEN_DOOR, false, f->style, f->color,
                                { 0, 0, 0, 0 } };
    }
    return n;
}

/* True when a balcony stands on side 'side' of mass 'mi' at floor 'floor' over a..b. */
static bool balcony_at(const Building3Spec *spec, int mi, int side, float floor, float a, float b)
{
    for (int i = 0; i < spec->feature_count; i++) {
        const Building3Feature *f = &spec->features[i];
        if (f->kind != BUILDING3_BALCONY || f->mass != mi || f->side != side) continue;
        if (SDL_fabsf(f->y - floor) < 0.3f && f->at > a - 0.3f && f->at < b + 0.3f) return true;
    }
    return false;
}

int b3_wall_columns(const Building3Mass *m, int side, float *out, int max)
{
    const B3Side sd = b3_side(m, side);
    const bool end_wall = side == BUILDING3_LEFT || side == BUILDING3_RIGHT;
    const bool homely = m->windows == BUILDING3_WINDOWS_SASH || m->windows == BUILDING3_WINDOWS_CASEMENT;
    const float bay = m->bay * (end_wall && homely ? 1.7f : 1.0f);
    return b3_columns(sd.a0, sd.a1, end_wall ? 1 : m->units, bay, 0.4f, out, max);   /* 0.4 m kept clear at the corners */
}

int b3_openings(const Building3Spec *spec, int mi, int side, int k, B3Opening *out, int max)
{
    const Building3Mass *m = &spec->masses[mi];
    const B3Side sd = b3_side(m, side);
    const float floor = b3_floor(m, k), h = b3_storey_h(m, k);
    float blocks[2 * B3_MAX_OPENINGS];
    int nb = 0;
    int n = feature_openings(spec, mi, side, floor, h, out, blocks, &nb);
    if (m->windows != BUILDING3_WINDOWS_NONE && !(m->blind & (1u << side))) {
        float cols[B3_MAX_COLUMNS];
        const int nc = b3_wall_columns(m, side, cols, B3_MAX_COLUMNS);
        for (int c = 0; c < nc && n < max; c++) {
            const float a0 = cols[c] - m->window_w * 0.5f, a1 = cols[c] + m->window_w * 0.5f;
            if (blocked(blocks, nb, a0, a1)) continue;
            float y0 = floor + m->sill, y1 = SDL_min(y0 + m->window_h, floor + h - 0.25f);
            Uint8 kind = B3_OPEN_WINDOW;
            if (balcony_at(spec, mi, side, floor, a0, a1)) {
                kind = B3_OPEN_FRENCH;
                y0 = floor + 0.05f;
                y1 = floor + SDL_min(2.25f, h - 0.3f);
            }
            if (y1 - y0 < 0.3f) continue;
            out[n++] = (B3Opening){ a0, a1, y0, y1, kind, b3_lit(spec, mi, side, k, c), m->windows, m->frame, { 0, 0, 0, 0 } };
        }
    }
    for (int i = 1; i < n; i++) {   /* sorted along the wall: an insertion sort of a few */
        const B3Opening x = out[i];
        int j = i - 1;
        while (j >= 0 && out[j].a0 > x.a0) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = x;
    }
    int kept = 0;   /* none overlapping, none outside the wall */
    for (int i = 0; i < n; i++) {
        if (out[i].a0 < sd.a0 + 0.05f || out[i].a1 > sd.a1 - 0.05f) continue;
        if (kept > 0 && out[i].a0 < out[kept - 1].a1 + 0.05f) continue;
        out[kept++] = out[i];
    }
    return kept;
}

/* ---- Walls -------------------------------------------------------------------------- */

/* One storey's band of wall y0..y1 cut round its openings (sorted). */
static void wall_band(B3Out *o, const Building3Mass *m, const B3Side *s, float y0, float y1, const B3Opening *op, int n)
{
    const Color none = { 0, 0, 0, 0 };
    float a = s->a0;
    for (int i = 0; i < n; i++) {
        wall_rect(o, m, s, a, op[i].a0, y0, y1, none);
        wall_rect(o, m, s, op[i].a0, op[i].a1, y0, SDL_max(y0, op[i].y0), op[i].under);
        wall_rect(o, m, s, op[i].a0, op[i].a1, SDL_min(y1, op[i].y1), y1, none);
        a = op[i].a1;
    }
    wall_rect(o, m, s, a, s->a1, y0, y1, none);
}

/* Side 'side' of mass 'mi' at the pass's level. */
static void wall_side(B3Out *o, int mi, int side)
{
    const Building3Mass *m = &o->spec->masses[mi];
    if (m->shared & (1u << side)) return;
    const B3Side s = b3_side(m, side);
    const Color none = { 0, 0, 0, 0 };
    const float top = b3_wall_top(m);
    if (o->level == BUILDING3_FAR) {
        wall_rect(o, m, &s, s.a0, s.a1, m->base, top, none);
        return;
    }
    if (m->windows == BUILDING3_WINDOWS_CURTAIN && !(m->blind & (1u << side))) {
        b3_curtain_side(o, mi, side);
        return;
    }
    B3Opening op[B3_MAX_OPENINGS];
    if (o->level == BUILDING3_MID) {
        wall_rect(o, m, &s, s.a0, s.a1, m->base, top, none);
        for (int k = 0; k < m->storeys; k++) {
            const int n = b3_openings(o->spec, mi, side, k, op, B3_MAX_OPENINGS);
            for (int i = 0; i < n; i++) b3_opening_flat(o, m, &s, &op[i]);
        }
        return;
    }
    for (int k = 0; k < m->storeys; k++) {
        const int n = b3_openings(o->spec, mi, side, k, op, B3_MAX_OPENINGS);
        const float y0 = b3_floor(m, k), y1 = k == m->storeys - 1 ? top : y0 + b3_storey_h(m, k);
        wall_band(o, m, &s, y0, y1, op, n);
        for (int i = 0; i < n; i++) b3_opening_near(o, m, &s, &op[i]);
    }
}

/* ---- A curtain wall ----------------------------------------------------------------- */

void b3_curtain_side(B3Out *o, int mi, int side)
{
    const Building3Spec *spec = o->spec;
    const Building3Mass *m = &spec->masses[mi];
    const B3Side s = b3_side(m, side);
    const bool near = o->level == BUILDING3_NEAR;
    const float len = s.a1 - s.a0, top = b3_wall_top(m), inset = near ? -0.06f : 0.0f;
    const int bays = SDL_clamp((int)(len / 1.5f + 0.5f), 1, B3_MAX_COLUMNS);
    const float step = len / (float)bays;
    const float last_top = b3_floor(m, m->storeys - 1) + b3_storey_h(m, m->storeys - 1);
    const Color spandrel = b3_shade(m->wall, 0.8f), none = { 0, 0, 0, 0 };
    for (int k = 0; k < m->storeys; k++) {
        const float f = b3_floor(m, k), h = b3_storey_h(m, k);
        const float glass0 = k == 0 ? f : f + 0.85f;   /* the lobby is glass to the floor */
        if (k > 0) {
            b3_quad(o, b3_side_pt(&s, s.a0, f, inset), b3_side_pt(&s, s.a1, f, inset), b3_side_pt(&s, s.a1, glass0, inset),
                    b3_side_pt(&s, s.a0, glass0, inset), s.out, spandrel, o->mat.metal, 0.0f);
        }
        for (int b = 0; b < bays; b++) {
            const bool lit = b3_lit(spec, mi, side, k, b / 2);
            const float a0 = s.a0 + step * (float)b, a1 = a0 + step;
            b3_quad(o, b3_side_pt(&s, a0, glass0, inset), b3_side_pt(&s, a1, glass0, inset), b3_side_pt(&s, a1, f + h, inset),
                    b3_side_pt(&s, a0, f + h, inset), s.out, lit ? B3_GLASS_LIT : B3_GLASS, o->mat.glass, lit ? 4.0f : 0.0f);
        }
    }
    wall_rect(o, m, &s, s.a0, s.a1, last_top, top, none);   /* the parapet's band */
    if (!near) return;
    for (int b = 0; b <= bays; b++) {   /* the fins, the whole height */
        const float a = s.a0 + step * (float)b;
        b3_side_box(o, &s, a - 0.05f, a + 0.05f, m->base, last_top, inset, 0.2f, m->frame, o->mat.metal, 0.0f, false);
    }
    for (int k = 1; k < m->storeys; k++) {   /* a transom at every floor */
        const float f = b3_floor(m, k);
        b3_side_box(o, &s, s.a0, s.a1, f - 0.06f, f + 0.06f, inset, 0.1f, m->frame, o->mat.metal, 0.0f, false);
    }
}

/* ---- The whole building ------------------------------------------------------------- */

/* The level's budget. */
static int budget(Building3Level level)
{
    return level == BUILDING3_NEAR ? BUILDING3_NEAR_BUDGET : level == BUILDING3_MID ? BUILDING3_MID_BUDGET : BUILDING3_FAR_BUDGET;
}

/* Meshes the spec into 'out' (NULL: counts only); '*wanted' the vertices asked for. */
static int run(const Building3Spec *spec, Building3Level level, Depth3Vertex *out, int capacity, int *wanted)
{
    B3Out o;
    SDL_memset(&o, 0, sizeof o);
    o.v = out;
    o.cap = out == NULL ? 0 : SDL_min(capacity, budget(level));
    o.cap -= o.cap % 3;   /* whole triangles only */
    o.spec = spec;
    o.level = (level >= BUILDING3_NEAR && level < BUILDING3_LEVEL_COUNT) ? level : BUILDING3_FAR;
    o.mat = b3_materials();
    for (int i = 0; i < spec->mass_count; i++) {
        for (int side = 0; side < 4; side++) wall_side(&o, i, side);
        b3_roof(&o, &spec->masses[i]);
    }
    b3_features(&o);
    *wanted = o.wanted;
    return o.count;
}

int building3_mesh(const Building3Spec *spec, Building3Level level, Depth3Vertex *out, int capacity)
{
    int wanted = 0;
    return run(spec, level, capacity > 0 ? out : NULL, capacity, &wanted);
}

int building3_mesh_size(const Building3Spec *spec, Building3Level level)
{
    int wanted = 0;
    (void)run(spec, level, NULL, 0, &wanted);
    return wanted;
}
