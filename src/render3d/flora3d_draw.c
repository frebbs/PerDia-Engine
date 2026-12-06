/* =============================================================================
 * render3d/flora3d_draw.c: the flora's copies for one frame (see
 * render3d/flora3d.h, section 4)
 *
 * The records, nearest first (the last update's order). A wood cell's
 * items and a cover cell's tufts are each one INSTANCE of a species' mesh,
 * at the level its distance asks for (flora3_item_looks): placed by the
 * item's foot, up and turn, all three taken from the planet's frame into
 * the world by the planet's turn. A FULL or THIN cell is one instance of
 * its room's mesh (its crowns are already where they stand, round the
 * cell's origin). The coarse levels give way to the fine ones by
 * screen-door see-through (Depth3InstanceLook.see_through): a FULL cell
 * fades out only once every place of it is within the items' reach AND
 * its items are built; a THIN cell only once its FULL cells are. Cells and
 * plants outside the view's cone are left out before they are handed to
 * the pass, so the pass's list of copies (DEPTH3_MAX_INSTANCES, shared)
 * holds only what may show.
 *
 * Reads the Flora3 (const) and writes nothing of it; adds copies to 'd'.
 * ============================================================================= */

#include "render3d/flora3d_internal.h"

#include <SDL3/SDL.h>

/* The planet's turn as floats, and what this draw has added. */
typedef struct Drawer {
    const Flora3 *f;
    Depth3       *d;
    Vec3          tx, ty, tz;     /* the planet's axes in the world */
    DVec3         centre;         /* the planet's centre, world */
    Vec3          forward;        /* the view's way, planet frame */
    float         cos_cone;       /* 0: no cone */
    bool          cone;
    Flora3Drawn   out;
} Drawer;

/* A planet-frame vector in the world. */
static Vec3 turn(const Drawer *dr, Vec3 p)
{
    return vec3_add(vec3_add(vec3_scale(dr->tx, p.x), vec3_scale(dr->ty, p.y)), vec3_scale(dr->tz, p.z));
}

/* Adds one copy, with its see-through; false when the draw's copies are used up. */
static bool add(Drawer *dr, const Depth3Mesh *m, const Depth3Instance *in, float see)
{
    if (dr->out.copies[0] + dr->out.copies[1] + dr->out.copies[2] + dr->out.copies[3] + dr->out.cover >= dr->f->desc.max_copies) {
        dr->out.refused++;
        return false;
    }
    if (see > 0.0f) {
        const Depth3InstanceLook look = { .see_through = see };
        depth3_mesh_draw_look(dr->d, m, in, &look);
    } else {
        depth3_mesh_draw(dr->d, m, in);
    }
    dr->out.triangles += (int)(m->indices != NULL ? m->indices->count / 3u : m->count / 3u);
    return true;
}

/* True when a sphere 'radius' round 'rel' (from the eye, planet frame) may be in view. */
static bool in_view(const Drawer *dr, Vec3 rel, float radius)
{
    if (!dr->cone) return true;
    const float dist = vec3_length(rel);
    return dist <= radius || vec3_dot(rel, dr->forward) >= dist * dr->cos_cone - radius;
}

/* A wood or cover cell's items, each at its level. */
static void draw_items(Drawer *dr, const Flora3Cell *c, const Flora3Item *items, Vec3 world, Vec3 eye)
{
    const Flora3 *f = dr->f;
    const Flora3Levels *lv = &f->desc.levels;
    const bool cover = c->layer == FLORA3_LAYER_COVER;
    for (int i = 0; i < c->count; i++) {
        const Flora3Item *it = &items[i];
        const Vec3 rel = vec3_sub(it->pos, eye);
        const float dist = vec3_length(rel) * f->scale;
        Flora3Look looks[2];
        int n;
        if (cover) {
            looks[0] = (Flora3Look){ FLORA3_NEAR, flora3_fade(dist, lv->cover, lv->cover * lv->band) };
            n = looks[0].see_through < 1.0f ? 1 : 0;
        } else {
            n = flora3_item_looks(dist, lv, looks);
        }
        const float size = f->height[it->kind] * it->scale;
        if (n == 0 || !in_view(dr, vec3_add(rel, vec3_scale(it->up, size * 0.5f)), size)) continue;
        const Vec3 x = turn(dr, vec3_scale(it->side, it->scale)), y = turn(dr, vec3_scale(it->up, it->scale));
        const Depth3Instance in = {
            .pos = vec3_add(world, turn(dr, it->pos)), .x = x, .y = y, .z = turn(dr, vec3_scale(vec3_cross(it->side, it->up), it->scale)),
            .tint = flora3i_tint(it), .glow = 1.0f,
        };
        for (int k = 0; k < n; k++) {
            const Depth3Mesh *m = &f->mesh[it->kind][it->variant][looks[k].level];
            if (m->count == 0) continue;
            if (!add(dr, m, &in, looks[k].see_through)) return;
            if (cover) dr->out.cover++;
            else dr->out.copies[looks[k].level]++;
        }
    }
}

/* True when every FULL cell under THIN cell 'c' is built. */
static bool children_ready(const Flora3 *f, const Flora3Cell *c)
{
    const Flora3Key k = flora3i_key_split(c->key);
    for (int b = 0; b < FLORA3_THIN_SPAN; b++) {
        for (int a = 0; a < FLORA3_THIN_SPAN; a++) {
            const Uint64 child = flora3i_key(FLORA3_LAYER_FULL, k.face, k.i * FLORA3_THIN_SPAN + a, k.j * FLORA3_THIN_SPAN + b);
            const int r = flora3i_find(f, child);
            if (r < 0 || f->cells[r].state != FLORA3_CELL_READY) return false;
        }
    }
    return true;
}

/* The see-through of a FULL or THIN cell 'near' .. 'far' from the eye (scaled). */
static float far_see(const Flora3 *f, const Flora3Cell *c, float near, float far)
{
    const Flora3Levels *lv = &f->desc.levels;
    const bool full = c->layer == FLORA3_LAYER_FULL;
    const float edge = full ? lv->full : lv->far, inner = full ? lv->items : lv->full;
    const float out = flora3_fade(near, edge, edge * lv->band);
    float in = 0.0f;
    if (far < inner) {   /* every place of it is within the finer level's reach: it may go once that is built */
        bool built;
        if (full) {
            const int r = flora3i_find(f, (c->key & ~(3ull << 60)) | ((Uint64)FLORA3_LAYER_ITEMS << 60));
            built = r >= 0 && f->cells[r].state == FLORA3_CELL_READY;
        } else {
            built = children_ready(f, c);
        }
        if (built) in = lv->band > 0.0f ? SDL_clamp((inner - far) / (inner * lv->band), 0.0f, 1.0f) : 1.0f;
    }
    return SDL_max(in, out);
}

/* One record. */
static void draw_cell(Drawer *dr, const Flora3Cell *c)
{
    const Flora3 *f = dr->f;
    if (c->state != FLORA3_CELL_READY || c->count == 0) return;
    const Vec3 eye = dvec3_relative(f->view.eye, c->origin);   /* the eye from the cell's origin, planet frame */
    const Vec3 mid = vec3_sub(vec3_scale(c->up, c->lift), eye);
    const float dist = vec3_length(mid);
    if (!in_view(dr, mid, c->radius)) return;
    const DVec3 o = c->origin;
    const DVec3 w = dvec3_add(dr->centre, dvec3(dr->tx.x * o.x + dr->ty.x * o.y + dr->tz.x * o.z, dr->tx.y * o.x + dr->ty.y * o.y + dr->tz.y * o.z,
                                                dr->tx.z * o.x + dr->ty.z * o.y + dr->tz.z * o.z));
    const Vec3 world = dvec3_to_vec3(w);
    if (c->layer == FLORA3_LAYER_ITEMS) {
        draw_items(dr, c, f->work->items + (size_t)c->slot * FLORA3_CELL_ITEMS, world, eye);
    } else if (c->layer == FLORA3_LAYER_COVER) {
        draw_items(dr, c, f->work->cover + (size_t)c->slot * FLORA3_COVER_ITEMS, world, eye);
    } else if (c->slot >= 0) {
        const float see = far_see(f, c, SDL_max(dist - c->radius, 0.0f) * f->scale, (dist + c->radius) * f->scale);
        if (see >= 1.0f) return;
        const Depth3Instance in = { .pos = world, .x = dr->tx, .y = dr->ty, .z = dr->tz, .tint = { 1.0f, 1.0f, 1.0f, 1.0f }, .glow = 1.0f };
        if (add(dr, &f->rooms[c->slot].mesh, &in, see)) dr->out.copies[c->layer == FLORA3_LAYER_FULL ? FLORA3_FULL : FLORA3_THIN]++;
    }
}

void flora3_draw(const Flora3 *f, Depth3 *d, DVec3 centre, const Planet3Turn *t, Flora3Drawn *out)
{
    Drawer dr = { .f = f, .d = d, .centre = centre };
    if (f->made && d != NULL && t != NULL) {
        dr.tx = dvec3_to_vec3(t->x);
        dr.ty = dvec3_to_vec3(t->y);
        dr.tz = dvec3_to_vec3(t->z);
        dr.forward = dvec3_to_vec3(f->view.forward);
        dr.cone = f->view.cone > 0.0f && f->view.cone < 3.0f;
        dr.cos_cone = dr.cone ? SDL_cosf(f->view.cone) : 0.0f;
        for (int i = 0; i < f->order_count; i++) draw_cell(&dr, &f->cells[f->order[i]]);
    }
    if (out != NULL) *out = dr.out;
}
