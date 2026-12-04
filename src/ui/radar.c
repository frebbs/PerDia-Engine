/* =============================================================================
 * ui/radar.c: a radar centred on the craft (see radar.h)
 *
 * The arithmetic is the orbit example's draw_radar, operation for
 * operation, so it draws the same vertices.
 * ============================================================================= */

#include "ui/radar.h"

#include "core/math.h"
#include "render/neon.h"

static const float RANGE_LEAST = 1e-6f;   /* a range of 0 would divide by zero: this is as near as it gets */

void radar_begin(Radar *rd, Renderer *r, Vec2 centre, Vec3 pos, const Basis3 *basis, const RadarStyle *s)
{
    *rd = (Radar){ .centre = centre, .radius = s->radius, .scale = s->radius / SDL_max(s->range, RANGE_LEAST), .pos = pos, .basis = *basis };
    renderer_glow(r, centre, s->radius * s->back_scale, s->back);
    neon_ring_plain(r, centre, s->radius, s->rim_segments, s->rim_width, s->rim);
    neon_ring_plain(r, centre, s->radius * 0.5f, s->inner_segments, s->inner_width, s->inner);
}

Vec2 radar_point(const Radar *rd, Vec3 p, Vec3 *local)
{
    const Vec3 l = basis3_to_local(&rd->basis, vec3_sub(p, rd->pos));
    if (local != NULL) *local = l;
    /* The screen's y grows down; ahead (local z) is up the radar. */
    return vec2(rd->centre.x + l.x * rd->scale, rd->centre.y - l.z * rd->scale);
}

void radar_segment(const Radar *rd, Renderer *r, Vec3 a, Vec3 b, float width, Color color)
{
    const Vec2 p0 = radar_point(rd, a, NULL), p1 = radar_point(rd, b, NULL);
    if (vec2_length(vec2_sub(p0, rd->centre)) < rd->radius && vec2_length(vec2_sub(p1, rd->centre)) < rd->radius) renderer_line(r, p0, p1, width, color);
}

void radar_blips(const Radar *rd, Renderer *r, const HudBlip *blips, int count, const RadarStyle *s)
{
    const float rad = rd->radius;
    for (int i = 0; i < count; i++) {
        Vec3 l;
        Vec2 p = radar_point(rd, blips[i].pos, &l);
        const Vec2 off = vec2_sub(p, rd->centre);
        const float len = vec2_length(off);
        if (len > rad) p = vec2_add(rd->centre, vec2_scale(off, rad / len));   /* far ones sit on the rim */
        const Color col = blips[i].color;
        const float stalk = clampf(-l.y * rd->scale, -rad * s->stalk_max, rad * s->stalk_max);
        renderer_line(r, p, vec2(p.x, p.y + stalk), s->stalk_width, color_scale(col, s->stalk_dim));
        renderer_rect(r, p, blips[i].size, blips[i].size, col);
    }
}

void radar_marker(const Radar *rd, Renderer *r, const RadarStyle *s)
{
    const Vec2 c = rd->centre;
    renderer_line(r, vec2(c.x, c.y - s->marker_nose), vec2(c.x - s->marker_wing, c.y + s->marker_wing), s->marker_width, s->marker);
    renderer_line(r, vec2(c.x, c.y - s->marker_nose), vec2(c.x + s->marker_wing, c.y + s->marker_wing), s->marker_width, s->marker);
}

RadarStyle radar_style_default(void)
{
    return (RadarStyle){
        .radius = 110.0f, .range = 2400.0f,
        .back = { 0.0f, 0.05f, 0.1f, 0.6f }, .back_scale = 1.1f,
        .rim = { 0.3f, 0.6f, 0.8f, 0.8f }, .rim_width = 1.5f, .rim_segments = 40,
        .inner = { 0.15f, 0.3f, 0.4f, 0.8f }, .inner_width = 1.0f, .inner_segments = 28,   /* the rim's colour x 0.5 (color_scale keeps alpha) */
        .stalk_width = 1.5f, .stalk_dim = 0.6f, .stalk_max = 0.5f,
        .marker = { 0.3f, 0.9f, 1.0f, 1.0f }, .marker_width = 2.0f, .marker_nose = 9.0f, .marker_wing = 6.0f,
    };
}
