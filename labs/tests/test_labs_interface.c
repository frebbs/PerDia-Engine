/* =============================================================================
 * tests/test_labs_interface.c: the interface's sounds and hooks, run headless
 *
 * The interface's own sounds as a game designs them again (GAME_SFX_REDESIGN),
 * and the frame and between-ticks hooks the engine calls. (The checks of the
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
 * it, which the pause menu's QUIT TO TITLE and the game-over screen's way out use as well. */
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
    app_between_ticks(&app);   /* the engine's own door to the hook, as the pause menu's QUIT TO TITLE uses */
    CHECK(labs_between_tick_calls() == before + 3);
}

int main(void)
{
    printf("test_labs_interface\n");
    test_frame_hook_in_play_and_demo();
    test_between_ticks_hook();
    test_sound_redesign();
    return test_finish();
}
