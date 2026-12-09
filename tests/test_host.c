/* =============================================================================
 * tests/test_host.c: the host runtime (core/host.h), headless
 *
 * Linked with the engine's library alone (perdia, no game): it is also the
 * proof that a host needs no game's code.
 *
 * THE INPUT, from made-up SDL events: a key pressed is pressed for one tick
 * and held for as long as it is down; a key pressed and released between two
 * ticks is still held and pressed for one tick, then neither; auto-repeat is
 * no press; a key let go and pressed again between ticks is pressed again;
 * the mouse's buttons the same; motion and wheel summed over a tick, then
 * cleared; losing the focus lets every key go.
 *
 * THE TICKS (host_ticks_due), from made-up frame times: 60 Hz frames give
 * one tick each, the remainder carried; a long stall is capped.
 *
 * THE RECORDER'S ARITHMETIC: the fixed clock's ticks before each frame
 * (2 a frame at 60 and 30; 2, 3, 2, 3 ... with an alpha at 60 and 24; no
 * drift after a long run), which frames a recording saves, and their names.
 *
 * THE LOOP (host_run) with no window and a collecting renderer: 'frames'
 * draws exactly that many frames and ends the run; on the fixed clock each
 * frame is drawn after exactly its ticks, whatever the real time.
 *
 * HIDDEN RUNS' CHOICE (host_hidden_asked): PERDIA_HIDDEN unset or empty
 * keeps the caller's default, "0" says no, anything else yes. (A hidden
 * run on the GPU: tests/test_hidden_run.c.)
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include "core/host.h"

static int g_failures;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                  \
        }                                                                  \
    } while (0)

static SDL_Event key_event(SDL_EventType type, SDL_Scancode key, bool repeat)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    e.key.scancode = key;
    e.key.repeat = repeat;
    e.key.down = type == SDL_EVENT_KEY_DOWN;
    return e;
}

static void send(HostInput *in, SDL_EventType type, SDL_Scancode key)
{
    const SDL_Event e = key_event(type, key, false);
    host_input_event(in, &e);
}

static void test_keys(void)
{
    HostInput in;
    SDL_zero(in);
    send(&in, SDL_EVENT_KEY_DOWN, SDL_SCANCODE_A);
    host_input_tick(&in);
    CHECK(host_key(&in, SDL_SCANCODE_A) && host_pressed(&in, SDL_SCANCODE_A));
    CHECK(!host_key(&in, SDL_SCANCODE_B) && !host_pressed(&in, SDL_SCANCODE_B));
    const SDL_Event repeat = key_event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_A, true);
    host_input_event(&in, &repeat);   /* auto-repeat: no new press */
    host_input_tick(&in);
    CHECK(host_key(&in, SDL_SCANCODE_A) && !host_pressed(&in, SDL_SCANCODE_A));   /* held, seen once */
    host_input_tick(&in);
    CHECK(host_key(&in, SDL_SCANCODE_A) && !host_pressed(&in, SDL_SCANCODE_A));
    send(&in, SDL_EVENT_KEY_UP, SDL_SCANCODE_A);
    host_input_tick(&in);
    CHECK(!host_key(&in, SDL_SCANCODE_A) && !host_pressed(&in, SDL_SCANCODE_A));

    /* A tap inside one tick: down and up before the tick comes. */
    send(&in, SDL_EVENT_KEY_DOWN, SDL_SCANCODE_SPACE);
    send(&in, SDL_EVENT_KEY_UP, SDL_SCANCODE_SPACE);
    host_input_tick(&in);
    CHECK(host_key(&in, SDL_SCANCODE_SPACE) && host_pressed(&in, SDL_SCANCODE_SPACE));
    host_input_tick(&in);
    CHECK(!host_key(&in, SDL_SCANCODE_SPACE) && !host_pressed(&in, SDL_SCANCODE_SPACE));

    /* Held, let go and pressed again between two ticks: a new press. */
    send(&in, SDL_EVENT_KEY_DOWN, SDL_SCANCODE_W);
    host_input_tick(&in);
    send(&in, SDL_EVENT_KEY_UP, SDL_SCANCODE_W);
    send(&in, SDL_EVENT_KEY_DOWN, SDL_SCANCODE_W);
    host_input_tick(&in);
    CHECK(host_key(&in, SDL_SCANCODE_W) && host_pressed(&in, SDL_SCANCODE_W));

    /* The focus lost: every key let go (its key-up goes elsewhere). */
    SDL_Event focus;
    SDL_zero(focus);
    focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    host_input_event(&in, &focus);
    host_input_tick(&in);
    CHECK(!host_key(&in, SDL_SCANCODE_W));
    /* Scancodes out of range are ignored, never written. */
    send(&in, SDL_EVENT_KEY_DOWN, (SDL_Scancode)SDL_SCANCODE_COUNT);
    host_input_tick(&in);
    CHECK(!host_key(&in, (SDL_Scancode)SDL_SCANCODE_COUNT));
}

static void test_mouse(void)
{
    HostInput in;
    SDL_zero(in);
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.button = SDL_BUTTON_LEFT;
    host_input_event(&in, &e);
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    host_input_event(&in, &e);   /* a click inside one tick */
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.x = 100.0f; e.motion.y = 50.0f; e.motion.xrel = 3.0f; e.motion.yrel = -2.0f;
    host_input_event(&in, &e);
    e.motion.x = 104.0f; e.motion.y = 49.0f; e.motion.xrel = 4.0f; e.motion.yrel = -1.0f;
    host_input_event(&in, &e);
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_WHEEL;
    e.wheel.y = 1.0f;
    e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
    host_input_event(&in, &e);
    e.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;   /* natural scrolling: the other way round */
    e.wheel.y = -1.0f;
    host_input_event(&in, &e);
    host_input_tick(&in);
    CHECK(host_button(&in, SDL_BUTTON_LEFT) && host_button_pressed(&in, SDL_BUTTON_LEFT));
    CHECK(!host_button(&in, SDL_BUTTON_RIGHT));
    CHECK(in.mouse_x == 104.0f && in.mouse_y == 49.0f);
    CHECK(in.mouse_dx == 7.0f && in.mouse_dy == -3.0f);
    CHECK(in.wheel == 2.0f);
    host_input_tick(&in);
    CHECK(!host_button(&in, SDL_BUTTON_LEFT) && !host_button_pressed(&in, SDL_BUTTON_LEFT));
    CHECK(in.mouse_dx == 0.0f && in.wheel == 0.0f && in.mouse_x == 104.0f);
}

static void test_ticks(void)
{
    const double tick = 1.0 / 60.0;
    double acc = 0.0;
    int total = 0;
    for (int f = 0; f < 600; f++) total += host_ticks_due(&acc, tick, tick);
    CHECK(total >= 599 && total <= 600);   /* one a frame (a rounding may carry the last) */
    CHECK(acc >= 0.0 && acc < tick);
    acc = 0.0;
    CHECK(host_ticks_due(&acc, tick * 0.5, tick) == 0);   /* half a tick: none yet ... */
    CHECK(host_ticks_due(&acc, tick * 0.6, tick) == 1);   /* ... and the rest makes one */
    CHECK(acc > tick * 0.09 && acc < tick * 0.11);       /* a tenth carried */
    acc = 0.0;
    CHECK(host_ticks_due(&acc, 5.0, tick) == 15);          /* a 5 s stall counts as 0.25 s */
    CHECK(host_ticks_due(&acc, -1.0, tick) == 0);
    CHECK(host_ticks_due(&acc, 1.0, 0.0) == 0);            /* no tick length: no ticks, no endless loop */
}

static void test_fixed_clock(void)
{
    /* 60 ticks and 30 frames a second: 2 ticks a frame, frame 0 at tick 0. */
    for (Uint64 f = 0; f < 300; f++) {
        CHECK(host_fixed_ticks_before(f, 60, 30) == 2 * f);
        CHECK(host_fixed_alpha(f, 60, 30) == 0.0f);
    }
    /* 60 and 24: 2.5 ticks a frame, so 2 and 3 in turn, half a tick carried. */
    CHECK(host_fixed_ticks_before(1, 60, 24) == 2 && host_fixed_alpha(1, 60, 24) == 0.5f);
    CHECK(host_fixed_ticks_before(2, 60, 24) == 5 && host_fixed_alpha(2, 60, 24) == 0.0f);
    CHECK(host_fixed_ticks_before(3, 60, 24) == 7 && host_fixed_alpha(3, 60, 24) == 0.5f);
    /* An hour of frames lands exactly on an hour of ticks: no drift. */
    CHECK(host_fixed_ticks_before(30u * 3600u, 60, 30) == 60u * 3600u);
    CHECK(host_fixed_ticks_before(24u * 3600u, 60, 24) == 60u * 3600u);
    CHECK(host_fixed_ticks_before(10, 0, 30) == 0 && host_fixed_ticks_before(10, 60, 0) == 0);
}

static void test_rec_frames(void)
{
    HostDesc d;
    SDL_zero(d);
    int n = -1;
    CHECK(!host_rec_number(&d, 0, &n));   /* no rec_path: nothing recorded */
    d.rec_path = "out/f";
    d.rec_start_frame = 10;
    d.rec_frames = 3;
    CHECK(!host_rec_number(&d, 9, &n));
    CHECK(host_rec_number(&d, 10, &n) && n == 0);
    CHECK(host_rec_number(&d, 12, &n) && n == 2);
    CHECK(!host_rec_number(&d, 13, &n));
    d.rec_frames = 0;   /* none asked for: one */
    CHECK(host_rec_number(&d, 10, &n) && n == 0 && !host_rec_number(&d, 11, &n));

    char name[32];
    CHECK(host_rec_file(name, sizeof name, "out/f", 0) && SDL_strcmp(name, "out/f_00000.bmp") == 0);
    CHECK(host_rec_file(name, sizeof name, "out/f", 149) && SDL_strcmp(name, "out/f_00149.bmp") == 0);
    CHECK(host_rec_file(name, sizeof name, "f", 123456) && SDL_strcmp(name, "f_123456.bmp") == 0);
    char tiny[8];
    CHECK(!host_rec_file(tiny, sizeof tiny, "out/f", 1));   /* cut: refused */
}

typedef struct Counts {
    int updates, draws;
    Uint32 vertices;   /* the last draw's batch */
} Counts;

static void count_update(void *ctx, Host *h, float dt)
{
    (void)h;
    (void)dt;
    ((Counts *)ctx)->updates++;
}

static void count_draw(void *ctx, Host *h, float alpha)
{
    Counts *c = ctx;
    c->draws++;
    CHECK(alpha >= 0.0f && alpha < 1.0f);
    renderer_rect(&h->renderer, vec2(10.0f, 10.0f), 4.0f, 4.0f, (Color){ 1, 1, 1, 1 });
    c->vertices = renderer_stats(&h->renderer).vertices;
}

static void test_run(void)
{
    static Host h;          /* static: the Renderer in it is big */
    static Vertex batch[64];
    SDL_zero(h);
    renderer_begin_collect(&h.renderer, batch, 64);   /* no window, no GPU */
    h.desc.frames = 3;
    h.tick_seconds = 1.0 / 60.0;
    h.running = true;
    Counts c = { 0 };
    const HostCallbacks cb = { .update = count_update, .draw = count_draw };
    host_run(&h, &cb, &c);
    CHECK(c.draws == 3 && h.frames == 3);
    CHECK(!h.running);
    CHECK((Uint64)c.updates == h.ticks);
    CHECK(c.vertices == 6);   /* the rectangle drawn in each frame: two triangles */
    host_quit(&h);
    CHECK(!h.running);

    /* The fixed clock: 5 frames at 30 a second, 60 ticks a second. The run
     * takes far less real time than 4/30 s, yet the last frame (4) is drawn
     * after exactly 8 ticks, and none run after it. */
    SDL_zero(h);
    renderer_begin_collect(&h.renderer, batch, 64);
    h.desc.frames = 5;
    h.desc.tick_rate = 60;
    h.desc.rec_fps = 30;
    h.fixed_clock = true;
    h.tick_seconds = 1.0 / 60.0;
    h.running = true;
    Counts f = { 0 };
    host_run(&h, &cb, &f);
    CHECK(f.draws == 5 && h.frames == 5);
    CHECK(f.updates == 8 && h.ticks == 8);
}

static void test_hidden_asked(void)
{
    CHECK(!host_hidden_asked(NULL, false));   /* not set: the caller's default */
    CHECK(host_hidden_asked(NULL, true));
    CHECK(host_hidden_asked("", true));       /* set but empty: as not set */
    CHECK(!host_hidden_asked("", false));
    CHECK(!host_hidden_asked("0", true));     /* "0" forbids it, even where the caller wants it */
    CHECK(host_hidden_asked("1", false));     /* anything else asks for it */
    CHECK(host_hidden_asked("yes", false));
    CHECK(!host_hidden_active());             /* nothing prepared in this program: no run is hidden */
}

int main(void)
{
    if (!SDL_Init(SDL_INIT_EVENTS)) {   /* the loop polls events; no video */
        printf("SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    test_keys();
    test_mouse();
    test_ticks();
    test_fixed_clock();
    test_rec_frames();
    test_run();
    test_hidden_asked();
    SDL_Quit();
    if (g_failures > 0) {
        printf("test_host: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("test_host: all checks passed\n");
    return 0;
}
