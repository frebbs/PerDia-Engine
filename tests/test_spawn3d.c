/* =============================================================================
 * tests/test_spawn3d.c: the spawner (systems/spawn3d.h), no window
 *
 * A flat world at y = 0 with a game of its own: squares of 8 m alternately
 * lit (block light 0.9, under a roof) and dark (open sky), a trench where
 * nothing stands, and a pool of the game's things the spawner fills through
 * the callbacks. Checked:
 *   - no cap is ever exceeded (a rule's, the total), however high the rate;
 *   - nothing spawns outside its band, its light range, its hours (a range
 *     past midnight) or its daylight, nor in a player's view when hidden;
 *   - the same seed gives the same spawns, another seed other ones;
 *   - a tick makes at most its attempts, and asks the game a bounded number
 *     of times;
 *   - things go when too far for too long, when burned by daylight (not
 *     under a roof), and the oldest of a full recycling rule makes room;
 *   - two players: bands round each, none spawned too near either, the caps
 *     shared; a thing the game lost frees its slot;
 *   - every outcome has a reason, in the why log and the ring;
 *   - the cost of a tick, measured (printed).
 * Names carry an sp_ prefix (this test is built with a game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/why.h"
#include "systems/describe3d.h"
#include "systems/spawn3d.h"

enum { SP_MAX = 1024, SP_LOG = 4096 };

/* The game's things and what it was asked. */
typedef struct SpThing {
    bool alive;
    int  rule, kind, slot;
    Vec3 pos;
} SpThing;

typedef struct SpGame {
    SpThing things[SP_MAX];
    int     count;
    int     stand_calls, light_calls, make_calls, removes[SPAWN3_REASON_COUNT];
    bool    roofs;          /* the lit squares are under a roof (sky 0); false: every square open */
    Vec3    log[SP_LOG];    /* every spot made, in order (the determinism check) */
    int     logged;
    double  hour;           /* the hour of the tick being run (the hours check) */
    float   daylight;
    int     bad;            /* spawns that broke a rule the test was watching */
} SpGame;

/* True on a lit square (8 m squares, alternately). */
static bool sp_lit(Vec3 at)
{
    const int i = (int)SDL_floorf(at.x / 8.0f), j = (int)SDL_floorf(at.z / 8.0f);
    return ((i + j) & 1) == 0;
}

static bool sp_stand(void *user, int kind, Vec3 at, Vec3 *spot)
{
    SpGame *g = user;
    (void)kind;
    g->stand_calls++;
    if (at.x > 30.0f && at.x < 34.0f) return false;   /* the trench */
    *spot = vec3(at.x, 0.0f, at.z);
    return true;
}

static Spawn3Light sp_light(void *user, Vec3 at)
{
    SpGame *g = user;
    g->light_calls++;
    const bool lit = sp_lit(at);
    return (Spawn3Light){ lit && g->roofs ? 0.0f : 1.0f, lit ? 0.9f : 0.0f };
}

static int sp_make(void *user, int rule, int kind, Vec3 at, int slot, Uint32 random)
{
    SpGame *g = user;
    (void)random;
    g->make_calls++;
    if (g->count >= SP_MAX) return -1;
    g->things[g->count] = (SpThing){ true, rule, kind, slot, at };
    if (g->logged < SP_LOG) g->log[g->logged++] = at;
    return g->count++;
}

static bool sp_where(void *user, int thing, Vec3 *at)
{
    const SpGame *g = user;
    if (!g->things[thing].alive) return false;
    *at = g->things[thing].pos;
    return true;
}

static void sp_remove(void *user, int thing, int reason)
{
    SpGame *g = user;
    g->things[thing].alive = false;
    g->removes[reason]++;
}

static Spawn3Game sp_game(SpGame *g)
{
    return (Spawn3Game){ .user = g, .stand = sp_stand, .light = sp_light, .make = sp_make, .where = sp_where,
                         .remove = sp_remove };
}

/* A dark-loving rule: 10 .. 30 m, light at most 0.3, hidden. */
static Spawn3Rule sp_dark_rule(void)
{
    Spawn3Rule r = spawn3_rule_default(7);
    r.near = 10.0f;
    r.far = 30.0f;
    r.light_max = 0.3f;
    r.cap = 6;
    r.rate = 30.0f;
    r.despawn_far = 0.0f;
    return r;
}

/* The game's things that are alive (its own count). */
static int sp_alive(const SpGame *g)
{
    int k = 0;
    for (int i = 0; i < g->count; i++) k += g->things[i].alive;
    return k;
}

static void test_caps_band_light(void)
{
    static Spawn3 s;
    static SpGame g;
    SDL_memset(&g, 0, sizeof g);
    g.roofs = true;
    Spawn3Config cfg = spawn3_config_default();
    cfg.total_cap = 9;
    spawn3_init(&s, &cfg, 42);
    Spawn3Rule dark = sp_dark_rule();
    Spawn3Rule lit = dark;
    lit.kind = 8;
    lit.light_min = 0.8f;
    lit.light_max = 1.0f;
    lit.group_min = 2;
    lit.group_max = 4;
    lit.group_radius = 2.0f;
    CHECK(spawn3_add_rule(&s, &dark) == 0 && spawn3_add_rule(&s, &lit) == 1);
    const Spawn3Game game = sp_game(&g);
    const Spawn3Player p = { vec3(0.0f, 1.6f, 0.0f), vec3(0.0f, 0.0f, 1.0f) };
    for (int t = 0; t < 600; t++) {
        spawn3_tick(&s, &game, &p, 1, 1.0, 0.0f, 1.0f / 60.0f);
        CHECK(s.counts[0].alive <= dark.cap && s.counts[1].alive <= lit.cap && s.alive <= cfg.total_cap);
        CHECK(s.attempts_last <= cfg.attempts_per_tick && s.alive == sp_alive(&g));
    }
    CHECK(s.alive == cfg.total_cap && s.counts[0].alive > 0 && s.counts[1].alive > 0);   /* both rules got in */
    for (int i = 0; i < g.count; i++) {
        const SpThing *t = &g.things[i];
        const Vec3 d = vec3_sub(t->pos, p.eye);
        const float dist = vec3_length(d);
        CHECK(dist >= 10.0f && dist <= 30.0f);                 /* the band */
        CHECK(!(t->pos.x > 30.0f && t->pos.x < 34.0f));        /* never in the trench */
        CHECK(sp_lit(t->pos) == (t->kind == 8));               /* dark ones in the dark, lit ones in the light */
        CHECK(!(t->pos.z > 0.0f && vec3_dot(d, p.look) >= 0.5f * dist));   /* never in the view's cone */
    }
    /* Every reason is counted; the refusals the world makes happened. */
    CHECK(s.outcomes[SPAWN3_SPAWNED] > 0 && s.outcomes[SPAWN3_TOO_LIGHT] > 0 && s.outcomes[SPAWN3_TOO_DARK] > 0);
    CHECK(s.outcomes[SPAWN3_IN_VIEW] > 0 && s.outcomes[SPAWN3_ALL_FULL] + s.outcomes[SPAWN3_RULE_FULL] > 0);
    char why[200] = "";
    CHECK(desc_check(&desc_spawn3, why, sizeof why) && desc_check(&desc_spawn3_rule, why, sizeof why));
    if (why[0] != '\0') fprintf(stderr, "  %s\n", why);
}

/* Runs a world from 'seed' for 'ticks' and returns its game. */
static void sp_run(SpGame *g, Spawn3 *s, Uint64 seed, int ticks)
{
    SDL_memset(g, 0, sizeof *g);
    spawn3_init(s, NULL, seed);
    Spawn3Rule r = sp_dark_rule();
    r.cap = 40;
    r.group_max = 3;
    (void)spawn3_add_rule(s, &r);
    const Spawn3Game game = sp_game(g);
    const Spawn3Player p = { vec3(0.0f, 1.6f, 0.0f), vec3(1.0f, 0.0f, 0.0f) };
    for (int t = 0; t < ticks; t++) spawn3_tick(s, &game, &p, 1, 23.0, 0.0f, 1.0f / 60.0f);
}

static void test_repeats(void)
{
    static SpGame a, b, c;
    static Spawn3 sa, sb, sc;
    sp_run(&a, &sa, 1234, 300);
    sp_run(&b, &sb, 1234, 300);
    sp_run(&c, &sc, 1235, 300);
    CHECK(a.logged > 10 && a.logged == b.logged);
    CHECK(same_bytes(a.log, b.log, sizeof(Vec3) * (size_t)a.logged));
    CHECK(c.logged > 0 && !same_bytes(a.log, c.log, sizeof(Vec3) * (size_t)SDL_min(a.logged, c.logged)));
    /* The spawner's own state is the same too (fixed arrays, zeroed by init: no stray padding). */
    CHECK(same_bytes(&sa, &sb, sizeof sa));
}

/* The game's 'make' for the hours test: records spawns outside the night. */
static int sp_make_night(void *user, int rule, int kind, Vec3 at, int slot, Uint32 random)
{
    SpGame *g = user;
    if (!(g->hour >= 20.0 || g->hour < 6.0) || g->daylight > 0.2f) g->bad++;
    return sp_make(user, rule, kind, at, slot, random);
}

static void test_hours_and_daylight(void)
{
    static Spawn3 s;
    static SpGame g;
    SDL_memset(&g, 0, sizeof g);
    spawn3_init(&s, NULL, 9);
    Spawn3Rule r = sp_dark_rule();
    r.hour_from = 20.0f;   /* 20:00 .. 06:00: past midnight */
    r.hour_to = 6.0f;
    r.daylight_max = 0.2f;
    r.light_max = 1.0f;
    r.cap = 400;
    r.rate = 4.0f;
    (void)spawn3_add_rule(&s, &r);
    Spawn3Game game = sp_game(&g);
    game.make = sp_make_night;
    const Spawn3Player p = { vec3(0.0f, 1.6f, 0.0f), vec3(1.0f, 0.0f, 0.0f) };
    int night = 0, day = 0;
    for (int t = 0; t < 2400; t++) {   /* a day of 2400 ticks: 100 a hour */
        g.hour = (double)t / 100.0;
        /* Dark 17:00 .. 20:00 (outside the hours, inside the daylight), and 21:00 .. 03:00; dusk and dawn
         * light between (inside the hours, outside the daylight). */
        const double h = g.hour;
        g.daylight = (h >= 7.0 && h < 17.0) ? 1.0f : (h >= 17.0 && h < 20.0) || h >= 21.0 || h < 3.0 ? 0.0f : 0.5f;
        const int before = s.alive;
        spawn3_tick(&s, &game, &p, 1, g.hour, g.daylight, 1.0f / 60.0f);
        if (s.alive > before && (g.hour >= 20.0 || g.hour < 6.0)) night++;
        else if (s.alive > before) day++;
    }
    CHECK(g.bad == 0 && night > 0 && day == 0);
    CHECK(s.outcomes[SPAWN3_NOT_THE_HOUR] > 0 && s.outcomes[SPAWN3_DAYLIGHT] > 0);
    CHECK(spawn3_rule_awake(&r, 23.5, 0.0f) && spawn3_rule_awake(&r, 2.0, 0.0f) && !spawn3_rule_awake(&r, 12.0, 0.0f));
    CHECK(!spawn3_rule_awake(&r, 2.0, 0.5f));
}

/* Counts calls of 'stand' a tick: never more than the attempts times a group. */
static void test_bounded_cost(void)
{
    static Spawn3 s;
    static SpGame g;
    SDL_memset(&g, 0, sizeof g);
    Spawn3Config cfg = spawn3_config_default();
    cfg.attempts_per_tick = 5;
    spawn3_init(&s, &cfg, 3);
    for (int i = 0; i < 4; i++) {
        Spawn3Rule r = sp_dark_rule();
        r.rate = 600.0f;   /* ten a tick round each player: far more than allowed */
        r.group_max = 4;
        r.light_max = 1.0f;
        r.cap = 100;
        r.recycle = true;   /* never waits for room: every tick makes all its attempts */
        (void)spawn3_add_rule(&s, &r);
    }
    const Spawn3Game game = sp_game(&g);
    /* The first looks west, away from the second (whose band would otherwise lie in its view). */
    const Spawn3Player ps[2] = { { vec3(0, 1.6f, 0), vec3(-1, 0, 0) }, { vec3(100, 1.6f, 0), vec3(1, 0, 0) } };
    int firsts[4] = { 0 };
    for (int t = 0; t < 200; t++) {
        const int calls = g.stand_calls;
        spawn3_tick(&s, &game, ps, 2, 0.0, 0.0f, 1.0f / 60.0f);
        CHECK(s.attempts_last == 5);
        CHECK(g.stand_calls - calls <= 5 * SPAWN3_GROUP_MAX);
        firsts[s.first_rule]++;
    }
    CHECK(firsts[0] == 50 && firsts[1] == 50 && firsts[2] == 50 && firsts[3] == 50);   /* turns taken fairly */
    /* ... by the players too: the second one's band gets spawns although the budget is tight. */
    int round_second = 0;
    for (int i = 0; i < g.count; i++) round_second += vec3_length(vec3_sub(g.things[i].pos, ps[1].eye)) <= 30.0f;
    CHECK(round_second > 0);
    CHECK(s.counts[0].attempts > 0 && s.counts[3].attempts > 0);
}

static void test_despawning(void)
{
    static Spawn3 s;
    static SpGame g;
    SDL_memset(&g, 0, sizeof g);
    g.roofs = true;
    spawn3_init(&s, NULL, 5);
    Spawn3Rule r = sp_dark_rule();
    r.light_max = 1.0f;
    r.cap = 20;
    r.despawn_far = 60.0f;
    r.despawn_after = 2.0f;
    r.burn_light = 0.5f;
    (void)spawn3_add_rule(&s, &r);
    const Spawn3Game game = sp_game(&g);
    Spawn3Player p = { vec3(0, 1.6f, 0), vec3(1, 0, 0) };
    for (int t = 0; t < 300; t++) spawn3_tick(&s, &game, &p, 1, 0.0, 0.0f, 1.0f / 60.0f);
    CHECK(s.alive == 20);
    /* Day breaks: the things in the open burn, those under a roof stay. */
    int open = 0;
    for (int i = 0; i < g.count; i++) open += g.things[i].alive && !sp_lit(g.things[i].pos);
    CHECK(open > 0 && open < 20);
    r.rate = 0.0f;
    s.rules[0].rate = 0.0f;   /* no new ones from here */
    spawn3_tick(&s, &game, &p, 1, 12.0, 1.0f, 1.0f / 60.0f);
    CHECK(g.removes[SPAWN3_GONE_BURNED] == open && s.alive == 20 - open && s.alive == sp_alive(&g));
    /* The player walks 200 m away: after two seconds (not before) the rest go. */
    p.eye = vec3(200.0f, 1.6f, 0.0f);
    for (int t = 0; t < 119; t++) spawn3_tick(&s, &game, &p, 1, 12.0, 1.0f, 1.0f / 60.0f);
    CHECK(s.alive == 20 - open && g.removes[SPAWN3_GONE_FAR] == 0);
    spawn3_tick(&s, &game, &p, 1, 12.0, 1.0f, 1.0f / 60.0f);
    CHECK(s.alive == 0 && g.removes[SPAWN3_GONE_FAR] == 20 - open);
    CHECK(s.counts[0].despawned == 20 && s.counts[0].spawned == 20);
}

static void test_recycle_and_lost(void)
{
    static Spawn3 s;
    static SpGame g;
    SDL_memset(&g, 0, sizeof g);
    spawn3_init(&s, NULL, 11);
    Spawn3Rule r = sp_dark_rule();
    r.light_max = 1.0f;
    r.cap = 3;
    r.recycle = true;
    r.rate = 6.0f;
    (void)spawn3_add_rule(&s, &r);
    const Spawn3Game game = sp_game(&g);
    const Spawn3Player p = { vec3(0, 1.6f, 0), vec3(1, 0, 0) };
    for (int t = 0; t < 600; t++) {
        spawn3_tick(&s, &game, &p, 1, 0.0, 0.0f, 1.0f / 60.0f);
        CHECK(s.counts[0].alive <= 3);
    }
    CHECK(g.removes[SPAWN3_GONE_OLDEST] > 0 && s.counts[0].spawned > 3);
    /* The survivors are the newest three made. */
    int newest = 0;
    for (int i = g.count - 3; i < g.count; i++) newest += g.things[i].alive;
    CHECK(newest == 3);
    /* The game kills one: its slot is freed on the next look, no 'remove' asked. */
    const int removes = g.removes[SPAWN3_GONE_LOST];
    s.rules[0].rate = 0.0f;
    g.things[g.count - 1].alive = false;
    spawn3_tick(&s, &game, &p, 1, 0.0, 0.0f, 1.0f / 60.0f);
    CHECK(s.counts[0].alive == 2 && g.removes[SPAWN3_GONE_LOST] == removes && s.outcomes[SPAWN3_GONE_LOST] == 1);
    const int slot = g.things[g.count - 2].slot;
    CHECK(spawn3_forget(&s, slot) && !spawn3_forget(&s, slot) && s.counts[0].alive == 1);
    spawn3_clear(&s, &game);
    CHECK(s.alive == 0 && sp_alive(&g) == 1);   /* the forgotten one is the game's own business */
}

static void test_two_players(void)
{
    static Spawn3 s;
    static SpGame g;
    SDL_memset(&g, 0, sizeof g);
    spawn3_init(&s, NULL, 21);
    Spawn3Rule r = sp_dark_rule();
    r.light_max = 1.0f;
    r.hidden = false;
    r.cap = 60;
    (void)spawn3_add_rule(&s, &r);
    const Spawn3Game game = sp_game(&g);
    /* B stands 20 m east of A: inside A's band, so A's candidates near B are refused. */
    const Spawn3Player ps[2] = { { vec3(0, 1.6f, 0), vec3(1, 0, 0) }, { vec3(20.0f, 1.6f, 0), vec3(1, 0, 0) } };
    static WhyLog log;
    why_reset(&log);
    WhyLog *before = why_attached();
    why_attach(&log);
    for (int t = 0; t < 400; t++) spawn3_tick(&s, &game, ps, 2, 0.0, 0.0f, 1.0f / 60.0f);
    why_attach(before);
    CHECK(s.alive == 60);   /* the cap is shared: two players do not make 120 */
    int round_a = 0, round_b = 0;
    for (int i = 0; i < g.count; i++) {
        const float da = vec3_length(vec3_sub(g.things[i].pos, ps[0].eye));
        const float db = vec3_length(vec3_sub(g.things[i].pos, ps[1].eye));
        CHECK(da >= 10.0f && db >= 10.0f && (da <= 30.0f || db <= 30.0f));
        round_a += g.things[i].pos.x < 0.0f;    /* only A's band reaches west of x = 0 ... */
        round_b += g.things[i].pos.x > 31.0f;   /* ... and only B's east of x = 30 */
    }
    CHECK(round_a > 0 && round_b > 0);
    CHECK(s.outcomes[SPAWN3_TOO_NEAR] > 0);
    const WhyNote *n = why_find(&log, &spawn3_why_rule, 0, s.tick);
    CHECK(n != NULL);
    bool too_near = false;
    for (Uint64 age = 0; age < why_count(&log); age++) {
        const WhyNote *k = why_at(&log, age);
        too_near |= k->rule == &spawn3_why_rule && k->reason == SPAWN3_TOO_NEAR && k->n[0] < 10.0f;
    }
    CHECK(too_near);
    const Spawn3Note *last = spawn3_recent(&s, 0);
    CHECK(last != NULL && spawn3_recent(&s, SPAWN3_RECENT) == NULL);
    CHECK(SDL_strcmp(spawn3_reason_name(SPAWN3_TOO_NEAR), "TOO_NEAR") == 0 && SDL_strcmp(spawn3_reason_name(99), "?") == 0);
}

/* The cost of a tick at the limits: a full pool (512 things), eight players,
 * every attempt used, a burning rule in daylight (a light call per thing). */
static void test_cost(void)
{
    static Spawn3 s;
    static SpGame g;
    SDL_memset(&g, 0, sizeof g);
    Spawn3Config cfg = spawn3_config_default();
    cfg.total_cap = SPAWN3_MAX;
    cfg.attempts_per_tick = SPAWN3_ATTEMPTS_MAX;
    spawn3_init(&s, &cfg, 77);
    Spawn3Rule r = sp_dark_rule();
    r.light_max = 1.0f;
    r.cap = SPAWN3_MAX;
    r.far = 80.0f;
    r.rate = 600.0f;
    r.area_cap = 600;
    r.area_radius = 20.0f;
    r.group_max = 4;
    r.burn_light = 2.0f;   /* never reached, but asked every tick */
    r.despawn_far = 500.0f;
    (void)spawn3_add_rule(&s, &r);
    const Spawn3Game game = sp_game(&g);
    Spawn3Player ps[SPAWN3_PLAYERS];
    for (int i = 0; i < SPAWN3_PLAYERS; i++) ps[i] = (Spawn3Player){ vec3(40.0f * (float)i, 1.6f, 0), vec3(0, 0, 1) };
    while (s.alive < SPAWN3_MAX && s.tick < 2000) spawn3_tick(&s, &game, ps, SPAWN3_PLAYERS, 0.0, 1.0f, 1.0f / 60.0f);
    CHECK(s.alive == SPAWN3_MAX);
    s.rules[0].recycle = true;   /* full: every attempt now looks for the oldest too */
    const Uint64 start = SDL_GetPerformanceCounter();
    enum { TICKS = 200 };
    for (int t = 0; t < TICKS; t++) spawn3_tick(&s, &game, ps, SPAWN3_PLAYERS, 0.0, 1.0f, 1.0f / 60.0f);
    const double us = (double)(SDL_GetPerformanceCounter() - start) * 1e6 / (double)SDL_GetPerformanceFrequency() / TICKS;
    printf("  spawn3_tick at its limits (512 things, 8 players, 64 attempts, recycling): %.1f us a tick\n", us);
    printf("  sizeof(Spawn3) = %zu bytes\n", sizeof(Spawn3));
}

int main(void)
{
    printf("test_spawn3d\n");
    test_caps_band_light();
    test_repeats();
    test_hours_and_daylight();
    test_bounded_cost();
    test_despawning();
    test_recycle_and_lost();
    test_two_players();
    test_cost();
    return test_finish();
}
