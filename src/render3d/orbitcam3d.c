/* =============================================================================
 * render3d/orbitcam3d.c: the orbit camera (orbitcam3d.h)
 * ============================================================================= */
#include <SDL3/SDL.h>
#include "render3d/orbitcam3d.h"

static const float DRAG_RATE  = 0.006f;   /* radians a logical pixel */
static const float KEY_RATE   = 1.4f;     /* radians a second, arrow keys */
static const float ZOOM_STEP  = 1.12f;    /* a wheel notch: this much nearer or farther */
static const float PITCH_MAX  = 1.5f;     /* just short of straight down or up */

void orbitcam3_set(OrbitCam3 *c, Vec3 target, float distance, float yaw, float pitch)
{
    c->target = target;
    c->distance = c->prev_distance = distance > 0.01f ? distance : 10.0f;
    c->yaw = c->prev_yaw = yaw;
    c->pitch = c->prev_pitch = pitch;
    if (c->auto_rate == 0.0f) c->auto_rate = 0.12f;
}

void orbitcam3_tick(OrbitCam3 *c, const HostInput *in, bool drag, bool wheel, float dt)
{
    c->prev_yaw = c->yaw;
    c->prev_pitch = c->pitch;
    c->prev_distance = c->distance;
    if (drag) {
        const float k = DRAG_RATE * (c->drag_scale > 0.0f ? c->drag_scale : 1.0f);
        c->yaw += in->mouse_dx * k;
        c->pitch += in->mouse_dy * k;
    }
    const float turn = (host_key(in, SDL_SCANCODE_RIGHT) ? 1.0f : 0.0f) - (host_key(in, SDL_SCANCODE_LEFT) ? 1.0f : 0.0f);
    const float nod = (host_key(in, SDL_SCANCODE_DOWN) ? 1.0f : 0.0f) - (host_key(in, SDL_SCANCODE_UP) ? 1.0f : 0.0f);
    c->yaw += turn * KEY_RATE * dt;
    c->pitch += nod * KEY_RATE * dt;
    if (c->autorotate) c->yaw += c->auto_rate * dt;
    c->pitch = SDL_clamp(c->pitch, -PITCH_MAX, PITCH_MAX);
    float notches = wheel ? in->wheel : 0.0f;
    if (host_key(in, SDL_SCANCODE_EQUALS) || host_key(in, SDL_SCANCODE_KP_PLUS)) notches += 4.0f * dt;
    if (host_key(in, SDL_SCANCODE_MINUS) || host_key(in, SDL_SCANCODE_KP_MINUS)) notches -= 4.0f * dt;
    if (notches != 0.0f) c->distance = SDL_clamp(c->distance * SDL_powf(ZOOM_STEP, -notches), 0.05f, 1e6f);
}

Basis3 orbitcam3_basis(float yaw, float pitch)
{
    /* The engine's camera at yaw (pi - yaw) looks along (sin yaw cos pitch, -sin pitch, -cos yaw cos pitch):
     * this camera's forward, the engine's turned over in z. Its right is then this camera's LEFT; mirrored, it
     * is the right, and x right, y up, z towards the eye at yaw 0 (orbitcam3d.h). */
    const Basis3 engine = basis3_from_yaw_pitch_roll(SDL_PI_F - yaw, pitch, 0.0f);
    return basis3_mirrored(&engine);
}

void orbitcam3_pose(const OrbitCam3 *c, float alpha, Vec3 *eye, Basis3 *view)
{
    const float yaw = c->prev_yaw + (c->yaw - c->prev_yaw) * alpha;
    const float pitch = c->prev_pitch + (c->pitch - c->prev_pitch) * alpha;
    const float dist = c->prev_distance + (c->distance - c->prev_distance) * alpha;
    *view = orbitcam3_basis(yaw, pitch);
    *eye = vec3_sub(c->target, vec3_scale(view->forward, dist));
    *eye = vec3_sub(*eye, vec3_scale(view->right, c->pan * dist));   /* the camera steps left: the subject sits right */
}
