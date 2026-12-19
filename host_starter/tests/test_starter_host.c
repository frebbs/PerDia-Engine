/* =============================================================================
 * tests/test_starter_host.c: the viewer's pure part and its drawing, headless
 *
 * No window and no GPU: the input is a HostInput made from SDL events by
 * the host's own pure functions (host_input_event, host_input_tick), the
 * pointer then placed by hand in logical pixels as host_run would, and the
 * object is drawn into a COLLECTING Depth3 (depth3_begin_collect), whose
 * vertices are read back. What is checked:
 *   - the first state: the clock at 0 s, real time, running; the readout on;
 *   - the clock: whole ticks add up to the time shown, a pause stops it,
 *     the rate steps by two and stops at its ends, a frame blends between
 *     two ticks, the readout writes the rate;
 *   - the keys: Space, the comma, the full stop and H do what the readout
 *     says;
 *   - the camera: a drag with the left button turns it, one without does
 *     not, the wheel zooms, and neither acts with the pointer on a panel;
 *   - the frame: the object turns with the clock (half a turn at 30 s), its
 *     faces lie on the object and face out of it (lit as a solid), and the
 *     scene's eye is the camera's distance from the object.
 * A new rule of the viewer gets a test here.
 * ============================================================================= */
#include <math.h>
#include <stdio.h>
#include <SDL3/SDL.h>
#include "viewer.h"

static int g_failed;
#define CHECK(cond, ...) do { if (!(cond)) { g_failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const float TICK = 1.0f / 60.0f;   /* the host's tick at its default rate */

/* A key press as the host sees it: the key goes down and up between two ticks. */
static void press(HostInput *in, SDL_Scancode key)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.scancode = key;
    e.key.down = true;
    host_input_event(in, &e);
    e.type = SDL_EVENT_KEY_UP;
    e.key.down = false;
    host_input_event(in, &e);
}

/* One tick of the viewer with what the events left in 'in', the pointer at
 * (x, y) logical pixels, moved (dx, dy) and the wheel turned 'wheel' notches. */
static void tick(Viewer *v, HostInput *in, float x, float y, float dx, float dy, float wheel)
{
    host_input_tick(in);
    in->mouse_x = x;
    in->mouse_y = y;
    in->mouse_dx = dx;
    in->mouse_dy = dy;
    in->wheel = wheel;
    viewer_tick(v, in, TICK);
}

/* The left mouse button down (true) or up. */
static void left_button(HostInput *in, bool down)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.down = down;
    host_input_event(in, &e);
}

static void first_state(void)
{
    static Viewer v;   /* static: the Ui inside is a few kilobytes */
    viewer_start(&v);
    CHECK(v.clock.seconds == 0.0 && v.clock.rate == 1.0 && !v.clock.paused, "the clock does not start at 0 s, x1, running");
    CHECK(v.hud && v.cam.distance > 1.0f, "the readout is off, or the camera inside the object");
}

static void clock_runs(void)
{
    /* The host hands its update a float dt (1/60 rounded to a float: 1.0000000522 s a second), so the
     * sums are compared to a millionth of a second. */
    ViewerClock c = { .rate = 1.0 };
    for (int i = 0; i < 60; i++) viewer_clock_tick(&c, (double)TICK);
    CHECK(fabs(c.seconds - 1.0) < 1e-6, "60 ticks at x1 are %.9f s, not 1", c.seconds);
    CHECK(fabs(viewer_clock_at(&c, 0.5f) - (c.seconds - (double)TICK * 0.5)) < 1e-9, "the frame's blend is not halfway between two ticks");
    const double before = c.seconds;
    c.rate = 4.0;
    viewer_clock_tick(&c, 0.5);
    CHECK(fabs(c.seconds - before - 2.0) < 1e-9 && c.prev_seconds == before, "x4 for 0.5 s does not add 2 s");
    const double stopped = c.seconds;
    c.paused = true;
    viewer_clock_tick(&c, 0.5);
    CHECK(c.seconds == stopped && viewer_clock_at(&c, 0.7f) == stopped, "a paused clock moved");
    CHECK(viewer_rate_faster(1.0) == 2.0 && viewer_rate_slower(1.0) == 0.5, "the rate does not step by two");
    CHECK(viewer_rate_faster(VIEWER_RATE_MAX) == VIEWER_RATE_MAX && viewer_rate_slower(VIEWER_RATE_MIN) == VIEWER_RATE_MIN,
          "the rate goes past its ends");
    char text[32];
    viewer_rate_text(&c, text, sizeof text);
    CHECK(SDL_strcmp(text, "paused") == 0, "a paused clock reads '%s'", text);
    c.paused = false;
    viewer_rate_text(&c, text, sizeof text);
    CHECK(SDL_strcmp(text, "x4") == 0, "x4 reads '%s'", text);
    c.rate = 0.25;
    viewer_rate_text(&c, text, sizeof text);
    CHECK(SDL_strcmp(text, "x1/4") == 0, "a quarter reads '%s'", text);
}

/* Space, the comma, the full stop and H; the pointer far from the panels. */
static void keys(void)
{
    static Viewer v;
    viewer_start(&v);
    HostInput in;
    SDL_zero(in);
    press(&in, SDL_SCANCODE_PERIOD);
    press(&in, SDL_SCANCODE_SPACE);
    tick(&v, &in, 960.0f, 300.0f, 0.0f, 0.0f, 0.0f);
    CHECK(v.clock.paused && v.clock.rate == 2.0 && v.clock.seconds == 0.0, "Space and . did not pause and speed up");
    press(&in, SDL_SCANCODE_SPACE);
    press(&in, SDL_SCANCODE_COMMA);
    press(&in, SDL_SCANCODE_COMMA);
    tick(&v, &in, 960.0f, 300.0f, 0.0f, 0.0f, 0.0f);   /* (two presses in one tick are one) */
    CHECK(!v.clock.paused && v.clock.rate == 1.0 && v.clock.seconds > 0.0, "Space and , did not run on and slow down");
    press(&in, SDL_SCANCODE_H);
    tick(&v, &in, 960.0f, 300.0f, 0.0f, 0.0f, 0.0f);
    CHECK(!v.hud, "H did not hide the readout");
}

/* A drag and the wheel, off the panels and on one. */
static void camera(void)
{
    static Viewer v;
    viewer_start(&v);
    HostInput in;
    SDL_zero(in);
    const float yaw = v.cam.yaw, distance = v.cam.distance;
    tick(&v, &in, 960.0f, 300.0f, 40.0f, 0.0f, 0.0f);
    CHECK(v.cam.yaw == yaw, "the pointer moving with no button turned the camera");
    left_button(&in, true);
    tick(&v, &in, 960.0f, 300.0f, 40.0f, 0.0f, 0.0f);
    CHECK(v.cam.yaw > yaw, "a drag to the right did not turn the camera");
    tick(&v, &in, 960.0f, 300.0f, 0.0f, 0.0f, 2.0f);
    CHECK(v.cam.distance < distance, "the wheel away from the user did not bring the camera nearer");
    /* On the readout (bottom left): the tick's pass says the pointer is the panel's. */
    tick(&v, &in, 60.0f, 1040.0f, 0.0f, 0.0f, 0.0f);
    CHECK(ui_wants_pointer(&v.ui), "the pointer on the readout is not the panel's");
    const float yaw_on_panel = v.cam.yaw, distance_on_panel = v.cam.distance;
    tick(&v, &in, 60.0f, 1040.0f, 40.0f, 0.0f, 2.0f);
    CHECK(v.cam.yaw == yaw_on_panel && v.cam.distance == distance_on_panel, "a drag or the wheel on a panel moved the camera");
}

/* The object turns with the clock; its faces are on it and face out; the eye is the camera's. */
static void frame(void)
{
    static Viewer v;
    viewer_start(&v);
    v.clock.seconds = v.clock.prev_seconds = 30.0;
    CHECK(fabsf(viewer_object_turn(&v, 1.0f) - SDL_PI_F) < 1e-4f, "30 s is not half a turn (%.5f)", (double)viewer_object_turn(&v, 1.0f));
    static Depth3 d;   /* static: a Depth3 is big */
    static Depth3Vertex verts[1024];
    depth3_begin_collect(&d, verts, (Uint32)(sizeof verts / sizeof verts[0]));
    CHECK(depth3_begin(&d, NULL), "the collecting pass did not begin");
    viewer_draw_object(&d, &v, 1.0f);
    depth3_end(&d, NULL, NULL);
    CHECK(d.count >= 36 && d.count % 3 == 0, "the object made %u vertices", (unsigned)d.count);
    for (Uint32 t = 0; t + 2 < d.count; t += 3) {
        const Depth3Vertex *a = &verts[t];
        const Vec3 centre = vec3((a[0].x + a[1].x + a[2].x) / 3.0f, (a[0].y + a[1].y + a[2].y) / 3.0f,
                                 (a[0].z + a[1].z + a[2].z) / 3.0f);
        const Vec3 normal = vec3(a->nx, a->ny, a->nz);
        CHECK(vec3_length(centre) < 1.75f, "triangle %u lies off the object", (unsigned)(t / 3));
        CHECK(vec3_dot(normal, centre) > 0.0f, "triangle %u faces into the object", (unsigned)(t / 3));
    }
    Depth3Scene scene;
    viewer_scene(&v, 1.0f, &scene);
    CHECK(fabsf(vec3_length(scene.eye) - v.cam.distance) < 1e-3f, "the eye is %.3f from the object, not the camera's %.3f",
          (double)vec3_length(scene.eye), (double)v.cam.distance);
    CHECK(scene.sun.r > 0.0f && scene.sky_box > 0.0f, "no sun or no sky");
}

int main(void)
{
    first_state();
    clock_runs();
    keys();
    camera();
    frame();
    if (g_failed > 0) {
        printf("test_starter_host: %d check(s) failed\n", g_failed);
        return 1;
    }
    printf("test_starter_host: all checks passed\n");
    return 0;
}
