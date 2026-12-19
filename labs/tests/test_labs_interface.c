/* =============================================================================
 * tests/test_labs_interface.c: the interface's sounds and hooks, run headless
 *
 * The interface's own sounds as a game designs them again (GAME_SFX_REDESIGN),
 * the frame and between-ticks hooks the engine calls, and the GPU shutdown
 * hook's list of the labs' GPU releases (game/labs_gpu.h). (The checks of the
 * labs that show the interface, UI, UI SCREEN, TITLE LAYOUT and SCREEN
 * LAYOUT, are in their own files, game/lab_<name>.c, and run in the labs.ui
 * test.)
 *
 * The big things are 'static': too big for the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include <string.h>
#include "audio/sfx.h"            /* sfx_redesigned: an engine sound the labs design again */
#include "audio/sfx_internal.h"   /* sfx_design, to read a design */
#include "core/app.h"             /* App: the frame hook's test draws two of the engine's screens */
#include "core/tuning.h"
#include "game/labs_gpu.h"       /* lab_gpu_on_release, labs_gpu_shutdown (GAME_GPU_SHUTDOWN) */
#include "render/layer.h"
#include "states/state.h"         /* STATE_DEF_PLAY, STATE_DEF_DEMO */
#include "ui/theme.h"   /* the layer the theme's words are drawn in */

/* The interface's SOUNDS as a game's own (audio/sfx.h): the labs' sfx.def
 * designs the engine's SFX_MEDAL again with a GAME_SFX_REDESIGN line, so
 * the synth makes that design for it (one sine note, a third of a second:
 * the engine's own ping is two layers), names it as before, and leaves the
 * other engine sounds (the menus') and the labs' own alone. */
static void test_sound_redesign(void)
{
    enum { RATE = 22050 };
    CHECK(sfx_redesigned(SFX_MEDAL) && !sfx_redesigned(SFX_MENU_MOVE) && !sfx_redesigned(SFX_LAB_DING_DONG) && !sfx_redesigned(SFX_COUNT));
    const SfxDef *medal = sfx_design(SFX_MEDAL);
    CHECK(medal->layer_count == 1 && medal->layers[0].wave == WAVE_SINE && medal->layers[0].freq_start == 330.0f);
    CHECK(sfx_length(SFX_MEDAL, RATE) == sfx_design_length(medal, RATE) && sfx_length(SFX_MEDAL, RATE) > RATE / 4 && sfx_length(SFX_MEDAL, RATE) < RATE / 2);
    CHECK(strcmp(sfx_name(SFX_MEDAL), "medal") == 0);
    /* What the mixer is handed (sfx_generate) is the game's design, sample for sample. */
    static float want[RATE];   /* a second's room: static, off the stack */
    float *made = NULL;        /* OWNED once generated: freed below */
    int count = 0;
    const int n = sfx_design_render(medal, RATE, want, RATE);
    CHECK(sfx_generate(SFX_MEDAL, RATE, &made, &count) && count == n && n > 0);
    if (made != NULL) CHECK(same_bytes(made, want, (size_t)n * sizeof want[0]));
    SDL_free(made);
    /* An engine sound nobody named keeps the engine's design: the menu's tick is one short layer. */
    CHECK(sfx_design(SFX_MENU_MOVE)->layer_count == 1 && sfx_length(SFX_MENU_MOVE, RATE) < RATE / 4);
    CHECK(SFX_ENGINE_COUNT == (int)SFX_LAB_DING_DONG);   /* the labs' first sound follows the engine's last */
}

/* The game's hook of every drawn frame (GAME_FRAME_INPUT, here
 * labs_frame_input) is called by the play screen and by the attract demo:
 * a game's file watch runs in both. The App is zeroed and 'static' (it
 * holds the World: megabytes). */
static void test_frame_hook_in_play_and_demo(void)
{
    static App    app;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    const GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 2027, .demo = true };
    world_start(&app.world, &setup);
    const int before = labs_frame_inputs();
    renderer_begin_collect(&app.renderer, buffer, RENDERER_MAX_VERTICES);
    STATE_DEF_PLAY.draw(&app, 0.0f);
    CHECK(labs_frame_inputs() == before + 1);
    renderer_begin_collect(&app.renderer, buffer, RENDERER_MAX_VERTICES);
    STATE_DEF_DEMO.draw(&app, 0.0f);
    CHECK(labs_frame_inputs() == before + 2);
}

/* The engine's GAME_BETWEEN_TICKS hook (labs_between_ticks): called once by every tick of the
 * play screen, drawn or not (no renderer is touched here); app_between_ticks is the one door to
 * it. Leaving play has its own hook (test_play_left_hook). */
static void test_between_ticks_hook(void)
{
    static App app;
    const GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 2027, .demo = true };
    world_start(&app.world, &setup);
    const int before = labs_between_tick_calls();
    STATE_DEF_PLAY.update(&app, 1.0f / 60.0f);
    CHECK(labs_between_tick_calls() == before + 1);
    STATE_DEF_PLAY.update(&app, 1.0f / 60.0f);
    CHECK(labs_between_tick_calls() == before + 2);
    app_between_ticks(&app);   /* the engine's own door to the hook */
    CHECK(labs_between_tick_calls() == before + 3);
    CHECK(labs_play_left_calls() == 0);   /* ordinary ticks never say play was left */
}

/* The engine's GAME_PLAY_LEFT hook (labs_play_left): called once per play with TITLE when play is
 * left for the title (app_play_left, from the pause menu's QUIT TO TITLE and the game-over way out),
 * once with QUIT when the program closes in play (app_close_play, from app_shutdown), never twice. */
static void test_play_left_hook(void)
{
    static App app;
    const int before = labs_play_left_calls();
    app.play_left_told = false;   /* a play starts (app_start_setup) */
    app_play_left(&app, GAME_PLAY_LEFT_TITLE);
    CHECK(labs_play_left_calls() == before + 1);
    CHECK(labs_play_left_last() == GAME_PLAY_LEFT_TITLE);
    app_play_left(&app, GAME_PLAY_LEFT_QUIT);   /* the same play: nothing more */
    app_close_play(&app);
    CHECK(labs_play_left_calls() == before + 1);

    /* Closing on the title (no play on the stack) says nothing. */
    app.play_left_told = false;
    app.states.count = 0;
    app_close_play(&app);
    CHECK(labs_play_left_calls() == before + 1);

    /* Closing with the pause menu over play says QUIT, once. */
    app.states.items[0] = STATE_PLAY;
    app.states.items[1] = STATE_PAUSE;
    app.states.count = 2;
    app_close_play(&app);
    CHECK(labs_play_left_calls() == before + 2);
    CHECK(labs_play_left_last() == GAME_PLAY_LEFT_QUIT);
    app_close_play(&app);
    CHECK(labs_play_left_calls() == before + 2);
}

/* ---- The labs' GPU releases (game/labs_gpu.h) ---------------------------------
 * Every lab with GPU objects registers one release function, and a run (the
 * attract demo, NEXT LAB) opens every lab, so the list must hold one for
 * each such lab: a function left off it is never called and its lab's
 * objects outlive the device. Here RELEASES functions, more than there
 * are such labs today, each noting when it ran; no GPU is needed (the
 * shutdown's pass was never made). */
enum { RELEASES = 96 };
static LabGpuRelease g_release_order[RELEASES];   /* the functions, in the order called */
static int g_release_calls;

#define RELEASE_FN(n) static void release_##n(void) { if (g_release_calls < RELEASES) g_release_order[g_release_calls] = release_##n; g_release_calls++; }
#define RELEASE_FN8(n) RELEASE_FN(n##0) RELEASE_FN(n##1) RELEASE_FN(n##2) RELEASE_FN(n##3) \
                       RELEASE_FN(n##4) RELEASE_FN(n##5) RELEASE_FN(n##6) RELEASE_FN(n##7)
RELEASE_FN8(1) RELEASE_FN8(2) RELEASE_FN8(3) RELEASE_FN8(4) RELEASE_FN8(5) RELEASE_FN8(6)
RELEASE_FN8(7) RELEASE_FN8(8) RELEASE_FN8(9) RELEASE_FN8(10) RELEASE_FN8(11) RELEASE_FN8(12)
#define RELEASE_PTR8(n) release_##n##0, release_##n##1, release_##n##2, release_##n##3, \
                        release_##n##4, release_##n##5, release_##n##6, release_##n##7
static const LabGpuRelease RELEASE_FNS[RELEASES] = {
    RELEASE_PTR8(1), RELEASE_PTR8(2), RELEASE_PTR8(3), RELEASE_PTR8(4), RELEASE_PTR8(5), RELEASE_PTR8(6),
    RELEASE_PTR8(7), RELEASE_PTR8(8), RELEASE_PTR8(9), RELEASE_PTR8(10), RELEASE_PTR8(11), RELEASE_PTR8(12),
};

/* Every function given is called once at shutdown, the last given first,
 * however many there are; one given twice is kept once; after the shutdown
 * the list is empty, and a new run registers again. */
static void test_gpu_releases(void)
{
    for (int round = 0; round < 2; round++) {
        g_release_calls = 0;
        for (int i = 0; i < RELEASES; i++) CHECK(lab_gpu_on_release(RELEASE_FNS[i]));
        for (int i = 0; i < RELEASES; i += 7) CHECK(lab_gpu_on_release(RELEASE_FNS[i]));   /* again: kept once */
        CHECK(!lab_gpu_on_release(NULL));
        labs_gpu_shutdown(NULL);
        CHECK(g_release_calls == RELEASES);
        bool reversed = g_release_calls == RELEASES;   /* the i-th called is the (RELEASES-1-i)-th given */
        for (int i = 0; i < RELEASES && reversed; i++) reversed = g_release_order[i] == RELEASE_FNS[RELEASES - 1 - i];
        CHECK(reversed);
        g_release_calls = 0;
        labs_gpu_shutdown(NULL);   /* the list was emptied: nothing called twice */
        CHECK(g_release_calls == 0);
    }
}

int main(void)
{
    printf("test_labs_interface\n");
    test_frame_hook_in_play_and_demo();
    test_between_ticks_hook();
    test_play_left_hook();
    test_sound_redesign();
    test_gpu_releases();
    return test_finish();
}
