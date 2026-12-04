/* =============================================================================
 * render3d/depth3d_space.c: pattern spaces for streamed faces (see
 * render3d/depth3d_space.h)
 *
 * Two halves. The ARITHMETIC (a space from a frame, a point in it) is pure.
 * The RUNS: while a space is set, the vertices added to the frame belong to
 * one run (its first vertex, how many, the space's twelve floats); the main
 * pass then draws the frame's streamed vertices as stretches, each after
 * the uniform block that says how its pictures are placed (the block
 * 'Space' of engine_depth3d.vert: three rows and a flag). The runs are in
 * the order they were added and never overlap, so drawing is one walk.
 *
 * OWNERSHIP: d->space_runs is allocated by the first depth3_set_space on a
 * pass with a GPU (DEPTH3_MAX_SPACES entries, about 115 KB) and freed by
 * depth3_space_shutdown (depth3_shutdown calls it). A collecting pass
 * allocates nothing: it only counts.
 * ============================================================================= */
#include "render3d/depth3d_space.h"
#include "render3d/depth3d_internal.h"

#include <SDL3/SDL.h>

/* One run of the frame's vertices and the space its pictures are placed in. */
typedef struct Depth3SpaceRun {
    Uint32 first, count;
    float  rows[12];
} Depth3SpaceRun;

/* The block 'Space' (set 1, binding 1) of engine_depth3d.vert, member for
 * member (std140: four vec4). */
typedef struct Depth3SpaceUniforms {
    float rows[12];   /* world to the pattern space, three rows */
    float flags[4];   /* x: 1 when the rows are to be used, 0: the world point as it is */
} Depth3SpaceUniforms;
_Static_assert(sizeof(Depth3SpaceUniforms) == 64, "engine_depth3d.vert, block Space: 64 bytes");

Depth3Space depth3_space(Vec3 o, Vec3 x, Vec3 y, Vec3 z, float size)
{
    const float k = 1.0f / (size > 0.0f ? size : 1.0f);
    const Vec3 axis[3] = { x, y, z };
    Depth3Space s;
    for (int i = 0; i < 3; i++) {
        s.row[i][0] = axis[i].x * k;
        s.row[i][1] = axis[i].y * k;
        s.row[i][2] = axis[i].z * k;
        s.row[i][3] = -vec3_dot(axis[i], o) * k;   /* so the thing's own origin is the pictures' */
    }
    return s;
}

Depth3Space depth3_space_shifted(Depth3Space space, Vec3 shift)
{
    space.row[0][3] += shift.x;
    space.row[1][3] += shift.y;
    space.row[2][3] += shift.z;
    return space;
}

Vec3 depth3_space_point(const Depth3Space *s, Vec3 p)
{
    return vec3(s->row[0][0] * p.x + s->row[0][1] * p.y + s->row[0][2] * p.z + s->row[0][3],
                s->row[1][0] * p.x + s->row[1][1] * p.y + s->row[1][2] * p.z + s->row[1][3],
                s->row[2][0] * p.x + s->row[2][1] * p.y + s->row[2][2] * p.z + s->row[2][3]);
}

Vec3 depth3_space_dir(const Depth3Space *s, Vec3 n)
{
    const Vec3 v = vec3(s->row[0][0] * n.x + s->row[0][1] * n.y + s->row[0][2] * n.z,
                        s->row[1][0] * n.x + s->row[1][1] * n.y + s->row[1][2] * n.z,
                        s->row[2][0] * n.x + s->row[2][1] * n.y + s->row[2][2] * n.z);
    return vec3_normalise(v, n);
}

/* Ends the run that is open, if any: kept if it holds vertices and there
 * is room (a collecting pass has no list and only counts). */
static void close_run(Depth3 *d)
{
    if (!d->space_on) return;
    d->space_on = false;
    const Uint32 count = d->count - d->space_first;
    if (count == 0) return;
    if (d->collecting) {
        d->space_count++;
        return;
    }
    if (d->space_runs == NULL || d->space_count >= (Uint32)DEPTH3_MAX_SPACES) {
        d->spaces_dropped++;   /* drawn all the same, placed by the world */
        return;
    }
    Depth3SpaceRun *run = &d->space_runs[d->space_count++];
    run->first = d->space_first;
    run->count = count;
    SDL_memcpy(run->rows, d->space_rows, sizeof run->rows);   /* sizeof an array: all twelve floats */
}

void depth3_set_space(Depth3 *d, const Depth3Space *space)
{
    if (!d->in_frame) return;
    /* The same space again: its run goes on (memcmp compares the bytes). */
    if (space != NULL && d->space_on && SDL_memcmp(space->row, d->space_rows, sizeof d->space_rows) == 0) return;
    close_run(d);
    if (space == NULL) return;
    if (!d->collecting && d->space_runs == NULL) {
        /* OWNED by the pass from here on; freed in depth3_space_shutdown. */
        d->space_runs = SDL_calloc((size_t)DEPTH3_MAX_SPACES, sizeof *d->space_runs);
        if (d->space_runs == NULL) SDL_Log("depth3: no memory for the pattern spaces: faces are placed by the world");
    }
    SDL_memcpy(d->space_rows, space->row, sizeof d->space_rows);
    d->space_first = d->count;
    d->space_on = true;
}

bool depth3_space_now(const Depth3 *d, Depth3Space *out)
{
    if (!d->space_on) return false;
    if (out != NULL) SDL_memcpy(out->row, d->space_rows, sizeof out->row);
    return true;
}

void depth3_space_begin_frame(Depth3 *d)
{
    d->space_on = false;
    d->space_count = 0;
    d->spaces_dropped = 0;
    d->space_first = 0;
}

void depth3_space_end_frame(Depth3 *d)
{
    close_run(d);
}

void depth3_space_shutdown(Depth3 *d)
{
    SDL_free(d->space_runs);   /* SDL_free(NULL) is safe */
    d->space_runs = NULL;
}

void depth3_space_push_world(SDL_GPUCommandBuffer *cmd)
{
    const Depth3SpaceUniforms u = { .flags = { 0.0f, 0.0f, 0.0f, 0.0f } };   /* the rest zeroed */
    SDL_PushGPUVertexUniformData(cmd, 1, &u, sizeof u);
}

void depth3_space_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd)
{
    Uint32 at = 0;   /* the first vertex not drawn yet */
    for (Uint32 i = 0; i < d->space_count && d->space_runs != NULL; i++) {
        const Depth3SpaceRun *run = &d->space_runs[i];
        if (run->first > at) {   /* the plain faces before this run */
            depth3_space_push_world(cmd);
            SDL_DrawGPUPrimitives(pass, run->first - at, 1, at, 0);
        }
        Depth3SpaceUniforms u = { .flags = { 1.0f, 0.0f, 0.0f, 0.0f } };
        SDL_memcpy(u.rows, run->rows, sizeof u.rows);
        SDL_PushGPUVertexUniformData(cmd, 1, &u, sizeof u);
        SDL_DrawGPUPrimitives(pass, run->count, 1, run->first, 0);
        at = run->first + run->count;
    }
    if (d->count > at) {
        depth3_space_push_world(cmd);
        SDL_DrawGPUPrimitives(pass, d->count - at, 1, at, 0);
    }
}
