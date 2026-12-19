/* =============================================================================
 * game/world_draw.c: the frame of PerDia Halls: the lit 3D pass, then the HUD
 *
 * One Depth3 for the whole run (render3d/depth3d.h), made on the first
 * frame that has a GPU and released by the GAME_GPU_SHUTDOWN hook. Each
 * frame: the scene's light and air (Depth3Scene: the sun, the fog, the sky,
 * shadows, and the nearest point lights: the rooms' lamps, the courtyard's
 * lamp posts, the blasts, the muzzle), the world (game/scene_draw.c), the
 * gun in hand, then the HUD (game/hud_draw.c) on top. A collecting renderer
 * (the tests) has no GPU: only the HUD is drawn.
 * ============================================================================= */
#include "game/world.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/tuning.h"
#include "render/layer.h"
#include "game/game_info.h"   /* halls_gpu_shutdown */
#include "game/scene.h"
#include "game/depth_demo.h"   /* off unless PERDIA_HALLS_DEPTH_DEMO is set */
#include "game/lights_demo.h"  /* off unless PERDIA_HALLS_LIGHTS is set */
#include "game/probes.h"       /* off unless PERDIA_HALLS_PROBES is 1 */

static Depth3 g_depth;
static bool   g_depth_tried;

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

void halls_gpu_shutdown(struct SDL_GPUDevice *gpu)
{
    (void)gpu;
    depth_demo_shutdown();   /* the proving grounds' meshes (off unless asked for) */
    lights_demo_shutdown();
    depth3_shutdown(&g_depth);
    g_depth_tried = false;
}

static void add_light(Depth3Scene *s, Vec3 pos, float radius, Color c)
{
    if (radius > 0.0f && s->light_count < DEPTH3_MAX_LIGHTS) s->lights[s->light_count++] = (Depth3Light){ pos, radius, c };
}

/* The level's own lamps (systems/lamps3d.h: on or off, fading, flickering) nearest the eye
 * first, up to 'room' of them, each at its brightness between the last tick and this. */
static void nearest_lights(Depth3Scene *s, const Lamps3 *lamps, Vec3 eye, float alpha, int room)
{
    bool used[LAMPS3_MAX] = { false };
    for (int n = 0; n < room; n++) {
        int best = -1;
        float best_d = 1e30f;
        for (int i = 0; i < lamps->count; i++) {
            const float d = vec3_length(vec3_sub(lamps->items[i].lamp.light.pos, eye));
            if (!used[i] && lamps3_brightness(lamps, i, alpha) > 0.0f && d < best_d) {
                best = i;
                best_d = d;
            }
        }
        if (best < 0) return;
        used[best] = true;
        Depth3Lamp lamp;
        if (lamps3_lamp(lamps, best, alpha, &lamp)) add_light(s, lamp.light.pos, lamp.light.radius, lamp.light.color);
    }
}

/* The light and the air: the engine's late afternoon (depth3_scene_default:
 * its sun, sky, planet, ambient light and haze, which is this courtyard's
 * look), with the numbers this game tunes written over it. Starting from
 * the default, not from zeros, means a field the engine adds to Depth3Scene
 * later arrives with the engine's value, not 0. */
static void fill_scene(Depth3Scene *s, const World *w, Vec3 eye, float yaw, float pitch, float time)
{
    depth3_scene_default(s);   /* every field written; no lights yet */
    s->eye = eye;
    s->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);   /* on foot: no roll */
    s->fov_x = tune.fov_degrees * SDL_PI_F / 180.0f;
    s->near = tune.eye_near;
    s->time = time;
    s->fog_density = tune.fog_density;
    s->shadow_map_size = tune.shadow_map_size;
    s->shadow_range = tune.shadow_range;
    s->shadow_far_range = tune.shadow_far_range;
    s->shadow_depth = tune.shadow_depth;
    s->shadow_normal_bias = tune.shadow_normal_bias;
    s->shadow_slope_bias = tune.shadow_slope_bias;
    s->shadow_strength = tune.shadow_strength;
    s->cloud_speed = tune.cloud_speed;
    s->cloud_cover = tune.cloud_cover;
    s->fog_falloff = tune.fog_falloff;
    s->sun_scatter = tune.sun_scatter;
    for (int i = 0; i < FLASH_MAX; i++) {
        const BlastFlash *f = &w->flashes[i];
        const float k = 1.0f - f->age / SDL_max(tune.blast_light_time, 0.01f);
        if (f->active && k > 0.0f) add_light(s, f->pos, f->radius * 3.0f, (Color){ 4.0f * k, 2.2f * k, 0.8f * k, 1 });
    }
    if (w->shot_age < tune.tracer_time) add_light(s, w->shot_from, 6.0f, (Color){ 0.8f, 1.6f, 2.0f, 1 });
}

void world_draw(const World *w, Renderer *r, const Art *art, Uint64 ui_tick, float alpha)
{
    (void)art;
    (void)ui_tick;
    Depth3 *d = depth_for(r);
    if (d != NULL && depth3_begin(d, r)) {
        float yaw = world_yaw(w, alpha), pitch = world_pitch(w, alpha);
        const float time = w->time + alpha * GAME_TICK_DT;
        Vec3 eye = world_eye(w, alpha);
        depth_demo_view(&eye, &yaw, &pitch, (double)time);   /* the water demo's own eye; else nothing */
        const Basis3 view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
        const Vec3 right = view.right, up = view.up;
        /* The screen shake moves the eye a little along the view's right and up. */
        const Vec2 shake = shake_offset(&w->shake, tune.shake_max, w->shake_strength, w->time);
        eye = vec3_add(eye, vec3_add(vec3_scale(right, shake.x * 0.002f), vec3_scale(up, -shake.y * 0.002f)));
        Depth3Scene scene;
        fill_scene(&scene, w, eye, yaw, pitch, time);
        if (lights_demo_on()) lights_demo_scene(&scene);   /* by night */
        depth_demo_scene(&scene);   /* the water demo's weather; else nothing */
        Depth3Light lamps[SCENE_MAX_LAMPS];
        const int lamp_count = scene_draw_world(d, w, eye, alpha, lamps);
        depth3_end_casters(d);
        lights_demo_draw(d, time);   /* many lights and their markers (off unless asked for) */
        scene_draw_gun(d, w, eye, yaw, pitch);
        /* The lamp posts first (the courtyard's light), then the rooms' own, nearest first. */
        for (int i = 0; i < lamp_count; i++) {
            if (vec3_length(vec3_sub(lamps[i].pos, eye)) < 40.0f) add_light(&scene, lamps[i].pos, lamps[i].radius, lamps[i].color);
        }
        nearest_lights(&scene, &w->lamps, eye, alpha, DEPTH3_MAX_LIGHTS - scene.light_count);
        halls_probes_frame(d, r, w, &scene, alpha);   /* the bounced light, baked (off unless asked for: game/probes.h) */
        depth3_end(d, r, &scene);
    }
    /* The HUD is the interface: its layer, so a saved frame takes the scene alone unless PERDIA_SNAP_HUD asks for it (render/layer.h). */
    const RenderLayer before = renderer_set_layer(r, RENDER_LAYER_UI);
    hud_draw(w, r);
    renderer_set_layer(r, before);
}
