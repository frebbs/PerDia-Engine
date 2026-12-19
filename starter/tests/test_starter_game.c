/* =============================================================================
 * The game's own tests: its rules, run headless
 *
 * The World needs only an Input struct (filled in by hand) and a fixed dt,
 * so these tests play whole games in milliseconds: no window, no GPU.
 * 'static World' everywhere: a World holds the level's brushes and the
 * event queue, so it lives in the program's static memory, not on the stack.
 * tests/test_common.h (the engine's) has start_game and saw_event. A new
 * rule gets a test here.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"
#include "game/demo_bot.h"
#include "states/state.h"     /* howto_*: the HOW TO PLAY pages */
#include "render/vecfont.h"   /* vecfont_drawable */

static void test_start(void)
{
    static World w;
    start_game(&w, 1, DIFFICULTY_NORMAL);
    CHECK(w.phase == PHASE_PLAYING && saw_event(&w, EVT_GAME_STARTED, -1));
    CHECK(world_hiscore_counts(&w));
    CHECK(w.level.brush_count > 4 && w.level.thing_count == 4);
    CHECK(w.player.body.pos.z == w.level.spawn.z && w.player.body.pos.y == 0.0f);
}

/* 'ticks' ticks with 'in' held. */
static void hold(World *w, const Input *in, int ticks)
{
    for (int t = 0; t < ticks; t++) world_update(w, in, 1, GAME_TICK_DT);
}

/* True while the player is inside the room, standing on the floor or above it. */
static bool in_room(const World *w)
{
    const Vec3 p = w->player.body.pos;
    return SDL_fabsf(p.x) < w->level.half && SDL_fabsf(p.z) < w->level.half && p.y > -0.01f;
}

/* Forward is north (+z) at yaw 0, and the player gets up to speed. */
static void test_walks(void)
{
    static World w;
    start_game(&w, 2, DIFFICULTY_NORMAL);
    Input in;
    memset(&in, 0, sizeof in);   /* every field zero: no button down */
    in.move_y = -1.0f;           /* forward */
    hold(&w, &in, GAME_TICK_RATE);
    CHECK(w.player.body.pos.z - w.level.spawn.z > 2.0f);
    CHECK(SDL_fabsf(w.player.body.pos.x) < 0.01f);
    CHECK(w.player.body.on_ground);
}

/* Walking on, whichever way he faces, the walls keep him in. */
static void test_walls(void)
{
    static World w;
    start_game(&w, 3, DIFFICULTY_NORMAL);
    Input in;
    memset(&in, 0, sizeof in);
    in.move_y = -1.0f;
    for (int k = 0; k < 4; k++) {
        world_place_player(&w, vec3(0.0f, 0.0f, 0.0f), (float)k * SDL_PI_F * 0.5f + 0.3f);
        hold(&w, &in, GAME_TICK_RATE * 6);
        CHECK(in_room(&w));
        CHECK(SDL_max(SDL_fabsf(w.player.body.pos.x), SDL_fabsf(w.player.body.pos.z)) > w.level.half - 1.0f);   /* he did reach a wall */
    }
}

/* A crate is solid: walking into it stops him in front of it. */
static void test_crate_blocks(void)
{
    static World w;
    start_game(&w, 4, DIFFICULTY_NORMAL);
    Input in;
    memset(&in, 0, sizeof in);
    in.move_y = -1.0f;
    world_place_player(&w, vec3(3.0f, 0.0f, -6.0f), 0.0f);   /* north, at the tall crate (z -3.4 .. -2.6) */
    hold(&w, &in, GAME_TICK_RATE * 3);
    CHECK(w.player.body.pos.z < -3.4f && w.player.body.pos.y < 0.01f);
}

/* A jump leaves the floor and lands again. */
static void test_jump(void)
{
    static World w;
    start_game(&w, 5, DIFFICULTY_NORMAL);
    world_place_player(&w, vec3(0.0f, 0.0f, 0.0f), 0.0f);
    Input in;
    memset(&in, 0, sizeof in);
    in.down[ACTION_JUMP] = true;
    float top = 0.0f;
    for (int t = 0; t < GAME_TICK_RATE * 2; t++) {
        if (t > 0) in.down[ACTION_JUMP] = false;   /* one press */
        world_update(&w, &in, 1, GAME_TICK_DT);
        top = SDL_max(top, w.player.body.pos.y);
    }
    CHECK(top > 0.5f);
    CHECK(w.player.body.on_ground && SDL_fabsf(w.player.body.pos.y) < 0.01f);
}

/* The same seed and the same inputs play the same game; the bot walks. */
static void test_deterministic(void)
{
    static World a, b;
    GameSetup setup = { .mode = MODE_ENDLESS, .difficulty = DIFFICULTY_HARD, .seed = 4242 };
    world_start(&a, &setup);
    world_start(&b, &setup);
    Input ia, ib;
    memset(&ia, 0, sizeof ia);
    memset(&ib, 0, sizeof ib);
    float travelled = 0.0f;
    bool inside = true;
    for (int t = 0; t < GAME_TICK_RATE * 20; t++) {
        demo_bot_input(&a, 0, &ia, (Uint64)t);
        demo_bot_input(&b, 0, &ib, (Uint64)t);
        world_update(&a, &ia, 1, GAME_TICK_DT);
        world_update(&b, &ib, 1, GAME_TICK_DT);
        travelled += vec3_length(vec3_sub(a.player.body.pos, a.player.body.prev_pos));
        inside = inside && in_room(&a);
    }
    CHECK(same_bytes(&a.player.body, &b.player.body, sizeof a.player.body));
    CHECK(travelled > 40.0f && inside);   /* the demo shows something moving, round the room */
}

/* A cheat marks the run: it never counts. */
static void test_cheats(void)
{
    static World w;
    start_game(&w, 3, DIFFICULTY_NORMAL);
    world_cheat_set_immortal(&w, true);
    CHECK(w.cheated && w.cheat_immortal && !world_hiscore_counts(&w));
    world_cheat_set_immortal(&w, false);
    CHECK(w.cheated);   /* switching it off doesn't un-cheat the run */
    world_set_speed(&w, 70);
    CHECK(w.speed_percent == 70);
}

static bool drawable(const char *s)
{
    return vecfont_drawable(s);
}

/* Every word the screens print from this game, in the vector font's characters. */
static void test_words(void)
{
    CHECK(howto_page_count() >= 1);
    for (int p = 0; p < howto_page_count(); p++) {
        CHECK(drawable(howto_title(p)) && howto_line_count(p) >= 1);
        for (int l = 0; l < howto_line_count(p); l++) CHECK(drawable(howto_name(p, l)) && drawable(howto_line(p, l)));
    }
    for (int m = 0; m < MODE_COUNT; m++) CHECK(drawable(game_mode_name((GameMode)m)) && drawable(game_mode_about((GameMode)m)));
    CHECK(drawable(GAME_NAME) && drawable(GAME_TAGLINE));
}

int main(void)
{
    printf("the game's own tests\n");
    test_start();
    test_walks();
    test_walls();
    test_crate_blocks();
    test_jump();
    test_deterministic();
    test_cheats();
    test_words();
    return test_finish();
}
