/* =============================================================================
 * render3d/kepler_cloud3d.c: a cloud of small bodies on Kepler orbits, placed
 * on the GPU (see kepler_cloud3d.h)
 *
 * Three parts:
 *   the PURE pieces: a body packed from its axes, the date split in two
 *     floats, and the double-precision reference of what the shader writes
 *     (the tests and kepler_cloud3_check compare against it);
 *   the GPU objects: one compute pipeline and two storage buffers, made
 *     once, released once; the bodies sent once an upload;
 *   the PLACING: one dispatch when the date, the bodies or the look changed,
 *     and the check that reads a GPU's places back.
 * Nothing is allocated in a frame: the only allocation is the check's
 * read-back, made and freed inside the call.
 * ============================================================================= */
#include "render3d/kepler_cloud3d.h"

#include "render/gpu_ledger.h"    /* gpu_release_buffer: every GPU object counted */
#include "render/gpu_staging.h"   /* gpu_staging_upload_buffer: the bodies sent once */

/* The shader's uniform block 'Kepler' (engine_kepler3d.comp; std140, every
 * row a vec4, the palette an array of vec4). */
typedef struct KeplerCloud3Uniforms {
    float  date[4];      /* x: hi, y: lo, z: a point's radius, w: unused */
    float  law[4];       /* x: gain, y: slope, z: h_zero, w: least */
    float  law2[4];      /* x: most */
    Uint32 sizes[4];     /* x: bodies, y: groups along x, z: kinds */
    float  other[4];     /* rgb */
    float  palette[KEPLER_CLOUD3_KINDS][4];
} KeplerCloud3Uniforms;
_Static_assert(sizeof(KeplerCloud3Uniforms) == 16 * (5 + KEPLER_CLOUD3_KINDS), "engine_kepler3d.comp, block Kepler");

/* ---- Pure ------------------------------------------------------------------------ */

bool kepler_cloud3_body_ok(const KeplerBody3 *b)
{
    /* The shader's kepler3_ok, in the same float: a NaN fails both. */
    return b->p[3] >= 0.0f && b->p[3] < KEPLER_CLOUD3_MAX_E;
}

void kepler_cloud3_pack(const KeplerAxes *axes, double mean, double epoch, double motion, float h, int kind,
                        KeplerBody3 *out)
{
    *out = (KeplerBody3){
        .p = { (float)axes->p.x, (float)axes->p.y, (float)axes->p.z, (float)axes->e },
        .q = { (float)axes->q.x, (float)axes->q.y, (float)axes->q.z, (float)motion },
        .m = { (float)mean, (float)epoch, h, (float)kind },
    };
}

void kepler_cloud3_date(double days, float out[2])
{
    out[0] = (float)days;
    out[1] = (float)(days - (double)out[0]);   /* exact in double: what the float left out */
}

DVec3 kepler_cloud3_place_cpu(const KeplerBody3 *b, double days)
{
    if (!kepler_cloud3_body_ok(b)) return dvec3(0.0, 0.0, 0.0);
    const double e = (double)b->p[3];
    const double mean = (double)b->m[0] + (double)b->q[3] * (days - (double)b->m[1]);
    const KeplerAxes ax = {
        .p = dvec3((double)b->p[0], (double)b->p[1], (double)b->p[2]),
        .q = dvec3((double)b->q[0], (double)b->q[1], (double)b->q[2]),
        .e = e,
    };
    return kepler_axes_at(&ax, kepler_eccentric_anomaly(mean, e));
}

Depth3Point kepler_cloud3_point_cpu(const KeplerCloud3Look *look, const KeplerBody3 *b, double days)
{
    if (!kepler_cloud3_body_ok(b)) return (Depth3Point){ 0 };
    const DVec3 at = kepler_cloud3_place_cpu(b, days);
    double light = SDL_pow(10.0, -(double)look->slope * ((double)b->m[2] - (double)look->h_zero));
    if (look->most > 0.0f) light = SDL_clamp(light, (double)look->least, (double)look->most);
    light *= (double)look->gain;
    /* The kind: the nearest whole number, its colour if the palette has it. */
    const double k = SDL_floor((double)b->m[3] + 0.5);
    const Uint32 kinds = SDL_min(look->kinds, (Uint32)KEPLER_CLOUD3_KINDS);
    const float *rgb = (k >= 0.0 && k < (double)kinds) ? look->palette[(int)k] : look->other;
    return (Depth3Point){ (float)at.x, (float)at.y, (float)at.z, look->radius,
                          (float)(rgb[0] * light), (float)(rgb[1] * light), (float)(rgb[2] * light), 1.0f };
}

/* ---- The GPU objects ---------------------------------------------------------------- */

bool kepler_cloud3_init(KeplerCloud3 *c, Depth3 *d, Uint32 capacity)
{
    SDL_memset(c, 0, sizeof *c);
    if (d == NULL || d->gpu == NULL || d->collecting) return false;   /* headless: quietly nothing */
    if (capacity == 0 || capacity > KEPLER_CLOUD3_MAX) {
        SDL_Log("kepler_cloud3: a capacity of %u bodies is not 1 to %d", (unsigned)capacity, KEPLER_CLOUD3_MAX);
        return false;
    }
    const GpuComputeDesc desc = { .readonly_buffers = 1, .readwrite_buffers = 1, .uniform_buffers = 1,
                                  .threads_x = KEPLER_CLOUD3_THREADS, .threads_y = 1, .threads_z = 1 };
    bool ok = gpu_compute_load(&c->place, d->gpu, "engine_kepler3d.comp.spv", &desc, "kepler_cloud3.place");
    if (ok) ok = (c->orbits = gpu_compute_buffer(d->gpu, capacity * KEPLER_CLOUD3_BODY_BYTES, "kepler_cloud3.orbits")) != NULL;
    if (ok) ok = (c->points = depth3_points_buffer_create(d, capacity)) != NULL;
    if (!ok) {
        kepler_cloud3_release(c, d);   /* what was made, released; zeroed */
        return false;
    }
    c->capacity = capacity;
    return true;
}

void kepler_cloud3_release(KeplerCloud3 *c, Depth3 *d)
{
    if (d != NULL && d->gpu != NULL) {
        gpu_compute_release(&c->place, d->gpu);   /* safe on a zeroed one */
        if (c->orbits != NULL) gpu_release_buffer(d->gpu, c->orbits);
        depth3_points_buffer_release(d, c->points);   /* safe on NULL */
    }
    SDL_memset(c, 0, sizeof *c);
}

void kepler_cloud3_set_look(KeplerCloud3 *c, const KeplerCloud3Look *look)
{
    KeplerCloud3Look copy = *look;
    copy.kinds = SDL_min(copy.kinds, (Uint32)KEPLER_CLOUD3_KINDS);
    /* Byte for byte: a look of the same numbers is the same look (no padding: floats and a Uint32). */
    if (SDL_memcmp(&copy, &c->look, sizeof copy) != 0) c->placed = false;
    c->look = copy;
}

bool kepler_cloud3_upload(KeplerCloud3 *c, Depth3 *d, const KeplerBody3 *bodies, Uint32 count)
{
    const Uint32 room = c->orbits != NULL ? c->capacity : KEPLER_CLOUD3_MAX;   /* headless: counted up to the most */
    if (count > room || (bodies == NULL && count > 0)) return false;
    c->count = count;
    c->rejected = 0;
    for (Uint32 i = 0; i < count; i++) c->rejected += kepler_cloud3_body_ok(&bodies[i]) ? 0u : 1u;
    c->placed = false;
    if (c->orbits == NULL || d == NULL || d->gpu == NULL || count == 0) return false;
    /* A transfer buffer for this upload only (uploads are rare: a catalogue
     * loaded, a belt made); cycled, so a frame still drawing keeps the old. */
    GpuStaging staging;
    gpu_staging_init(&staging, d->gpu, "kepler_cloud3.upload");
    const bool ok = gpu_staging_upload_buffer(&staging, c->orbits, 0, bodies, count * KEPLER_CLOUD3_BODY_BYTES, true);
    gpu_staging_release(&staging);
    return ok;
}

/* ---- The placing ---------------------------------------------------------------------- */

/* The block for a placing at 'days': the date, the look, the sizes. */
static void pack_uniforms(const KeplerCloud3 *c, double days, Uint32 groups_x, KeplerCloud3Uniforms *u)
{
    SDL_memset(u, 0, sizeof *u);   /* sizeof *u: the block's size, not the pointer's */
    const KeplerCloud3Look *l = &c->look;
    kepler_cloud3_date(days, u->date);   /* date[0] = hi, date[1] = lo */
    u->date[2] = l->radius;
    u->law[0] = l->gain;
    u->law[1] = l->slope;
    u->law[2] = l->h_zero;
    u->law[3] = l->least;
    u->law2[0] = l->most;
    u->sizes[0] = c->count;
    u->sizes[1] = groups_x;
    u->sizes[2] = l->kinds;
    for (int k = 0; k < 3; k++) u->other[k] = l->other[k];
    for (Uint32 i = 0; i < l->kinds; i++)
        for (int k = 0; k < 3; k++) u->palette[i][k] = l->palette[i][k];
}

/* One dispatch at 'days' on 'cmd': every body placed. */
static bool dispatch(KeplerCloud3 *c, SDL_GPUCommandBuffer *cmd, double days)
{
    Uint32 gx = 0, gy = 0;
    gpu_compute_split_groups(gpu_compute_groups(c->count, KEPLER_CLOUD3_THREADS), &gx, &gy);
    KeplerCloud3Uniforms u;
    pack_uniforms(c, days, gx, &u);
    SDL_GPUBuffer *ro[1] = { c->orbits }, *rw[1] = { c->points };
    const GpuComputeBinds binds = { .readonly_buffers = ro, .readwrite_buffers = rw, .uniforms = { &u },
                                    .uniform_sizes = { sizeof u } };
    if (!gpu_compute_dispatch(cmd, &c->place, &binds, gx, gy, 1)) return false;
    c->placed = true;
    c->placed_days = days;
    return true;
}

bool kepler_cloud3_place(KeplerCloud3 *c, SDL_GPUCommandBuffer *cmd, double days)
{
    if (cmd == NULL || c->place.pipeline == NULL || c->points == NULL || c->count == 0) return false;
    if (c->placed && c->placed_days == days) return true;   /* the date stands: nothing to do */
    return dispatch(c, cmd, days);
}

Depth3Points kepler_cloud3_points(const KeplerCloud3 *c)
{
    return (Depth3Points){ .buffer = c->points, .count = c->count, .brightness = 1.0f };
}

/* ---- The check on a real GPU -------------------------------------------------------- */

/* One read-back point against its reference: the errors into '*out'. */
static void compare_one(const KeplerCloud3Look *look, const KeplerBody3 *b, const Depth3Point *gpu, double days,
                        KeplerCloud3Check *out)
{
    const Depth3Point cpu = kepler_cloud3_point_cpu(look, b, days);
    const bool drawn = gpu->radius > 0.0f && gpu->a > 0.0f;
    if (drawn != kepler_cloud3_body_ok(b)) out->wrong_refusals++;
    out->compared++;
    if (!kepler_cloud3_body_ok(b)) return;
    const double a = SDL_sqrt((double)b->p[0] * b->p[0] + (double)b->p[1] * b->p[1] + (double)b->p[2] * b->p[2]);
    const double dx = (double)gpu->x - cpu.x, dy = (double)gpu->y - cpu.y, dz = (double)gpu->z - cpu.z;
    if (a > 0.0) out->place_error = SDL_max(out->place_error, SDL_sqrt(dx * dx + dy * dy + dz * dz) / a);
    const float want[3] = { cpu.r, cpu.g, cpu.b }, got[3] = { gpu->r, gpu->g, gpu->b };
    for (int k = 0; k < 3; k++) {
        if (want[k] > 0.0f) out->light_error = SDL_max(out->light_error, SDL_fabs((double)(got[k] - want[k])) / want[k]);
    }
}

bool kepler_cloud3_check(KeplerCloud3 *c, SDL_GPUDevice *gpu, const KeplerBody3 *bodies, double days,
                         KeplerCloud3Check *out)
{
    SDL_memset(out, 0, sizeof *out);
    if (gpu == NULL || bodies == NULL || c->place.pipeline == NULL || c->count == 0) return false;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
    if (cmd == NULL) return false;
    c->placed = false;   /* placed again, whatever it held */
    const bool recorded = dispatch(c, cmd, days);
    if (!recorded) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    if (!gpu_compute_submit_wait(gpu, cmd)) {
        c->placed = false;
        return false;
    }
    const Uint32 n = SDL_min(c->count, (Uint32)KEPLER_CLOUD3_CHECK_MAX);
    Depth3Point *back = SDL_malloc((size_t)n * sizeof *back);   /* for this call only */
    bool ok = back != NULL && gpu_compute_buffer_read(gpu, c->points, 0, back, n * (Uint32)sizeof *back);
    for (Uint32 i = 0; ok && i < n; i++) compare_one(&c->look, &bodies[i], &back[i], days, out);
    SDL_free(back);
    return ok;
}
