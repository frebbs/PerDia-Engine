/* =============================================================================
 * render/starfield.c: the layered 2D sky (see starfield.h)
 * ============================================================================= */

#include "render/starfield.h"

#include <SDL3/SDL.h>
#include "core/hash.h"   /* hash_mix_u32 / hash_mix01: the hash the starfield's sky is made with */

/* Short local names for the two hashes this file uses everywhere. */
#define hash_u32 hash_mix_u32
#define hash01   hash_mix01

void starfield_style_default(StarfieldStyle *style, Vec2 area)
{
    *style = (StarfieldStyle){
        .area = area,
        .layers = {
            { 300, 0.22f, 2.4f, 3.6f, 0.55f, 0.010f },
            { 140, 0.50f, 3.2f, 5.0f, 0.75f, 0.022f },
            {  54, 1.00f, 4.4f, 7.4f, 1.00f, 0.045f },
        },
        .layer_count = 3,
        .margin = 80.0f,
        .twinkle_base = 0.65f, .twinkle_amp = 0.35f,
        .streak_from = 2.0f,
        .colors = { { 0.80f, 0.86f, 1.00f, 1.0f }, { 1.00f, 0.92f, 0.75f, 1.0f }, { 1.00f, 0.70f, 0.62f, 1.0f } },
        .color_share = { 0.70f, 0.90f },
        .shoot_slot = 6.0f, .shoot_life = 0.7f,
        .shoot_from = { 200.0f, 60.0f }, .shoot_span = { 1500.0f, 380.0f }, .shoot_vel = { 900.0f, 380.0f },
        .comet_slot = 90.0f, .comet_life = 30.0f, .comet_chance = 0.55f,
        .dust_count = 36,
        .dust_streak_from = 1.5f,
    };
}

float starfield_wrap(float v, float range)
{
    const float r = SDL_fmodf(v, range);
    return r < 0.0f ? r + range : r;
}

/* A star's colour from its hash: like real stars, by temperature. */
static Color star_colour(const StarfieldStyle *st, Uint32 h)
{
    const float pick = hash01(h ^ 0x5bd1e995u);
    if (pick < st->color_share[0]) return st->colors[0];
    if (pick < st->color_share[1]) return st->colors[1];
    return st->colors[2];
}

void starfield_draw_stars(Renderer *r, const StarfieldStyle *st, const StarfieldView *view, const Texture *dot)
{
    const float W = st->area.x, H = st->area.y, margin = st->margin;
    const float streak = SDL_max(view->speed - st->streak_from, 0.0f);   /* warp: the faster, the longer each star */
    const int layers = SDL_min(st->layer_count, (int)STARFIELD_MAX_LAYERS);
    for (int l = 0; l < layers; l++) {
        const StarfieldLayer *L = &st->layers[l];
        for (int i = 0; i < L->count; i++) {
            const Uint32 h = hash_u32((Uint32)(l * 1000 + i) + 7u);
            const float x = starfield_wrap(hash01(h) * W - view->sway * L->parallax, W);
            const float y = starfield_wrap(hash01(h ^ 0x9e3779b9u) * (H + margin) + view->travel * L->speed, H + margin) - margin * 0.5f;
            const float size = L->size_min + (L->size_max - L->size_min) * hash01(h ^ 0x85ebca6bu);
            const float twinkle = st->twinkle_base + st->twinkle_amp * SDL_sinf(view->time * (1.0f + 2.0f * hash01(h ^ 0xc2b2ae35u)) + hash01(h) * 6.28f);
            Color c = star_colour(st, h);
            c.r *= view->tint.r; c.g *= view->tint.g; c.b *= view->tint.b;
            c.a = L->bright * twinkle;
            if (dot == NULL) {
                renderer_rect(r, vec2(x, y), size * 0.5f, size * 0.5f, c);
                continue;
            }
            const float len = size + streak * L->speed * 9.0f;     /* stretched along the flight */
            c.a *= size / SDL_min(len, size * 6.0f) * 0.6f + 0.4f;  /* a long streak is fainter */
            renderer_sprite(r, dot, vec2(x, y), size, len, 0.0f, c);
        }
    }
}

void starfield_draw_shooting_stars(Renderer *r, const StarfieldStyle *st, const StarfieldView *view)
{
    const float slot_len = st->shoot_slot, life = st->shoot_life;
    if (slot_len <= 0.0f || life <= 0.0f) return;
    const int slot = (int)(view->time / slot_len);
    for (int k = slot - 1; k <= slot; k++) {   /* this slot's and the last one's, which may still be flying */
        if (k < 0) continue;
        const Uint32 h = hash_u32((Uint32)k * 2654435761u + 99u);
        if (hash01(h) > 0.5f) continue;
        const float start = (float)k * slot_len + hash01(h ^ 1u) * (slot_len - life);
        const float t = (view->time - start) / life;
        if (t < 0.0f || t > 1.0f) continue;
        const Vec2 from = vec2(st->shoot_from.x + hash01(h ^ 2u) * st->shoot_span.x, st->shoot_from.y + hash01(h ^ 3u) * st->shoot_span.y);
        const float dir = (hash01(h ^ 4u) < 0.5f ? -1.0f : 1.0f);
        const Vec2 vel = vec2(dir * st->shoot_vel.x, st->shoot_vel.y);
        const Vec2 head = vec2_add(from, vec2_scale(vel, t * life));
        const float fade = SDL_sinf(t * SDL_PI_F);   /* in and out */
        for (int seg = 0; seg < 8; seg++) {          /* a tail of fading pieces */
            const float a0 = (float)seg / 8.0f, a1 = (float)(seg + 1) / 8.0f;
            const Vec2 p0 = vec2_sub(head, vec2_scale(vel, a0 * 0.12f)), p1 = vec2_sub(head, vec2_scale(vel, a1 * 0.12f));
            renderer_line(r, p0, p1, 2.0f - 1.5f * a0, (Color){ 0.9f, 0.95f, 1.0f, 0.7f * fade * (1.0f - a0) });
        }
    }
}

void starfield_draw_comets(Renderer *r, const StarfieldStyle *st, const StarfieldView *view, const Texture *dot)
{
    if (dot == NULL) return;
    const float slot_len = st->comet_slot, life = st->comet_life;
    if (slot_len <= 0.0f || life <= 0.0f) return;
    const int slot = (int)(view->time / slot_len);
    for (int k = slot - 1; k <= slot; k++) {
        if (k < 0) continue;
        const Uint32 h = hash_u32((Uint32)k * 40503u + 7777u);
        if (hash01(h) > st->comet_chance) continue;
        const float start = (float)k * slot_len + 5.0f + hash01(h ^ 1u) * (slot_len - life - 10.0f);
        const float t = (view->time - start) / life;
        if (t < 0.0f || t > 1.0f) continue;
        const bool ltr = hash01(h ^ 2u) < 0.5f;   /* left to right */
        const Vec2 from = vec2(ltr ? -120.0f : st->area.x + 120.0f, 80.0f + hash01(h ^ 3u) * 300.0f);
        const Vec2 to = vec2(ltr ? st->area.x + 120.0f : -120.0f, 200.0f + hash01(h ^ 4u) * 400.0f);
        const Vec2 head = vec2_lerp(from, to, t);
        const Vec2 back = vec2_scale(vec2_sub(from, to), 1.0f / vec2_length(vec2_sub(from, to)));   /* the tail points back */
        const Color tint = { 0.7f, 0.9f, 1.0f, 1.0f };
        for (int i = 24; i >= 1; i--) {   /* the tail: dots shrinking and fading away from the head */
            const float f = (float)i / 24.0f;
            const Vec2 p = vec2_add(head, vec2_scale(back, f * 260.0f));
            Color c = tint;
            c.a = 0.18f * (1.0f - f);
            const float sz = 26.0f * (1.0f - f * 0.6f);
            renderer_sprite(r, dot, p, sz, sz, 0.0f, c);
        }
        renderer_sprite(r, dot, head, 30.0f, 30.0f, 0.0f, (Color){ 0.6f, 0.85f, 1.0f, 0.45f });   /* the coma */
        renderer_sprite(r, dot, head, 8.0f, 8.0f, 0.0f, (Color){ 1.6f, 1.7f, 1.8f, 0.9f });       /* the nucleus */
    }
}

void starfield_draw_dust(Renderer *r, const StarfieldStyle *st, const StarfieldView *view, const Texture *dot)
{
    if (dot == NULL) return;
    const float W = st->area.x, H = st->area.y;
    const float streak = SDL_max(view->speed - st->dust_streak_from, 0.0f);
    for (int i = 0; i < st->dust_count; i++) {
        const Uint32 h = hash_u32((Uint32)i + 50000u);
        const float x = starfield_wrap(hash01(h) * W - view->sway * 0.09f, W);
        const float y = starfield_wrap(hash01(h ^ 7u) * H + view->travel * 2.4f, H + 40.0f) - 20.0f;
        const float len = 2.0f + streak * 18.0f;
        renderer_sprite(r, dot, vec2(x, y), 2.0f, len, 0.0f, (Color){ 0.7f, 0.75f, 0.9f, 0.18f });
    }
}
