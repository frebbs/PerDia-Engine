/* =============================================================================
 * view/view_planet.c: the planet subject: perdia_gen's planet, live
 *
 * The same ground perdia_gen writes to a file (gen/planet_surface.h, from the
 * seed, the radius and the relief), drawn as a live planet
 * (render3d/planet3d.h): patches refine round the eye as the camera comes
 * down, built on the viewer's job queue.
 *
 * REGENERATING (a new seed or relief). The surface's numbers live in
 * g_surface, which the planet BORROWS (its 'ctx') and its jobs read on the
 * worker threads. So they may not change under a planet: planet3_release
 * comes first (it cancels the planet's waiting jobs and waits for the
 * running ones, so no worker reads the surface after it returns), then the
 * surface takes the new numbers, then a new planet is made on the same
 * queue. The queue itself stays: its threads never stop.
 *
 * Drawing state, file-scope statics: one planet for the program (the
 * Planet3 is about 450 KB and must not move while made: its jobs hold its
 * address).
 * ============================================================================= */

#include "view.h"

#include <stdio.h>   /* snprintf */
#include "planet_surface.h"
#include "render3d/planet3d.h"

enum {
    SLOTS = 2048,   /* the pool: patches on the GPU at once (58 KB each) */
    SLOTS_SETTLED = PLANET3_SLOTS_MAX,   /* when every frame settles (a recording): all its detail fits, 240 MB */
    BUILDS = 8,     /* patches handed to the GPU a frame */
    SETTLE = 4096,  /* at most this many built by one settled frame (v->settle; a tour's first) */
};
static const float TARGET_PX = 8.0f;   /* a patch splits while one of its quads spans more pixels than this */

static Planet3    g_planet;
static GenSurface g_surface;   /* the planet's 'ctx': changed only while no planet is made */
static bool       g_made;

static void release_planet(Viewer *v)
{
    (void)v;
    planet3_release(&g_planet);   /* its jobs out of the queue first, then its meshes: safe when not made */
    g_made = false;
}

static bool make_planet(Viewer *v)
{
    release_planet(v);
    gen_surface_init(&g_surface, v->params.seed, v->params.radius, v->params.relief);
    const Planet3Desc desc = {
        .radius = v->params.radius, .relief = (float)v->params.relief, .surface = gen_surface_sample, .ctx = &g_surface,
        .slots = v->settle ? SLOTS_SETTLED : SLOTS, .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &v->jobs,
    };
    g_made = planet3_init(&g_planet, &v->depth, &desc);
    return g_made;
}

static void draw_planet(Viewer *v, Depth3 *d, const ViewFrame *f)
{
    if (!g_made) return;
    const Planet3View view = {
        .eye = f->eye, .forward = f->forward, .cone = f->cone, .pixels = f->pixels, .target = TARGET_PX, .builds = BUILDS,
    };
    if (v->settle || (v->tour != NULL && !v->tour_started)) {
        planet3_settle(&g_planet, d, &view, SETTLE);   /* blocks until this view has all its detail */
    } else {
        planet3_update(&g_planet, d, &view);
    }
    depth3_end_casters(d);   /* the planet casts no shadow: the maps reach metres, the planet is kilometres */
    const Planet3Turn none = { dvec3(1, 0, 0), dvec3(0, 1, 0), dvec3(0, 0, 1) };   /* its frame is the world's */
    planet3_draw(&g_planet, d, dvec3_scale(f->eye, -1.0), &none);   /* the centre, seen from the eye */
}

static double planet_ground(const Viewer *v, DVec3 dir)
{
    float height = 0.0f;
    Color unused;
    gen_surface_sample(&g_surface, dvec3_normalise(dir, dvec3(0.0, 1.0, 0.0)), 1.0, &height, &unused);
    return v->params.radius + (double)height;
}

/* The planet's rows of the readout: what is drawn and what is being built. */
static void planet_readout(const Viewer *v, Ui *ui)
{
    (void)v;
    const Planet3Stats *s = &g_planet.stats;
    if (!g_made) {
        ui_note(ui, "No planet (see the log)", UI_ROLE_WARN);
        return;
    }
    char text[32];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "%d", s->drawn);
    ui_value(ui, "Patches", text);
    snprintf(text, sizeof text, "%d", s->triangles);
    ui_value(ui, "Triangles", text);
    snprintf(text, sizeof text, "%d", s->deepest);
    ui_value(ui, "Deepest level", text);
    snprintf(text, sizeof text, "%d", s->building);
    ui_value(ui, "Jobs building", text);
    snprintf(text, sizeof text, "%d / %d", s->used, g_planet.desc.slots);
    ui_value(ui, "Pool", text);
}

const ViewSubject VIEW_PLANET = {
    .name = "planet",
    .title = "Planet",
    .make = make_planet,
    .update = NULL,
    .draw = draw_planet,
    .release = release_planet,
    .ground = planet_ground,
    .readout = planet_readout,
    .export_file = view_export_planet,
};
