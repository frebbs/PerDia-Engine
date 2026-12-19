/* =============================================================================
 * game/labs_run.c: playing a lab headless (see labs_run.h)
 * ============================================================================= */

#include "game/labs_run.h"

#include <stdio.h>

static int g_failures;   /* file-scope: zero when the program starts */

int lab_check_failures(void)
{
    return g_failures;
}

void lab_check_fail(const char *file, int line, const char *condition)
{
    fprintf(stderr, "FAIL %s:%d: %s\n", file, line, condition);
    g_failures++;
}

void run_lab(LabRun *run, LabId id, Uint64 seed, int ticks)
{
    SDL_memset(run, 0, sizeof *run);   /* 'sizeof *run': the size of the LabRun, not of the pointer */
    rng_seed(&run->rng, seed, 7u);
    lab_start(id, &run->state, seed);
    float time = 0.0f;
    for (int t = 0; t < ticks; t++) {
        lab_input_begin(&run->in);
        lab_bot(id, &run->state, &run->in, (Uint64)t);
        lab_input_end(&run->in);
        events_clear(&run->events);
        const LabTick tick = { .in = &run->in, .dt = GAME_TICK_DT, .time = time, .events = &run->events, .rng = &run->rng };
        lab_update(id, &run->state, &tick);
        run->events_seen += run->events.count;
        run->events_dropped += run->events.dropped;
        time += GAME_TICK_DT;
    }
}

RendererStats draw_lab(LabId id, const LabState *s)
{
    static Renderer r;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
    lab_draw(id, s, &r, 0.5f, 3.0f);
    return renderer_stats(&r);
}

void lab_world_start(World *w, Uint64 seed)
{
    const GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = seed };
    world_start(w, &setup);
}

void lab_world_press(World *w, Input *in, Action a)
{
    lab_input_begin(in);
    in->down[a] = true;
    lab_input_end(in);
    world_update(w, in, 1, GAME_TICK_DT);
}

void lab_world_idle(World *w, Input *in, float menu_y)
{
    lab_input_begin(in);
    lab_input_end(in);
    in->menu_y = menu_y;
    world_update(w, in, 1, GAME_TICK_DT);
}
