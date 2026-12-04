/* =============================================================================
 * ui/ui_backdrop.c: the backdrops drawn in code (see ui_backdrop.h)
 *
 * NOTHING IS STORED. Star number 7 of seed 3 is at the same place every
 * frame because its place is a HASH of (3, 7): a function that turns two
 * numbers into a well-scrambled third (core/hash.h). What moves is worked
 * out from the time: a star's place is "where it started, plus its speed
 * times the time, folded back into the picture". So a backdrop needs no
 * update, no array of stars and no start-up; drawing it at time 100 does
 * not need the 6000 frames before.
 *
 * Each kind is a short function below; ui_backdrop_draw picks one. The
 * counts are fixed tables (STAR_MAX, GRID_ROWS ...) and the vertex budget
 * in ui_backdrop.h is their sum, checked by tests/test_ui_backdrop.c.
 * ============================================================================= */

#include "ui/ui_backdrop.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/hash.h"
#include "core/math.h"
#include "render/color.h"
#include "render/layer.h"

/* The most of each thing, at 'amount' 1. Six vertices a star or a line,
 * 72 a glow (render/renderer.h: renderer_glow is 24 triangles). */
enum {
    STAR_MAX     = 420,   /* a STARS field: 2520 vertices */
    GRID_ROWS    = 22,    /* lines across the floor */
    GRID_COLUMNS = 20,    /* lines running to the horizon, each side of the middle one */
    GRID_PIECES  = 3,     /* each of those is drawn in pieces, dimmer towards the horizon */
    GLOW_MAX     = 10,    /* a NEBULA's glows: 720 vertices */
    NEBULA_STARS = 120,   /* ...and its stars: 720 more */
};

/* One depth of the star field: its share of the stars, how fast it drifts
 * (the nearest: 1), a star's size and its brightness. Far to near. */
typedef struct StarDepth {
    float share, speed, size_min, size_max, bright;
} StarDepth;
static const StarDepth STAR_DEPTHS[] = {
    { 0.60f, 0.25f, 1.6f, 2.4f, 0.45f },
    { 0.30f, 0.55f, 2.2f, 3.4f, 0.70f },
    { 0.10f, 1.00f, 3.2f, 4.8f, 1.00f },
};
enum { STAR_DEPTH_COUNT = sizeof STAR_DEPTHS / sizeof STAR_DEPTHS[0] };

static const float STAR_EDGE = 8.0f;   /* stars wrap this far outside the picture, so none pops in at an edge */

/* 'v' folded into 0 .. range, for negative v too (fmodf keeps the sign). */
static float wrap(float v, float range)
{
    const float m = SDL_fmodf(v, range);
    return m < 0.0f ? m + range : m;
}

static float clamp01(float v)
{
    return SDL_clamp(v, 0.0f, 1.0f);
}

/* The sky: the whole picture, 'top' blending down to 'bottom'. */
static void draw_sky(Renderer *r, const UiBackdrop *b)
{
    if (b->top.a <= 0.0f && b->bottom.a <= 0.0f) return;
    const Color corners[4] = { b->top, b->top, b->bottom, b->bottom };   /* top-left, top-right, bottom-right, bottom-left */
    renderer_rect_gradient(r, vec2(0.0f, 0.0f), vec2((float)GAME_WIDTH, (float)GAME_HEIGHT), corners);
}

/* Which depth star 'i' of 'count' is in, by its number alone: the first
 * 60% are the far ones, the next 30% the middle, the rest the near. */
static const StarDepth *star_depth(int i, int count)
{
    const float place = ((float)i + 0.5f) / (float)count;   /* 0..1 through the stars */
    float edge = 0.0f;
    for (int d = 0; d < STAR_DEPTH_COUNT - 1; d++) {
        edge += STAR_DEPTHS[d].share;
        if (place < edge) return &STAR_DEPTHS[d];
    }
    return &STAR_DEPTHS[STAR_DEPTH_COUNT - 1];
}

/* 'count' stars of 'b', drifting at 'speed'. Everything about a star but
 * its depth comes from hashes of the seed and its number. */
static void draw_stars(Renderer *r, const UiBackdrop *b, float time, int count, float speed)
{
    const float w = (float)GAME_WIDTH + 2.0f * STAR_EDGE, h = (float)GAME_HEIGHT + 2.0f * STAR_EDGE;
    const float dx = SDL_cosf(b->angle) * speed * time, dy = SDL_sinf(b->angle) * speed * time;
    const float strength = clamp01(b->strength);
    const bool still = r->style.reduce_flashing;
    for (int i = 0; i < count; i++) {
        const StarDepth *d = star_depth(i, count);
        const Uint32 id = hash_mix_u32(b->seed) + (Uint32)i;   /* this star's own number: every hash below starts from it */
        const float x = wrap(hash_01(id, 1) * w + dx * d->speed, w) - STAR_EDGE;
        const float y = wrap(hash_01(id, 2) * h + dy * d->speed, h) - STAR_EDGE;
        const float size = d->size_min + (d->size_max - d->size_min) * hash_01(id, 3);
        /* The twinkle: each star on its own rhythm and phase. Held still
         * (at its average) when flashing is to be reduced. */
        const float beat = SDL_sinf(time * (0.8f + 2.4f * hash_01(id, 4)) + hash_01(id, 5) * SDL_PI_F * 2.0f);
        const float twinkle = still ? 0.8f : 0.8f + 0.2f * beat;
        Color c = hash_01(id, 6) < 0.2f ? b->ink2 : b->ink;
        c.a *= d->bright * twinkle * strength;
        renderer_rect(r, vec2(x, y), size, size, c);
    }
}

/* The floor of lines. A row at depth d (1: under the eye's feet, at the
 * bottom edge) is drawn at horizon + (bottom - horizon) / d: twice as far,
 * half as low. That one division is the whole of the perspective. */
static void draw_grid(Renderer *r, const UiBackdrop *b, float time)
{
    const float w = (float)GAME_WIDTH, h = (float)GAME_HEIGHT, cx = w * 0.5f;
    const float horizon = h * 0.56f, drop = h - horizon;
    const float amount = clamp01(b->amount), strength = clamp01(b->strength);
    const int rows = 6 + (int)((float)(GRID_ROWS - 6) * amount);
    const int columns = 6 + (int)((float)(GRID_COLUMNS - 6) * amount);
    const int half_columns = columns / 2;   /* whole columns each side of the middle */
    const float cell = w / (float)(half_columns + 2);   /* the squares' width at the bottom edge */

    /* The horizon's glow: a band fading upwards and one fading downwards. */
    Color glow = b->ink2, none = b->ink2;
    glow.a *= 0.45f * strength;
    none.a = 0.0f;
    const Color above[4] = { none, none, glow, glow }, below[4] = { glow, glow, none, none };
    renderer_rect_gradient(r, vec2(0.0f, horizon - 170.0f), vec2(w, horizon), above);
    renderer_rect_gradient(r, vec2(0.0f, horizon), vec2(w, horizon + 110.0f), below);

    /* The rows slide towards the eye: every row's depth shrinks by the
     * same share of a square, and the share starts again at 1. */
    const float slide = wrap(time * b->speed, 1.0f);
    for (int k = 0; k < rows; k++) {
        const float d = (float)(k + 1) - slide + 0.02f;   /* never 0: the nearest row is just below the picture */
        const float y = horizon + drop / d;
        if (y > h + 4.0f) continue;
        Color c = b->ink;
        c.a *= strength * (1.0f - (float)k / (float)rows);   /* fainter with distance */
        renderer_line(r, vec2(0.0f, y), vec2(w, y), SDL_max(3.0f / SDL_sqrtf(d), 1.0f), c);
    }
    /* The lines running away: straight from the bottom edge to the far end
     * of the floor, where they nearly meet. In pieces, each fainter. */
    const float far = (float)rows;
    for (int j = -columns; j <= columns; j++) {
        for (int p = 0; p < GRID_PIECES; p++) {
            /* Piece p runs between two depths; the depths are spaced so the pieces look alike in length. */
            const float d0 = SDL_powf(far, (float)p / (float)GRID_PIECES), d1 = SDL_powf(far, (float)(p + 1) / (float)GRID_PIECES);
            Color c = b->ink;
            c.a *= strength * (0.9f - 0.3f * (float)p);
            renderer_line(r, vec2(cx + (float)j * cell / d0, horizon + drop / d0),
                          vec2(cx + (float)j * cell / d1, horizon + drop / d1), p == 0 ? 2.0f : 1.5f, c);
        }
    }
}

/* The glows: each wanders round a place of its own on a slow loop (a sine
 * across, a cosine up and down, at two unrelated rates). */
static void draw_nebula(Renderer *r, const UiBackdrop *b, float time)
{
    const float w = (float)GAME_WIDTH, h = (float)GAME_HEIGHT;
    const float amount = clamp01(b->amount), strength = clamp01(b->strength);
    const int glows = 3 + (int)((float)(GLOW_MAX - 3) * amount);
    const float t = time * b->speed;
    for (int i = 0; i < glows; i++) {
        const Uint32 id = hash_mix_u32(b->seed ^ 0xA53C9E1Du) + (Uint32)i;
        const float x = hash_01(id, 1) * w + SDL_sinf(t * (0.03f + 0.07f * hash_01(id, 3)) + hash_01(id, 5) * 6.283f) * (140.0f + 200.0f * hash_01(id, 7));
        const float y = hash_01(id, 2) * h + SDL_cosf(t * (0.03f + 0.07f * hash_01(id, 4)) + hash_01(id, 6) * 6.283f) * (90.0f + 140.0f * hash_01(id, 8));
        const float radius = (280.0f + 360.0f * hash_01(id, 9)) * (1.0f + 0.06f * SDL_sinf(t * 0.11f + (float)i));
        Color c = color_lerp(b->ink, b->ink2, hash_01(id, 10));
        c.a *= strength * (0.16f + 0.16f * hash_01(id, 11));
        renderer_glow(r, vec2(x, y), radius, c);
    }
    /* A few stars over them, in white so they read against either colour. */
    UiBackdrop stars = *b;
    stars.ink = stars.ink2 = (Color){ 0.85f, 0.9f, 1.0f, 1.0f };
    stars.angle = SDL_PI_F;
    draw_stars(r, &stars, time, 30 + (int)((float)(NEBULA_STARS - 30) * amount), 4.0f * b->speed);
}

/* The veil over the live world: one rectangle, coming on smoothly. */
static void draw_dim(Renderer *r, const UiBackdrop *b, float time)
{
    const float on = b->fade > 0.0f ? smoothstepf(clamp01(time / b->fade)) : 1.0f;
    Color c = b->top;
    c.a = clamp01(b->strength) * on;
    if (c.a <= 0.0f) return;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), (float)GAME_WIDTH, (float)GAME_HEIGHT, c);
}

void ui_backdrop_draw(Renderer *r, const UiBackdrop *b, float time)
{
    if (b->kind <= UI_BACKDROP_NONE || b->kind >= UI_BACKDROP_KIND_COUNT) return;
    /* The layer: the scene's for a picture; for the veil, the layer the
     * interface over it is drawn in. The one in force comes back after. */
    const RenderLayer layer = (b->kind == UI_BACKDROP_DIM && !b->in_scene) ? RENDER_LAYER_UI : RENDER_LAYER_SCENE;
    const RenderLayer before = renderer_set_layer(r, layer);
    if (b->kind != UI_BACKDROP_DIM) draw_sky(r, b);
    switch (b->kind) {
    case UI_BACKDROP_STARS:  draw_stars(r, b, time, 60 + (int)((float)(STAR_MAX - 60) * clamp01(b->amount)), b->speed); break;
    case UI_BACKDROP_GRID:   draw_grid(r, b, time); break;
    case UI_BACKDROP_NEBULA: draw_nebula(r, b, time); break;
    case UI_BACKDROP_DIM:    draw_dim(r, b, time); break;
    default: break;   /* a GRADIENT is its sky */
    }
    renderer_set_layer(r, before);
}

/* ---- The ready-made ones ------------------------------------------------------ */

/* A description with every field zero but the kind and full strength. */
static UiBackdrop blank(UiBackdropKind kind)
{
    UiBackdrop b;
    SDL_zero(b);   /* every byte, the spare ones too */
    b.kind = kind;
    b.strength = 1.0f;
    return b;
}

UiBackdrop ui_backdrop_gradient(Color top, Color bottom)
{
    UiBackdrop b = blank(UI_BACKDROP_GRADIENT);
    b.top = top;
    b.bottom = bottom;
    return b;
}

UiBackdrop ui_backdrop_stars(Uint32 seed)
{
    UiBackdrop b = blank(UI_BACKDROP_STARS);
    b.seed = seed;
    b.top = (Color){ 0.0f, 0.005f, 0.02f, 1.0f };
    b.bottom = (Color){ 0.015f, 0.02f, 0.06f, 1.0f };
    b.ink = (Color){ 0.75f, 0.85f, 1.0f, 1.0f };
    b.ink2 = (Color){ 1.0f, 0.8f, 0.55f, 1.0f };
    b.amount = 0.7f;
    b.speed = 18.0f;
    b.angle = SDL_PI_F;   /* to the left */
    return b;
}

UiBackdrop ui_backdrop_grid(void)
{
    UiBackdrop b = blank(UI_BACKDROP_GRID);
    b.top = (Color){ 0.01f, 0.0f, 0.04f, 1.0f };
    b.bottom = (Color){ 0.03f, 0.0f, 0.07f, 1.0f };
    b.ink = (Color){ 0.2f, 0.85f, 1.0f, 1.0f };
    b.ink2 = (Color){ 1.0f, 0.2f, 0.75f, 1.0f };
    b.amount = 0.6f;
    b.speed = 0.5f;
    b.strength = 0.7f;
    return b;
}

UiBackdrop ui_backdrop_nebula(Uint32 seed)
{
    UiBackdrop b = blank(UI_BACKDROP_NEBULA);
    b.seed = seed;
    b.top = (Color){ 0.005f, 0.0f, 0.02f, 1.0f };
    b.bottom = (Color){ 0.0f, 0.01f, 0.03f, 1.0f };
    b.ink = (Color){ 0.5f, 0.2f, 1.0f, 1.0f };
    b.ink2 = (Color){ 0.1f, 0.8f, 0.75f, 1.0f };
    b.amount = 0.6f;
    b.speed = 1.0f;
    b.strength = 0.8f;
    return b;
}

UiBackdrop ui_backdrop_dim(float strength, float fade)
{
    UiBackdrop b = blank(UI_BACKDROP_DIM);
    b.top = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    b.strength = strength;
    b.fade = fade;
    return b;
}
