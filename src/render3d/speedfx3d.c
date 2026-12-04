/* =============================================================================
 * render3d/speedfx3d.c: the field of view by speed, the jump tunnel and the
 * spool-up (see speedfx3d.h)
 *
 * THE FIELD OF VIEW is a pure curve (speedfx3_fov, speedfx3_fov_log) and an
 * ease towards it, the same ease as the chase camera's (render3d/chase3d.c):
 * a share 1 - e^(-rate x dt) of the way each tick.
 *
 * THE TUNNEL AND THE SPOOL are built in the camera's own frame (its right,
 * up and forward, from v->basis): rings and lines at distances ahead of the
 * eye. A perspective picture looks the same at any scale, so the distances
 * are in a "unit" of look->scale near planes (40 by default): every point is
 * at least 0.4 units ahead, always in front of the near plane, and a line
 * whose end would not project is simply not drawn.
 *   The rings are spaced 'gap' units apart along the axis and slide towards
 *   the eye as the tunnel flows; one that reaches the eye goes round to the
 *   far end (a modulo), faint at both ends so none pops in or out. The
 *   streaks do the same at their own pace, each placed round the wall by a
 *   hash of the look's seed and its number.
 *
 * Nothing kept, nothing allocated.
 * ============================================================================= */

#include "render3d/speedfx3d.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "core/math.h"

/* ---- the field of view ---- */

float speedfx3_fov(float base_fov, float speed, float ref_speed, float max_extra)
{
    if (!(ref_speed > 0.0f)) return base_fov;   /* also catches a NaN */
    const float k = clampf(SDL_fabsf(speed) / ref_speed, 0.0f, 1.0f);
    return base_fov + max_extra * smoothstepf(k);
}

float speedfx3_fov_log(float base_fov, float speed, float from_speed, float to_speed, float max_extra)
{
    const float size = SDL_fabsf(speed);
    if (!(from_speed > 0.0f) || !(to_speed > from_speed) || !(size > from_speed)) return base_fov;
    /* How many powers of 'to / from' the speed is past from_speed: a share
     * of the way on a log scale (a log of a ratio over the log of the span). */
    const float k = clampf(SDL_logf(size / from_speed) / SDL_logf(to_speed / from_speed), 0.0f, 1.0f);
    return base_fov + max_extra * smoothstepf(k);
}

void speedfx3_fov_place(SpeedFx3Fov *f, float fov)
{
    f->fov = fov;
    f->prev_fov = fov;
}

void speedfx3_fov_follow(SpeedFx3Fov *f, float target, float rate, float dt)
{
    f->prev_fov = f->fov;
    if (!(rate > 0.0f) || !(dt > 0.0f)) return;
    const float share = 1.0f - SDL_expf(-rate * dt);
    f->fov += (target - f->fov) * share;
}

float speedfx3_fov_at(const SpeedFx3Fov *f, float alpha)
{
    return lerpf(f->prev_fov, f->fov, clampf(alpha, 0.0f, 1.0f));
}

/* ---- the look ---- */

/* The caps on what a look may ask for (see SpeedFx3Tunnel). */
enum { MAX_RINGS = 64, MAX_SIDES = 64, MAX_STREAKS = 256, MAX_DASHES = 64 };

SpeedFx3Tunnel speedfx3_tunnel_default(Uint32 seed)
{
    SpeedFx3Tunnel t;
    SDL_zero(t);   /* every byte 0 first, so the struct's padding is never left unset */
    t.rings = 10;
    t.sides = 16;
    t.streaks = 40;
    t.dashes = 12;
    t.scale = 40.0f;
    t.gap = 1.2f;
    t.flow = 40.0f;
    t.width = 1.5f;
    t.seed = seed;
    t.ring = (Color){ 0.5f, 1.0f, 2.0f, 1.0f };
    t.streak_a = (Color){ 0.4f, 1.6f, 2.0f, 1.0f };
    t.streak_b = (Color){ 1.4f, 0.5f, 2.0f, 1.0f };
    t.glow = (Color){ 0.5f, 0.8f, 1.4f, 0.8f };
    t.spool = (Color){ 0.6f, 1.3f, 2.0f, 1.0f };
    return t;
}

/* The tunnel's unit: 'scale' near planes, and never 0 (a camera with no near plane). */
static float fx_unit(const View3R *v, const SpeedFx3Tunnel *look)
{
    return SDL_max(v->base.near * SDL_max(look->scale, 1.0f), 1.0e-6f);
}

/* The point 'd' ahead of the eye, 'radius' from the view's axis at 'angle'
 * round it (0: to the right, a quarter turn: up). */
static Vec3 ahead(const View3R *v, float d, float angle, float radius)
{
    const Basis3 *b = &v->basis;
    const Vec3 side = vec3_add(vec3_scale(b->right, SDL_cosf(angle) * radius), vec3_scale(b->up, SDL_sinf(angle) * radius));
    return vec3_add(v->base.eye, vec3_add(vec3_scale(b->forward, d), side));
}

/* A line between two 3D points, if both project (both in front of the eye). */
static void line3(Renderer *r, const View3R *v, Vec3 a, Vec3 b, float width, Color c)
{
    Vec2 sa, sb;
    if (view3r_project(v, a, &sa, NULL) && view3r_project(v, b, &sb, NULL)) renderer_line(r, sa, sb, width, c);
}

/* A ring of 'sides' lines round the view's axis, 'd' ahead, turned by 'twist'. */
static void ring(Renderer *r, const View3R *v, int sides, float d, float radius, float twist, float width, Color c)
{
    const float step = 2.0f * SDL_PI_F / (float)sides;
    for (int i = 0; i < sides; i++) {
        const float a0 = twist + step * (float)i;
        line3(r, v, ahead(v, d, a0, radius), ahead(v, d, a0 + step, radius), width, c);
    }
}

/* A distance that wraps round 0..length (fmod can give a negative answer). */
static float wrap_distance(float d, float length)
{
    float w = SDL_fmodf(d, length);
    if (w < 0.0f) w += length;
    return w;
}

/* ---- the tunnel ---- */

/* The tunnel at a brightness 'fade' and a 'rush' (how long the streaks are
 * and how thick the rings), both 0..1, flowed 'flow' ring gaps. */
static void draw_tunnel(Renderer *r, const View3R *v, const SpeedFx3Tunnel *look, float fade, float rush, float flow, float time)
{
    if (!(fade > 0.0f)) return;
    const int rings = SDL_clamp(look->rings, 1, MAX_RINGS);
    const int sides = SDL_clamp(look->sides, 3, MAX_SIDES);
    const int streaks = SDL_clamp(look->streaks, 0, MAX_STREAKS);
    const float unit = fx_unit(v, look);
    const float gap = SDL_max(look->gap, 0.05f);
    const float length = (float)rings * gap;   /* the tunnel's depth, in units */
    const float spin = SDL_fmodf(time * 0.2f, 2.0f * SDL_PI_F);
    const float k_fade = SDL_min(fade, 1.0f);
    const float k_rush = clampf(rush, 0.0f, 1.0f);

    for (int i = 0; i < rings; i++) {
        const float d = wrap_distance(((float)i - flow) * gap, length);
        /* Faint far away and just before passing the eye, so none pops. */
        const float k = k_fade * (1.0f - d / length) * smoothstepf(clampf(d / 1.5f, 0.0f, 1.0f));
        ring(r, v, sides, (d + 0.4f) * unit, unit, spin + 0.4f * d, look->width + k_rush, color_scale(look->ring, k));
    }
    const Uint32 base = hash_mix_u32(look->seed);
    for (int i = 0; i < streaks; i++) {
        const Uint32 id = base + (Uint32)i;
        const float angle = hash_01(id, 10) * 2.0f * SDL_PI_F + spin;
        const float radius = unit * (0.7f + 0.4f * hash_01(id, 11));
        const float rate = 1.0f + hash_01(id, 12);   /* streaks flow at their own pace */
        const float d = wrap_distance(hash_01(id, 13) * length - flow * gap * rate, length);
        const float len = 0.5f + 3.0f * k_rush;
        const float k = k_fade * (1.0f - d / length);
        const Color c = color_scale((i & 1) ? look->streak_b : look->streak_a, k);
        line3(r, v, ahead(v, (d + 0.4f) * unit, angle, radius), ahead(v, (d + 0.4f + len) * unit, angle, radius), look->width, c);
    }
    Vec2 centre;
    if (view3r_project(v, ahead(v, length * unit * 4.0f, 0.0f, 0.0f), &centre, NULL)) {
        const Color g = look->glow;
        renderer_glow(r, centre, 60.0f + 80.0f * k_rush, (Color){ g.r * k_fade, g.g * k_fade, g.b * k_fade, g.a * k_fade });
    }
}

void speedfx3_draw_tunnel(Renderer *r, const View3R *v, const SpeedFx3Tunnel *look, float intensity, float flow, float time)
{
    draw_tunnel(r, v, look, intensity, intensity, flow, time);
}

float speedfx3_jump_fade(float progress)
{
    if (!(progress > 0.0f) || !(progress < 1.0f)) return 0.0f;
    return smoothstepf(clampf(progress / 0.12f, 0.0f, 1.0f)) * smoothstepf(clampf((1.0f - progress) / 0.15f, 0.0f, 1.0f));
}

float speedfx3_jump_travel(float progress)
{
    const float p = clampf(progress, 0.0f, 1.0f);
    return p - SDL_sinf(2.0f * SDL_PI_F * p) / (2.0f * SDL_PI_F);
}

void speedfx3_draw_jump(Renderer *r, const View3R *v, const SpeedFx3Tunnel *look, float progress, float time)
{
    const float fade = speedfx3_jump_fade(progress);
    if (fade <= 0.0f) return;
    /* The flow: the jump's travel x the look's whole flow, plus a slow
     * drift with the time, so the tunnel moves even while progress holds. */
    const float flow = look->flow * speedfx3_jump_travel(progress) + time * 0.3f;
    draw_tunnel(r, v, look, fade, SDL_sinf(SDL_PI_F * progress), flow, time);
}

/* ---- the spool ---- */

void speedfx3_draw_spool(Renderer *r, const View3R *v, const SpeedFx3Tunnel *look, float amount, float time)
{
    if (!(amount > 0.0f)) return;
    const float a = SDL_min(amount, 1.0f);
    const int dashes = SDL_clamp(look->dashes, 0, MAX_DASHES);
    const int sides = SDL_clamp(look->sides, 3, MAX_SIDES);
    const float unit = fx_unit(v, look);
    const float far = 20.0f * unit;
    /* Dashes running in from the edge of the view to the point ahead,
     * faster and longer as the spool builds. */
    const float pace = 0.5f + 2.0f * a;
    const Uint32 base = hash_mix_u32(look->seed);
    for (int i = 0; i < dashes; i++) {
        const float angle = 2.0f * SDL_PI_F * (float)i / (float)dashes;
        const float s = SDL_fmodf(time * pace + hash_01(base + (Uint32)i, 20), 1.0f);
        const float s1 = SDL_min(1.0f, s + 0.15f + 0.25f * a);
        /* Along the dash: from 1.5 units ahead and 1.6 out, in to the point. */
        const Vec3 p0 = ahead(v, lerpf(1.5f * unit, far, s), angle, lerpf(1.6f * unit, 0.0f, s));
        const Vec3 p1 = ahead(v, lerpf(1.5f * unit, far, s1), angle, lerpf(1.6f * unit, 0.0f, s1));
        line3(r, v, p0, p1, look->width - 0.5f + a, color_scale(look->spool, a * (1.0f - 0.5f * s)));
    }
    /* The ring ahead, shrinking and pulsing faster as the drive fills. */
    const float pulse = 0.5f + 0.5f * SDL_sinf(SDL_fmodf(time * (4.0f + 14.0f * a), 2.0f * SDL_PI_F));
    const float radius = unit * (0.9f - 0.5f * a) * (1.0f + 0.08f * pulse);
    ring(r, v, sides, 6.0f * unit, radius, SDL_fmodf(time, 2.0f * SDL_PI_F), look->width + a, color_scale(look->spool, a * (0.6f + 0.6f * pulse)));
    Vec2 centre;
    if (view3r_project(v, ahead(v, far, 0.0f, 0.0f), &centre, NULL)) {
        const Color g = look->glow;
        const float k = a * (0.8f + 0.2f * pulse);
        renderer_glow(r, centre, 12.0f + 50.0f * k, (Color){ g.r * a * 1.2f, g.g * a * 1.2f, g.b * a * 1.2f, g.a * a });
    }
}
