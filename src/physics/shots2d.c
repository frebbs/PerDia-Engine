/* =============================================================================
 * physics/shots2d.c: the 2D shot pool (see shots2d.h)
 * ============================================================================= */

#include "physics/shots2d.h"

#include <SDL3/SDL.h>

void shots2d_clear(Shots2D *pool)
{
    SDL_memset(pool, 0, sizeof *pool);   /* every 'alive' false */
}

Shot2D *shots2d_spawn(Shots2D *pool, Vec2 pos, Vec2 vel)
{
    /* A straight search for a free slot: with 128 slots it costs nothing. */
    for (int i = 0; i < SHOTS2D_MAX; i++) {
        Shot2D *s = &pool->items[i];   /* a pointer to slot i, NOT a copy of it */
        if (!s->alive) {
            *s = (Shot2D){ .pos = pos, .prev_pos = pos, .vel = vel, .alive = true, .last_hit = -1 };
            return s;
        }
    }
    return NULL;
}

int shots2d_count(const Shots2D *pool)
{
    int count = 0;
    for (int i = 0; i < SHOTS2D_MAX; i++) count += pool->items[i].alive ? 1 : 0;
    return count;
}

int shots2d_count_kind(const Shots2D *pool, int kind)
{
    int count = 0;
    for (int i = 0; i < SHOTS2D_MAX; i++) count += (pool->items[i].alive && pool->items[i].kind == kind) ? 1 : 0;
    return count;
}

void shots2d_update(Shots2D *pool, float dt, Vec2 area, float margin)
{
    for (int i = 0; i < SHOTS2D_MAX; i++) {
        Shot2D *s = &pool->items[i];
        if (!s->alive) continue;
        s->prev_pos = s->pos;
        s->pos = vec2_add(s->pos, vec2_scale(s->vel, dt));
        if (s->pos.y < -margin || s->pos.y > area.y + margin || s->pos.x < -margin || s->pos.x > area.x + margin) {
            s->alive = false;   /* "freeing" a pooled shot is just this */
        }
    }
}

void shot2d_draw_streak(Renderer *r, const Shot2D *s, float alpha, const Shot2DLook *look)
{
    const Vec2 p = shot2d_at(s, alpha);
    const RendererScale before = renderer_push_scale(r, p, look->scale);   /* design sizes below, drawn at look->scale */
    if (s->vel.x == 0.0f) {
        renderer_rect(r, p, look->width, look->length, look->color);
    } else {
        /* Velocity x (half the length / its length): half the streak along it. */
        const Vec2 dir = vec2_scale(s->vel, look->length * 0.5f / vec2_length(s->vel));
        renderer_line(r, vec2_sub(p, dir), vec2_add(p, dir), look->width, look->color);
    }
    renderer_pop_scale(r, before);
}

void shot2d_draw_hot(Renderer *r, const Shot2D *s, float alpha, const Shot2DLook *look)
{
    const Vec2 p = shot2d_at(s, alpha);
    const float speed = vec2_length(s->vel);
    const Vec2 dir = speed > 0.0f ? vec2_scale(s->vel, 1.0f / speed) : vec2(0.0f, 1.0f);   /* length 1 */
    const float body = look->length * 0.5f, core = look->core_length * 0.5f;
    const RendererScale before = renderer_push_scale(r, p, look->scale);
    renderer_line(r, vec2_sub(p, vec2_scale(dir, body)), vec2_add(p, vec2_scale(dir, body)), look->width, look->color);
    renderer_line(r, vec2_sub(p, vec2_scale(dir, core)), vec2_add(p, vec2_scale(dir, core)), look->core_width, look->core);
    renderer_pop_scale(r, before);
}

void shot2d_draw_arrow(Renderer *r, const Shot2D *s, float alpha, const Shot2DLook *look)
{
    const float speed = vec2_length(s->vel);
    if (speed <= 0.0f) return;
    const Vec2 p = shot2d_at(s, alpha);
    const Vec2 dir = vec2_scale(s->vel, 1.0f / speed);   /* along the flight */
    const Vec2 side = vec2(-dir.y, dir.x);               /* at right angles to it */
    const RendererScale before = renderer_push_scale(r, p, look->scale);
    const Vec2 tip = vec2_add(p, vec2_scale(dir, 14.0f));
    const Vec2 back = vec2_sub(tip, vec2_scale(dir, 12.0f));
    /* The shaft, then two barbs: an arrowhead pointing where it flies. */
    renderer_line(r, vec2_sub(p, vec2_scale(dir, 14.0f)), tip, 4.0f, look->color);
    renderer_line(r, tip, vec2_add(back, vec2_scale(side, 8.0f)), 3.0f, look->color);
    renderer_line(r, tip, vec2_sub(back, vec2_scale(side, 8.0f)), 3.0f, look->color);
    renderer_pop_scale(r, before);
}

void shots2d_draw(const Shots2D *pool, Renderer *r, float alpha, const Shot2DLook *look, Shot2DStyle style)
{
    for (int i = 0; i < SHOTS2D_MAX; i++) {
        const Shot2D *s = &pool->items[i];   /* the pool is const: read only */
        if (!s->alive) continue;
        if (style == SHOT2D_HOT) shot2d_draw_hot(r, s, alpha, look);
        else if (style == SHOT2D_ARROW) shot2d_draw_arrow(r, s, alpha, look);
        else shot2d_draw_streak(r, s, alpha, look);
    }
}

Shot2DLook shot2d_look_default(void)
{
    return (Shot2DLook){
        .scale = 1.0f, .width = 4.0f, .length = 24.0f, .core_width = 2.0f, .core_length = 20.0f,
        .color = { 0.48f, 1.44f, 1.6f, 1.0f },   /* (0.3, 0.9, 1.0) x 1.6: above 1, so it glows */
        .core = { 2.0f, 2.0f, 2.0f, 1.0f },
    };
}
