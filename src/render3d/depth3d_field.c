/* =============================================================================
 * render3d/depth3d_field.c: the height fields' CPU side (see depth3d_field.h)
 *
 * The frame's list of fields (copies, in the order they were added), the
 * buffers (made, filled, released), the defaults, the block's packing, and
 * the PURE SUMS the shaders do (the lift, the height between vertices, the
 * caustic), which the tests check against the textbook. No drawing here:
 * depth3d_field_gpu.c draws what this file keeps, and a collecting Depth3
 * keeps the list all the same.
 *
 * The list is allocated ONCE, by the first field a pass is given (a game
 * with none never pays for it), and freed by depth3_shutdown.
 * ============================================================================= */
#include "render3d/depth3d_field.h"
#include "render3d/depth3d_field_internal.h"

#include "render/gpu_compute.h"   /* gpu_compute_buffer: a buffer compute shaders write and graphics shaders read */
#include "render/gpu_ledger.h"    /* gpu_release_buffer: every GPU object counted */

/* ---- The defaults ----------------------------------------------------------------- */

void depth3_field_default(Depth3Field *f, Depth3FieldLook look)
{
    SDL_memset(f, 0, sizeof *f);   /* every byte: the buffer NULL, the grid empty */
    f->look = look;
    f->height = 1.0f;
    /* Clear water over a pale floor: art direction, so it stays in code. The
     * absorption is water's own order (red goes first), scaled up so a tank
     * half a unit deep shows a tint at all: a look, not a measurement. */
    f->water = (Depth3FieldWater){
        .depth = 0.5f,
        .floor = { 0.82f, 0.84f, 0.80f, 1.0f },
        .lines = { 0.45f, 0.50f, 0.52f, 1.0f },
        .line_spacing = 0.5f,
        .wall = { 0.55f, 0.58f, 0.60f, 1.0f },
        .absorb = { 0.60f, 0.16f, 0.12f, 1.0f },
        .body = { 0.05f, 0.16f, 0.17f, 1.0f },
        .ior = 1.33f,
        .lamp = { 0.0f, 0.0f, 0.0f },
        .lamp_light = { 0.0f, 0.0f, 0.0f, 1.0f },
        .gloss = 0.85f,
    };
    f->map = (Depth3FieldMap){
        .stops = { { 0.01f, 0.02f, 0.12f, 1.0f }, { 0.02f, 0.31f, 0.29f, 1.0f }, { 0.43f, 0.65f, 0.45f, 1.0f }, { 0.90f, 0.80f, 0.62f, 1.0f } },
        .full = 1.0f,
        .glow = 0.35f,
    };
}

/* ---- The list --------------------------------------------------------------------- */

void depth3_field_begin_frame(Depth3 *d)
{
    d->field_count = 0;
    d->field_dropped = 0;
}

bool depth3_field_fits(const Depth3Field *f)
{
    const int most = DEPTH3_FIELD_MAX_SIDE;
    if (f->grid_cols < 2 || f->grid_rows < 2 || f->grid_cols > most || f->grid_rows > most) return false;
    if (f->cols < 2 || f->rows < 2 || f->i0 < 0 || f->k0 < 0) return false;
    if (f->i0 + f->cols > f->grid_cols || f->k0 + f->rows > f->grid_rows) return false;
    return f->cell > 0.0f;   /* false for a NaN too */
}

bool depth3_field(Depth3 *d, const Depth3Field *f)
{
    if (!d->in_frame || !depth3_field_fits(f)) {
        d->field_dropped++;
        return false;
    }
    if (d->field == NULL) {
        /* The first field of the pass: the list, once (zeroed: the pipeline in it starts as NULL). */
        d->field = SDL_calloc(1, sizeof *d->field);
        if (d->field == NULL) {
            d->field_dropped++;
            return false;
        }
    }
    if (d->field_count >= DEPTH3_MAX_FIELDS) {
        d->field_dropped++;
        return false;
    }
    if (!d->collecting && d->gpu != NULL) (void)depth3_field_make_pipeline(d);   /* once; a failure is logged there */
    d->field->list[d->field_count++] = *f;   /* a copy: the caller's may go (its buffer is borrowed) */
    return true;
}

const Depth3Field *depth3_fields(const Depth3 *d)
{
    return d->field != NULL && d->field_count > 0 ? d->field->list : NULL;
}

/* ---- The buffers ------------------------------------------------------------------ */

SDL_GPUBuffer *depth3_field_buffer_create(Depth3 *d, Uint32 count)
{
    const Uint32 most = (Uint32)DEPTH3_FIELD_MAX_SIDE * (Uint32)DEPTH3_FIELD_MAX_SIDE;
    if (d->gpu == NULL || d->collecting || count == 0 || count > most) return NULL;
    return gpu_compute_buffer(d->gpu, count * (Uint32)sizeof(float), "field.buffer");
}

void depth3_field_buffer_release(Depth3 *d, SDL_GPUBuffer *buffer)
{
    if (buffer != NULL && d->gpu != NULL) gpu_release_buffer(d->gpu, buffer);
}

bool depth3_field_upload(Depth3 *d, SDL_GPUBuffer *buffer, Uint32 count, const float *values)
{
    const Uint32 most = (Uint32)DEPTH3_FIELD_MAX_SIDE * (Uint32)DEPTH3_FIELD_MAX_SIDE;
    if (d->gpu == NULL || d->collecting || buffer == NULL || values == NULL || count == 0 || count > most) return false;
    return depth3_upload_buffer(d, buffer, 0, values, count * (Uint32)sizeof(float), true);
}

/* ---- Pure: the shaders' sums (engine_field3d.glsl) --------------------------------- */

float depth3_field_lift(const Depth3Field *f, float value)
{
    if (!(f->limit > 0.0f)) return f->height * value;
    const float s = value / f->limit;
    return f->height * f->limit * s / SDL_sqrtf(1.0f + s * s);
}

/* The value at grid vertex (i, k), clamped into the grid, times 'scale' (the real surface's lift, field_lens). */
static float raw_times(const Depth3Field *f, const float *values, int i, int k, float scale)
{
    i = SDL_clamp(i, 0, f->grid_cols - 1);
    k = SDL_clamp(k, 0, f->grid_rows - 1);
    return values[i + f->grid_cols * k] * scale;
}

/* The lifted value at grid vertex (i, k), clamped into the grid (field_lifted). */
static float lifted(const Depth3Field *f, const float *values, int i, int k)
{
    i = SDL_clamp(i, 0, f->grid_cols - 1);
    k = SDL_clamp(k, 0, f->grid_rows - 1);
    return depth3_field_lift(f, values[i + f->grid_cols * k]);
}

/* The surface over world (x, z), bilinear (field_height): its lift only, without the level. 'lens': the
 * caustics' real surface (lens_height x value, field_lens_height) when it has one, else the drawn lift. */
static float surface_at(const Depth3Field *f, const float *values, float x, float z, bool lens)
{
    const float tx = (x - f->x0) / f->cell, tz = (z - f->z0) / f->cell;
    const float ix = SDL_floorf(tx), iz = SDL_floorf(tz);
    const float fx = tx - ix, fz = tz - iz;
    const int a = (int)ix, b = (int)iz;
    float h00 = lifted(f, values, a, b), h10 = lifted(f, values, a + 1, b);
    float h01 = lifted(f, values, a, b + 1), h11 = lifted(f, values, a + 1, b + 1);
    if (lens && f->water.lens_height > 0.0f) {   /* the same four vertices, the real surface's height */
        const float k = f->water.lens_height;
        h00 = raw_times(f, values, a, b, k);
        h10 = raw_times(f, values, a + 1, b, k);
        h01 = raw_times(f, values, a, b + 1, k);
        h11 = raw_times(f, values, a + 1, b + 1, k);
    }
    const float low = h00 + (h10 - h00) * fx, high = h01 + (h11 - h01) * fx;
    return low + (high - low) * fz;
}

float depth3_field_height_at(const Depth3Field *f, const float *values, float x, float z)
{
    if (values == NULL || !depth3_field_fits(f)) return f->level;
    return f->level + surface_at(f, values, x, z, false);
}

/* The lens law about the surface point (x, z) that sends its light to the place asked for when the water is flat,
 * 'kd' the light's move a unit of slope (field_caustic_at): 1 / |det(1 + kd H)| at the point one step back along
 * the slope, capped. */
static float caustic_from(const Depth3Field *f, const float *values, float x, float z, float kd)
{
    const float c = f->cell;
    /* One step back along the slope: the surface point whose light lands here. */
#define LENS(px, pz) surface_at(f, values, (px), (pz), true)
    const float gx = (LENS(x + c, z) - LENS(x - c, z)) / (2.0f * c);
    const float gz = (LENS(x, z + c) - LENS(x, z - c)) / (2.0f * c);
    const float sx = x - kd * gx, sz = z - kd * gz;
    /* Its second derivatives, by differences one cell wide. */
    const float h = LENS(sx, sz), cc = c * c;
    const float hxx = (LENS(sx + c, sz) + LENS(sx - c, sz) - 2.0f * h) / cc;
    const float hzz = (LENS(sx, sz + c) + LENS(sx, sz - c) - 2.0f * h) / cc;
    const float hxz = (LENS(sx + c, sz + c) - LENS(sx + c, sz - c) - LENS(sx - c, sz + c) + LENS(sx - c, sz - c)) / (4.0f * cc);
#undef LENS
    /* The lens map x -> x + kd grad h squeezes areas by det(1 + kd H); the light, conserved, is brighter by its inverse. */
    const float det = (1.0f + kd * hxx) * (1.0f + kd * hzz) - kd * kd * hxz * hxz;
    return 1.0f / SDL_max(SDL_fabsf(det), 1.0f / DEPTH3_FIELD_CAUSTIC_MAX);
}

float depth3_field_caustic_at(const Depth3Field *f, const float *values, float x, float z)
{
    if (values == NULL || !depth3_field_fits(f)) return 1.0f;
    const float ior = SDL_max(f->water.ior, 1.0f);
    return caustic_from(f, values, x, z, f->water.depth * (1.0f - 1.0f / ior));   /* D (1 - 1/n): a unit of slope's move */
}

/* Whether world (x, z) lies in the window drawn, grown by 'grow' each way. */
static bool in_window(const Depth3Field *f, float x, float z, float grow)
{
    const float lo_x = f->x0 + (float)f->i0 * f->cell, lo_z = f->z0 + (float)f->k0 * f->cell;
    const float hi_x = lo_x + (float)(f->cols - 1) * f->cell, hi_z = lo_z + (float)(f->rows - 1) * f->cell;
    return x >= lo_x - grow && x <= hi_x + grow && z >= lo_z - grow && z <= hi_z + grow;
}

float depth3_field_screen_light(const Depth3Field *f, const float *values, float x, float z, bool *through)
{
    if (through != NULL) *through = false;
    if (values == NULL || !depth3_field_fits(f)) return 1.0f;
    const Depth3FieldWater *w = &f->water;
    const float n = SDL_max(w->ior, 1.0f), depth = SDL_max(w->depth, 0.0f), gap = SDL_max(w->screen, 0.0f);
    const float seen = depth / n + gap, straight = depth + gap;   /* the way down, the water as depth / n of air; and not */
    const bool lamp = w->lamp_light.r > 0.0f || w->lamp_light.g > 0.0f || w->lamp_light.b > 0.0f;
    /* The spread: the picture M times the water's (1 with no lamp: straight down), the surface point under the
     * lamp's line to here, and the same for the light that misses the water. */
    float m = 1.0f, m_direct = 1.0f, px = x, pz = z, qx = x, qz = z;
    if (lamp) {
        const float h = SDL_max(w->lamp.y - f->level, 1e-3f);
        m = (h + seen) / h;
        m_direct = (h + straight) / h;
        px = w->lamp.x + (x - w->lamp.x) / m;
        pz = w->lamp.z + (z - w->lamp.z) / m;
        qx = w->lamp.x + (x - w->lamp.x) / m_direct;
        qz = w->lamp.z + (z - w->lamp.z) / m_direct;
    }
    if (in_window(f, px, pz, 0.0f)) {
        if (through != NULL) *through = true;
        const float kd = (n - 1.0f) * seen;   /* out of the water every tilt grows n times: (n - 1)(depth / n + screen) */
        return caustic_from(f, values, px, pz, kd / m) / (m * m);
    }
    if (in_window(f, qx, qz, SDL_max(w->frame, 0.0f))) return 0.0f;   /* the frame's shadow */
    return 1.0f / (m_direct * m_direct);                              /* the lamp's own light, past the tank */
}

/* ---- The block --------------------------------------------------------------------- */

static void set4(float row[4], float a, float b, float c, float e)
{
    row[0] = a; row[1] = b; row[2] = c; row[3] = e;
}

static void colour4(float row[4], Color c, float a)
{
    set4(row, c.r, c.g, c.b, a);
}

void depth3_field_pack(const Depth3Field *f, Depth3FieldUniforms *out)
{
    SDL_memset(out, 0, sizeof *out);   /* sizeof *out: the struct's size, not the pointer's */
    const Depth3FieldWater *w = &f->water;
    set4(out->grid, (float)f->grid_cols, (float)f->grid_rows, (float)f->i0, (float)f->k0);
    set4(out->window, (float)f->cols, (float)f->rows, f->cell, f->look == DEPTH3_FIELD_MAP ? 1.0f : 0.0f);
    set4(out->place, f->x0, f->z0, f->level, f->height);
    set4(out->lens, f->limit > 0.0f ? f->limit : 0.0f, SDL_max(w->depth, 0.0f), SDL_max(w->ior, 1.0f), SDL_clamp(w->gloss, 0.0f, 1.0f));
    colour4(out->floor, w->floor, SDL_max(w->line_spacing, 0.0f));
    colour4(out->lines, w->lines, SDL_max(w->lens_height, 0.0f));
    colour4(out->wall, w->wall, 0.0f);
    colour4(out->absorb, w->absorb, 0.0f);
    colour4(out->body, w->body, 0.0f);
    const bool lamp = w->lamp_light.r > 0.0f || w->lamp_light.g > 0.0f || w->lamp_light.b > 0.0f;
    set4(out->lamp, w->lamp.x, w->lamp.y, w->lamp.z, lamp ? 1.0f : 0.0f);
    colour4(out->lamp_light, w->lamp_light, 0.0f);
    for (int i = 0; i < 4; i++) colour4(out->stops[i], f->map.stops[i], 0.0f);
    set4(out->map, f->map.full > 0.0f ? f->map.full : 1.0f, SDL_max(f->map.glow, 0.0f), 0.0f, 0.0f);
    set4(out->screen, SDL_max(w->screen, 0.0f), SDL_max(w->screen_reach, 0.0f), SDL_max(w->frame, 0.0f), 0.0f);
}
