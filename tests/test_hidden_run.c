/* =============================================================================
 * tests/test_hidden_run.c: a hidden run (core/host.h, HIDDEN RUNS) on the GPU
 *
 * A host made with HostDesc.hidden draws a few frames and saves the last as
 * a .bmp; the test then reads the file back. What it checks:
 *   - nothing can reach a screen: SDL's video driver is "offscreen" and the
 *     window carries SDL_WINDOW_HIDDEN in every frame;
 *   - every frame asked for is drawn (a hidden window does not pause the
 *     loop, as a minimised one does);
 *   - the picture is the frame drawn, read from the offscreen target: the
 *     left half red, the right half black (a 960-unit rectangle drawn over
 *     the left half of the 1920 x 1080 logical screen).
 *
 * It needs a GPU (and the engine's shaders beside it: <build>/shaders). With
 * none, host_init fails and the test is SKIPPED (exit 77, ctest's
 * SKIP_RETURN_CODE), not failed: a machine with no GPU cannot draw at all.
 * PERDIA_HIDDEN is set to 1 first, so an environment that says 0 cannot
 * make this test show a window.
 *
 * Usage: test_engine_hidden_run <file.bmp>   (the frame is written there)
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

/* What the draw callback saw, frame by frame. */
typedef struct Seen {
    int  frames;          /* draw calls */
    bool always_hidden;   /* the window had SDL_WINDOW_HIDDEN in every one */
} Seen;

static void draw(void *ctx, Host *h, float alpha)
{
    (void)alpha;
    Seen *seen = ctx;   /* the caller's, handed back */
    seen->frames++;
    if ((SDL_GetWindowFlags(h->window) & SDL_WINDOW_HIDDEN) == 0) seen->always_hidden = false;
    /* The left half of the logical screen (1920 x 1080), a plain red. */
    renderer_rect(&h->renderer, vec2(480.0f, 540.0f), 960.0f, 1080.0f, (Color){ 0.8f, 0.05f, 0.05f, 1.0f });
}

/* The saved frame's pixel at (x, y) as 8-bit r, g, b. False when it cannot be read. */
static bool pixel(SDL_Surface *s, int x, int y, Uint8 *r, Uint8 *g, Uint8 *b)
{
    Uint8 a = 0;
    return SDL_ReadSurfacePixel(s, x, y, r, g, b, &a);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: test_engine_hidden_run <file.bmp>\n");
        return 2;
    }
    const char *path = argv[1];   /* borrowed from argv: lives as long as the program */
    SDL_setenv_unsafe(HOST_HIDDEN_ENV, "1", 1);   /* hidden whatever the environment said */
    SDL_RemovePath(path);   /* a file left by an earlier run must not pass for this one's */

    static Host host;   /* static: the Renderer in it is big */
    const HostDesc desc = { .title = "hidden run test", .frames = 3, .snap_path = path, .hidden = true };
    if (!host_init(&host, &desc)) {
        printf("test_hidden_run: SKIPPED: no GPU to draw with (%s)\n", SDL_GetError());
        return 77;
    }
    CHECK(host.hidden);
    CHECK(host_hidden_active());
    const char *driver = SDL_GetCurrentVideoDriver();   /* borrowed: SDL's */
    CHECK(driver != NULL && SDL_strcmp(driver, "offscreen") == 0);
    Seen seen = { .frames = 0, .always_hidden = true };
    const HostCallbacks callbacks = { .update = NULL, .draw = draw, .event = NULL, .gpu_shutdown = NULL };
    host_run(&host, &callbacks, &seen);
    CHECK(seen.frames == 3);
    CHECK(seen.always_hidden);
    CHECK(!host.snap_failed);
    host_shutdown(&host, &callbacks, &seen);

    SDL_Surface *s = SDL_LoadBMP(path);   /* OWNED: destroyed below */
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(s->w == 1920 && s->h == 1080);
        Uint8 r = 0, g = 0, b = 0;
        CHECK(pixel(s, 480, 540, &r, &g, &b));
        printf("left (480, 540): %u %u %u\n", r, g, b);
        CHECK(r > 120 && g < 60 && b < 60);   /* red, through the bloom and the tone map */
        CHECK(pixel(s, 1440, 540, &r, &g, &b));
        printf("right (1440, 540): %u %u %u\n", r, g, b);
        CHECK(r < 40 && g < 40 && b < 40);    /* nothing drawn there: dark */
        SDL_DestroySurface(s);
    }
    if (g_failures > 0) {
        printf("test_hidden_run: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("test_hidden_run: all checks passed\n");
    return 0;
}
