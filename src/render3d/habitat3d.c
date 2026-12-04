/* =============================================================================
 * render3d/habitat3d.c: a spinning habitat's geometry (see habitat3d.h)
 *
 * Every function is a few lines of trigonometry about the axis. The one
 * picture to keep in mind: a deck point at x lies at the ANGLE
 * x / radius + turn round the axis, measured from straight below the
 * centre (-y) towards east (+x), and at the DISTANCE radius - y from the
 * axis (up on the deck is towards the axis). So a world point is
 *     centre + (d sin a, -d cos a, z)
 * and the inverse reads the angle back with atan2.
 * ============================================================================= */

#include "render3d/habitat3d.h"

#include <SDL3/SDL.h>

float habitat3_circumference(const Habitat3 *h)
{
    return 2.0f * SDL_PI_F * h->radius;
}

float habitat3_wrap(const Habitat3 *h, float x)
{
    const float c = habitat3_circumference(h);
    x = SDL_fmodf(x, c);          /* the remainder: between -c and c */
    if (x < 0.0f) x += c;
    return x < c ? x : 0.0f;      /* -tiny + c rounds to c in floats: that is 0 */
}

float habitat3_rate(const Habitat3 *h)
{
    return 2.0f * SDL_PI_F / h->spin_period;
}

float habitat3_turn(const Habitat3 *h, float time)
{
    float t = SDL_fmodf(time, h->spin_period);   /* the time into this turn */
    if (t < 0.0f) t += h->spin_period;
    return t * habitat3_rate(h);
}

float habitat3_gravity(const Habitat3 *h, float height)
{
    const float rate = habitat3_rate(h);
    const float from_axis = h->radius - height;
    return from_axis > 0.0f ? rate * rate * from_axis : 0.0f;
}

Vec3 habitat3_point(const Habitat3 *h, Vec3 deck, float turn)
{
    const float angle = deck.x / h->radius + turn;
    const float d = h->radius - deck.y;   /* up on the deck is towards the axis */
    return vec3(h->centre.x + d * SDL_sinf(angle), h->centre.y - d * SDL_cosf(angle), h->centre.z + deck.z);
}

Vec3 habitat3_dir(const Habitat3 *h, Vec3 dir, float x, float turn)
{
    /* A turn about the axis (the world's z): x and y turn, z stays. */
    const float angle = x / h->radius + turn;
    const float c = SDL_cosf(angle), s = SDL_sinf(angle);
    return vec3(dir.x * c - dir.y * s, dir.x * s + dir.y * c, dir.z);
}

Vec3 habitat3_deck(const Habitat3 *h, Vec3 world, float turn)
{
    const float ex = world.x - h->centre.x;   /* east of the axis */
    const float dn = h->centre.y - world.y;   /* below it */
    const float d = SDL_sqrtf(ex * ex + dn * dn);
    /* atan2 of (east, below): 0 straight below, growing towards east, as habitat3_point measures. */
    const float angle = (d > 0.0f ? SDL_atan2f(ex, dn) : 0.0f) - turn;
    return vec3(habitat3_wrap(h, angle * h->radius), h->radius - d, world.z - h->centre.z);
}

float habitat3_deck_x(const Habitat3 *h, Vec3 world, float turn)
{
    return habitat3_deck(h, world, turn).x;
}

int habitat3_units(const Habitat3 *h, float length, float *unit_length)
{
    const float c = habitat3_circumference(h);
    int n = (int)SDL_roundf(c / length);
    if (n < 3) n = 3;   /* fewer than three units is no ring */
    if (unit_length != NULL) *unit_length = c / (float)n;
    return n;
}

Depth3Instance habitat3_instance(const Habitat3 *h, float x, float turn)
{
    /* The mesh was bent with its middle at x = 0 and the centre straight
     * above it, so its place is a turn about the axis: its origin goes to
     * the floor at x, its x and y axes turn with the ring, z stays. */
    return (Depth3Instance){
        .pos = habitat3_point(h, vec3(x, 0.0f, 0.0f), turn),
        .x = habitat3_dir(h, vec3(1.0f, 0.0f, 0.0f), x, turn),
        .y = habitat3_dir(h, vec3(0.0f, 1.0f, 0.0f), x, turn),
        .z = vec3(0.0f, 0.0f, 1.0f),
        .tint = { 1.0f, 1.0f, 1.0f, 1.0f },
        .glow = 1.0f,
    };
}

Flight3Frame habitat3_frame(const Habitat3 *h, float weight)
{
    return (Flight3Frame){ .centre = h->centre, .vel = vec3(0.0f, 0.0f, 0.0f),
                           .spin = vec3(0.0f, 0.0f, habitat3_rate(h)), .weight = SDL_clamp(weight, 0.0f, 1.0f) };
}
