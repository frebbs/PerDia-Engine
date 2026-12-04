/* =============================================================================
 * ui/reticle.c: the target-lock sight (see reticle.h)
 * ============================================================================= */

#include "ui/reticle.h"

#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"

float reticle_progress(const Aim3Lock *lock, float need)
{
    return clampf(lock->held / SDL_max(need, 0.01f), 0.0f, 1.0f);
}

Vec3 reticle_lead_point(Vec3 from, Vec3 at, Vec3 aim)
{
    const float dist = vec3_length(vec3_sub(at, from));
    return vec3_add(from, vec3_scale(aim, dist));
}

/* One line in the style's kind. */
static void line(Renderer *r, Vec2 a, Vec2 b, const ReticleStyle *s, Color c)
{
    if (s->neon) neon_line(r, a, b, s->width, c);
    else renderer_line(r, a, b, s->width, c);
}

void reticle_brackets(Renderer *r, Vec2 at, float half, bool locked, const ReticleStyle *s)
{
    const Color c = locked ? s->locked : s->seeking;
    const float arm = half * s->arm;
    for (int k = 0; k < 4; k++) {
        /* Bit 0 of k picks left or right, bit 1 top or bottom: the four corners. */
        const float sx = (k & 1) ? 1.0f : -1.0f, sy = (k & 2) ? 1.0f : -1.0f;
        const Vec2 corner = vec2(at.x + sx * half, at.y + sy * half);
        line(r, corner, vec2(corner.x - sx * arm, corner.y), s, c);
        line(r, corner, vec2(corner.x, corner.y - sy * arm), s, c);
    }
    if (locked && s->word != NULL) font_draw_text(r, s->word, vec2(at.x, at.y + half + s->word_gap), s->word_size, FONT_ALIGN_CENTER, c);
}

void reticle_lead(Renderer *r, Vec2 at, const ReticleStyle *s)
{
    if (s->lead_neon) neon_ring(r, at, s->lead_radius, s->lead_segments, s->lead_width, s->lead);
    else neon_ring_plain(r, at, s->lead_radius, s->lead_segments, s->lead_width, s->lead);
}

ReticleStyle reticle_style_default(void)
{
    return (ReticleStyle){
        .seeking = { 0.24f, 0.72f, 0.8f, 1.0f }, .locked = { 1.0f, 0.25f, 0.2f, 1.0f }, .width = 2.5f, .arm = 0.45f,
        .neon = false, .word = NULL, .word_size = 0.0f, .word_gap = 0.0f,
        .lead = { 1.0f, 0.25f, 0.2f, 1.0f }, .lead_radius = 12.0f, .lead_width = 2.0f, .lead_segments = 16, .lead_neon = false,
    };
}
