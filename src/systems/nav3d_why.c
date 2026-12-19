/* =============================================================================
 * systems/nav3d_why.c: why not: the questions a level tool asks of a walking
 * map (see nav3d.h)
 *
 * Each asks the world again, with the build's own rules (nv_stand, nv_sweep,
 * nv_lands from systems/nav3d.c, shared through nav3d_internal.h), and changes
 * nothing in the map but nav3d_why_unreached's own queue (Nav3d.scratch and
 * Nav3d.seen, left as they were found). nav3d_why_unreached's answer is
 * also noted in the attached why log (core/why.h), under nav3d_why_rule.
 * ============================================================================= */
#include "systems/nav3d.h"
#include "systems/nav3d_internal.h"

#include <SDL3/SDL.h>

/* ---- Why not: questions a level tool asks ------------------------------------- */

/* The room over the floor 'top' at (x, z): how far up a thin slab as wide
 * as the body goes before it meets something ('limit' if nothing does), or
 * -1 if it starts inside a solid (a wall stands within the body's width). */
static float headroom(const Nav3d *n, const Nav3dWorld *w, float x, float z, float top, float limit)
{
    const Vec3 slab = vec3(n->cfg.half.x, NV_THIN, n->cfg.half.z);
    Nav3dTrace t;
    w->trace(w->user, vec3(x, top + NV_LIFT + NV_THIN, z), vec3(x, top + limit, z), slab, &t);
    if (t.start_solid) return -1.0f;
    return t.fraction >= 1.0f ? limit : t.end.y + NV_THIN - top;
}

/* Tells the world the area the next traces stay in, as a build does. */
static void why_region(const Nav3d *n, const Nav3dWorld *w, Vec3 a, Vec3 b)
{
    const float pad = n->cell + n->cfg.half.x + n->cfg.half.z;
    if (w->region != NULL) w->region(w->user, SDL_min(a.x, b.x) - pad, SDL_min(a.z, b.z) - pad, SDL_max(a.x, b.x) + pad, SDL_max(a.z, b.z) + pad);
}

Nav3dWhy nav3d_why_stand(const Nav3d *n, const Nav3dWorld *w, Vec3 feet, Nav3dReason *out)
{
    Nav3dReason local;   /* so the code below always has somewhere to write */
    if (out == NULL) out = &local;
    *out = (Nav3dReason){ .why = NAV3D_WHY_OUTSIDE, .at = feet, .towards = feet };
    /* An unbuilt map has no grid (its cell is 0, and 0 / 0 makes no column), so it is asked first. */
    if (!n->built) return out->why;
    const int cx = nv_column_x(n, feet.x), cz = nv_column_z(n, feet.z);
    if (!nv_column_inside(n, cx, cz)) return out->why;
    const float x = n->x0 + (float)cx * n->cell, z = n->z0 + (float)cz * n->cell;
    out->at = out->towards = vec3(x, feet.y, z);
    why_region(n, w, out->at, out->at);
    /* The floor asked about: of those on offer in the column, the nearest to the feet. */
    float tops[NAV3D_MAX_FLOORS];
    const int offered = w->floors(w->user, x, z, n->min_normal_y, tops, NAV3D_MAX_FLOORS);
    const int count = SDL_clamp(offered, 0, NAV3D_MAX_FLOORS);
    out->why = NAV3D_WHY_NO_FLOOR;
    if (count == 0) return out->why;
    float top = tops[0];
    for (int i = 1; i < count; i++) {
        if (nv_absf(tops[i] - feet.y) < nv_absf(top - feet.y)) top = tops[i];
    }
    out->at.y = out->towards.y = top;
    float stood = 0.0f;
    if (nv_stand(n, w, x, z, top, &stood, &out->why)) {
        out->why = NAV3D_WHY_NONE;
        return out->why;
    }
    if (out->why == NAV3D_WHY_NO_ROOM) {
        /* The roof, or a wall? A body needs its height (and the sliver it is held above the floor). */
        const float need = n->cfg.half.y * 2.0f + NV_LIFT, room = headroom(n, w, x, z, top, need + n->cfg.step_height + 1.0f);
        if (room >= 0.0f && room < need) *out = (Nav3dReason){ NAV3D_WHY_HEADROOM, out->at, out->towards, room, need };
    }
    return out->why;
}

/* Why the sweep from a to b found something in the way: the roof (a thin
 * slab at the feet's height goes through) or a wall. */
static void why_swept(const Nav3d *n, const Nav3dWorld *w, Vec3 a, Vec3 b, Nav3dReason *out)
{
    const Vec3 slab = vec3(n->cfg.half.x, NV_THIN, n->cfg.half.z);
    const float base = SDL_max(a.y, b.y), need = n->cfg.half.y * 2.0f + NV_LIFT, limit = need + n->cfg.step_height + 1.0f;
    Nav3dTrace t;
    w->trace(w->user, vec3(a.x, base + NV_LIFT + NV_THIN, a.z), vec3(b.x, base + NV_LIFT + NV_THIN, b.z), slab, &t);
    out->why = NAV3D_WHY_BLOCKED;
    if (t.start_solid || t.fraction < 1.0f) return;
    /* The lowest roof over the walk: at its two ends and its middle. */
    float room = limit;
    for (int i = 0; i <= 2; i++) {
        const Vec3 at = vec3_lerp(a, b, (float)i * 0.5f);
        room = SDL_min(room, SDL_max(headroom(n, w, at.x, at.z, base, limit), 0.0f));
    }
    if (room >= need) return;   /* the feet pass and so would a body: something thin, then */
    out->why = NAV3D_WHY_HEADROOM;
    out->have = room;
    out->need = need;
}

Nav3dWhy nav3d_why_link(const Nav3d *n, const Nav3dWorld *w, int node, int d, Nav3dReason *out)
{
    Nav3dReason local;
    if (out == NULL) out = &local;
    *out = (Nav3dReason){ .why = NAV3D_WHY_OUTSIDE };
    if (!n->built || node < 0 || node >= n->node_count || d < 0 || d >= NAV3D_DIRS) return out->why;
    const NavNode3d *a = &n->nodes[node];
    const Vec3 pa = nav3d_pos(n, node);
    const int ox = a->col % n->side_x + nav3d_dir_x(d), oz = a->col / n->side_x + nav3d_dir_z(d);
    out->at = pa;
    out->towards = vec3(pa.x + (float)nav3d_dir_x(d) * n->cell, pa.y, pa.z + (float)nav3d_dir_z(d) * n->cell);
    if (a->links & (1u << d)) {
        out->why = NAV3D_WHY_NONE;
        return out->why;
    }
    if (!nv_column_inside(n, ox, oz)) return out->why;
    const int other = oz * n->side_x + ox;
    if (n->col_count[other] == 0) {
        /* Nowhere to stand there: say why (the reason keeps this node as its 'at'). */
        Nav3dReason there;
        (void)nav3d_why_stand(n, w, out->towards, &there);
        *out = (Nav3dReason){ there.why == NAV3D_WHY_NONE ? NAV3D_WHY_BLOCKED : there.why, pa, there.at, there.have, there.need };
        return out->why;
    }
    int v = n->col_first[other];   /* the node there nearest in height */
    for (int i = 1; i < n->col_count[other]; i++) {
        if (nv_absf(n->nodes[n->col_first[other] + i].y - a->y) < nv_absf(n->nodes[v].y - a->y)) v = n->col_first[other] + i;
    }
    const Vec3 pb = nav3d_pos(n, v);
    const float dy = pb.y - pa.y;
    out->towards = pb;
    why_region(n, w, pa, pb);
    float height = 0.0f;
    if (dy > n->cfg.step_height) {
        *out = (Nav3dReason){ NAV3D_WHY_RISE, pa, pb, dy, n->cfg.step_height };
    } else if (-dy > n->cfg.max_drop) {
        *out = (Nav3dReason){ NAV3D_WHY_DROP, pa, pb, -dy, n->cfg.max_drop };
    } else if (!nv_sweep(n, w, pa, pb, &height)) {
        why_swept(n, w, pa, pb, out);
    } else if (!(nv_absf(dy) <= NV_LIFT && height <= SDL_max(pa.y, pb.y) + NV_LIFT) && !nv_lands(n, w, pb, height)) {
        out->why = NAV3D_WHY_BLOCKED;
    } else {
        out->why = NAV3D_WHY_BARRIER;   /* the walk itself is free: a barrier cut the link */
    }
    return out->why;
}

bool nav3d_why_unreached(Nav3d *n, const Nav3dWorld *w, int from, Vec3 to, Nav3dReason *out)
{
    Nav3dReason local;
    if (out == NULL) out = &local;
    *out = (Nav3dReason){ .why = NAV3D_WHY_OUTSIDE, .at = to, .towards = to };
    if (!n->built || from < 0 || from >= n->node_count) return false;
    const int target = nav3d_find(n, to, n->cfg.step_height);
    if (target < 0) {
        /* Nowhere to stand at the place itself. */
        if (nav3d_why_stand(n, w, to, out) == NAV3D_WHY_NONE) out->why = NAV3D_WHY_BLOCKED;
        why_note(&nav3d_why_rule, from, 1, (int)out->why, out->have, out->need, -1.0f);
        return false;
    }
    /* The same breadth-first walk as nav3d_nearest_reachable; on the way,
     * of every step the map does NOT allow, the one that would end nearest
     * the target is kept: that is where the map stops short of it. */
    int head = 0, tail = 0, stop_node = -1, stop_dir = 0;
    float least = 0.0f;
    n->scratch[tail++] = (Uint16)from;
    n->seen[from] = 1;
    while (head < tail) {
        const int u = n->scratch[head++];
        const Vec3 p = nav3d_pos(n, u);
        for (int dir = 0; dir < NAV3D_DIRS; dir++) {
            if (n->nodes[u].links & (1u << dir)) {
                const int v = nav3d_link_target(n, u, dir);
                if (n->seen[v]) continue;
                n->seen[v] = 1;
                n->scratch[tail++] = (Uint16)v;
                continue;
            }
            const Vec3 q = vec3(p.x + (float)nav3d_dir_x(dir) * n->cell, p.y, p.z + (float)nav3d_dir_z(dir) * n->cell);
            const float dist = vec3_dot(vec3_sub(q, to), vec3_sub(q, to));
            if (stop_node < 0 || dist < least) {
                stop_node = u;
                stop_dir = dir;
                least = dist;
            }
        }
    }
    const bool reached = n->seen[target] != 0;
    for (int i = 0; i < tail; i++) n->seen[n->scratch[i]] = 0;
    if (reached) {
        *out = (Nav3dReason){ .why = NAV3D_WHY_NONE, .at = nav3d_pos(n, from), .towards = nav3d_pos(n, target) };
        why_note(&nav3d_why_rule, from, 0, (int)out->why, 0.0f, 0.0f, (float)target);
        return true;
    }
    if (stop_node >= 0) (void)nav3d_why_link(n, w, stop_node, stop_dir, out);
    why_note(&nav3d_why_rule, from, 1, (int)out->why, out->have, out->need, (float)stop_node);
    return false;
}

/* The names a note of nav3d_why_unreached is read with (core/why.h). */
static const char *const WHY_CHOICES[] = { "REACHED", "STOPS_SHORT" };
static const WhyReason WHY_REASONS[] = {
    { "NONE", { NULL, NULL, "target_node" } },
    { "OUTSIDE", { NULL, NULL, "stop_node" } },
    { "NO_FLOOR", { NULL, NULL, "stop_node" } },
    { "STEEP", { NULL, NULL, "stop_node" } },
    { "NO_ROOM", { NULL, NULL, "stop_node" } },
    { "HEADROOM", { "have", "need", "stop_node" } },
    { "FORBIDDEN", { NULL, NULL, "stop_node" } },
    { "RISE", { "have", "need", "stop_node" } },
    { "DROP", { "have", "need", "stop_node" } },
    { "BLOCKED", { NULL, NULL, "stop_node" } },
    { "BARRIER", { NULL, NULL, "stop_node" } },
};
_Static_assert(sizeof WHY_REASONS / sizeof WHY_REASONS[0] == NAV3D_WHY_BARRIER + 1, "a name for every Nav3dWhy");

const WhyRule nav3d_why_rule = { "reach", "node", WHY_CHOICES, 2, WHY_REASONS, NAV3D_WHY_BARRIER + 1 };

void nav3d_reason_text(const Nav3dReason *r, char *text, size_t size)
{
    static const char *const WHY[] = { "can be walked",
                                       "outside the map",
                                       "no floor to stand on",
                                       "the floor is too steep",
                                       "no room to stand (a wall within the body's width)",
                                       "the headroom is too low",
                                       "a forbidden spot",
                                       "the step up is too high",
                                       "the drop is too deep",
                                       "something stands in the way",
                                       "a barrier (a locked door) cuts the way" };
    const char *why = (r->why >= 0 && (size_t)r->why < SDL_arraysize(WHY)) ? WHY[r->why] : "unknown";
    char numbers[64] = "";
    if (r->need > 0.0f) SDL_snprintf(numbers, sizeof numbers, " (%.2f m, %s %.2f m)", (double)r->have, r->why == NAV3D_WHY_HEADROOM ? "a body needs" : "at most", (double)r->need);
    SDL_snprintf(text, size, "at (%.2f, %.2f, %.2f) towards (%.2f, %.2f, %.2f): %s%s", (double)r->at.x, (double)r->at.y, (double)r->at.z, (double)r->towards.x,
                 (double)r->towards.y, (double)r->towards.z, why, numbers);
}

