/* =============================================================================
 * render3d/depth3d_lamp_shadow_gpu.c: the lamps' shadows, the GPU half (see
 * depth3d_lamp_shadow.h and depth3d_lamp_shadow_internal.h)
 *
 * A FRAME:
 *   1. depth3_lamp_shadow_begin: the streamed sums start from 0.
 *   2. depth3_lamp_shadow_note, as the game writes its casting triangles:
 *      each one's hash is added to the sum of every lamp of the WATCH list
 *      (the lamps that cast in the frame before) whose sphere it meets.
 *   3. depth3_lamp_shadow_plan (from depth3_lights_prepare): the budget
 *      (depth3_lamp_shadow_assign) gives the kept lamps that ask their tile
 *      class; each takes back the atlas faces that hold its own depth already
 *      (same key: same place, axis, reach, cone and class), or free ones; the
 *      faces' records (matrix rows and tile) and each kept light's record
 *      (its first face, faces, strength, push) are written; the casting
 *      lamps' spheres go to the culling (d->cull.lamp).
 *   4. The culling (depth3d_cull.c) gives every casting thing that meets
 *      such a sphere the lamp bit; depth3_mesh_upload_lamps folds the mesh
 *      copies with it into the lamps' signatures.
 *   5. depth3_lamp_shadow_pass: models, skinned copies and GPU-written runs
 *      folded too; a lamp's faces are drawn when it is new to them, its
 *      signature differs from theirs, or something inside its sphere moves
 *      unseen; the records go up; the faces are drawn, each cleared first
 *      (a depth-only triangle at the far plane over the tile), then every
 *      caster through the sun's own shadow pipelines; the watch list becomes
 *      this frame's casting lamps.
 *
 * OWNERSHIP: struct Depth3LampShadowPass (one allocation, about 70 KB) and its
 * GPU objects (the atlas, the records' buffer and its transfer buffer, the
 * clearing pipeline) are d->lamp_shadow's, released by depth3_lamp_shadow_release.
 * ============================================================================= */
#include "render3d/depth3d_lamp_shadow.h"
#include "render3d/depth3d_lamp_shadow_internal.h"
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_model_internal.h"   /* the model copies' list, read for their signatures */
#include "render3d/skin3d_internal.h"          /* the skinned copies' list, read: they move unseen */
#include "render/gpu_ledger.h"                 /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/shader.h"
#include "core/sort.h"                         /* sort_array: never allocates */

#include <stddef.h>   /* offsetof */
#include <stdint.h>   /* uintptr_t: an address as a number */

/* ---- The streamed sums -------------------------------------------------------------------- */

void depth3_lamp_shadow_begin(Depth3 *d)
{
    struct Depth3LampShadowPass *p = d->lamp_shadow;
    if (p != NULL) SDL_memset(p->watch_sum, 0, sizeof p->watch_sum);
}

/* A triangle's hash: the six floats of each corner the shadow pass reads (its
 * place; its glow, material and see-through, which say whether it casts). */
static Uint64 triangle_hash(const Depth3Vertex *t)
{
    Uint64 h = 0x9e3779b97f4a7c15ull;
    for (int k = 0; k < 3; k++) {
        const float f[6] = { t[k].x, t[k].y, t[k].z, t[k].emissive, t[k].pattern, t[k].see_through };
        Uint32 w[6];
        SDL_memcpy(w, f, sizeof w);   /* the floats' bits as numbers (a copy: no aliasing trouble) */
        for (int i = 0; i < 6; i++) h = (h ^ w[i]) * 0x100000001b3ull + (h >> 29);
    }
    h ^= h >> 31;
    h *= 0xbf58476d1ce4e5b9ull;
    return h ^ (h >> 29);
}

void depth3_lamp_shadow_note(Depth3 *d, const Depth3Vertex *v, Uint32 count)
{
    struct Depth3LampShadowPass *p = d->lamp_shadow;
    if (p == NULL || p->watch_count == 0 || d->cast_end != UINT32_MAX) return;   /* nothing watched, or not casting */
    for (Uint32 i = 0; i + 2 < count; i += 3) {
        const Depth3Vertex *t = &v[i];
        const Vec3 lo = vec3(SDL_min(t[0].x, SDL_min(t[1].x, t[2].x)), SDL_min(t[0].y, SDL_min(t[1].y, t[2].y)),
                             SDL_min(t[0].z, SDL_min(t[1].z, t[2].z)));
        const Vec3 hi = vec3(SDL_max(t[0].x, SDL_max(t[1].x, t[2].x)), SDL_max(t[0].y, SDL_max(t[1].y, t[2].y)),
                             SDL_max(t[0].z, SDL_max(t[1].z, t[2].z)));
        if (hi.x < p->watch_lo.x || hi.y < p->watch_lo.y || hi.z < p->watch_lo.z || lo.x > p->watch_hi.x ||
            lo.y > p->watch_hi.y || lo.z > p->watch_hi.z) continue;   /* far from every watched lamp */
        const Vec3 c = vec3_scale(vec3_add(lo, hi), 0.5f);
        const float r = 0.5f * vec3_length(vec3_sub(hi, lo));
        Uint64 h = 0;
        for (int k = 0; k < p->watch_count; k++) {
            const float *s = p->watch[k];
            const float dx = c.x - s[0], dy = c.y - s[1], dz = c.z - s[2], reach = r + s[3];
            if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
            if (h == 0) h = triangle_hash(t);   /* worked out once, for the first lamp it meets */
            p->watch_sum[k] += h;               /* a sum: the order triangles come in does not matter */
        }
    }
}

/* ---- The plan ------------------------------------------------------------------------------- */

/* Most important first, then by kept index (repeatable). */
static int compare_ask(const void *pa, const void *pb)
{
    const Depth3LampRank *a = pa, *b = pb;
    if (a->importance != b->importance) return a->importance > b->importance ? -1 : 1;
    return a->index < b->index ? -1 : (a->index > b->index ? 1 : 0);
}

/* The key of a lamp's faces: everything its matrices come from. */
static Uint64 lamp_key(const Depth3LampTile *t, int atlas)
{
    const float f[10] = { t->pos.x, t->pos.y, t->pos.z, t->dir.x, t->dir.y, t->dir.z, t->cone, t->reach,
                          (float)t->tile_class, (float)atlas };
    return depth3_lamp_shadow_hash(f, sizeof f, (Uint64)t->faces);
}

/* The lamps that ask (kept index, importance) into p->order, most important first; returns how many. */
static int gather_asks(struct Depth3LampShadowPass *p, const Depth3Lamp *all, const Depth3LampRank *rank, int kept)
{
    int n = 0;
    for (int j = 0; j < kept && n < DEPTH3_MAX_SHADED_LIGHTS; j++) {
        if (all[rank[j].index].shadow) p->order[n++] = (Depth3LampRank){ rank[j].importance, (Uint32)j };
    }
    sort_array(p->order, (size_t)n, sizeof *p->order, compare_ask);
    return n;
}

/* Fills tile 't' for lamp 'l' with the class granted: its place, sphere, faces and key. */
static void make_tile(Depth3LampTile *t, const Depth3Lamp *l, int tile_class, int atlas)
{
    SDL_zerop(t);
    t->faces = depth3_lamp_shadow_faces(l->cone_outer);
    t->pos = l->light.pos;
    t->dir = t->faces == 1 ? vec3_normalise(l->dir, vec3(0.0f, -1.0f, 0.0f)) : vec3(0.0f, 0.0f, 0.0f);
    t->cone = t->faces == 1 ? l->cone_outer : 0.0f;
    t->reach = SDL_max(l->light.radius, 0.05f);
    t->tile_class = tile_class;
    depth3_lamp_sphere(l, &t->centre, &t->radius);
    t->key = lamp_key(t, atlas);
}

/* Takes back the faces that hold 't's depth already; false (none taken) unless all of them do. */
static bool claim_cached(struct Depth3LampShadowPass *p, Depth3LampTile *t)
{
    int first;
    const int slots = depth3_lamp_shadow_class_slots(t->tile_class, &first);
    for (int role = 0; role < t->faces; role++) {
        t->slot[role] = -1;
        for (int s = first; s < first + slots; s++) {
            const Depth3LampFace *f = &p->faces[s];
            if (!f->held && f->valid && f->key == t->key && f->role == role) t->slot[role] = s;
        }
        if (t->slot[role] < 0) return false;
    }
    for (int role = 0; role < t->faces; role++) p->faces[t->slot[role]].held = true;
    return true;
}

/* Gives 't' free faces of its class (ones holding nothing first); the budget left room. */
static void claim_free(struct Depth3LampShadowPass *p, Depth3LampTile *t)
{
    int first;
    const int slots = depth3_lamp_shadow_class_slots(t->tile_class, &first);
    for (int role = 0; role < t->faces; role++) {
        int pick = -1;
        for (int s = first; s < first + slots && pick < 0; s++) pick = !p->faces[s].held && !p->faces[s].valid ? s : -1;
        for (int s = first; s < first + slots && pick < 0; s++) pick = !p->faces[s].held ? s : -1;
        if (pick < 0) pick = first;   /* never: depth3_lamp_shadow_assign counted the room */
        p->faces[pick] = (Depth3LampFace){ .key = t->key, .role = role, .held = true };   /* valid only once drawn */
        t->slot[role] = pick;
    }
}

/* The records of 't' (its faces from 'record' on) and of kept light 'j'. */
static void write_records(struct Depth3LampShadowPass *p, const Depth3LampTile *t, int j, int record, float strength)
{
    const int texels = depth3_lamp_shadow_tile_texels(p->atlas_size, t->tile_class);
    const float s = (float)p->atlas_size;
    float drawn_tan = 1.0f;
    for (int role = 0; role < t->faces; role++) {
        float *out = &p->rec[DEPTH3_MAX_SHADED_LIGHTS * LS3_INFO_FLOATS + (record + role) * LS3_FACE_FLOATS];
        float rows[4][4];
        depth3_lamp_shadow_face_rows(t->pos, t->dir, t->cone, t->reach, role, texels, rows, &drawn_tan);
        SDL_memcpy(out, rows, sizeof rows);
        int x, y;
        (void)depth3_lamp_shadow_slot(p->atlas_size, t->slot[role], &x, &y);
        out[16] = (float)x / s;
        out[17] = (float)y / s;
        out[18] = (float)texels / s;
        out[19] = p->softness / s;
    }
    float *info = &p->rec[j * LS3_INFO_FLOATS];
    info[0] = (float)record;
    info[1] = (float)t->faces;
    info[2] = strength;
    info[3] = ls3_normal_offset(p->bias, drawn_tan, (float)texels, 1.0f);
}

/* Each asking lamp's ask: its importance, its faces, how wide its sphere looks from the eye. */
static void fill_asks(struct Depth3LampShadowPass *p, const Depth3 *d, const Depth3Lamp *all, const Depth3LampRank *rank,
                      int count, const Depth3LightGrid *g)
{
    const float per_unit = (float)SDL_max(d->height, 1u) * 0.5f / SDL_max(g->tan_y, 1e-3f);   /* pixels at 1 m */
    for (int i = 0; i < count; i++) {
        const Depth3Lamp *l = &all[rank[p->order[i].index].index];
        Vec3 c;
        float r;
        depth3_lamp_sphere(l, &c, &r);
        const float dist = vec3_length(vec3_sub(c, g->eye));
        p->asks[i] = (Depth3LampShadowAsk){
            .importance = p->order[i].importance,
            .pixels = dist > r ? r / dist * per_unit : 1e9f,   /* the eye inside its sphere: as large as can be */
            .faces = depth3_lamp_shadow_faces(l->cone_outer),
        };
    }
}

void depth3_lamp_shadow_plan(Depth3 *d, const Depth3Scene *scene, const Depth3Lamp *all, const Depth3LampRank *rank,
                             int kept, const Depth3LightGrid *grid)
{
    d->cull.lamp_count = 0;
    struct Depth3LampShadowPass *p = d->lamp_shadow;
    if (p == NULL) {   /* made by the first frame a lamp asks: a game that never asks pays nothing */
        bool any = false;
        for (int j = 0; j < kept && !any; j++) any = all[rank[j].index].shadow;
        if (!any || d->gpu == NULL) return;
        p = d->lamp_shadow = SDL_calloc(1, sizeof *p);
        if (p == NULL) return;
    }
    const Depth3LampShadows *set = &scene->lamp_shadows;
    p->atlas_size = depth3_lamp_shadow_atlas(set);
    p->softness = set->softness > 0.0f ? SDL_clamp(set->softness, 0.25f, 1.5f) : 1.0f;
    p->bias = set->normal_bias > 0.0f ? set->normal_bias : 1.5f;
    p->tile_count = 0;
    p->ready = false;
    p->asked = gather_asks(p, all, rank, kept);
    fill_asks(p, d, all, rank, p->asked, grid);
    const int most = set->max_lamps > 0 ? set->max_lamps : DEPTH3_LAMP_SHADOW_LAMPS;
    (void)depth3_lamp_shadow_assign(p->asks, p->asked, most, p->atlas_size, p->grants);
    for (int j = 0; j < kept; j++) {
        float *info = &p->rec[j * LS3_INFO_FLOATS];
        info[0] = -1.0f; info[1] = 0.0f; info[2] = 0.0f; info[3] = 0.0f;   /* no shadow */
    }
    for (int i = 0; i < p->asked && p->tile_count < LS3_MAX_LAMPS; i++) {
        if (p->grants[i].tile_class < 0) continue;
        make_tile(&p->tiles[p->tile_count++], &all[rank[p->order[i].index].index], p->grants[i].tile_class, p->atlas_size);
    }
    for (int s = 0; s < DEPTH3_LAMP_SHADOW_FACES; s++) p->faces[s].held = false;
    bool cached[LS3_MAX_LAMPS];
    for (int k = 0; k < p->tile_count; k++) cached[k] = claim_cached(p, &p->tiles[k]);
    int record = 0, k = 0;
    for (int i = 0; i < p->asked && k < p->tile_count; i++) {
        if (p->grants[i].tile_class < 0) continue;
        Depth3LampTile *t = &p->tiles[k];
        if (!cached[k]) claim_free(p, t);
        t->watch = -1;
        for (int w = 0; w < p->watch_count; w++) t->watch = p->watch_key[w] == t->key ? w : t->watch;
        write_records(p, t, (int)p->order[i].index, record, p->grants[i].strength);
        record += t->faces;
        SDL_memcpy(d->cull.lamp[k], &t->centre, sizeof(Vec3));
        d->cull.lamp[k][3] = t->radius;
        k++;
    }
    d->cull.lamp_count = p->tile_count;
}

/* ---- The signatures ------------------------------------------------------------------------- */

void depth3_lamp_shadow_fold(Depth3 *d, Vec3 centre, float radius, Uint64 hash)
{
    struct Depth3LampShadowPass *p = d->lamp_shadow;
    if (p == NULL) return;
    for (int k = 0; k < p->tile_count; k++) {
        Depth3LampTile *t = &p->tiles[k];
        const float reach = radius + t->radius;
        const Vec3 to = vec3_sub(centre, t->centre);
        if (vec3_dot(to, to) <= reach * reach) t->sig += hash;
    }
}

void depth3_lamp_shadow_moving(Depth3 *d, Vec3 centre, float radius)
{
    struct Depth3LampShadowPass *p = d->lamp_shadow;
    if (p == NULL) return;
    for (int k = 0; k < p->tile_count; k++) {
        Depth3LampTile *t = &p->tiles[k];
        const float reach = radius + t->radius;
        const Vec3 to = vec3_sub(centre, t->centre);
        if (vec3_dot(to, to) <= reach * reach) t->moving = true;
    }
}

/* A sphere stored as four floats (x, y, z, radius) as a centre. */
static Vec3 sphere_centre(const float s[4])
{
    return vec3(s[0], s[1], s[2]);
}

Uint64 depth3_lamp_shadow_model_hash(const struct Depth3ModelItem *it, const float *weights, int count)
{
    const uintptr_t which[2] = { (uintptr_t)(const void *)it->model, (uintptr_t)(const void *)it->morph };   /* by address */
    Uint64 h = depth3_lamp_shadow_hash(which, sizeof which, 0x6d6f64656cull);   /* "model" */
    /* Its place, axes and tint; not 'pose', whose row numbers change with the frame's order, not with the shape. */
    h = depth3_lamp_shadow_hash(&it->place, offsetof(Depth3ModelPlaceUniforms, pose), h);
    if (weights != NULL && count > 0) h = depth3_lamp_shadow_hash(weights, (size_t)count * sizeof *weights, h);
    return h;
}

/* The casters the mesh upload did not fold: still and morphing models by
 * their place (and a morph's weights, read back from the frame's rows), and
 * what moves unseen (bending models, skinned copies, GPU-written runs). */
static void fold_the_rest(Depth3 *d)
{
    const struct Depth3ModelPass *m = d->model;
    for (Uint32 i = 0; m != NULL && i < d->model_count; i++) {
        const Depth3ModelItem *it = &m->items[i];
        if ((it->passes & DEPTH3_CULL_LAMP_BIT) == 0) continue;
        int count = 0;
        const float *weights = it->morph != NULL && it->skin == NULL
                                   ? depth3_model_morph_weights(d, (Uint32)(it->place.pose[1] + 1.0f), &count) : NULL;
        if (it->skin != NULL || (it->morph != NULL && weights == NULL)) {   /* bending, or weights not to be read */
            depth3_lamp_shadow_moving(d, sphere_centre(it->sphere), it->sphere[3]);
            continue;
        }
        depth3_lamp_shadow_fold(d, sphere_centre(it->sphere), it->sphere[3], depth3_lamp_shadow_model_hash(it, weights, count));
    }
    const struct Skin3Pass *sk = d->skin;
    for (Uint32 i = 0; sk != NULL && i < d->skin_count; i++) {
        const Skin3Item *it = &sk->items[i];
        if ((it->passes & DEPTH3_CULL_LAMP_BIT) != 0) depth3_lamp_shadow_moving(d, sphere_centre(it->sphere), it->sphere[3]);
    }
    for (Uint32 i = 0; i < d->gpu_run_count; i++) {
        const Depth3GpuRun *run = &d->gpu_runs[i];
        if ((run->passes & DEPTH3_CULL_LAMP_BIT) != 0) depth3_lamp_shadow_moving(d, run->centre, run->radius);
    }
}

void depth3_lamp_shadow_choose(Depth3 *d, struct Depth3LampShadowPass *p)
{
    fold_the_rest(d);
    const bool every = (d->cull.skip & RENDERER_SKIP_LAMP_CACHE) != 0;   /* the benchmark: every face, every frame */
    p->stats.faces_drawn = p->stats.faces_cached = 0;
    for (int k = 0; k < p->tile_count; k++) {
        Depth3LampTile *t = &p->tiles[k];
        if (t->watch >= 0) t->sig += p->watch_sum[t->watch];
        t->draw = every || p->reset || t->watch < 0 || t->moving;
        for (int role = 0; role < t->faces && !t->draw; role++) {
            const Depth3LampFace *f = &p->faces[t->slot[role]];
            t->draw = !f->valid || f->sig != t->sig;
        }
        if (t->draw) p->stats.faces_drawn += (Uint32)t->faces;
        else p->stats.faces_cached += (Uint32)t->faces;
    }
    p->reset = false;   /* depth3_lamp_shadows_reset is answered by this frame's draws */
    p->stats.lamps = (Uint32)p->tile_count;
    p->stats.refused = (Uint32)(p->asked - p->tile_count);
}

void depth3_lamp_shadow_keep_watch(struct Depth3LampShadowPass *p)
{
    p->watch_count = p->tile_count;
    p->watch_lo = vec3(1e30f, 1e30f, 1e30f);
    p->watch_hi = vec3(-1e30f, -1e30f, -1e30f);
    for (int k = 0; k < p->tile_count; k++) {
        const Depth3LampTile *t = &p->tiles[k];
        p->watch_key[k] = t->key;
        p->watch[k][0] = t->centre.x; p->watch[k][1] = t->centre.y; p->watch[k][2] = t->centre.z; p->watch[k][3] = t->radius;
        const Vec3 r = vec3(t->radius, t->radius, t->radius);
        const Vec3 lo = vec3_sub(t->centre, r), hi = vec3_add(t->centre, r);
        p->watch_lo = vec3(SDL_min(p->watch_lo.x, lo.x), SDL_min(p->watch_lo.y, lo.y), SDL_min(p->watch_lo.z, lo.z));
        p->watch_hi = vec3(SDL_max(p->watch_hi.x, hi.x), SDL_max(p->watch_hi.y, hi.y), SDL_max(p->watch_hi.z, hi.z));
    }
}


void depth3_lamp_shadow_mark_drawn(struct Depth3LampShadowPass *p, bool empty)
{
    for (int k = 0; k < p->tile_count; k++) {
        const Depth3LampTile *t = &p->tiles[k];
        for (int role = 0; t->draw && role < t->faces; role++) {
            Depth3LampFace *f = &p->faces[t->slot[role]];
            f->sig = t->sig;
            f->valid = !empty;   /* an empty face (the benchmark's) is never taken for the lamp's */
        }
    }
}
