/* =============================================================================
 * tests/test_common.c: the shared test helpers (see test_common.h)
 *
 * Because the World only needs an Input struct (which we can fill in by hand)
 * and a fixed dt, the tests simulate minutes of play in milliseconds.
 * ============================================================================= */

#include "test_common.h"

int g_failures = 0;

int test_finish(void)
{
    if (g_failures == 0) {
        printf("All tests passed.\n");
        return 0;
    }
    printf("%d check(s) FAILED.\n", g_failures);
    return 1;
}

void start_game(World *w, Uint64 seed, Difficulty d)
{
    GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = d, .seed = seed };
    world_start(w, &setup);
}

/* The game's main button: its first action that also confirms in menus
 * (FIRE in the default list), or CONFIRM if it lists none. */
static Action primary_action(void)
{
    for (int a = 0; a < ACTION_GAME_COUNT; a++) {
        if (input_action_flags((Action)a) & INPUT_ACTION_CONFIRMS) return (Action)a;
    }
    return ACTION_CONFIRM;
}

void fake_input(Input *in, bool fire, float move_x)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        in->was_down[a] = in->down[a];
    }
    in->down[primary_action()] = fire;
    for (int a = 0; a < ACTION_COUNT; a++) {
        in->pressed[a] = in->down[a] && !in->was_down[a];
    }
    in->move_x = move_x;
}

void run_ticks(World *w, Input *in, int ticks)
{
    for (int t = 0; t < ticks; t++) {
        fake_input(in, false, 0.0f);
        world_update(w, in, 1, GAME_TICK_DT);
    }
}

bool saw_event(const World *w, EventType type, int value)
{
    for (int i = 0; i < w->events.count; i++) {
        const GameEvent *e = &w->events.items[i];
        if (e->type == type && (value < 0 || e->value == value)) return true;
    }
    return false;
}
