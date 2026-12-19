/* =============================================================================
 * render3d/props3d_controls.c: a switch and a lift's platform (see props3d_controls.h)
 *
 * Both are posed boxes (render3d/shape3d.h). The lever's box is placed in a
 * frame of its own, turned about the plate's x axis by the throw, so the
 * same box swings from down to up.
 * ============================================================================= */
#include "render3d/props3d_controls.h"

#include <SDL3/SDL.h>

Props3Switch props3_switch_default(void)
{
    return (Props3Switch){
        .width = 0.3f, .height = 0.44f, .depth = 0.05f, .lever_length = 0.22f, .throw_angle = 0.7f,
        .plate = { { 0.22f, 0.23f, 0.25f, 1 }, 0.0f }, .lever = { { 0.12f, 0.12f, 0.13f, 1 }, 0.0f },
        .knob = { { 0.85f, 0.2f, 0.1f, 1 }, 0.1f },
        .lamp_off = { { 1.0f, 0.15f, 0.1f, 1 }, 1.6f }, .lamp_on = { { 0.2f, 1.0f, 0.35f, 1 }, 1.8f },
    };
}

void props3_switch(Depth3 *d, const Frame3 *f, const Props3Switch *s, float lever)
{
    const float t = SDL_clamp(lever, 0.0f, 1.0f);
    const float hw = s->width * 0.5f, hh = s->height * 0.5f, hd = s->depth * 0.5f;
    shape_box_in(d, f, vec3(0, 0, hd), vec3(hw, hh, hd), s->plate);
    shape_box_in(d, f, vec3(0, -hh * 0.15f, s->depth + 0.01f), vec3(hw * 0.35f, hh * 0.35f, 0.01f), s->lever);   /* the pivot's housing */
    /* The lamp: off's colour to on's as the lever goes. */
    const Paint lamp = { { s->lamp_off.color.r + (s->lamp_on.color.r - s->lamp_off.color.r) * t,
                           s->lamp_off.color.g + (s->lamp_on.color.g - s->lamp_off.color.g) * t,
                           s->lamp_off.color.b + (s->lamp_on.color.b - s->lamp_off.color.b) * t, 1 },
                         s->lamp_off.glow + (s->lamp_on.glow - s->lamp_off.glow) * t };
    shape_box_in(d, f, vec3(0, hh * 0.7f, s->depth + 0.005f), vec3(hw * 0.25f, 0.025f, 0.008f), lamp);
    /* The lever: straight out along z, leaning down (off) or up (on) about x. */
    const float a = s->throw_angle * (2.0f * t - 1.0f);
    const Vec3 out = frame3_dir(f, vec3(0, SDL_sinf(a), SDL_cosf(a)));
    const Vec3 up = frame3_dir(f, vec3(0, SDL_cosf(a), -SDL_sinf(a)));
    const Frame3 arm = frame3_axes(frame3_point(f, vec3(0, -hh * 0.15f, s->depth + 0.02f)), f->x, up, out);
    const Frame3 arm_s = frame3_scaled(arm, f->s);
    shape_box_in(d, &arm_s, vec3(0, 0, s->lever_length * 0.5f), vec3(0.015f, 0.015f, s->lever_length * 0.5f), s->lever);
    shape_box_in(d, &arm_s, vec3(0, 0, s->lever_length), vec3(0.03f, 0.03f, 0.03f), s->knob);
}

Props3Platform props3_platform_default(void)
{
    return (Props3Platform){
        .deck = { { 0.34f, 0.35f, 0.37f, 1 }, 0.0f }, .body = { { 0.12f, 0.13f, 0.15f, 1 }, 0.0f },
        .stripe = { { 0.95f, 0.75f, 0.1f, 1 }, 0.05f }, .rim = { { 1.0f, 0.6f, 0.15f, 1 }, 2.5f }, .stripe_width = 0.12f,
    };
}

void props3_platform(Depth3 *d, Vec3 lo, Vec3 hi, const Props3Platform *p, float moving)
{
    const Vec3 c = vec3_scale(vec3_add(lo, hi), 0.5f), h = vec3_scale(vec3_sub(hi, lo), 0.5f);
    const Frame3 f = frame3_yaw(vec3(c.x, lo.y, c.z), 0.0f);
    const float sw = SDL_min(p->stripe_width, SDL_min(h.x, h.z) * 0.5f);
    shape_box_in(d, &f, vec3(0, h.y - 0.01f, 0), vec3(h.x, h.y - 0.01f, h.z), p->body);
    shape_box_in(d, &f, vec3(0, h.y * 2.0f - 0.005f, 0), vec3(h.x - sw, 0.005f, h.z - sw), p->deck);
    /* The four stripes round the deck's edge. */
    shape_box_in(d, &f, vec3(0, h.y * 2.0f - 0.005f, h.z - sw * 0.5f), vec3(h.x, 0.005f, sw * 0.5f), p->stripe);
    shape_box_in(d, &f, vec3(0, h.y * 2.0f - 0.005f, -h.z + sw * 0.5f), vec3(h.x, 0.005f, sw * 0.5f), p->stripe);
    shape_box_in(d, &f, vec3(h.x - sw * 0.5f, h.y * 2.0f - 0.005f, 0), vec3(sw * 0.5f, 0.005f, h.z - sw), p->stripe);
    shape_box_in(d, &f, vec3(-h.x + sw * 0.5f, h.y * 2.0f - 0.005f, 0), vec3(sw * 0.5f, 0.005f, h.z - sw), p->stripe);
    const float k = SDL_clamp(moving, 0.0f, 1.0f);
    if (k <= 0.0f) return;
    const Paint rim = { p->rim.color, p->rim.glow * k };
    shape_box_in(d, &f, vec3(0, h.y * 2.0f - 0.03f, 0), vec3(h.x + 0.01f, 0.02f, h.z + 0.01f), rim);
}
