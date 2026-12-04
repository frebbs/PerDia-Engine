/* =============================================================================
 * physics/ground.c: the height-map ground and the bodies on it (see ground.h)
 * ============================================================================= */

#include "physics/ground.h"

#include <SDL3/SDL.h>
#include "render/neon.h"

void ground_init(Ground *g, float spacing, float origin, float y, float water_drop)
{
    SDL_memset(g, 0, sizeof *g);   /* 'sizeof *g': the size of the Ground it points at, not of the pointer. Zero = every stretch GROUND_LAND */
    g->spacing = spacing;
    g->origin  = origin;
    g->water_y = y + water_drop;
    for (int i = 0; i < GROUND_POINTS; i++) g->y[i] = y;
}

void ground_flat(Ground *g, float width, float y)
{
    ground_init(g, width / (float)(GROUND_POINTS - 1), 0.0f, y, 30.0f);
}

float ground_min_x(const Ground *g)
{
    return g->origin;
}

float ground_max_x(const Ground *g)
{
    return g->origin + g->spacing * (float)(GROUND_POINTS - 1);
}

/* The world x of point 'i'. */
static float point_x(const Ground *g, int i)
{
    return g->origin + (float)i * g->spacing;
}

/* Which stretch 'x' is on: 0 .. GROUND_POINTS - 2, or -1 outside the window. */
static int stretch_at(const Ground *g, float x)
{
    if (!(g->spacing > 0.0f)) return -1;   /* no spacing (a Ground never set up): no stretches. '!(a > 0)' is also true for a NaN */
    const float at = (x - g->origin) / g->spacing;
    if (at < 0.0f || at >= (float)(GROUND_POINTS - 1)) return -1;
    return (int)at;   /* the cast drops the fraction: the point to the left */
}

void ground_raise(Ground *g, float x0, float x1, float height, float ramp)
{
    for (int i = 0; i < GROUND_POINTS; i++) {
        const float x = point_x(g, i);
        /* How far outside [x0, x1] this point is; 0 inside. */
        const float outside = x < x0 ? x0 - x : x > x1 ? x - x1 : 0.0f;
        float k = 1.0f;                       /* the share of 'height' this point gets */
        if (outside > 0.0f) {
            if (ramp <= 0.0f || outside >= ramp) continue;
            k = 1.0f - outside / ramp;
            k = smoothstepf(k);               /* the ramp eases in and out, no sharp corner (core/math.h) */
        }
        g->y[i] -= height * k;                /* minus: up the screen is a smaller y */
    }
}

void ground_water(Ground *g, float x0, float x1, float depth)
{
    for (int i = 0; i + 1 < GROUND_POINTS; i++) {
        /* A stretch is water if it lies wholly between x0 and x1; the points
         * strictly inside the gap drop to the bed, the two banks stay. */
        if (point_x(g, i) < x0 - 0.01f || point_x(g, i + 1) > x1 + 0.01f) continue;
        g->kind[i] = GROUND_WATER;
        if (point_x(g, i) > x0 + 0.01f) g->y[i] = g->water_y + depth;
    }
}

void ground_water_stretches(Ground *g, int first, int count, float depth)
{
    const int end = SDL_min(first + count, GROUND_POINTS - 1);   /* one past the last stretch, kept inside the window */
    for (int i = SDL_max(first, 0); i < end; i++) {
        g->kind[i] = GROUND_WATER;
        if (i > first) g->y[i] = g->water_y + depth;   /* point 'first' is the bank: it stays */
    }
}

void ground_bridge_stretches(Ground *g, int first, int count)
{
    if (first < 0 || count < 1 || first + count > GROUND_POINTS - 1) return;   /* both banks must be points of the window */
    /* The banks' heights are read BEFORE anything is changed. */
    const float y0 = g->y[first], y1 = g->y[first + count];
    for (int i = first; i < first + count; i++) {
        g->kind[i] = GROUND_BRIDGE;
        if (i > first) g->y[i] = lerpf(y0, y1, (float)(i - first) / (float)count);
    }
}

void ground_bridge(Ground *g, float x0, float x1)
{
    /* The banks' heights are read BEFORE anything is changed, then every
     * point between them is put on the straight line from one to the other. */
    const float y0 = ground_y_at(g, x0), y1 = ground_y_at(g, x1);
    for (int i = 0; i + 1 < GROUND_POINTS; i++) {
        if (point_x(g, i) < x0 - 0.01f || point_x(g, i + 1) > x1 + 0.01f) continue;
        g->kind[i] = GROUND_BRIDGE;
        if (point_x(g, i) > x0 + 0.01f) g->y[i] = lerpf(y0, y1, (point_x(g, i) - x0) / SDL_max(x1 - x0, 0.01f));
    }
}

float ground_y_at(const Ground *g, float x)
{
    if (!(g->spacing > 0.0f)) return g->y[0];        /* no spacing: no slope to work out (and no dividing by 0) */
    const float at = (x - g->origin) / g->spacing;   /* which point, as a fraction: 2.25 = a quarter of the way from point 2 to 3 */
    if (at <= 0.0f) return g->y[0];
    if (at >= (float)(GROUND_POINTS - 1)) return g->y[GROUND_POINTS - 1];
    const int i = (int)at;                           /* the point to the left */
    return lerpf(g->y[i], g->y[i + 1], at - (float)i);
}

GroundKind ground_kind_at(const Ground *g, float x)
{
    const int i = stretch_at(g, x);
    return i < 0 ? GROUND_LAND : (GroundKind)g->kind[i];
}

void ground_shift(Ground *g, int stretches)
{
    const int n = SDL_clamp(stretches, -(GROUND_POINTS - 1), GROUND_POINTS - 1);
    if (n == 0) return;
    const int keep = GROUND_POINTS - SDL_abs(n);
    if (n > 0) {
        /* The window moves right: point n becomes point 0. SDL_memmove (not
         * memcpy) because the two ranges overlap inside the same array. */
        const float join = g->y[GROUND_POINTS - 1];
        SDL_memmove(&g->y[0], &g->y[n], sizeof g->y[0] * (size_t)keep);
        SDL_memmove(&g->kind[0], &g->kind[n], sizeof g->kind[0] * (size_t)keep);
        for (int i = keep; i < GROUND_POINTS; i++) g->y[i] = join;
        for (int i = keep - 1; i < GROUND_POINTS; i++) g->kind[i] = GROUND_LAND;
    } else {
        const float join = g->y[0];
        SDL_memmove(&g->y[-n], &g->y[0], sizeof g->y[0] * (size_t)keep);
        SDL_memmove(&g->kind[-n], &g->kind[0], sizeof g->kind[0] * (size_t)keep);
        for (int i = 0; i < -n; i++) {
            g->y[i] = join;
            g->kind[i] = GROUND_LAND;
        }
    }
    g->origin += (float)n * g->spacing;
}

void ground_body_step(GroundBody *b, const Ground *g, const GroundBodyMove *m, float dt)
{
    b->prev_pos = b->pos;
    const bool was_on_ground = b->on_ground;

    /* Sideways first. The ground at the new place may be higher than the
     * feet: a slope. Up to max_climb it is walked up (the landing below
     * lifts the body onto it); steeper than that it is a wall. */
    const float feet_y = b->pos.y + m->feet;
    float nx = clampf(b->pos.x + b->vel.x * dt, m->min_x, m->max_x);
    const float rise = feet_y - ground_y_at(g, nx);          /* > 0: the ground there is above the feet */
    if (rise > m->max_climb * SDL_fabsf(nx - b->pos.x) + 0.5f) nx = b->pos.x;
    b->pos.x = nx;

    /* Then down. Gravity adds to the falling speed every step (that is what
     * makes a jump an arc), up to max_fall. */
    b->vel.y = SDL_min(b->vel.y + m->gravity * dt, m->max_fall);
    b->pos.y += b->vel.y * dt;
    const float surface = ground_y_at(g, b->pos.x);
    const float gap = surface - (b->pos.y + m->feet);        /* > 0: the feet are above the ground */
    const bool landed = gap <= 0.0f;
    /* Walking downhill the ground drops away a little each step: stay on it
     * instead of hopping down it (but never while rising in a jump). */
    const bool followed = was_on_ground && b->vel.y >= 0.0f && gap <= m->snap;
    b->on_ground = landed || followed;
    if (b->on_ground) {
        b->pos.y = surface - m->feet;
        b->vel.y = 0.0f;
    }
    /* Over a gap with the feet under the surface of the water: it fell in. */
    b->in_water = ground_kind_at(g, b->pos.x) == GROUND_WATER && b->pos.y + m->feet > g->water_y;
}

/* One stretch of water: the pool from its surface down, and a line along
 * the surface that ripples with time. */
static void draw_water(const Ground *g, Renderer *r, const GroundStyle *s, float x0, float x1)
{
    const float wy = g->water_y;
    renderer_triangle(r, vec2(x0, wy), vec2(x1, wy), vec2(x1, s->bottom), s->water_fill);
    renderer_triangle(r, vec2(x0, wy), vec2(x1, s->bottom), vec2(x0, s->bottom), s->water_fill);
    /* The ripple is a function of the WORLD x, so neighbouring stretches join up. */
    const float r0 = SDL_sinf(x0 * 0.06f + s->time * 2.5f) * 3.0f, r1 = SDL_sinf(x1 * 0.06f + s->time * 2.5f) * 3.0f;
    neon_line(r, vec2(x0, wy + r0), vec2(x1, wy + r1), s->line_width * 0.7f, s->water_line);
}

void ground_draw_styled(const Ground *g, Renderer *r, const GroundStyle *s)
{
    const bool all = s->view_min == 0.0f && s->view_max == 0.0f;
    for (int i = 0; i + 1 < GROUND_POINTS; i++) {
        const Vec2 a = vec2(point_x(g, i), g->y[i]), b = vec2(point_x(g, i + 1), g->y[i + 1]);
        if (!all && (b.x < s->view_min || a.x > s->view_max)) continue;   /* off the screen: not drawn */
        switch ((GroundKind)g->kind[i]) {
        case GROUND_WATER:
            draw_water(g, r, s, a.x, b.x);
            break;
        case GROUND_BRIDGE:
            /* The water under it, then the deck and a post down from it. */
            draw_water(g, r, s, a.x, b.x);
            neon_line(r, a, b, s->line_width * 1.6f, s->bridge);
            neon_line(r, a, vec2(a.x, a.y + 18.0f), s->line_width * 0.8f, s->bridge);
            break;
        case GROUND_LAND:
        default:
            /* A four-sided slab from the surface down to 'bottom', drawn as
             * two triangles, and the surface line over it. */
            renderer_triangle(r, a, b, vec2(b.x, s->bottom), s->land_fill);
            renderer_triangle(r, a, vec2(b.x, s->bottom), vec2(a.x, s->bottom), s->land_fill);
            neon_line(r, a, b, s->line_width, s->land_line);
            break;
        }
    }
}

void ground_draw(const Ground *g, Renderer *r, float bottom, Color line, Color fill, float line_width)
{
    const GroundStyle style = {
        .land_line = line, .land_fill = fill,
        .water_line = { 0.35f, 0.75f, 1.0f, 1.0f }, .water_fill = { 0.03f, 0.10f, 0.28f, 0.9f },
        .bridge = { 1.0f, 0.75f, 0.35f, 1.0f },
        .line_width = line_width, .bottom = bottom,
    };
    ground_draw_styled(g, r, &style);
}

GroundBodyMove ground_body_move_default(void)
{
    return (GroundBodyMove){ .gravity = 2600.0f, .max_fall = 1800.0f, .max_climb = 1.2f, .snap = 14.0f, .feet = 42.0f,
                       .min_x = 46.0f, .max_x = 1.0e9f };
}

GroundStyle ground_style_default(void)
{
    return (GroundStyle){
        .land_line = { 0.35f, 1.0f, 0.6f, 1.0f }, .land_fill = { 0.02f, 0.10f, 0.07f, 0.92f },
        .water_line = { 0.35f, 0.75f, 1.0f, 1.0f }, .water_fill = { 0.03f, 0.10f, 0.28f, 0.9f },
        .bridge = { 1.0f, 0.75f, 0.35f, 1.0f },
        .line_width = 3.0f, .bottom = 1120.0f,   /* time, view_min and view_max: 0 */
    };
}
