/* =============================================================================
 * tests/test_halls.c: PerDia Halls' rules, run headless
 *
 * The World needs only an Input (filled in by hand, or by the demo bot) and
 * a fixed dt, so these play the halls in milliseconds with no window: the
 * level and its systems start, the world ticks with the bot playing (the
 * same game twice), the red door stays shut without its key and opens with
 * it, a shot barrel sets off its row, and a walker comes to the player and
 * strikes. The level text's links: the closet's switch opens its locked
 * door and lights its lamp, the store's lights come on as the player walks
 * in, and the lookout's lift carries the player up and comes home. 'static World': a World is megabytes (the walking map).
 * ============================================================================= */
#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"
#include "game/demo_bot.h"
#include "game/level_text.h"

static void fresh(World *w)
{
    GameSetup s = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 9 };
    world_start(w, &s);
}

/* Runs 'seconds' with 'in' held; returns how many events of 'type' came. */
static int run_held(World *w, const Input *in, float seconds, EventType type)
{
    int seen = 0;
    for (int t = 0; t < (int)(seconds * (float)GAME_TICK_RATE); t++) {
        world_update(w, in, 1, GAME_TICK_DT);
        for (int e = 0; e < w->events.count; e++) seen += w->events.items[e].type == type ? 1 : 0;
    }
    return seen;
}

static void no_walkers(World *w)
{
    for (int i = 0; i < WALKERS3_MAX; i++) w->walkers.items[i].active = false;
}

static void test_start(void)
{
    static World w;
    fresh(&w);
    CHECK(w.phase == PHASE_PLAYING && w.wave == 1 && w.lives == NORMAL_LIVES && w.player.alive);
    CHECK(saw_event(&w, EVT_GAME_STARTED, -1) && saw_event(&w, EVT_WAVE_STARTED, -1));
    CHECK(w.level.dropped == 0 && w.doors.count == 3 && w.doors.doors[LEVEL_RED_DOOR].key == LEVEL_RED_KEY);
    CHECK(w.nav.built && w.nav.node_count > 1000 && w.nav.dropped == 0);
    CHECK(walkers3_alive_count(&w.walkers) == 6 && w.hazards.count == 9 && w.pickups.count == 9);
    /* The level text's living parts: 7 lamps, a switch, a lift, an area, 4 links. */
    CHECK(w.lamps.count == 7 && w.switches.count == 1 && w.lifts.count == 1 && w.areas.count == 1 && w.links.count == 4);
    CHECK(w.player.body.on_ground || w.player.body.pos.y < 0.1f);
}

/* The bot plays; the same seed and inputs play the same game. */
static void test_ticks_with_the_bot(void)
{
    static World a, b;
    fresh(&a);
    fresh(&b);
    Input ia, ib;
    memset(&ia, 0, sizeof ia);
    memset(&ib, 0, sizeof ib);
    int shots = 0;
    for (int t = 0; t < GAME_TICK_RATE * 45; t++) {
        demo_bot_input(&a, 0, &ia, (Uint64)t);
        demo_bot_input(&b, 0, &ib, (Uint64)t);
        world_update(&a, &ia, 1, GAME_TICK_DT);
        world_update(&b, &ib, 1, GAME_TICK_DT);
        shots += saw_event(&a, EVT_SHOT_FIRED, -1) ? 1 : 0;    }
    CHECK(same_bytes(&a.player.body.pos, &b.player.body.pos, sizeof(Vec3)));
    CHECK(a.score == b.score && a.kills == b.kills && a.lives == b.lives);
    CHECK(shots > 0 && a.score > 0);    CHECK(a.kills > 0 && a.wave >= 2);   /* it fought its way through and out */
}

static void test_red_door(void)
{
    static World w;
    fresh(&w);
    no_walkers(&w);
    Input in;
    memset(&in, 0, sizeof in);
    in.move_y = -1.0f;   /* walking forward, north, into the door */
    world_place_player(&w, vec3(0.0f, 0.0f, -1.0f), 0.0f);
    CHECK(run_held(&w, &in, 2.0f, EVT_DOOR_LOCKED) == 1);
    CHECK(w.doors.doors[1].open <= 0.0f && w.player.body.pos.z < 1.6f && w.message == MSG_NEED_KEY);
    /* Walk over the key in the alcove. */
    memset(&in, 0, sizeof in);
    world_place_player(&w, vec3(14.5f, 0.0f, -8.0f), 0.0f);
    CHECK(run_held(&w, &in, 0.2f, EVT_KEY_TAKEN) == 1 && keys3_has(w.player.keys, LEVEL_RED_KEY));
    /* Back at the door: it opens, and the player walks through into the courtyard. */
    in.move_y = -1.0f;
    world_place_player(&w, vec3(0.0f, 0.0f, -1.0f), 0.0f);
    CHECK(run_held(&w, &in, 2.5f, EVT_DOOR_OPENED) >= 1);
    CHECK(w.player.body.pos.z > 3.0f);
}

static void test_barrel_chain(void)
{
    static World w;
    fresh(&w);
    no_walkers(&w);
    /* West, at the row's middle barrel's middle: the gun's line meets it. */
    const Vec3 c = hazards3_centre(&w.hazards, 1);
    world_place_player(&w, vec3(-1.6f, 0.0f, c.z), -SDL_PI_F * 0.5f);
    const float eye = w.player.body.eye;
    w.player.body.pitch = SDL_atan2f(eye - c.y, -1.6f - c.x);
    Input in;
    memset(&in, 0, sizeof in);
    in.down[ACTION_FIRE] = true;
    world_update(&w, &in, 1, GAME_TICK_DT);   /* one shot */
    CHECK(saw_event(&w, EVT_SHOT_FIRED, -1) && w.hazards.barrels[1].lit);
    in.down[ACTION_FIRE] = false;
    const int blasts = run_held(&w, &in, 3.0f, EVT_BARREL_BLAST);
    CHECK(blasts >= 4);
    for (int i = 0; i < 4; i++) CHECK(!w.hazards.barrels[i].active);   /* the whole row */
    CHECK(w.hazards.barrels[4].active);                                 /* the plain one across the room */
    CHECK(w.player.alive && w.player.health < 100);                    /* close enough to feel it, not to die */
}

static void test_walker_comes(void)
{
    static World w;
    fresh(&w);
    /* Only the hound in the alcove; the player stands in the store room, in its sight through the opening. */
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (w.walkers.items[i].active && w.walkers.items[i].kind != 1) w.walkers.items[i].active = false;
        if (w.walkers.items[i].active && w.walkers.items[i].body.pos.z > 0.0f) w.walkers.items[i].active = false;
    }
    CHECK(walkers3_alive_count(&w.walkers) == 1);
    world_place_player(&w, vec3(1.0f, 0.0f, -6.0f), SDL_PI_F * 0.5f);
    Input in;
    memset(&in, 0, sizeof in);
    const int health = w.player.health;
    const int spotted = run_held(&w, &in, 0.5f, EVT_WALKER_SPOTTED);
    const int swings = run_held(&w, &in, 12.0f, EVT_WALKER_SWING);
    CHECK(spotted == 1 && swings >= 1 && w.player.health < health);
    int hound = -1;
    for (int i = 0; i < WALKERS3_MAX; i++) hound = w.walkers.items[i].active ? i : hound;
    CHECK(hound >= 0);
    if (hound >= 0) {
        const Vec3 p = w.walkers.items[hound].body.pos;
        const Vec3 q = w.player.body.pos;   /* (its blows push the player about) */
        CHECK(SDL_sqrtf((p.x - q.x) * (p.x - q.x) + (p.z - q.z) * (p.z - q.z)) < 2.5f);
    }
}

static void test_exit(void)
{
    static World w;
    fresh(&w);
    world_cheat_clear_wave(&w);
    Input in;
    memset(&in, 0, sizeof in);
    CHECK(run_held(&w, &in, 0.1f, EVT_WAVE_CLEARED) == 1 && w.phase == PHASE_WAVE_CLEAR);
    run_held(&w, &in, tune.level_clear_time + 0.2f, EVT_WAVE_STARTED);
    CHECK(w.phase == PHASE_PLAYING && w.wave == 2 && w.player.body.pos.z < -20.0f);
}

/* The closet: its door locked by the level's start, its switch opens it and lights its lamp. */
static void test_closet_switch(void)
{
    static World w;
    char error[256];
    CHECK(level_text_load(&w, error, sizeof error));   /* the baked text reads (into a spare World) */
    fresh(&w);
    no_walkers(&w);
    Input in;
    memset(&in, 0, sizeof in);
    const int closet_lamp = 5;
    run_held(&w, &in, 0.1f, EVT_SWITCH_USED);
    Vec3 lo, hi;
    CHECK(w.doors.doors[LEVEL_CLOSET_DOOR].held == DOOR3_HELD_SHUT && doors3_barrier(&w.doors, LEVEL_CLOSET_DOOR, &lo, &hi));
    /* Walking into the door: it stays shut and says so. */
    in.move_y = -1.0f;
    world_place_player(&w, vec3(-6.5f, 0.0f, -20.0f), -SDL_PI_F * 0.5f);
    CHECK(run_held(&w, &in, 1.5f, EVT_DOOR_LOCKED) == 1 && w.doors.doors[LEVEL_CLOSET_DOOR].open <= 0.0f);
    CHECK(lamps3_brightness(&w.lamps, closet_lamp, 1.0f) == 0.0f);
    /* Facing the switch on the wall, a step away: USE. */
    memset(&in, 0, sizeof in);
    world_place_player(&w, vec3(-6.8f, 0.0f, -18.0f), -SDL_PI_F * 0.5f);
    w.player.body.pitch = 0.3f;
    in.pressed[ACTION_USE] = true;
    in.down[ACTION_USE] = true;
    CHECK(run_held(&w, &in, 1.0f / 60.0f, EVT_SWITCH_USED) == 1 && w.switches.items[0].on);
    in.pressed[ACTION_USE] = false;
    in.down[ACTION_USE] = false;
    CHECK(run_held(&w, &in, 2.0f, EVT_DOOR_OPENED) == 1 && !doors3_barrier(&w.doors, LEVEL_CLOSET_DOOR, &lo, &hi));
    CHECK(w.doors.doors[LEVEL_CLOSET_DOOR].open >= 1.0f && lamps3_brightness(&w.lamps, closet_lamp, 1.0f) > 0.0f);
}

/* The store's lamps are dark until the player walks in. */
static void test_store_lights(void)
{
    static World w;
    fresh(&w);
    no_walkers(&w);
    Input in;
    memset(&in, 0, sizeof in);
    run_held(&w, &in, 1.0f, EVT_SWITCH_USED);
    CHECK(lamps3_brightness(&w.lamps, 2, 1.0f) == 0.0f && lamps3_brightness(&w.lamps, 3, 1.0f) == 0.0f);
    CHECK(lamps3_brightness(&w.lamps, 0, 1.0f) > 0.0f);   /* the hall's are on */
    world_place_player(&w, vec3(0.0f, 0.0f, -6.0f), 0.0f);
    run_held(&w, &in, 1.0f, EVT_SWITCH_USED);
    CHECK(lamps3_brightness(&w.lamps, 2, 1.0f) == 1.0f && lamps3_brightness(&w.lamps, 3, 1.0f) == 1.0f);
}

/* The lookout's lift: stepped on, it carries the player up; left, it comes home; the map follows. */
static void test_lift(void)
{
    static World w;
    fresh(&w);
    no_walkers(&w);
    Input in;
    memset(&in, 0, sizeof in);
    world_place_player(&w, vec3(12.6f, 0.05f, 22.9f), 0.0f);
    const int moved = run_held(&w, &in, 4.0f, EVT_LIFT_MOVED);
    CHECK(moved == 2 && w.lifts.items[0].at == 1 && SDL_fabsf(w.player.body.pos.y - 3.05f) < 0.05f && w.player.body.on_ground);
    CHECK(nav3d_find(&w.nav, w.player.body.pos, 0.5f) >= 0);   /* a node at the upper stop */
    in.move_y = -1.0f;   /* north, onto the lookout */
    run_held(&w, &in, 0.8f, EVT_LIFT_MOVED);
    in.move_y = 0.0f;
    CHECK(w.player.body.pos.z > 24.2f && SDL_fabsf(w.player.body.pos.y - 3.0f) < 0.05f);
    CHECK(run_held(&w, &in, 4.0f, EVT_LIFT_MOVED) == 2 && w.lifts.items[0].at == 0);
}

int main(void)
{
    printf("test_halls\n");
    test_start();
    test_ticks_with_the_bot();
    test_red_door();
    test_barrel_chain();
    test_walker_comes();
    test_exit();
    test_closet_switch();
    test_store_lights();
    test_lift();
    return test_finish();
}
