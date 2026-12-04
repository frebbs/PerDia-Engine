/* =============================================================================
 * tests/test_habitat3d.c: a spinning habitat's geometry (render3d/habitat3d.h)
 *
 * A ring 40 m across the floor's radius, turning once in 12.7 s, with its
 * axis through a point off the origin (so the centre is honoured), and the
 * game-style one with its floor at deck x = 0 on the world's origin. Checked
 * as numbers: deck points and directions go to the world and back; the floor
 * curves up ahead and behind; the gravity is rate^2 r and smaller towards
 * the axis; x wraps round; the units close the ring; the instance puts a
 * bent mesh's vertex where habitat3_point puts the deck point; the frame
 * spins the rim at rate x radius, the way the turn moves the floor.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/habitat3d.h"

static const float EPS = 1e-3f;   /* metres: float trigonometry on a 40 m ring */

static const Habitat3 RING = { .radius = 40.0f, .spin_period = 12.7f, .centre = { 5.0f, 32.0f, -3.0f } };
static const Habitat3 GAME = { .radius = 40.0f, .spin_period = 12.7f, .centre = { 0.0f, 40.0f, 0.0f } };

static bool near3(Vec3 a, Vec3 b, float eps)
{
    return vec3_length(vec3_sub(a, b)) < eps;
}

static void test_point_and_back(void)
{
    /* The game's convention: the floor at x 0, turn 0, is the world's origin; up is +y. */
    CHECK(near3(habitat3_point(&GAME, vec3(0.0f, 0.0f, 0.0f), 0.0f), vec3(0.0f, 0.0f, 0.0f), EPS));
    CHECK(near3(habitat3_point(&GAME, vec3(0.0f, 2.0f, 1.5f), 0.0f), vec3(0.0f, 2.0f, 1.5f), EPS));
    /* A quarter round the ring (x = c / 4) is level with the centre, east of it. */
    const float quarter = habitat3_circumference(&GAME) * 0.25f;
    CHECK(near3(habitat3_point(&GAME, vec3(quarter, 0.0f, 0.0f), 0.0f), vec3(40.0f, 40.0f, 0.0f), EPS));
    /* Every point goes to the world and back (x wrapped), on the off-origin ring too, turned. */
    const float turns[] = { 0.0f, 0.7f, 3.0f, 6.1f };
    const Vec3 decks[] = { { 0.5f, 0.0f, 0.0f }, { 100.0f, 3.0f, -2.0f }, { 240.0f, 12.0f, 7.0f }, { 61.0f, 39.0f, 0.0f } };
    for (int t = 0; t < 4; t++) {
        for (int k = 0; k < 4; k++) {
            const Vec3 w = habitat3_point(&RING, decks[k], turns[t]);
            const Vec3 back = habitat3_deck(&RING, w, turns[t]);
            CHECK(near3(back, decks[k], 2e-3f));
            CHECK(SDL_fabsf(habitat3_deck_x(&RING, w, turns[t]) - decks[k].x) < 2e-3f);
            /* At deck height y the point is radius - y from the axis. */
            const float ex = w.x - RING.centre.x, ey = w.y - RING.centre.y;
            CHECK(SDL_fabsf(SDL_sqrtf(ex * ex + ey * ey) - (RING.radius - decks[k].y)) < EPS);
        }
    }
    /* A point beyond the end is the same as its wrapped one. */
    const float c = habitat3_circumference(&RING);
    CHECK(near3(habitat3_point(&RING, vec3(10.0f + c, 1.0f, 0.0f), 0.4f), habitat3_point(&RING, vec3(10.0f, 1.0f, 0.0f), 0.4f), EPS));
}

static void test_floor_curves_up(void)
{
    /* Seen from the floor at x 0, the floor ahead and behind rises. */
    const Vec3 here = habitat3_point(&GAME, vec3(0.0f, 0.0f, 0.0f), 0.0f);
    const Vec3 ahead = habitat3_point(&GAME, vec3(10.0f, 0.0f, 0.0f), 0.0f);
    const Vec3 behind = habitat3_point(&GAME, vec3(-10.0f, 0.0f, 0.0f), 0.0f);
    CHECK(ahead.y > here.y + 1.0f && behind.y > here.y + 1.0f);
    CHECK(ahead.x > 0.0f && behind.x < 0.0f);   /* east is +x */
    /* The deck's up turns with x: at a quarter it points west, at the centre's side. */
    const float quarter = habitat3_circumference(&GAME) * 0.25f;
    CHECK(near3(habitat3_dir(&GAME, vec3(0.0f, 1.0f, 0.0f), quarter, 0.0f), vec3(-1.0f, 0.0f, 0.0f), 1e-5f));
    /* A direction keeps its length, and z is left alone. */
    const Vec3 d = habitat3_dir(&RING, vec3(3.0f, -4.0f, 2.0f), 77.0f, 1.3f);
    CHECK(SDL_fabsf(vec3_length(d) - SDL_sqrtf(29.0f)) < 1e-4f && d.z == 2.0f);
    /* The direction between two near deck points, bent, is the bent direction. */
    const Vec3 a = habitat3_point(&RING, vec3(50.0f, 1.0f, 0.0f), 2.0f);
    const Vec3 b = habitat3_point(&RING, vec3(50.0f, 1.0f, 0.01f), 2.0f);
    const Vec3 up_a = habitat3_point(&RING, vec3(50.0f, 1.01f, 0.0f), 2.0f);
    CHECK(near3(vec3_scale(vec3_sub(b, a), 100.0f), habitat3_dir(&RING, vec3(0.0f, 0.0f, 1.0f), 50.0f, 2.0f), 2e-2f));
    CHECK(near3(vec3_scale(vec3_sub(up_a, a), 100.0f), habitat3_dir(&RING, vec3(0.0f, 1.0f, 0.0f), 50.0f, 2.0f), 2e-2f));
}

static void test_gravity_and_turn(void)
{
    const float rate = 2.0f * SDL_PI_F / 12.7f;
    CHECK(SDL_fabsf(habitat3_rate(&RING) - rate) < 1e-6f);
    CHECK(SDL_fabsf(habitat3_gravity(&RING, 0.0f) - rate * rate * 40.0f) < 1e-4f);
    CHECK(habitat3_gravity(&RING, 0.0f) > 9.5f && habitat3_gravity(&RING, 0.0f) < 10.0f);   /* about one g */
    /* Falls towards the axis: half way up, half the gravity; at the axis and past it, none. */
    CHECK(SDL_fabsf(habitat3_gravity(&RING, 20.0f) - habitat3_gravity(&RING, 0.0f) * 0.5f) < 1e-4f);
    CHECK(habitat3_gravity(&RING, 40.0f) == 0.0f && habitat3_gravity(&RING, 50.0f) == 0.0f);
    /* The turn: a quarter period a quarter turn; a whole period back to 0; kept in 0 .. 2 pi. */
    CHECK(SDL_fabsf(habitat3_turn(&RING, 12.7f * 0.25f) - SDL_PI_F * 0.5f) < 1e-5f);
    CHECK(habitat3_turn(&RING, 12.7f * 1000.0f + 1.0f) < 2.0f * SDL_PI_F);
    CHECK(SDL_fabsf(habitat3_turn(&RING, 12.7f * 3.0f + 1.0f) - rate) < 1e-4f);
    CHECK(habitat3_turn(&RING, -1.0f) >= 0.0f);
    /* Turning moves a deck point the way walking east does. */
    CHECK(near3(habitat3_point(&RING, vec3(4.0f, 0.0f, 0.0f), 0.1f), habitat3_point(&RING, vec3(8.0f, 0.0f, 0.0f), 0.0f), EPS));
}

static void test_wrap_and_units(void)
{
    const float c = habitat3_circumference(&RING);
    CHECK(SDL_fabsf(c - 2.0f * SDL_PI_F * 40.0f) < 1e-4f);
    CHECK(SDL_fabsf(habitat3_wrap(&RING, c + 3.0f) - 3.0f) < 1e-3f);
    CHECK(SDL_fabsf(habitat3_wrap(&RING, -3.0f) - (c - 3.0f)) < 1e-3f);
    CHECK(habitat3_wrap(&RING, 5.0f) == 5.0f);
    const float w = habitat3_wrap(&RING, -1e-7f);
    CHECK(w >= 0.0f && w < c);
    /* Units of about 4 m: a whole number, each nudged, together the circumference. */
    float len = 0.0f;
    const int n = habitat3_units(&RING, 4.0f, &len);
    CHECK(n == 63);
    CHECK(SDL_fabsf(len * (float)n - c) < 1e-3f && SDL_fabsf(len - 4.0f) < 0.05f);
    CHECK(habitat3_units(&RING, 1000.0f, &len) == 3 && SDL_fabsf(len * 3.0f - c) < 1e-3f);
    CHECK(habitat3_units(&RING, 4.0f, NULL) == 63);
    /* The last unit's end is the first's start. */
    CHECK(near3(habitat3_point(&RING, vec3(len * 3.0f, 0.0f, 0.0f), 0.3f), habitat3_point(&RING, vec3(0.0f, 0.0f, 0.0f), 0.3f), EPS));
}

static void test_instance(void)
{
    /* A mesh's vertex: a deck point near x 0, bent at turn 0, relative to the floor at x 0. */
    const Vec3 decks[] = { { 1.5f, 2.0f, 0.7f }, { -2.0f, 0.0f, -4.0f }, { 0.0f, 3.0f, 0.0f } };
    const Vec3 origin = habitat3_point(&RING, vec3(0.0f, 0.0f, 0.0f), 0.0f);
    for (int k = 0; k < 3; k++) {
        const Vec3 v = vec3_sub(habitat3_point(&RING, decks[k], 0.0f), origin);
        const float x = 123.0f, turn = 2.2f;
        const Depth3Instance at = habitat3_instance(&RING, x, turn);
        const Vec3 placed = vec3_add(at.pos, vec3_add(vec3_scale(at.x, v.x), vec3_add(vec3_scale(at.y, v.y), vec3_scale(at.z, v.z))));
        CHECK(near3(placed, habitat3_point(&RING, vec3(decks[k].x + x, decks[k].y, decks[k].z), turn), 2e-3f));
        CHECK(at.tint.r == 1.0f && at.glow == 1.0f);
    }
}

static void test_frame(void)
{
    const Flight3Frame f = habitat3_frame(&RING, 1.0f);
    CHECK(near3(f.centre, RING.centre, 1e-6f) && f.weight == 1.0f);
    CHECK(habitat3_frame(&RING, 2.0f).weight == 1.0f && habitat3_frame(&RING, -1.0f).weight == 0.0f);
    /* The rim's velocity in the frame: omega x r, rate x radius long, the way the floor moves as the ring turns. */
    const float x = 30.0f, turn = 0.8f, dt = 1e-3f;
    const Vec3 rim = habitat3_point(&RING, vec3(x, 0.0f, 2.0f), turn);
    const Vec3 v = flight3_frame_velocity(&f, rim);
    CHECK(SDL_fabsf(vec3_length(v) - habitat3_rate(&RING) * RING.radius) < 1e-3f);
    const Vec3 later = habitat3_point(&RING, vec3(x, 0.0f, 2.0f), turn + habitat3_rate(&RING) * dt);
    CHECK(near3(vec3_scale(vec3_sub(later, rim), 1.0f / dt), v, 0.05f));
}

int main(void)
{
    printf("test_habitat3d\n");
    test_point_and_back();
    test_floor_curves_up();
    test_gravity_and_turn();
    test_wrap_and_units();
    test_instance();
    test_frame();
    return test_finish();
}
