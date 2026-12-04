/* =============================================================================
 * render3d/sky3d.c: stars and dust for a 3D view (see sky3d.h)
 * ============================================================================= */

#include "render3d/sky3d.h"

#include <SDL3/SDL.h>
#include "core/hash.h"   /* hash_01 */

Vec3 sky3_sphere_point(float a, float b)
{
    const float z = 2.0f * a - 1.0f, t = 2.0f * SDL_PI_F * b, flat = SDL_sqrtf(SDL_max(0.0f, 1.0f - z * z));
    return vec3(flat * SDL_cosf(t), z, flat * SDL_sinf(t));
}

Sky3Stars sky3_stars_default(float distance)
{
    return (Sky3Stars){
        .count = 520,
        .distance = distance,
        .colors = { { 0.8f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.85f, 0.7f, 1.0f }, { 0.7f, 0.75f, 1.0f, 1.0f } },
        .glow_above = 0.93f,
    };
}

void sky3_draw_stars(Renderer *r, const View3R *v, const Sky3Stars *stars, float strength, float time)
{
    for (Uint32 i = 0; i < (Uint32)SDL_max(stars->count, 0); i++) {
        const Vec3 dir = sky3_sphere_point(hash_01(i, 0), hash_01(i, 1));
        Vec2 s;
        if (!view3r_project(v, vec3_add(v->base.eye, vec3_scale(dir, stars->distance)), &s, NULL)) continue;
        if (s.x < -4.0f || s.y < -4.0f || s.x > v->base.screen.x + 4.0f || s.y > v->base.screen.y + 4.0f) continue;
        const float bright = hash_01(i, 2);
        const float twinkle = 0.75f + 0.25f * SDL_sinf(time * (1.0f + 3.0f * hash_01(i, 3)) + bright * 40.0f);
        const Color c = color_scale(stars->colors[i % 3], (0.25f + 1.6f * bright * bright) * twinkle * strength);
        const float size = 1.2f + 2.2f * bright * bright;
        renderer_rect(r, s, size, size, c);
        if (bright > stars->glow_above) renderer_glow(r, s, size * 5.0f, color_scale(c, 0.35f));
    }
}

Sky3Dust sky3_dust_default(float box, float streak)
{
    return (Sky3Dust){ .box = box, .reach = 3, .streak = streak, .width = 1.3f, .bright = 0.55f, .color = { 0.6f, 0.75f, 0.9f, 1.0f } };
}

void sky3_draw_dust(Renderer *r, const View3R *v, const Sky3Dust *dust, Vec3 vel)
{
    const float box = dust->box;
    if (box <= 0.0f || dust->reach <= 0) return;
    const int reach = dust->reach;
    const Vec3 eye = v->base.eye;
    const int bx = (int)SDL_floorf(eye.x / box), by = (int)SDL_floorf(eye.y / box), bz = (int)SDL_floorf(eye.z / box);
    const Vec3 streak = vec3_scale(vel, dust->streak);
    for (int dz = -reach; dz <= reach; dz++) {
        for (int dy = -reach; dy <= reach; dy++) {
            for (int dx = -reach; dx <= reach; dx++) {
                const int x = bx + dx, y = by + dy, z = bz + dz;
                /* One number per box (a big odd multiplier per axis mixes them), then its hash. */
                const Uint32 id = (Uint32)x * 73856093u ^ (Uint32)y * 19349663u ^ (Uint32)z * 83492791u;
                const Vec3 p = vec3(((float)x + hash_01(id, 0)) * box, ((float)y + hash_01(id, 1)) * box, ((float)z + hash_01(id, 2)) * box);
                const float dist = vec3_length(vec3_sub(p, eye));
                const float k = 1.0f - dist / (box * (float)reach);
                if (k <= 0.0f) continue;
                Vec2 a, b;
                if (!view3r_project(v, p, &a, NULL) || !view3r_project(v, vec3_sub(p, streak), &b, NULL)) continue;
                renderer_line(r, b, a, dust->width, color_scale(dust->color, dust->bright * k));
            }
        }
    }
}
