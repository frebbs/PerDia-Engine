/* =============================================================================
 * tests/test_viewmodel3d.c: a first-person weapon's frame (render3d/viewmodel3d.h)
 *
 * Pure arithmetic: held still, the weapon sits at its place in the eye's
 * axes, whichever way the eye looks; a turn leaves it behind, never past
 * its limit; a stride bobs it down; a shot kicks it back and its muzzle
 * up, easing out; lowered, it hangs below its place with its muzzle down;
 * a muzzle given in its own coordinates comes out in the world.
 *
 * Names carry a vm_ prefix: this test is built with every game, and
 * test_common.h brings in that game's own headers.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/viewmodel3d.h"

static void test_place(void)
{
    const ViewModel3 v = viewmodel3_default();
    const ViewModel3State still = { .raised = 1.0f };
    const Vec3 eye = vec3(3, 1.6f, -2);
    const Basis3 view = basis3_from_yaw_pitch_roll(0.9f, 0.3f, 0.0f);
    const Frame3 f = viewmodel3_frame(&v, &still, eye, &view);
    /* Its place in the eye's own axes, and the eye's axes for its own. */
    const Vec3 rel = vec3_sub(f.o, eye);
    CHECK(SDL_fabsf(vec3_dot(rel, view.right) - v.right) < 1e-5f && SDL_fabsf(vec3_dot(rel, view.up) + v.down) < 1e-5f &&
          SDL_fabsf(vec3_dot(rel, view.forward) - v.forward) < 1e-5f);
    CHECK(vec3_dot(f.z, view.forward) > 0.99999f && vec3_dot(f.y, view.up) > 0.99999f && f.s == 1.0f);
    /* A muzzle 0.4 m along the barrel: 0.4 m further along the way the eye looks. */
    const Vec3 muzzle = viewmodel3_point(&f, vec3(0, 0, 0.4f));
    CHECK(SDL_fabsf(vec3_dot(vec3_sub(muzzle, f.o), view.forward) - 0.4f) < 1e-5f);
    ViewModel3 small = v;
    small.scale = 0.5f;
    const Frame3 g = viewmodel3_frame(&small, &still, eye, &view);
    CHECK(SDL_fabsf(vec3_length(vec3_sub(viewmodel3_point(&g, vec3(0, 0, 0.4f)), g.o)) - 0.2f) < 1e-5f);
}

static void test_motions(void)
{
    const ViewModel3 v = viewmodel3_default();
    const Vec3 eye = vec3(0, 0, 0);
    const Basis3 view = basis3_from_yaw_pitch_roll(0.0f, 0.0f, 0.0f);
    const ViewModel3State still = { .raised = 1.0f };
    const Frame3 rest = viewmodel3_frame(&v, &still, eye, &view);
    /* Turning right: it is left behind, to the left; a wild turn stops at the limit. */
    ViewModel3State s = still;
    s.turn_yaw = 1.0f;
    Frame3 f = viewmodel3_frame(&v, &s, eye, &view);
    CHECK(SDL_fabsf((rest.o.x - f.o.x) - v.sway) < 1e-5f && f.z.x < 0.0f);
    s.turn_yaw = 500.0f;
    f = viewmodel3_frame(&v, &s, eye, &view);
    CHECK(SDL_fabsf((rest.o.x - f.o.x) - v.sway_max) < 1e-5f && f.z.x > -0.1f);
    /* A stride: never above its place, lowest in mid-step, back at rest between steps. */
    s = still;
    s.stride = 1.0f;
    s.walk_phase = SDL_PI_F * 0.5f;
    f = viewmodel3_frame(&v, &s, eye, &view);
    CHECK(SDL_fabsf((rest.o.y - f.o.y) - v.bob_up) < 1e-5f);
    s.walk_phase = SDL_PI_F;
    CHECK(SDL_fabsf(viewmodel3_frame(&v, &s, eye, &view).o.y - rest.o.y) < 1e-5f);
    /* A shot: back along the view and the muzzle up; the kick eases to nothing. */
    s = still;
    s.kick = viewmodel3_kick(0.0f, 0.2f);
    f = viewmodel3_frame(&v, &s, eye, &view);
    CHECK(s.kick == 1.0f && SDL_fabsf((rest.o.z - f.o.z) - v.kick_back) < 1e-5f && f.z.y > 0.1f);
    CHECK(SDL_fabsf(viewmodel3_kick(0.1f, 0.2f) - 0.25f) < 1e-5f && viewmodel3_kick(0.2f, 0.2f) == 0.0f);
    CHECK(viewmodel3_kick(-0.1f, 0.2f) == 0.0f && viewmodel3_kick(0.1f, 0.0f) == 0.0f);
    /* Lowered: below its place, its muzzle down; half raised: half way. */
    s = still;
    s.raised = 0.0f;
    f = viewmodel3_frame(&v, &s, eye, &view);
    CHECK(SDL_fabsf((rest.o.y - f.o.y) - v.lower_drop) < 1e-5f && f.z.y < -0.5f);
    s.raised = 0.5f;
    CHECK(SDL_fabsf((rest.o.y - viewmodel3_frame(&v, &s, eye, &view).o.y) - v.lower_drop * 0.5f) < 1e-5f);
    /* A sidestep to the right: it rolls that way (its up leans right); its axes stay square. */
    s = still;
    s.strafe = 1.0f;
    f = viewmodel3_frame(&v, &s, eye, &view);
    CHECK(f.y.x > 0.0f && SDL_fabsf(vec3_dot(f.x, f.y)) < 1e-5f && SDL_fabsf(vec3_length(f.z) - 1.0f) < 1e-5f);
}

int main(void)
{
    printf("test_viewmodel3d\n");
    test_place();
    test_motions();
    return test_finish();
}
