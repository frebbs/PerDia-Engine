/* =============================================================================
 * ui/cockpit.c: a canopy frame and dash gauges over a 3D view (see cockpit.h)
 *
 * Every shape is worked out in the unleaned picture first (curves sampled
 * into small local arrays of points), and each point goes through
 * cockpit_point just before it is drawn, so the whole cockpit leans and
 * shakes as one. The arrays are fixed-size locals on the stack: nothing is
 * allocated, nothing outlives a call.
 *
 * The curves are quadratic Beziers: from p0 to p2 pulled towards a control
 * point c. Their middle (t = 1/2) is (p0 + 2c + p2) / 4, so a control point
 * set at the straight middle plus TWICE the wanted amount moves the curve's
 * middle by exactly that amount (the style's curve numbers).
 * ============================================================================= */

#include "ui/cockpit.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"

enum {
    MAX_SEGMENTS = 48,                     /* a curve's pieces at most: the local arrays' size */
    MAX_POINTS   = MAX_SEGMENTS + 1,
    GLASS_POINTS = 4 * MAX_POINTS,         /* the glass's outline: two struts, the bow, the dash */
    MAX_RUNGS    = 24,                     /* the attitude ladder's rungs above and below the horizon, at most */
};

/* Is 'c' drawn at all? A piece whose colour has no opacity is left out. */
static bool visible(Color c)
{
    return c.a > 0.0f;
}

static int segments_of(const CockpitStyle *s)
{
    return SDL_clamp(s->segments, 1, MAX_SEGMENTS);
}

Vec2 cockpit_point(const CockpitStyle *s, const CockpitPose *pose, Vec2 p)
{
    const float c = SDL_cosf(pose->roll), sn = SDL_sinf(pose->roll);
    const float x = p.x - s->pivot.x, y = p.y - s->pivot.y;
    /* The screen's y grows down, so this standard turn goes CLOCKWISE on the screen for a positive roll. */
    return vec2(s->pivot.x + x * c - y * sn + pose->offset.x, s->pivot.y + x * sn + y * c + pose->offset.y);
}

/* A quadratic Bezier from p0 to p2 whose middle is moved by 'bend' from the
 * straight line's middle, sampled into 'out' (n + 1 points). */
static void curve(Vec2 p0, Vec2 bend, Vec2 p2, int n, Vec2 *out)
{
    const Vec2 c = vec2((p0.x + p2.x) * 0.5f + 2.0f * bend.x, (p0.y + p2.y) * 0.5f + 2.0f * bend.y);
    for (int i = 0; i <= n; i++) {
        const float t = (float)i / (float)n, u = 1.0f - t;
        out[i] = vec2(u * u * p0.x + 2.0f * u * t * c.x + t * t * p2.x, u * u * p0.y + 2.0f * u * t * c.y + t * t * p2.y);
    }
}

/* The dash line's height at 'x' (unleaned): its curve runs straight across
 * in x, so x gives its t directly. */
static float dash_y_at(const CockpitStyle *s, float x)
{
    const float x0 = -s->overscan, x2 = (float)GAME_WIDTH + s->overscan;
    const float t = clampf((x - x0) / SDL_max(x2 - x0, 1.0f), 0.0f, 1.0f);
    return s->dash_y - 4.0f * s->dash_rise * t * (1.0f - t);   /* the middle (t = 1/2) is dash_rise above */
}

/* One strut's centre line, foot to head; 'side' -1 for the left, +1 for the right. */
static void strut_line(const CockpitStyle *s, float side, int n, Vec2 *out)
{
    const float mid = (float)GAME_WIDTH * 0.5f;
    const float foot_x = mid + side * (mid - s->strut_foot), head_x = mid + side * (mid - s->strut_head);
    const Vec2 foot = vec2(foot_x, dash_y_at(s, foot_x)), head = vec2(head_x, s->bow_y);
    const Vec2 along = vec2_sub(head, foot);
    const float len = SDL_max(vec2_length(along), 1e-3f);
    Vec2 out_dir = vec2(-along.y / len, along.x / len);   /* across the strut... */
    if (out_dir.x * side < 0.0f) out_dir = vec2_scale(out_dir, -1.0f);   /* ...towards its own side of the screen */
    curve(foot, vec2_scale(out_dir, s->strut_curve), head, n, out);
}

/* The bow's centre line, from the left strut's head to the right's. */
static void bow_line(const CockpitStyle *s, int n, Vec2 *out)
{
    const float mid = (float)GAME_WIDTH * 0.5f;
    curve(vec2(s->strut_head, s->bow_y), vec2(0.0f, s->bow_curve), vec2(mid + (mid - s->strut_head), s->bow_y), n, out);
}

/* A band 'width' across along the line 'p' (n + 1 points): its two edges
 * into 'a' and 'b', turned by the pose. */
static void band_edges(const CockpitStyle *s, const CockpitPose *pose, const Vec2 *p, int n, float width, Vec2 *a, Vec2 *b)
{
    for (int i = 0; i <= n; i++) {
        const Vec2 d = vec2_sub(p[SDL_min(i + 1, n)], p[SDL_max(i - 1, 0)]);
        const float len = SDL_max(vec2_length(d), 1e-3f);
        const Vec2 across = vec2(-d.y / len * width * 0.5f, d.x / len * width * 0.5f);
        a[i] = cockpit_point(s, pose, vec2_add(p[i], across));
        b[i] = cockpit_point(s, pose, vec2_sub(p[i], across));
    }
}

/* A solid band and its two neon edges. */
static void draw_band(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, const Vec2 *p, int n, float width, bool edges)
{
    if (width <= 0.0f) return;
    Vec2 a[MAX_POINTS], b[MAX_POINTS];   /* local arrays: gone when the function returns */
    band_edges(s, pose, p, n, width, a, b);
    for (int i = 0; i < n; i++) {
        if (visible(s->fill)) {
            renderer_triangle(r, a[i], a[i + 1], b[i + 1], s->fill);
            renderer_triangle(r, a[i], b[i + 1], b[i], s->fill);
        }
        if (edges) {
            neon_line(r, a[i], a[i + 1], s->line_width, s->line);
            neon_line(r, b[i], b[i + 1], s->line_width, s->line);
        }
    }
}

/* The tint over the glass: a fan of triangles from inside the frame to its
 * outline (up the left strut, across the bow, down the right strut, back
 * along the dash). */
static void draw_glass(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, int n)
{
    if (!visible(s->glass)) return;
    Vec2 ring[GLASS_POINTS], line[MAX_POINTS];
    int count = 0;
    strut_line(s, -1.0f, n, line);
    for (int i = 0; i <= n; i++) ring[count++] = line[i];
    bow_line(s, n, line);
    for (int i = 1; i <= n; i++) ring[count++] = line[i];
    strut_line(s, 1.0f, n, line);
    for (int i = n - 1; i >= 0; i--) ring[count++] = line[i];
    const float right = (float)GAME_WIDTH - s->strut_foot;
    for (int i = 1; i < n; i++) {   /* the dash between the feet, right to left (the feet are already in) */
        const float x = lerpf(right, s->strut_foot, (float)i / (float)n);
        ring[count++] = vec2(x, dash_y_at(s, x));
    }
    const float mid_x = (float)GAME_WIDTH * 0.5f;
    const Vec2 hub = cockpit_point(s, pose, vec2(mid_x, (s->bow_y + s->bow_curve + dash_y_at(s, mid_x)) * 0.5f));
    for (int i = 0; i < count; i++) {
        renderer_triangle(r, hub, cockpit_point(s, pose, ring[i]), cockpit_point(s, pose, ring[(i + 1) % count]), s->glass);
    }
}

/* The dash panel under the dash line, down past the screen's bottom, and the line itself. */
static void draw_dash(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, int n, bool panel)
{
    const float x0 = -s->overscan, x2 = (float)GAME_WIDTH + s->overscan, bottom = (float)GAME_HEIGHT + s->overscan;
    for (int i = 0; i < n; i++) {
        const float xa = lerpf(x0, x2, (float)i / (float)n), xb = lerpf(x0, x2, (float)(i + 1) / (float)n);
        const Vec2 a = cockpit_point(s, pose, vec2(xa, dash_y_at(s, xa))), b = cockpit_point(s, pose, vec2(xb, dash_y_at(s, xb)));
        if (panel && visible(s->dash_fill)) {
            const Vec2 c = cockpit_point(s, pose, vec2(xb, bottom)), d = cockpit_point(s, pose, vec2(xa, bottom));
            renderer_triangle(r, a, b, c, s->dash_fill);
            renderer_triangle(r, a, c, d, s->dash_fill);
        }
        if (!panel && s->line_width > 0.0f && visible(s->line)) neon_line(r, a, b, s->line_width, s->line);
    }
}

void cockpit_draw_frame(Renderer *r, const CockpitStyle *s, const CockpitPose *pose)
{
    const int n = segments_of(s);
    const bool edges = s->line_width > 0.0f && visible(s->line);
    Vec2 left[MAX_POINTS], right[MAX_POINTS], bow[MAX_POINTS];
    strut_line(s, -1.0f, n, left);
    strut_line(s, 1.0f, n, right);
    bow_line(s, n, bow);
    draw_glass(r, s, pose, n);
    draw_band(r, s, pose, bow, n, s->bow_width, edges);
    draw_band(r, s, pose, left, n, s->strut_width, edges);
    draw_band(r, s, pose, right, n, s->strut_width, edges);
    draw_dash(r, s, pose, n, true);    /* the panel covers the struts' feet... */
    draw_dash(r, s, pose, n, false);   /* ...and the dash line runs over it */
}

/* ---- the gauges ---- */

/* A neon line between two unleaned points, leaned by the pose. */
static void gauge_line(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, Vec2 a, Vec2 b, Color c)
{
    neon_line(r, cockpit_point(s, pose, a), cockpit_point(s, pose, b), s->gauge_width, c);
}

/* A box's outline round 'at', w x h. */
static void gauge_box(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, Vec2 at, float w, float h, Color c)
{
    const Vec2 k[4] = { { at.x - w * 0.5f, at.y - h * 0.5f }, { at.x + w * 0.5f, at.y - h * 0.5f },
                        { at.x + w * 0.5f, at.y + h * 0.5f }, { at.x - w * 0.5f, at.y + h * 0.5f } };
    for (int i = 0; i < 4; i++) gauge_line(r, s, pose, k[i], k[(i + 1) % 4], c);
}

/* Figures at 'p' (unleaned; 'p.y' their middle), upright, moved with the lean. */
static void gauge_text(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, const char *text, Vec2 p, FontAlign align, Color c)
{
    if (s->text_size <= 0.0f || !visible(c)) return;
    const Vec2 q = cockpit_point(s, pose, vec2(p.x, p.y - s->text_size * 0.5f));
    font_draw_text(r, text, q, s->text_size, align, c);
}

static bool gauges_drawn(const CockpitStyle *s, float w, float h)
{
    return w > 0.0f && h > 0.0f && s->gauge_width > 0.0f;
}

void cockpit_speed_tape(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, Vec2 at, float speed)
{
    const float w = s->tape_width, h = s->tape_height;
    if (!gauges_drawn(s, w, h)) return;
    gauge_box(r, s, pose, at, w, h, s->gauge);
    const int ticks = SDL_max(s->tape_ticks, 2), every = SDL_max(s->tape_label_every, 1);
    const float step = SDL_max(s->tape_step, 1e-3f), spacing = h / (float)ticks;
    const float half_range = (float)ticks * 0.5f * step;
    const int k0 = (int)SDL_ceilf((speed - half_range) / step), k1 = (int)SDL_floorf((speed + half_range) / step);
    const float right = at.x + w * 0.5f;
    char text[24];   /* snprintf never writes past 'sizeof text' bytes */
    for (int k = k0; k <= k1; k++) {
        const float y = at.y - ((float)k * step - speed) / step * spacing;   /* higher speeds above */
        if (SDL_fabsf(y - at.y) > h * 0.5f) continue;
        const bool major = k % every == 0;
        gauge_line(r, s, pose, vec2(right - w * (major ? 0.35f : 0.18f), y), vec2(right, y), s->gauge_dim);
        if (major && SDL_fabsf(y - at.y) < h * 0.5f - s->text_size * 0.6f) {
            snprintf(text, sizeof text, "%d", (int)SDL_lroundf((float)k * step));
            gauge_text(r, s, pose, text, vec2(right - w * 0.45f, y), FONT_ALIGN_RIGHT, s->gauge_dim);
        }
    }
    /* The caret: an arrowhead on the tape's left side pointing in, and the speed beside it. */
    const float left = at.x - w * 0.5f, a = SDL_max(w * 0.12f, 4.0f);
    gauge_line(r, s, pose, vec2(left - a, at.y - a), vec2(left, at.y), s->gauge_hot);
    gauge_line(r, s, pose, vec2(left - a, at.y + a), vec2(left, at.y), s->gauge_hot);
    snprintf(text, sizeof text, "%d", (int)SDL_lroundf(speed));
    gauge_text(r, s, pose, text, vec2(left - a * 1.6f, at.y), FONT_ALIGN_RIGHT, s->gauge_hot);
}

void cockpit_throttle(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, Vec2 at, float throttle)
{
    const float w = s->throttle_width, h = s->throttle_height;
    if (!gauges_drawn(s, w, h)) return;
    gauge_box(r, s, pose, at, w, h, s->gauge);
    const float inset = SDL_min(w, h) * 0.15f, bottom = at.y + h * 0.5f - inset;
    const float top = bottom - (h - 2.0f * inset) * clampf(throttle, 0.0f, 1.0f);
    if (top < bottom && visible(s->gauge_hot)) {   /* the fill: two triangles, leaned */
        const Vec2 a = cockpit_point(s, pose, vec2(at.x - w * 0.5f + inset, top)), b = cockpit_point(s, pose, vec2(at.x + w * 0.5f - inset, top));
        const Vec2 c = cockpit_point(s, pose, vec2(at.x + w * 0.5f - inset, bottom)), d = cockpit_point(s, pose, vec2(at.x - w * 0.5f + inset, bottom));
        const Color fill = color_with_alpha(s->gauge_hot, s->gauge_hot.a * 0.6f);
        renderer_triangle(r, a, b, c, fill);
        renderer_triangle(r, a, c, d, fill);
        gauge_line(r, s, pose, vec2(at.x - w * 0.5f + inset, top), vec2(at.x + w * 0.5f - inset, top), s->gauge_hot);
    }
    for (int q = 1; q < 4; q++) {   /* a tick at each quarter, outside on the left */
        const float y = at.y + h * 0.5f - h * (float)q * 0.25f;
        gauge_line(r, s, pose, vec2(at.x - w * 0.5f - w * 0.3f, y), vec2(at.x - w * 0.5f, y), s->gauge_dim);
    }
}

/* One line across the ball, centred 'off' along its down axis 'n' and
 * running along 'd', at most 'half' each way, cut to stay inside the rim. */
static void ball_chord(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, Vec2 at, Vec2 d, Vec2 n, float off, float half, Color c)
{
    const float rad = s->attitude_radius * 0.92f;   /* a little inside the rim */
    if (SDL_fabsf(off) >= rad) return;
    const float h = SDL_min(half, SDL_sqrtf(rad * rad - off * off));   /* the ends at most 'rad' from the middle */
    const Vec2 m = vec2(at.x + n.x * off, at.y + n.y * off);
    gauge_line(r, s, pose, vec2(m.x - d.x * h, m.y - d.y * h), vec2(m.x + d.x * h, m.y + d.y * h), c);
}

void cockpit_attitude(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, Vec2 at, float pitch, float roll)
{
    const float rad = s->attitude_radius;
    if (!gauges_drawn(s, rad, rad)) return;
    neon_ring(r, cockpit_point(s, pose, at), rad, 32, s->gauge_width, s->gauge);
    /* Banked right, the horizon's right end rises: it runs along d; n is the ball's "down", across it. */
    const Vec2 d = vec2(SDL_cosf(roll), -SDL_sinf(roll)), n = vec2(SDL_sinf(roll), SDL_cosf(roll));
    const float scale = s->attitude_scale;
    /* The nose down (pitch positive) puts the horizon above the middle; a rung 'a' above the horizon higher still. */
    ball_chord(r, s, pose, at, d, n, -pitch * scale, rad, s->gauge_hot);
    const float step = s->attitude_step;
    if (step > 0.0f && scale > 0.0f) {
        for (int k = -MAX_RUNGS; k <= MAX_RUNGS; k++) {
            if (k == 0) continue;
            const float off = -(pitch + (float)k * step) * scale;
            ball_chord(r, s, pose, at, d, n, off, rad * (k % 2 == 0 ? 0.45f : 0.25f), s->gauge_dim);
        }
    }
    /* The craft's mark: fixed to the ball, a W of wings either side of a dot. */
    const float m = rad * 0.3f;
    gauge_line(r, s, pose, vec2(at.x - m * 1.6f, at.y), vec2(at.x - m * 0.6f, at.y), s->gauge);
    gauge_line(r, s, pose, vec2(at.x - m * 0.6f, at.y), vec2(at.x - m * 0.3f, at.y + m * 0.4f), s->gauge);
    gauge_line(r, s, pose, vec2(at.x + m * 1.6f, at.y), vec2(at.x + m * 0.6f, at.y), s->gauge);
    gauge_line(r, s, pose, vec2(at.x + m * 0.6f, at.y), vec2(at.x + m * 0.3f, at.y + m * 0.4f), s->gauge);
}

void cockpit_draw_gauges(Renderer *r, const CockpitStyle *s, const CockpitPose *pose, const CockpitReadings *read)
{
    cockpit_speed_tape(r, s, pose, s->tape_at, read->speed);
    cockpit_attitude(r, s, pose, s->attitude_at, read->pitch, read->roll);
    cockpit_throttle(r, s, pose, s->throttle_at, read->throttle);
}

CockpitStyle cockpit_style_default(void)
{
    const float w = (float)GAME_WIDTH;
    return (CockpitStyle){
        .pivot = { w * 0.5f, (float)GAME_HEIGHT * 0.5f }, .overscan = 40.0f, .segments = 16,
        .dash_y = 850.0f, .dash_rise = 60.0f,
        .strut_foot = 330.0f, .strut_head = -40.0f, .strut_curve = 40.0f, .strut_width = 46.0f,
        .bow_y = 120.0f, .bow_curve = 50.0f, .bow_width = 34.0f,
        .line_width = 2.5f, .line = { 0.3f, 0.9f, 1.0f, 1.0f },
        .fill = { 0.02f, 0.03f, 0.07f, 0.96f }, .dash_fill = { 0.03f, 0.05f, 0.1f, 0.96f }, .glass = { 0.2f, 0.5f, 0.9f, 0.06f },
        .gauge = { 0.3f, 0.9f, 1.0f, 1.0f }, .gauge_dim = { 0.3f, 0.6f, 0.8f, 0.8f }, .gauge_hot = { 1.0f, 0.8f, 0.3f, 1.0f },
        .gauge_width = 2.0f, .text_size = 16.0f,
        .tape_at = { w * 0.5f - 270.0f, 960.0f }, .tape_width = 90.0f, .tape_height = 170.0f,
        .tape_step = 10.0f, .tape_ticks = 8, .tape_label_every = 2,
        .throttle_at = { w * 0.5f + 230.0f, 960.0f }, .throttle_width = 34.0f, .throttle_height = 160.0f,
        .attitude_at = { w * 0.5f, 950.0f }, .attitude_radius = 92.0f, .attitude_scale = 260.0f, .attitude_step = 0.1745329f,   /* 10 degrees */
    };
}
