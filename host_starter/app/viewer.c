/* =============================================================================
 * app/viewer.c: the viewer's pure part: its start, one tick, the clock
 * (viewer.h)
 *
 * Nothing here opens a window or touches the GPU: every function reads its
 * arguments and writes the state it is given, so the tests (tests/) run
 * them headless with a HostInput filled by hand.
 * ============================================================================= */

#include "viewer.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>

/* The camera's first place: three-quarters on, a little above, a few of the
 * object's sizes away (radians and the object's units). */
static const float START_DISTANCE = 7.5f;
static const float START_YAW = 0.6f;
static const float START_PITCH = 0.35f;

void viewer_start(Viewer *v)
{
    SDL_zerop(v);   /* every field 0, false or NULL first: then only what differs */
    orbitcam3_set(&v->cam, vec3(0.0f, 0.0f, 0.0f), START_DISTANCE, START_YAW, START_PITCH);
    v->clock.rate = 1.0;
    v->hud = true;
    const UiStyle clean = ui_style_clean();
    ui_init(&v->ui, &clean);
}

void viewer_clock_tick(ViewerClock *c, double dt)
{
    c->prev_seconds = c->seconds;
    if (!c->paused) c->seconds += dt * c->rate;
}

double viewer_rate_faster(double rate)
{
    return SDL_min(rate * 2.0, VIEWER_RATE_MAX);
}

double viewer_rate_slower(double rate)
{
    return SDL_max(rate * 0.5, VIEWER_RATE_MIN);
}

double viewer_clock_at(const ViewerClock *c, float alpha)
{
    return c->prev_seconds + (c->seconds - c->prev_seconds) * (double)alpha;
}

void viewer_rate_text(const ViewerClock *c, char *out, size_t size)
{
    if (c->paused) {
        snprintf(out, size, "paused");
    } else if (c->rate >= 1.0) {
        snprintf(out, size, "x%.0f", c->rate);
    } else {
        snprintf(out, size, "x1/%.0f", 1.0 / c->rate);   /* the rates are powers of two: 1/rate is whole */
    }
}

/* The readout's tick pass: its pieces laid out for this tick's pointer and
 * nothing drawn, so ui_wants_pointer knows whether the pointer is on a panel. */
static void hud_tick(Viewer *v, const HostInput *in, float dt)
{
    if (!v->hud) {
        ui_begin(&v->ui, NULL, NULL, 0.0f);   /* an empty pass: no panel, so the pointer is the world's */
        ui_end(&v->ui);
        return;
    }
    UiInput ui_in;
    ui_input_from_host(&ui_in, in, false);   /* false: no W A S D for the interface */
    ui_begin(&v->ui, NULL, &ui_in, dt);
    viewer_hud(v, &v->ui);
    ui_end(&v->ui);
}

void viewer_tick(Viewer *v, const HostInput *in, float dt)
{
    hud_tick(v, in, dt);
    if (host_pressed(in, SDL_SCANCODE_SPACE)) v->clock.paused = !v->clock.paused;
    if (host_pressed(in, SDL_SCANCODE_PERIOD)) v->clock.rate = viewer_rate_faster(v->clock.rate);
    if (host_pressed(in, SDL_SCANCODE_COMMA)) v->clock.rate = viewer_rate_slower(v->clock.rate);
    if (host_pressed(in, SDL_SCANCODE_H)) v->hud = !v->hud;
    /* A drag turns the camera only while the left button is held and the
     * pointer is not on a panel; the wheel zooms only off the panels. */
    const bool free = !ui_wants_pointer(&v->ui);
    orbitcam3_tick(&v->cam, in, free && host_button(in, SDL_BUTTON_LEFT), free, dt);
    viewer_clock_tick(&v->clock, (double)dt);
}
