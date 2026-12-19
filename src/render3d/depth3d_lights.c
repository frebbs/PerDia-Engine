/* =============================================================================
 * render3d/depth3d_lights.c: many point and spot lights, clustered (see
 * depth3d_lights.h)
 *
 * Each frame, in depth3_end (depth3_lights_prepare):
 *   1. the scene's own lights are put in front of the lights added this
 *      frame, so the two are one array (no copy of the added ones);
 *   2. the PICK: lights out of view, faded out, black or of no radius are
 *      left out; if more than DEPTH3_MAX_SHADED_LIGHTS are left, the most
 *      important are kept (one sort, only on such frames);
 *   3. each kept light is written for the GPU (3 vec4s: place and radius,
 *      colour times its fade and the cone's inner cosine, axis and the
 *      outer cosine) into the mapped transfer buffer;
 *   4. the ASSIGNMENT: for each kept light, the boxes of the view it
 *      touches (depth3_lamp_cells) become (box, light) pairs; a counting
 *      sort by box then writes, per box, where its list starts and how long
 *      it is, followed by all the lists, one after the other.
 * depth3_lights_upload copies both to the GPU's two storage buffers, which
 * engine_depth3d.frag reads. Every array is allocated once (depth3_lights_init).
 *
 * DECALS (render3d/depth3d_decals.h) ride in the same two buffers, after the
 * lights' own: their rows after the kept lights' (in the same mapped
 * transfer buffer), their table and lists after the lights' lists, written
 * by depth3d_decals_bin.c with the same grid of boxes. So no shader gains a
 * binding. The first frame a decal is in view makes both buffers (and the
 * transfer buffer) larger, once (room_for_decals): a game with no decal
 * keeps the sizes it always had.
 * ============================================================================= */
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_lamp_shadow_internal.h"   /* depth3_lamp_shadow_plan: which kept lamps cast */
#include "render3d/depth3d_decals_internal.h"   /* depth3_decals_bin, _write: the decals in the same buffers */
#include "render/gpu_ledger.h"   /* GPU objects made and released through the ledger */
#include "core/sort.h"          /* sort_array: a sort that never allocates */

enum {
    LAMP_FLOATS = 12,   /* one light on the GPU: three vec4s */
    ALL_LAMPS = DEPTH3_MAX_LIGHTS + DEPTH3_MAX_FRAME_LIGHTS,
};
/* Bytes of the two GPU buffers (and, one after the other, of the transfer
 * buffer) for the lights alone; with decals, DEPTH3_DECAL_ROW_BYTES and
 * DEPTH3_DECAL_LIST_BYTES more. */
static const Uint32 LAMP_BYTES = DEPTH3_MAX_SHADED_LIGHTS * LAMP_FLOATS * (Uint32)sizeof(float);
static const Uint32 CLUSTER_BYTES = (DEPTH3_CLUSTER_CELLS * 2 + DEPTH3_MAX_LIGHT_REFS) * (Uint32)sizeof(Uint32);

/* The pass's light lists. Private: depth3d.h only names the struct. One
 * allocation of about 800 KB, made by depth3_init, freed by depth3_shutdown. */
struct Depth3LightSet {
    SDL_GPUBuffer         *lamp_buffer;      /* OWNED: the shaded lights */
    SDL_GPUBuffer         *cluster_buffer;   /* OWNED: per box (start, count), then the lists */
    SDL_GPUTransferBuffer *transfer;         /* OWNED: both, lamp_room apart */
    Uint32                 lamp_room, cluster_room;    /* the two buffers' sizes (larger once decals come) */
    Uint32                 lamp_bytes, cluster_bytes;   /* this frame's, to copy */
    int                    added;            /* lights added this frame */
    /* The scene's lights go in the first DEPTH3_MAX_LIGHTS slots (the last
     * of them, right before the added ones), the added ones after. */
    Depth3Lamp             lamps[ALL_LAMPS];
    Depth3LampRank         rank[ALL_LAMPS];
    Uint32                 pairs[DEPTH3_MAX_LIGHT_REFS];        /* box << 16 | kept light */
    Uint32                 cell_count[DEPTH3_CLUSTER_CELLS];
    Uint32                 cell_next[DEPTH3_CLUSTER_CELLS];     /* the counting sort's write place per box */
    Uint16                 cells[DEPTH3_CLUSTER_CELLS];         /* one light's boxes (scratch) */
    Depth3LightGrid        grid;
};

/* ---- Pure helpers ------------------------------------------------------------- */

static bool is_spot(const Depth3Lamp *l)
{
    return l->cone_outer > 0.0f && l->cone_outer < SDL_PI_F;
}

static Vec3 spot_dir(const Depth3Lamp *l)
{
    return vec3_normalise(l->dir, vec3(0.0f, -1.0f, 0.0f));
}

Depth3Lamp depth3_spot(Vec3 pos, Vec3 dir, float radius, Color color, float inner, float outer)
{
    return (Depth3Lamp){ .light = { .pos = pos, .radius = radius, .color = color }, .dir = dir,
                         .cone_inner = inner, .cone_outer = outer };
}

void depth3_light_grid(Depth3LightGrid *g, const Depth3Scene *s, float aspect)
{
    SDL_memset(g, 0, sizeof *g);
    /* The camera's axes as the picture is made (rolled too): the clusters
     * are tiles of the SCREEN, so they turn with it. */
    g->forward = s->view.forward;
    g->right = s->view.right;
    g->up = s->view.up;
    g->eye = s->eye;
    /* The same view as depth3_view_projection: x across by the field of
     * view, y by the picture's shape. */
    g->tan_x = SDL_tanf(s->fov_x * 0.5f);
    g->tan_y = g->tan_x / SDL_max(aspect, 1e-3f);
    g->side_x = SDL_sqrtf(1.0f + g->tan_x * g->tan_x);
    g->side_y = SDL_sqrtf(1.0f + g->tan_y * g->tan_y);
    g->near = SDL_max(s->near, 1e-4f);
    g->fade_distance = SDL_max(s->light_fade_distance, 0.0f);
    const float far = SDL_max(g->fade_distance > 0.0f ? g->fade_distance : DEPTH3_CLUSTER_FAR, DEPTH3_CLUSTER_NEAR * 4.0f);
    g->slice_scale = (float)(DEPTH3_CLUSTER_SLICES - 1) / SDL_logf(far / DEPTH3_CLUSTER_NEAR);
    g->slice_z[0] = 0.0f;
    for (int k = 1; k < DEPTH3_CLUSTER_SLICES; k++) {
        g->slice_z[k] = DEPTH3_CLUSTER_NEAR * SDL_expf((float)(k - 1) / g->slice_scale);
    }
    g->slice_z[DEPTH3_CLUSTER_SLICES] = 1e9f;   /* the last slice reaches on */
    for (int i = 0; i <= DEPTH3_CLUSTER_X; i++) g->tile_x[i] = (-1.0f + 2.0f * (float)i / (float)DEPTH3_CLUSTER_X) * g->tan_x;
    for (int j = 0; j <= DEPTH3_CLUSTER_Y; j++) g->tile_y[j] = (1.0f - 2.0f * (float)j / (float)DEPTH3_CLUSTER_Y) * g->tan_y;
    /* The largest box of each slice, by its half-diagonal: the widest
     * tile is the outermost one (its far end spreads most). */
    for (int k = 0; k < DEPTH3_CLUSTER_SLICES; k++) {
        const float z0 = g->slice_z[k], z1 = g->slice_z[k + 1];
        const float hx = (g->tile_x[DEPTH3_CLUSTER_X] * z1 - g->tile_x[DEPTH3_CLUSTER_X - 1] * z0) * 0.5f;
        const float hy = (g->tile_y[0] * z1 - g->tile_y[1] * z0) * 0.5f;
        const float hz = (z1 - z0) * 0.5f;
        g->slice_box[k] = SDL_sqrtf(hx * hx + hy * hy + hz * hz);
    }
}

int depth3_light_slice(const Depth3LightGrid *g, float ahead)
{
    if (!(ahead >= DEPTH3_CLUSTER_NEAR)) return 0;   /* also a NaN */
    const float k = 1.0f + SDL_floorf(SDL_logf(ahead / DEPTH3_CLUSTER_NEAR) * g->slice_scale);
    return (int)SDL_min(k, (float)(DEPTH3_CLUSTER_SLICES - 1));
}

float depth3_lamp_fade(const Depth3Lamp *l, Vec3 eye, float pass_fade)
{
    const float far = l->fade_distance > 0.0f ? l->fade_distance : pass_fade;
    if (far <= 0.0f) return 1.0f;
    const float dist = vec3_length(vec3_sub(l->light.pos, eye));
    const float start = far * (1.0f - DEPTH3_LIGHT_FADE_BAND);
    if (dist <= start) return 1.0f;
    if (dist >= far) return 0.0f;
    const float t = (dist - start) / (far - start);
    return 1.0f - t * t * (3.0f - 2.0f * t);   /* smoothstep: no step where it starts or ends */
}

/* depth3_lamp_sphere for a spot whose axis and the cosine and sine of its
 * outer half-angle are known already. */
static void sphere_of(const Depth3Lamp *l, Vec3 dir, float c, float s, Vec3 *centre, float *radius)
{
    const float r = SDL_max(l->light.radius, 0.0f);
    const float angle = l->cone_outer;
    if (!is_spot(l) || angle >= SDL_PI_F * 0.5f) {   /* a point, or a cone wider than a half-sphere */
        *centre = l->light.pos;
        *radius = r;
        return;
    }
    /* A cone of half-angle 'angle', 'r' long, capped by its sphere. Wide
     * (over 45 degrees): the sphere through its rim, round the rim's middle.
     * Narrow: the sphere through the apex and the rim, its centre on the axis. */
    if (angle > SDL_PI_F * 0.25f) {
        *centre = vec3_add(l->light.pos, vec3_scale(dir, r * c));
        *radius = r * s;
    } else {
        *radius = r / (2.0f * c);
        *centre = vec3_add(l->light.pos, vec3_scale(dir, *radius));
    }
}

void depth3_lamp_sphere(const Depth3Lamp *l, Vec3 *centre, float *radius)
{
    const bool spot = is_spot(l);
    sphere_of(l, spot ? spot_dir(l) : vec3(0.0f, -1.0f, 0.0f), spot ? SDL_cosf(l->cone_outer) : 1.0f,
              spot ? SDL_sinf(l->cone_outer) : 0.0f, centre, radius);
}

static float importance_of(const Depth3Lamp *l, Vec3 eye, float fade)
{
    Vec3 c;
    float rad;
    depth3_lamp_sphere(l, &c, &rad);
    const float d = SDL_max(vec3_length(vec3_sub(c, eye)) - rad, 0.0f);
    const float r = SDL_max(l->light.radius, 0.0f);
    const float bright = SDL_max(l->light.color.r, SDL_max(l->light.color.g, l->light.color.b));
    return SDL_max(bright, 0.0f) * fade * r * r / SDL_max(r * r + d * d, 1e-12f);
}

float depth3_lamp_importance(const Depth3Lamp *l, Vec3 eye, float pass_fade)
{
    return importance_of(l, eye, depth3_lamp_fade(l, eye, pass_fade));
}

/* A world point in the camera's terms: x right, y up, z ahead. */
static Vec3 to_view(const Depth3LightGrid *g, Vec3 p)
{
    const Vec3 d = vec3_sub(p, g->eye);
    return vec3(vec3_dot(d, g->right), vec3_dot(d, g->up), vec3_dot(d, g->forward));
}

/* Can a sphere (view space) be seen: in front of the near plane and inside
 * the four side planes (each through the eye: x = +-tan_x z, y = +-tan_y z). */
static bool in_view(const Depth3LightGrid *g, Vec3 v, float r)
{
    if (v.z + r <= g->near) return false;
    const float nx = g->side_x, ny = g->side_y;   /* the side planes' normals' lengths */
    return (v.x + g->tan_x * v.z) >= -r * nx && (g->tan_x * v.z - v.x) >= -r * nx &&
           (v.y + g->tan_y * v.z) >= -r * ny && (g->tan_y * v.z - v.y) >= -r * ny;
}

/* The tiles (0 .. count - 1, in the order of the slope c / z) a sphere
 * covers along one axis: from the two lines through the eye that touch
 * its circle (c, z, r). When the eye is level with it or inside (z <= r),
 * every tile. False: it is wholly to one side of the view. */
static bool tile_range(float c, float z, float r, float tan_half, int count, int *lo, int *hi)
{
    float smin = -1e30f, smax = 1e30f;
    if (z > r) {
        /* The lines x = s z that touch the circle: (c - s z)^2 = r^2 (1 + s^2). */
        const float den = z * z - r * r;
        const float root = SDL_sqrtf(c * c + den);
        smin = (c * z - r * root) / den;
        smax = (c * z + r * root) / den;
    }
    if (smax < -tan_half || smin > tan_half) return false;
    const float per = (float)count * 0.5f / tan_half;   /* tiles per unit of slope */
    *lo = (int)SDL_clamp((smin + tan_half) * per, 0.0f, (float)(count - 1));
    *hi = (int)SDL_clamp((smax + tan_half) * per, 0.0f, (float)(count - 1));
    return true;
}

/* How far 'v' lies outside [lo, hi] (0 inside). */
static float outside(float v, float lo, float hi)
{
    return v < lo ? lo - v : (v > hi ? v - hi : 0.0f);
}

/* A spot's cone in the camera's terms, for the test of each box. */
typedef struct ConeView {
    Vec3  apex, dir;      /* view space; dir length 1 */
    float cos_a, sin_a;   /* its outer half-angle */
    float range;          /* how far it reaches */
} ConeView;

/* Does the cone miss the sphere (c, r)? The sphere is out of it when its
 * centre lies farther from the cone's side than r, or beyond its reach, or
 * behind its apex. Conservative: true only when it surely misses. No square
 * root: the distance from the side, cos * across - along * sin, is compared
 * with r squared (across^2 is |v|^2 - along^2). */
static bool cone_misses(const ConeView *cone, Vec3 c, float r)
{
    const Vec3 v = vec3_sub(c, cone->apex);
    const float along = vec3_dot(v, cone->dir);
    const float across2 = SDL_max(vec3_dot(v, v) - along * along, 0.0f);
    const float edge = r + along * cone->sin_a;   /* cos * across must exceed this to be outside */
    /* '|' rather than '||': every part is cheap, and a branch per part would
     * be guessed wrong half the time over a light's boxes. */
    return (along < -r) | (along > r + cone->range) | (edge < 0.0f) | (cone->cos_a * cone->cos_a * across2 > edge * edge);
}

/* The tile (0 .. count - 1) a slope (x / ahead or y / ahead) falls in, clamped. */
static int tile_of(float slope, float tan_half, int count)
{
    return (int)SDL_clamp((slope + tan_half) * (float)count * 0.5f / tan_half, 0.0f, (float)(count - 1));
}

/* The slopes (x / ahead) a circle of radius 'rr' round 'c' covers between
 * the depths 'zlo' and 'zhi' (both > 0): the extremes are at one end or the other. */
static void slab_slopes(float c, float rr, float zlo, float zhi, float *lo, float *hi)
{
    *lo = SDL_min((c - rr) / zlo, (c - rr) / zhi);
    *hi = SDL_max((c + rr) / zlo, (c + rr) / zhi);
}

/* The slice of 'ahead' by a search of the slices' ends: the same answer as
 * depth3_light_slice but for rounding at an end (which the sphere's margin
 * covers), without a logarithm. */
static int slice_search(const Depth3LightGrid *g, float ahead)
{
    int lo = 0, hi = DEPTH3_CLUSTER_SLICES - 1;   /* the answer is in lo .. hi */
    while (lo < hi) {
        const int mid = (lo + hi + 1) / 2;
        if (ahead >= g->slice_z[mid]) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

int depth3_lamp_cells(const Depth3LightGrid *g, const Depth3Lamp *l, Uint16 *out, int max)
{
    /* A spot narrower than a half-sphere: each box that passes the sphere is
     * also tried against the cone itself (far fewer boxes for a headlight). */
    const bool spot = is_spot(l) && l->cone_outer < SDL_PI_F * 0.5f;
    const Vec3 axis = spot ? spot_dir(l) : vec3(0.0f, -1.0f, 0.0f);
    const float cos_a = spot ? SDL_cosf(l->cone_outer) : 1.0f, sin_a = spot ? SDL_sinf(l->cone_outer) : 0.0f;
    Vec3 centre;
    float r;
    sphere_of(l, axis, cos_a, sin_a, &centre, &r);
    const Vec3 v = to_view(g, centre);
    if (r <= 0.0f || v.z + r <= g->near) return 0;
    int x0, x1, b0, b1;
    if (!tile_range(v.x, v.z, r, g->tan_x, DEPTH3_CLUSTER_X, &x0, &x1)) return 0;
    if (!tile_range(v.y, v.z, r, g->tan_y, DEPTH3_CLUSTER_Y, &b0, &b1)) return 0;
    const float reach = r * 1.001f + 1e-3f;   /* a hair wider: the shader's rounding at a box's edge */
    const float r2 = reach * reach;
    const int k0 = slice_search(g, v.z - reach), k1 = slice_search(g, v.z + reach);
    ConeView cone = { 0 };
    if (spot) {
        cone = (ConeView){ to_view(g, l->light.pos), vec3(vec3_dot(axis, g->right), vec3_dot(axis, g->up), vec3_dot(axis, g->forward)),
                           cos_a, sin_a, l->light.radius * 1.001f + 1e-3f };
    }
    int n = 0;
    Uint16 spare = 0;
    for (int k = k0; k <= k1; k++) {
        /* The part of the sphere in this slice: between zlo and zhi ahead, no
         * wider than its widest circle there. Its tiles, from the slopes at
         * either end, narrow the whole sphere's tiles slice by slice. */
        const float z0 = g->slice_z[k], z1 = g->slice_z[k + 1];
        const float zlo = SDL_max(SDL_max(z0, v.z - reach), g->near), zhi = SDL_min(z1, v.z + reach);
        if (zlo > zhi) continue;
        const float dz = outside(v.z, z0, z1);
        const float rr = SDL_sqrtf(SDL_max(r2 - dz * dz, 0.0f));
        float slo, shi;
        slab_slopes(v.x, rr, zlo, zhi, &slo, &shi);
        const int c0 = SDL_max(x0, tile_of(slo, g->tan_x, DEPTH3_CLUSTER_X)), c1 = SDL_min(x1, tile_of(shi, g->tan_x, DEPTH3_CLUSTER_X));
        slab_slopes(v.y, rr, zlo, zhi, &slo, &shi);
        /* rows count from the top: the highest slope is row 0's side */
        const int y0 = DEPTH3_CLUSTER_Y - 1 - SDL_min(b1, tile_of(shi, g->tan_y, DEPTH3_CLUSTER_Y));
        const int y1 = DEPTH3_CLUSTER_Y - 1 - SDL_max(b0, tile_of(slo, g->tan_y, DEPTH3_CLUSTER_Y));
        /* Each box is bounded by its slice's two depths and its tile's
         * slopes: the box round that (an AABB in view space) is tried
         * against the sphere. Its x part depends on the column only, so it
         * is worked out once a slice: the distance across and the middle. */
        float dx2[DEPTH3_CLUSTER_X], mid_x[DEPTH3_CLUSTER_X];
        for (int x = c0; x <= c1; x++) {
            const float left = g->tile_x[x], right = g->tile_x[x + 1];
            const float xlo = SDL_min(left * z0, left * z1), xhi = SDL_max(right * z0, right * z1);
            const float dx = outside(v.x, xlo, xhi);
            dx2[x] = dx * dx;
            mid_x[x] = (xlo + xhi) * 0.5f;
        }
        const float mid_z = (z0 + z1) * 0.5f;
        for (int y = y0; y <= y1; y++) {
            const float top = g->tile_y[y], bottom = g->tile_y[y + 1];
            const float ylo = SDL_min(bottom * z0, bottom * z1), yhi = SDL_max(top * z0, top * z1);
            const float dy = outside(v.y, ylo, yhi);
            const float dyz2 = dz * dz + dy * dy;
            if (dyz2 > r2) continue;
            const float mid_y = (ylo + yhi) * 0.5f;
            const int row = (k * DEPTH3_CLUSTER_Y + y) * DEPTH3_CLUSTER_X;
            for (int x = c0; x <= c1; x++) {
                /* Kept or not without a branch (the answer flips often along a
                 * row): the box is always written, to 'out' while there is
                 * room, else to a spare slot, and n moves on only if kept. */
                const bool touches = dyz2 + dx2[x] <= r2;
                const bool in_cone = !spot || !cone_misses(&cone, vec3(mid_x[x], mid_y, mid_z), g->slice_box[k]);
                Uint16 *slot = n < max ? &out[n] : &spare;
                *slot = (Uint16)(row + x);
                n += (int)(touches & in_cone);
            }
        }
    }
    return n;
}

/* The sort's order: most important first, then by index (repeatable). */
static int compare_rank(const void *pa, const void *pb)
{
    const Depth3LampRank *a = pa, *b = pb;
    if (a->importance != b->importance) return a->importance > b->importance ? -1 : 1;
    return a->index < b->index ? -1 : (a->index > b->index ? 1 : 0);
}

int depth3_lamp_pick(const Depth3LightGrid *g, const Depth3Lamp *lamps, int count, Depth3LampRank *work, int max,
                     int *visible)
{
    int n = 0;
    for (int i = 0; i < count; i++) {
        const Depth3Lamp *l = &lamps[i];
        const Color c = l->light.color;
        if (l->light.radius <= 0.0f || SDL_max(c.r, SDL_max(c.g, c.b)) <= 0.0f) continue;
        const float fade = depth3_lamp_fade(l, g->eye, g->fade_distance);
        if (fade <= 0.0f) continue;
        Vec3 centre;
        float r;
        depth3_lamp_sphere(l, &centre, &r);
        if (!in_view(g, to_view(g, centre), r)) continue;
        work[n++] = (Depth3LampRank){ importance_of(l, g->eye, fade), (Uint32)i };
    }
    if (visible != NULL) *visible = n;
    if (n <= max) return n;
    sort_array(work, (size_t)n, sizeof *work, compare_rank);   /* only when there are too many; core/sort.h: no allocation */
    return SDL_max(max, 0);
}

/* ---- The pass's lists ---------------------------------------------------------------- */

void depth3_lights_shutdown(Depth3 *d)
{
    struct Depth3LightSet *set = d->light_set;
    if (set == NULL) return;
    if (d->gpu != NULL) {
        if (set->lamp_buffer != NULL) gpu_release_buffer(d->gpu, set->lamp_buffer);
        if (set->cluster_buffer != NULL) gpu_release_buffer(d->gpu, set->cluster_buffer);
        if (set->transfer != NULL) gpu_release_transfer(d->gpu, set->transfer);
    }
    SDL_free(set);
    d->light_set = NULL;
}

/* The three GPU objects at 'lamp_room' and 'cluster_room' bytes, into the
 * out pointers. False, with none kept (each made one released), on failure. */
static bool make_buffers(Depth3 *d, Uint32 lamp_room, Uint32 cluster_room, SDL_GPUBuffer **lamp_out,
                         SDL_GPUBuffer **cluster_out, SDL_GPUTransferBuffer **transfer_out)
{
    const SDL_GPUBufferCreateInfo lamps = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = lamp_room };
    const SDL_GPUBufferCreateInfo cells = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = cluster_room };
    const SDL_GPUTransferBufferCreateInfo tb = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = lamp_room + cluster_room };
    SDL_GPUBuffer *lamp = gpu_create_buffer(d->gpu, &lamps, "depth3.lamps");   /* render/gpu_ledger.h: counted */
    SDL_GPUBuffer *cluster = gpu_create_buffer(d->gpu, &cells, "depth3.clusters");
    SDL_GPUTransferBuffer *transfer = gpu_create_transfer(d->gpu, &tb, "depth3.lights");
    if (lamp == NULL || cluster == NULL || transfer == NULL) {
        SDL_Log("depth3: the light buffers could not be made: %s", SDL_GetError());
        if (lamp != NULL) gpu_release_buffer(d->gpu, lamp);
        if (cluster != NULL) gpu_release_buffer(d->gpu, cluster);
        if (transfer != NULL) gpu_release_transfer(d->gpu, transfer);
        return false;
    }
    *lamp_out = lamp;
    *cluster_out = cluster;
    *transfer_out = transfer;
    return true;
}

bool depth3_lights_init(Depth3 *d)
{
    /* sizeof *set: the whole struct, its arrays too (zeroed by calloc). */
    struct Depth3LightSet *set = SDL_calloc(1, sizeof *set);
    if (set == NULL) return false;
    d->light_set = set;
    if (!make_buffers(d, LAMP_BYTES, CLUSTER_BYTES, &set->lamp_buffer, &set->cluster_buffer, &set->transfer)) {
        depth3_lights_shutdown(d);
        return false;
    }
    set->lamp_room = LAMP_BYTES;
    set->cluster_room = CLUSTER_BYTES;
    return true;
}

/* Room for decals in the two buffers: made larger the first time (the old
 * ones released: SDL keeps them until the GPU is done with them). False,
 * the old ones kept, if the larger ones could not be made (logged): the
 * frame then shows no decal. */
static bool room_for_decals(Depth3 *d, struct Depth3LightSet *set)
{
    if (set->lamp_room > LAMP_BYTES) return true;
    SDL_GPUBuffer *lamp, *cluster;
    SDL_GPUTransferBuffer *transfer;
    const Uint32 lamp_room = LAMP_BYTES + DEPTH3_DECAL_ROW_BYTES, cluster_room = CLUSTER_BYTES + DEPTH3_DECAL_LIST_BYTES;
    if (!make_buffers(d, lamp_room, cluster_room, &lamp, &cluster, &transfer)) return false;
    gpu_release_buffer(d->gpu, set->lamp_buffer);
    gpu_release_buffer(d->gpu, set->cluster_buffer);
    gpu_release_transfer(d->gpu, set->transfer);
    set->lamp_buffer = lamp;
    set->cluster_buffer = cluster;
    set->transfer = transfer;
    set->lamp_room = lamp_room;
    set->cluster_room = cluster_room;
    return true;
}

void depth3_lights_begin(Depth3 *d)
{
    d->lights_shaded = 0;
    d->lights_dropped = 0;
    d->light_refs_dropped = 0;
    if (d->light_set != NULL) d->light_set->added = 0;
}

void depth3_add_light(Depth3 *d, const Depth3Lamp *lamp)
{
    struct Depth3LightSet *set = d->light_set;
    if (!d->in_frame || set == NULL || set->added >= DEPTH3_MAX_FRAME_LIGHTS) {
        d->lights_dropped++;
        return;
    }
    set->lamps[DEPTH3_MAX_LIGHTS + set->added++] = *lamp;
}

/* One light as the shader reads it (engine_depth3d.frag's lamp rows). */
static void lamp_record(const Depth3Lamp *l, float fade, float *out)
{
    const Depth3Light *p = &l->light;
    Vec3 dir = vec3(0.0f, -1.0f, 0.0f);
    float cos_outer = -2.0f, cos_inner = -1.5f;   /* a point light: every direction is inside the "cone" */
    if (is_spot(l)) {
        dir = spot_dir(l);
        cos_outer = SDL_cosf(l->cone_outer);
        cos_inner = SDL_max(SDL_cosf(SDL_clamp(l->cone_inner, 0.0f, l->cone_outer)), cos_outer + 1e-4f);
    }
    out[0] = p->pos.x; out[1] = p->pos.y; out[2] = p->pos.z; out[3] = SDL_max(p->radius, 0.001f);
    out[4] = p->color.r * fade; out[5] = p->color.g * fade; out[6] = p->color.b * fade; out[7] = cos_inner;
    out[8] = dir.x; out[9] = dir.y; out[10] = dir.z; out[11] = cos_outer;
}

/* The (box, light) pairs of the kept lights, then the lists by box into
 * 'out' (the transfer buffer's cluster part): a counting sort. */
static Uint32 assign(Depth3 *d, struct Depth3LightSet *set, const Depth3Lamp *all, int kept, Uint32 *out)
{
    Uint32 refs = 0;
    SDL_memset(set->cell_count, 0, sizeof set->cell_count);
    for (int j = 0; j < kept; j++) {
        const int n = depth3_lamp_cells(&set->grid, &all[set->rank[j].index], set->cells, DEPTH3_CLUSTER_CELLS);
        for (int k = 0; k < n; k++) {
            if (refs >= DEPTH3_MAX_LIGHT_REFS) {
                d->light_refs_dropped++;
                continue;
            }
            set->pairs[refs++] = (Uint32)set->cells[k] << 16 | (Uint32)j;
            set->cell_count[set->cells[k]]++;
        }
    }
    Uint32 at = DEPTH3_CLUSTER_CELLS * 2;   /* the lists start after the boxes' (start, count) */
    for (int c = 0; c < DEPTH3_CLUSTER_CELLS; c++) {
        out[c * 2] = at;
        out[c * 2 + 1] = set->cell_count[c];
        set->cell_next[c] = at;
        at += set->cell_count[c];
    }
    for (Uint32 i = 0; i < refs; i++) out[set->cell_next[set->pairs[i] >> 16]++] = set->pairs[i] & 0xffffu;
    return at;
}

void depth3_lights_prepare(Depth3 *d, const Depth3Scene *s)
{
    struct Depth3LightSet *set = d->light_set;
    d->lights_shaded = 0;
    if (set == NULL) return;
    set->lamp_bytes = set->cluster_bytes = 0;
    const int own = SDL_clamp(s->light_count, 0, DEPTH3_MAX_LIGHTS);
    Depth3Lamp *all = &set->lamps[DEPTH3_MAX_LIGHTS - own];   /* the scene's, right before the added ones */
    for (int i = 0; i < own; i++) all[i] = (Depth3Lamp){ .light = s->lights[i], .shadow = s->lamp_shadows.scene_lights };
    depth3_light_grid(&set->grid, s, (float)d->width / (float)SDL_max(d->height, 1u));
    int visible = 0;
    const int kept = depth3_lamp_pick(&set->grid, all, own + set->added, set->rank, DEPTH3_MAX_SHADED_LIGHTS, &visible);
    d->lights_dropped += (Uint32)(visible - kept);
    set->added = 0;
    depth3_lamp_shadow_plan(d, s, all, set->rank, kept, &set->grid);   /* which of them cast (depth3d_lamp_shadow_gpu.c) */
    Uint32 decals = depth3_decals_bin(d, &set->grid);   /* the decals in view, in the same boxes (depth3d_decals_bin.c) */
    if (decals > 0 && !room_for_decals(d, set)) decals = 0;
    if (kept == 0 && decals == 0) return;
    /* cycle = true: the GPU may still read last frame's lists. */
    float *dst = SDL_MapGPUTransferBuffer(d->gpu, set->transfer, true);
    if (dst == NULL) {
        SDL_Log("depth3: the light lists could not be mapped: %s", SDL_GetError());
        d->lights_dropped += (Uint32)kept;
        return;
    }
    for (int j = 0; j < kept; j++) {
        const Depth3Lamp *l = &all[set->rank[j].index];
        lamp_record(l, depth3_lamp_fade(l, set->grid.eye, set->grid.fade_distance), dst + (size_t)j * LAMP_FLOATS);
    }
    /* The cluster part starts lamp_room in: a byte offset, so through a char pointer. */
    Uint32 *lists = (Uint32 *)(void *)((char *)dst + set->lamp_room);
    Uint32 words = assign(d, set, all, kept, lists);
    /* The decals' rows right after the kept lights' (a light is three rows), their table after the lights' lists. */
    const Uint32 lamp_floats = (Uint32)kept * LAMP_FLOATS;
    if (decals > 0) words += depth3_decals_write(d, dst + lamp_floats, lamp_floats / 4u, lists + words, words);
    SDL_UnmapGPUTransferBuffer(d->gpu, set->transfer);
    d->lights_shaded = (Uint32)kept;
    set->lamp_bytes = (lamp_floats + decals * DEPTH3_DECAL_ROWS * 4u) * (Uint32)sizeof(float);
    set->cluster_bytes = words * (Uint32)sizeof(Uint32);
}

bool depth3_lights_pending(const Depth3 *d)
{
    return d->light_set != NULL && d->light_set->cluster_bytes > 0;   /* lights kept, or decals shown */
}

void depth3_lights_upload(Depth3 *d, SDL_GPUCopyPass *copy)
{
    const struct Depth3LightSet *set = d->light_set;
    if (!depth3_lights_pending(d)) return;
    const SDL_GPUTransferBufferLocation lamps_src = { .transfer_buffer = set->transfer, .offset = 0 };
    const SDL_GPUBufferRegion lamps_dst = { .buffer = set->lamp_buffer, .offset = 0, .size = set->lamp_bytes };
    SDL_UploadToGPUBuffer(copy, &lamps_src, &lamps_dst, true);
    const SDL_GPUTransferBufferLocation cells_src = { .transfer_buffer = set->transfer, .offset = set->lamp_room };
    const SDL_GPUBufferRegion cells_dst = { .buffer = set->cluster_buffer, .offset = 0, .size = set->cluster_bytes };
    SDL_UploadToGPUBuffer(copy, &cells_src, &cells_dst, true);
}

void depth3_lights_uniforms(const Depth3 *d, Depth3FragmentUniforms *u)
{
    const struct Depth3LightSet *set = d->light_set;
    const float shaded = set != NULL ? (float)d->lights_shaded : 0.0f;
    u->light_grid[0] = (float)d->width / (float)DEPTH3_CLUSTER_X;
    u->light_grid[1] = (float)d->height / (float)DEPTH3_CLUSTER_Y;
    u->light_grid[2] = set != NULL ? set->grid.slice_scale : 0.0f;
    u->light_grid[3] = shaded;
    u->light_depth[0] = set != NULL ? set->grid.near : 0.05f;
    u->light_depth[1] = DEPTH3_CLUSTER_NEAR;
    u->light_depth[2] = depth3_lamp_shadow_active(d) ? 1.0f : 0.0f;   /* lamps cast this frame: their records are there */
    u->light_depth[3] = depth3_lamp_shadow_texel(d);                  /* one texel of their atlas */
}

SDL_GPUBuffer *depth3_lights_lamp_buffer(const Depth3 *d)
{
    return d->light_set != NULL ? d->light_set->lamp_buffer : NULL;
}

void depth3_lights_bind(const Depth3 *d, SDL_GPURenderPass *pass)
{
    const struct Depth3LightSet *set = d->light_set;
    if (set == NULL) return;
    SDL_GPUBuffer *buffers[2] = { set->lamp_buffer, set->cluster_buffer };
    SDL_BindGPUFragmentStorageBuffers(pass, 0, buffers, 2);
}
