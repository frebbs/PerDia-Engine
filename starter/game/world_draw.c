/* =============================================================================
 * game/world_draw.c: the frame: the lit 3D pass, then the HUD
 *
 * One Depth3 for the whole run (render3d/depth3d.h), made on the first frame
 * that has a GPU and released by the GAME_GPU_SHUTDOWN hook. Each frame:
 *   1. depth3_begin;
 *   2. the room's faces and props, drawn by their shapes (they may cast shadows);
 *   3. depth3_end_casters;
 *   4. depth3_end with the scene: the eye, the sun and sky (the engine's
 *      late afternoon, depth3_scene_default) and the lamp's light.
 * Then a crosshair over it all. A collecting renderer (the tests) has no
 * GPU: only the crosshair is drawn.
 *
 * Drawing only READS the World ('const World *'): nothing here can change
 * the game. 'alpha' (0..1) says how far the frame is between the last tick
 * and the next, so the eye moves smoothly at any frame rate.
 * ============================================================================= */

#include "game/world.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/tuning.h"
#include "render3d/depth3d.h"
#include "render3d/props3d.h"

static Depth3 g_depth;        /* 'static': one for the whole run */
static bool   g_depth_tried;  /* the GPU objects are made once, on the first frame that has a GPU */

static Depth3 *depth_for(Renderer *r)
{
    SDL_GPUDevice *gpu = renderer_gpu(r);   /* NULL for a collecting renderer */
    if (gpu == NULL) return NULL;
    if (!g_depth_tried) {
        g_depth_tried = true;
        (void)depth3_init(&g_depth, gpu);   /* the engine's look: depth3_look_default */
    }
    return &g_depth;
}

void starter_gpu_shutdown(struct SDL_GPUDevice *gpu)
{
    (void)gpu;
    depth3_shutdown(&g_depth);
    g_depth_tried = false;
}

/* The faces of every visible brush: each face of a convex solid is a convex polygon. */
static void draw_brushes(Depth3 *d, const Level *l)
{
    static const Color COLORS[MAT_COUNT] = { { 0.30f, 0.31f, 0.34f, 1 }, { 0.42f, 0.44f, 0.48f, 1 }, { 0, 0, 0, 1 } };
    static const Depth3Pattern PATTERNS[MAT_COUNT] = { DEPTH3_PATTERN_GRATING, DEPTH3_PATTERN_PANELS, DEPTH3_PATTERN_PLAIN };
    for (int i = 0; i < l->brush_count; i++) {
        const Brush3 *b = &l->brushes[i];
        if (b->material == MAT_CLIP || b->material < 0 || b->material >= MAT_COUNT) continue;
        for (int p = 0; p < b->plane_count; p++) {
            Vec3 pts[BRUSH3_MAX_FACE_POINTS];   /* the face's corners: on the stack */
            const int n = brush3_face(b, p, pts);
            if (n >= 3) depth3_polygon(d, pts, n, b->planes[p].normal, COLORS[b->material], 0.0f, PATTERNS[b->material]);
        }
    }
}

/* The props; the lamp post's light goes into 'lamp' (returns true then). */
static bool draw_thing(Depth3 *d, const LevelThing *t, Depth3Light *lamp)
{
    const Frame3 f = frame3_yaw(t->pos, 0.0f);
    switch (t->type) {
    case THING_CRATE: {
        Props3Crate c = props3_crate_default();
        c.half = vec3(t->size * 0.5f, t->size * 0.5f, t->size * 0.5f);
        props3_crate(d, &f, &c);
        return false;
    }
    case THING_PILLAR: {
        Props3Pillar p = props3_pillar_default();
        p.height = 4.0f;
        props3_pillar(d, &f, &p);
        return false;
    }
    case THING_LAMP: {
        const Props3Lamp l = props3_lamp_default();
        *lamp = props3_lamp_post(d, t->pos, 0.0f, &l);
        return true;
    }
    default: return false;
    }
}

void world_draw(const World *w, Renderer *r, const Art *art, Uint64 ui_tick, float alpha)
{
    (void)art;
    (void)ui_tick;
    Depth3 *d = depth_for(r);
    if (d != NULL && depth3_begin(d, r)) {
        Depth3Scene scene;
        depth3_scene_default(&scene);   /* every field written, no lights yet: the engine's late afternoon */
        scene.eye = world_eye(w, alpha);
        scene.view = basis3_from_yaw_pitch_roll(world_yaw(w, alpha), world_pitch(w, alpha), 0.0f);   /* on foot: no roll */
        scene.fov_x = tune.fov_degrees * SDL_PI_F / 180.0f;
        scene.near = tune.eye_near;
        scene.time = w->time + alpha * GAME_TICK_DT;
        draw_brushes(d, &w->level);
        for (int i = 0; i < w->level.thing_count; i++) {
            Depth3Light lamp;
            if (draw_thing(d, &w->level.things[i], &lamp) && scene.light_count < DEPTH3_MAX_LIGHTS) {
                scene.lights[scene.light_count++] = lamp;
            }
        }
        depth3_end_casters(d);
        depth3_end(d, r, &scene);
    }
    /* The crosshair: four short lines round the middle of the screen. */
    const Vec2 c = vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f);
    const float s = tune.crosshair_size, g = s * 0.35f;
    const Color white = { 1.0f, 1.0f, 1.0f, 0.8f };
    renderer_line(r, vec2(c.x - s, c.y), vec2(c.x - g, c.y), 2.0f, white);
    renderer_line(r, vec2(c.x + g, c.y), vec2(c.x + s, c.y), 2.0f, white);
    renderer_line(r, vec2(c.x, c.y - s), vec2(c.x, c.y - g), 2.0f, white);
    renderer_line(r, vec2(c.x, c.y + g), vec2(c.x, c.y + s), 2.0f, white);
}
