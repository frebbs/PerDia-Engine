/* =============================================================================
 * render3d/smear3d.c: fast movers drawn as smears (smear3d.h): the law,
 * the frame's interval, and a few bodies' points sent to one buffer
 * ============================================================================= */
#include "render3d/smear3d.h"
#include <SDL3/SDL.h>

float smear3_plain_arc(float radius)
{
    return SMEAR3_START * 2.0f * radius;
}

float smear3_light(float length, float radius)
{
    const float start = smear3_plain_arc(radius);
    if (length <= start) return 1.0f;
    const float kept = SDL_PI_F * radius * radius / (2.0f * radius * length + SDL_PI_F * radius * radius);
    if (length >= 2.0f * start) return kept;
    return 1.0f + (length - start) / start * (kept - 1.0f);
}

float smear3_length(const Vec3 *path, int count)
{
    float length = 0.0f;
    for (int j = 1; j < count; j++) length += vec3_length(vec3_sub(path[j], path[j - 1]));
    return length;
}

int smear3_points(const Vec3 *path, int count, float radius, Color light, float floor, Depth3Point *out, int room)
{
    const float length = smear3_length(path, count);
    if (count < 2 || room < 2 || length <= smear3_plain_arc(radius)) return 0;
    const int n = SDL_clamp((int)SDL_ceil(length / (0.5f * radius)) + 1, 2, room);
    const float gap = length / (float)(n - 1);
    const float k = SDL_max(smear3_light(length, radius), floor) * gap / (radius * 32.0f / 35.0f);
    int seg = 1;
    float before = 0.0f;   /* the path's length before segment 'seg' */
    for (int i = 0; i < n; i++) {
        const float want = gap * (float)i;
        float piece = vec3_length(vec3_sub(path[seg], path[seg - 1]));
        while (want > before + piece && seg < count - 1) {
            before += piece;
            seg++;
            piece = vec3_length(vec3_sub(path[seg], path[seg - 1]));
        }
        const float u = piece > 0.0f ? SDL_clamp((want - before) / piece, 0.0f, 1.0f) : 0.0f;
        const Vec3 at = vec3_add(path[seg - 1], vec3_scale(vec3_sub(path[seg], path[seg - 1]), u));
        out[i] = (Depth3Point){ at.x, at.y, at.z, radius, light.r * k, light.g * k, light.b * k, 1.0f };
    }
    return n;
}

void smear3_note(Smear3Clock *c, double now)
{
    c->from = now != c->shown ? c->shown : now;
    c->shown = now;
}

double smear3_span(const Smear3Clock *c, double now)
{
    return c->shown == now ? SDL_max(c->shown - c->from, 0.0) : 0.0;
}

void smear3_begin(Smear3 *s, Depth3 *d)
{
    s->filled = 0;
    s->live = !s->failed && d != NULL && d->gpu != NULL && !d->collecting;
}

bool smear3_add(Smear3 *s, const Vec3 *path, int count, float radius, Color light, float floor)
{
    if (!s->live) return false;
    const int room = SDL_min(SMEAR3_POINTS - s->filled, SMEAR3_BODY_POINTS);
    const int n = smear3_points(path, count, radius, light, floor, &s->up[s->filled], room);
    s->filled += n;
    return n > 0;
}

bool smear3_send(Smear3 *s, Depth3 *d)
{
    s->drawn = 0;
    if (!s->live || s->filled == 0) return true;
    if (s->buffer == NULL) s->buffer = depth3_points_buffer_create(d, SMEAR3_POINTS);
    if (s->buffer == NULL || !depth3_points_upload(d, s->buffer, (Uint32)s->filled, s->up)) {
        s->failed = true;
        s->live = false;
        return false;
    }
    s->drawn = s->filled;
    return true;
}

void smear3_draw(const Smear3 *s, Depth3 *d)
{
    if (s->drawn <= 0 || s->buffer == NULL) return;
    const Depth3Points set = { .buffer = s->buffer, .count = (Uint32)s->drawn, .brightness = 1.0f };
    (void)depth3_points(d, &set);
}

void smear3_release(Smear3 *s, Depth3 *d)
{
    if (d != NULL) depth3_points_buffer_release(d, s->buffer);
    s->buffer = NULL;
    s->drawn = s->filled = 0;
    s->live = false;
}
