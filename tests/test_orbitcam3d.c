/* =============================================================================
 * tests/test_orbitcam3d.c: the orbit camera (render3d/orbitcam3d.h), headless
 *
 * Its axes are the right-handed set its header promises: at yaw 0 and pitch
 * 0 it looks along -z with x to the right and y up; at yaw pi/2 along +x; a
 * pitch above 0 looks down; the basis is mirrored (right = forward x up) and
 * orthonormal at any yaw and pitch. The eye stands 'distance' back from the
 * target along the view. A drag turns it by the drag's pixels, the arrow
 * keys by their rate, the wheel brings it nearer by a fixed factor a notch;
 * the pitch stops short of straight up and down; a drag or a wheel the
 * caller does not pass on (the pointer over a panel) moves nothing. The draw
 * blends last tick's numbers into this tick's. The input is a HostInput
 * filled by hand: no window.
 * ============================================================================= */
#include <math.h>
#include <stdio.h>
#include <SDL3/SDL.h>
#include "render3d/orbitcam3d.h"

static int g_failed;
#define CHECK(cond, ...) do { if (!(cond)) { g_failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static bool near3(Vec3 a, Vec3 b, float tol)
{
    return fabsf(a.x - b.x) < tol && fabsf(a.y - b.y) < tol && fabsf(a.z - b.z) < tol;
}

/* The axes at the four places the header names, and the hand of every basis. */
static void axes(void)
{
    const Basis3 front = orbitcam3_basis(0.0f, 0.0f);
    CHECK(near3(front.forward, vec3(0, 0, -1), 1e-5f), "yaw 0 does not look along -z");
    CHECK(near3(front.right, vec3(1, 0, 0), 1e-5f) && near3(front.up, vec3(0, 1, 0), 1e-5f), "yaw 0: x is not right or y not up");
    const Basis3 side = orbitcam3_basis(SDL_PI_F * 0.5f, 0.0f);
    CHECK(near3(side.forward, vec3(1, 0, 0), 1e-5f), "yaw pi/2 does not look along +x");
    const Basis3 down = orbitcam3_basis(0.0f, 0.5f);
    CHECK(down.forward.y < -0.4f, "a pitch above 0 does not look down (forward y %.3f)", (double)down.forward.y);
    for (int i = 0; i < 24; i++) {
        const float yaw = (float)i * 0.7f - 6.0f, pitch = (float)(i % 7) * 0.4f - 1.2f;
        const Basis3 b = orbitcam3_basis(yaw, pitch);
        const Vec3 fxu = vec3_cross(b.forward, b.up);
        CHECK(near3(b.right, fxu, 1e-4f), "yaw %.2f pitch %.2f: right is not forward x up", (double)yaw, (double)pitch);
        CHECK(basis3_is_mirrored(&b), "yaw %.2f pitch %.2f: the basis is not mirrored", (double)yaw, (double)pitch);
        CHECK(fabsf(vec3_length(b.right) - 1.0f) < 1e-4f && fabsf(vec3_dot(b.forward, b.up)) < 1e-4f, "not orthonormal");
    }
}

/* The eye 'distance' back along the view; the draw's blend. */
static void pose(void)
{
    OrbitCam3 c = { 0 };
    orbitcam3_set(&c, vec3(1, 2, 3), 10.0f, 0.3f, 0.2f);
    Vec3 eye;
    Basis3 view;
    orbitcam3_pose(&c, 1.0f, &eye, &view);
    CHECK(fabsf(vec3_length(vec3_sub(eye, vec3(1, 2, 3))) - 10.0f) < 1e-3f, "the eye is not 10 from the target");
    CHECK(near3(vec3_add(eye, vec3_scale(view.forward, 10.0f)), vec3(1, 2, 3), 1e-3f), "the eye does not look at the target");
    orbitcam3_set(&c, vec3(0, 0, 0), 0.0f, 0.0f, 0.0f);
    CHECK(c.distance == 10.0f && c.auto_rate > 0.0f, "no distance is not made a usable one (%.3f)", (double)c.distance);
    /* A tick that turns it: halfway, the draw shows half the turn. */
    HostInput in;
    SDL_zero(in);
    in.mouse_dx = 100.0f;
    orbitcam3_tick(&c, &in, true, false, 1.0f / 60.0f);
    const float turned = c.yaw - c.prev_yaw;
    CHECK(turned > 0.0f, "a drag to the right does not turn it");
    orbitcam3_pose(&c, 0.5f, &eye, &view);
    const Basis3 half = orbitcam3_basis(c.prev_yaw + 0.5f * turned, c.pitch);
    CHECK(near3(view.forward, half.forward, 1e-5f), "the draw does not blend last tick's yaw into this one's");
}

/* The moves: a drag, the keys, the wheel, the limits, and what the caller holds back. */
static void moves(void)
{
    OrbitCam3 c = { 0 };
    orbitcam3_set(&c, vec3(0, 0, 0), 8.0f, 0.0f, 0.0f);
    HostInput in;
    SDL_zero(in);
    in.mouse_dx = 50.0f;
    in.mouse_dy = 20.0f;
    in.wheel = 1.0f;
    orbitcam3_tick(&c, &in, false, false, 0.1f);
    CHECK(c.yaw == 0.0f && c.pitch == 0.0f && c.distance == 8.0f, "a drag or wheel held back (over a panel) moved it");
    orbitcam3_tick(&c, &in, true, true, 0.1f);
    CHECK(fabsf(c.yaw / c.pitch - 2.5f) < 1e-3f && c.yaw > 0.0f, "a drag turns it unevenly (yaw %.4f, pitch %.4f)", (double)c.yaw,
          (double)c.pitch);
    CHECK(c.distance < 8.0f && fabsf(8.0f / c.distance - 1.12f) < 1e-3f, "a wheel notch nearer: %.4f, not 8 / 1.12", (double)c.distance);
    c.drag_scale = 2.0f;
    const float before = c.yaw;
    SDL_zero(in);
    in.mouse_dx = 50.0f;
    orbitcam3_tick(&c, &in, true, false, 0.1f);
    CHECK(fabsf((c.yaw - before) / before - 2.0f) < 1e-3f, "the drag speed does not scale the turn");
    /* The arrow keys: a second of the right key turns it by its rate. */
    SDL_zero(in);
    in.held[SDL_SCANCODE_RIGHT / 64] |= (Uint64)1 << (SDL_SCANCODE_RIGHT % 64);
    CHECK(host_key(&in, SDL_SCANCODE_RIGHT), "the test's key is not seen as held");
    const float yaw0 = c.yaw;
    for (int i = 0; i < 60; i++) orbitcam3_tick(&c, &in, false, false, 1.0f / 60.0f);
    CHECK(fabsf(c.yaw - yaw0 - 1.4f) < 1e-3f, "a second of the right key turned it %.4f, not 1.4", (double)(c.yaw - yaw0));
    /* The pitch's stops, and the distance's. */
    SDL_zero(in);
    in.mouse_dy = 1e6f;
    in.wheel = 1e3f;
    orbitcam3_tick(&c, &in, true, true, 0.1f);
    CHECK(c.pitch <= 1.5f && c.pitch > 1.49f, "the pitch went past its stop: %.4f", (double)c.pitch);
    CHECK(c.distance >= 0.05f, "the wheel took it to %.5f", (double)c.distance);
    in.mouse_dy = -1e6f;
    in.wheel = -1e3f;
    orbitcam3_tick(&c, &in, true, true, 0.1f);
    CHECK(c.pitch >= -1.5f && c.distance <= 1e6f, "the pitch or distance went past its other stop");
    /* Turning by itself. */
    orbitcam3_set(&c, vec3(0, 0, 0), 5.0f, 0.0f, 0.0f);
    c.autorotate = true;
    SDL_zero(in);
    orbitcam3_tick(&c, &in, false, false, 2.0f);
    CHECK(fabsf(c.yaw - 2.0f * c.auto_rate) < 1e-5f, "two seconds of turning by itself: %.4f", (double)c.yaw);
}

int main(void)
{
    axes();
    pose();
    moves();
    if (g_failed == 0) printf("orbitcam3d: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
