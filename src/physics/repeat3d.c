/* =============================================================================
 * physics/repeat3d.c: the solids of a repeating track, built round each move
 * (see repeat3d.h)
 *
 * Two steps. repeat3_units_near turns the move's extent along x into the
 * units it may touch, for each copy of the track (one period back, this
 * one, one period on) when it wraps. repeat3_trace walks that list, asks
 * for each unit's boxes into a local array, moves each to its place, and
 * clips the trace by the ones near the move. Every array is a local of a
 * fixed size: what the function's frame holds is freed when it returns, so
 * nothing outlives the call and nothing is allocated.
 * ============================================================================= */
#include "physics/repeat3d.h"

#include <SDL3/SDL_stdinc.h>

/* The rests shorter than this (metres) count as none: a period equal to
 * count * L, in floats, may leave a sliver. */
static const float REST_MIN = 0.01f;

float repeat3_rest_half_length(const Repeat3Track *track)
{
    if (track->period <= 0.0f) return 0.0f;
    const float rest = track->period - (float)track->count * track->unit_length;
    return rest > REST_MIN ? rest * 0.5f : 0.0f;
}

/* The first and last units of the copy starting at 'base' that overlap
 * lo .. hi; false when none does. The floats are compared before they
 * become ints, so a far-off x never overflows the conversion. */
static bool unit_span(const Repeat3Track *t, float base, float lo, float hi, int *first, int *last)
{
    const float a = (lo - base) / t->unit_length, b = (hi - base) / t->unit_length;
    if (b < 0.0f || a >= (float)t->count) return false;
    *first = a <= 0.0f ? 0 : (int)SDL_floorf(a);
    *last = b >= (float)t->count ? t->count - 1 : (int)SDL_floorf(b);
    return *first <= *last;
}

int repeat3_units_near(const Repeat3Track *track, Vec3 start, Vec3 end, Vec3 half, Repeat3Near *out, int max)
{
    if (track->unit_length <= 0.0f || track->count <= 0 || max <= 0) return 0;
    const float L = track->unit_length;
    const float lo = SDL_min(start.x, end.x) - half.x - track->reach;
    const float hi = SDL_max(start.x, end.x) + half.x + track->reach;
    const float rest_half = repeat3_rest_half_length(track);
    const bool wraps = track->period > 0.0f;
    int n = 0;
    /* The copies one period either side: a move near x = 0 meets the units at the far end too. */
    for (int copy = wraps ? -1 : 0; copy <= (wraps ? 1 : 0); copy++) {
        const float base = (float)copy * track->period;
        int first, last;
        if (unit_span(track, base, lo, hi, &first, &last)) {
            for (int u = first; u <= last && n < max; u++) out[n++] = (Repeat3Near){ u, base + ((float)u + 0.5f) * L };
        }
        /* The rest, after the last unit. */
        const float rest0 = base + (float)track->count * L, rest1 = base + track->period;
        if (rest_half > 0.0f && hi > rest0 && lo < rest1 && n < max) {
            out[n++] = (Repeat3Near){ REPEAT3_REST, (rest0 + rest1) * 0.5f };
        }
    }
    return n;
}

/* The cheap test brush3_trace_may_touch makes, on the box before a brush
 * is built from it (a Brush3 is some 680 bytes to fill). */
static bool box_may_touch(const Repeat3Box *b, Vec3 start, Vec3 end, Vec3 half)
{
    const float m = BRUSH3_TRACE_EPSILON * 2.0f;
    return SDL_min(start.x, end.x) - half.x - m <= b->hi.x && SDL_max(start.x, end.x) + half.x + m >= b->lo.x &&
           SDL_min(start.y, end.y) - half.y - m <= b->hi.y && SDL_max(start.y, end.y) + half.y + m >= b->lo.y &&
           SDL_min(start.z, end.z) - half.z - m <= b->hi.z && SDL_max(start.z, end.z) + half.z + m >= b->lo.z;
}

/* One near unit's boxes, in its own space, into 'boxes' (REPEAT3_MAX_UNIT_BOXES long): the
 * rest's plain box, or the callback's answer kept inside 0 .. the array's length. */
static int unit_boxes_of(const Repeat3Track *track, Repeat3UnitBoxesFn fn, void *user, int unit, Repeat3Box *boxes)
{
    if (unit == REPEAT3_REST && track->has_rest_box) {
        const float rh = repeat3_rest_half_length(track);
        boxes[0] = (Repeat3Box){ vec3(-rh, track->rest_box.lo.y, track->rest_box.lo.z),
                                 vec3(rh, track->rest_box.hi.y, track->rest_box.hi.z) };
        return 1;
    }
    if (fn == NULL) return 0;
    const int n = fn(user, unit, boxes, REPEAT3_MAX_UNIT_BOXES);
    return SDL_clamp(n, 0, (int)REPEAT3_MAX_UNIT_BOXES);
}

void repeat3_trace(const Repeat3Track *track, Repeat3UnitBoxesFn unit_boxes, void *user, Vec3 start, Vec3 end,
                   Vec3 half, Trace3 *t, int first_id)
{
    Repeat3Near near[REPEAT3_MAX_NEAR];
    const int n = repeat3_units_near(track, start, end, half, near, REPEAT3_MAX_NEAR);
    for (int k = 0; k < n; k++) {
        Repeat3Box boxes[REPEAT3_MAX_UNIT_BOXES];   /* this unit's, reused by the next */
        const int count = unit_boxes_of(track, unit_boxes, user, near[k].unit, boxes);
        /* The rest's numbers come after the last unit's. */
        const int slot = near[k].unit == REPEAT3_REST ? track->count : near[k].unit;
        const Vec3 shift = vec3(near[k].offset, 0.0f, 0.0f);
        for (int i = 0; i < count; i++) {
            const Repeat3Box placed = { vec3_add(boxes[i].lo, shift), vec3_add(boxes[i].hi, shift) };
            if (!box_may_touch(&placed, start, end, half)) continue;
            Brush3 b;   /* built for this clip alone, on the stack */
            brush3_box(&b, placed.lo, placed.hi, 0);
            brush3_trace_clip(t, &b, first_id + slot * REPEAT3_MAX_UNIT_BOXES + i, start, end, half);
        }
    }
}

bool repeat3_hit_unit(const Repeat3Track *track, int first_id, int hit, int *unit, int *box)
{
    const int k = hit - first_id;
    if (hit < 0 || k < 0 || k >= (track->count + 1) * REPEAT3_MAX_UNIT_BOXES) return false;
    const int slot = k / REPEAT3_MAX_UNIT_BOXES;
    *unit = slot == track->count ? REPEAT3_REST : slot;
    if (box != NULL) *box = k % REPEAT3_MAX_UNIT_BOXES;
    return true;
}
