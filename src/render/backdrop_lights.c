/* =============================================================================
 * render/backdrop_lights.c: lights drifting in the dark (see backdrop_lights.h)
 *
 * The sums are the example games' backdrop, word for word, with their
 * tune.* numbers read from the style instead: the same lights in the same
 * places, to the last bit (tests/test_helpers.c draws both and compares).
 * ============================================================================= */

#include "render/backdrop_lights.h"

#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH, GAME_HEIGHT, GAME_TICK_DT */
#include "core/hash.h"
#include "render/neon.h"   /* color_with_alpha */

/* Each kind uses its own range of hash indices, so a firefly and a mote
 * with the same number don't share their "random" values. */
enum { SEED_FIREFLY = 1000, SEED_STREAM = 2000, SEED_SPORE = 3000 };

BackdropLights backdrop_lights_default(void)
{
    /* A designated initialiser: fields not named are zero. */
    return (BackdropLights){
        .motes = 90, .fireflies = 26, .spore_streams = 4, .spores_per_stream = 14,
        .mote_colors = { { 0.25f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.3f, 0.85f, 1.0f }, { 0.7f, 0.6f, 1.0f, 1.0f } },
        .mote_color_count = 3,
        .firefly_colors = { { 0.75f, 1.0f, 0.35f, 1.0f }, { 1.0f, 0.8f, 0.3f, 1.0f } },
        .firefly_color_count = 2,
        .spore_color = { 1.0f, 0.75f, 0.9f, 1.0f },
        .mote_speed = 22.0f, .mote_sway = 26.0f, .mote_size = 12.0f, .mote_alpha = 0.55f, .margin = 40.0f,
        .firefly_size = 26.0f, .firefly_alpha = 0.9f, .firefly_wander = 70.0f, .firefly_wander_speed = 0.35f,
        .firefly_blink_rate = 0.3f,
        .spore_fall_speed = 30.0f, .spore_stream_width = 120.0f, .spore_size = 8.0f, .spore_alpha = 0.5f,
    };
}

float backdrop_lights_time(Uint64 tick, float alpha)
{
    return ((float)tick + alpha) * GAME_TICK_DT;
}

/* A count from the style, kept in 0 .. 'max' (a loop bound must never be
 * negative or huge, whatever a style holds). */
static Uint32 count(int n, int max)
{
    return (Uint32)SDL_clamp(n, 0, max);
}

void backdrop_lights_motes(Renderer *r, const Texture *dot, float t, float strength, const Color *colors,
                           const BackdropLights *s)
{
    const Color *pick = colors != NULL ? colors : s->mote_colors;
    const Uint32 kinds = count(s->mote_color_count, BACKDROP_LIGHT_COLORS_MAX);
    if (kinds == 0) return;
    const float h = (float)GAME_HEIGHT + 2.0f * s->margin;
    for (Uint32 i = 0; i < count(s->motes, BACKDROP_LIGHTS_MAX); i++) {
        float speed = s->mote_speed * (0.4f + hash_01(i, 1));        /* units per second, upwards */
        float y0    = hash_01(i, 2) * h;
        float y     = (float)GAME_HEIGHT + s->margin - SDL_fmodf(y0 + t * speed, h);
        float sway  = s->mote_sway * SDL_sinf(t * (0.2f + hash_01(i, 3) * 0.3f) + hash_01(i, 4) * 6.283f);
        float x     = hash_01(i, 0) * (float)GAME_WIDTH + sway;
        float size  = s->mote_size * (0.5f + hash_01(i, 5));
        /* Each mote twinkles slowly, out of step with the others. */
        float lit   = 0.5f + 0.5f * SDL_sinf(t * (0.5f + hash_01(i, 6)) + hash_01(i, 7) * 6.283f);
        Color c     = pick[i % kinds];
        c.a         = s->mote_alpha * (0.35f + 0.65f * lit) * strength;
        renderer_sprite(r, dot, vec2(x, y), size, size, 0.0f, c);
    }
}

/* A firefly's blink: 0 most of the time, a quick rise and fall to 1 once
 * per cycle. sin^16 of half a turn is a narrow bump; each firefly has its
 * own rate and phase, so they never blink together. */
static float blink(const BackdropLights *s, float t, Uint32 i)
{
    float rate = s->firefly_blink_rate * (0.6f + 0.8f * hash_01(i, 6));
    float v = SDL_sinf((t * rate + hash_01(i, 7)) * SDL_PI_F);
    float v2 = v * v, v4 = v2 * v2, v8 = v4 * v4;
    return v8 * v8;
}

void backdrop_lights_fireflies(Renderer *r, const Texture *dot, float t, float strength, const BackdropLights *s)
{
    const Uint32 kinds = count(s->firefly_color_count, BACKDROP_LIGHT_COLORS_MAX);
    if (kinds == 0) return;
    for (Uint32 n = 0; n < count(s->fireflies, BACKDROP_LIGHTS_MAX); n++) {
        Uint32 i = SEED_FIREFLY + n;
        /* Home spot, then a wander: two loops at unrelated speeds per axis,
         * so the path never quite repeats and looks like searching. */
        float sp = s->firefly_wander_speed * (0.6f + 0.8f * hash_01(i, 2));
        float wx = SDL_sinf(t * sp + hash_01(i, 3) * 6.283f) * 0.7f + SDL_sinf(t * sp * 2.3f + 1.3f) * 0.3f;
        float wy = SDL_cosf(t * sp * 0.8f + hash_01(i, 4) * 6.283f) * 0.7f + SDL_sinf(t * sp * 1.7f + 4.1f) * 0.3f;
        Vec2  p  = vec2(hash_01(i, 0) * (float)GAME_WIDTH + wx * s->firefly_wander,
                        hash_01(i, 1) * (float)GAME_HEIGHT + wy * s->firefly_wander);
        float lit  = 0.08f + 0.92f * blink(s, t, i);   /* a faint ember between blinks */
        Color c    = s->firefly_colors[n % kinds];
        float size = s->firefly_size * (0.7f + 0.6f * hash_01(i, 5));
        renderer_glow(r, p, size * (0.6f + 0.6f * lit), color_with_alpha(c, s->firefly_alpha * lit * 0.5f * strength));
        renderer_sprite(r, dot, p, size * 0.35f, size * 0.35f, 0.0f, color_with_alpha(c, s->firefly_alpha * lit * strength));
    }
}

void backdrop_lights_spores(Renderer *r, const Texture *dot, float t, float strength, const BackdropLights *s)
{
    const float h = (float)GAME_HEIGHT + 2.0f * s->margin;
    const Uint32 streams = count(s->spore_streams, BACKDROP_LIGHTS_MAX), each = count(s->spores_per_stream, BACKDROP_LIGHTS_MAX);
    for (Uint32 k = 0; k < streams; k++) {
        Uint32 si = SEED_STREAM + k;
        /* The stream's centre sways slowly across its own share of the width. */
        float lane   = ((float)k + 0.5f) / (float)streams * (float)GAME_WIDTH;
        float centre = lane + SDL_sinf(t * 0.05f * (0.7f + hash_01(si, 0)) + hash_01(si, 1) * 6.283f) * (float)GAME_WIDTH * 0.12f;
        for (Uint32 n = 0; n < each; n++) {
            Uint32 i = SEED_SPORE + k * each + n;
            float speed = s->spore_fall_speed * (0.7f + 0.6f * hash_01(i, 0));
            float y = SDL_fmodf(hash_01(i, 1) * h + t * speed, h) - s->margin;
            /* Swirl round the centre line as it falls (a slow helix seen from the side). */
            float swirl = SDL_sinf(t * (0.6f + hash_01(i, 2)) + hash_01(i, 3) * 6.283f);
            float x = centre + (hash_01(i, 4) - 0.5f) * s->spore_stream_width + swirl * s->spore_stream_width * 0.3f;
            float size = s->spore_size * (0.6f + 0.8f * hash_01(i, 5));
            float lit  = 0.6f + 0.4f * swirl;   /* brighter on the "near" side of the swirl */
            renderer_sprite(r, dot, vec2(x, y), size, size, 0.0f, color_with_alpha(s->spore_color, s->spore_alpha * lit * strength));
        }
    }
}

void backdrop_lights_draw(Renderer *r, const Art *art, Uint64 tick, float alpha, float strength,
                          const Color *lights, const BackdropLights *style)
{
    const Texture *dot = art_dot(art);
    if (dot == NULL || strength <= 0.0f) return;
    const float t = backdrop_lights_time(tick, alpha);
    backdrop_lights_motes(r, dot, t, strength, lights, style);
    backdrop_lights_spores(r, dot, t, strength, style);
    backdrop_lights_fireflies(r, dot, t, strength, style);
}
