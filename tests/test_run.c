/* =============================================================================
 * tests/test_run.c: the run's rules and screen shake (systems/run.h,
 * render/shake.h, render3d/shake3d.h, input_autofire), no window
 *
 * These pieces were MOVED out of the games, and a move must not change a
 * single bit: replay fingerprints hash every event. So this test keeps a
 * copy of the games' old code (the OLD_ functions below, as they were in
 * sample/game/world.c and orbit's scene_draw.c, and in two variants: a
 * surge score and a table combo), drives the old copy and the
 * engine's pieces with the same long script of hits, ticks, points, deaths
 * and knocks (from a tiny random generator with a fixed seed), and
 * compares every value after every step, floats bit for bit, and every
 * event each side emitted, in order.
 * ============================================================================= */

#include <limits.h>   /* INT_MIN, INT_MAX */
#include <SDL3/SDL.h>
#include "input/input.h"
#include "render/shake.h"
#include "render3d/shake3d.h"
#include "core/rng.h"
#include "systems/run.h"
#include "test_common.h"

/* ---- A tiny World with an event log ---------------------------------------
 * Both sides keep the same fields; each event records the snapshot the
 * games' events carry that can change here (lives and score). */

enum { LOG_MAX = 20000, EV_SCORE = 1, EV_LIFE, EV_COMBO };

typedef struct Ev { int type, value, lives, score; } Ev;

typedef struct Mini {
    int   score, lives, next_extra_life;
    int   combo, combo_kills;   /* the old side's combo */
    float combo_time;
    float trauma;
    RunCombo run;               /* the new side's combo */
    Shake shake;                /* the new side's shake */
    Ev    log[LOG_MAX];
    int   count;
} Mini;

static void log_event(Mini *m, int type, int value)
{
    if (m->count < LOG_MAX) m->log[m->count++] = (Ev){ type, value, m->lives, m->score };
}

/* Bit for bit: two floats that compare equal may still differ (0 and -0). */
static bool same_float(float a, float b)
{
    return same_bytes(&a, &b, sizeof a);
}

/* The same simple generator every run: x = x * a + c (mod 2^64). */
static Uint64 g_seed = 12345u;
static int roll(int n)
{
    g_seed = g_seed * 6364136223846793005ull + 1442695040888963407ull;
    return (int)((g_seed >> 33) % (Uint64)n);
}

/* ---- The old code, as the games had it ---------------------------------- */

enum { COMBO_MAX = 6, LIVES_MAX = 5, LIFE_EVERY = 900, TABLE_MAX = 8 };
static const float COMBO_WINDOW = 0.9f, MULT = 1.5f, SURGE = 1.25f, DT = 1.0f / 120.0f;
static const int   HITS_FOR[TABLE_MAX + 1] = { 0, 0, 2, 4, 7, 11, 16, 22, 29 };

static void old_combo_hit(Mini *w)
{
    int before = SDL_max(w->combo, 1);
    w->combo = (w->combo_time > 0.0f) ? SDL_min(before + 1, COMBO_MAX) : 1;
    w->combo_time = COMBO_WINDOW;
    if (w->combo != before) log_event(w, EV_COMBO, w->combo);
}

static void old_combo_break(Mini *w)
{
    if (w->combo > 1) log_event(w, EV_COMBO, 1);
    w->combo = 1;
    w->combo_time = 0.0f;
}

static void old_combo_tick(Mini *w, float dt)
{
    if (w->combo_time > 0.0f) {
        w->combo_time -= dt;
        if (w->combo_time <= 0.0f) old_combo_break(w);
    }
}

/* 'surge' 0: the sample's rounding; else the OVERDRIVE form (a surge). */
static void old_add_score(Mini *w, int points, float surge)
{
    int gained = surge > 0.0f ? (int)((float)points * MULT * surge + 0.5f) : (int)((float)points * MULT + 0.5f);
    if (gained <= 0) return;
    w->score += gained;
    log_event(w, EV_SCORE, gained);
    while (LIFE_EVERY > 0 && w->score >= w->next_extra_life) {
        w->next_extra_life += LIFE_EVERY;
        if (w->lives < LIVES_MAX) {
            w->lives++;
            log_event(w, EV_LIFE, 0);
        }
    }
}

static void old_add_trauma(Mini *w, float amount)
{
    w->trauma = SDL_min(1.0f, w->trauma + amount);
}

static Vec2 old_shake_offset(const Mini *w, float time, float max, float strength)
{
    float amount = w->trauma * w->trauma * max * strength;
    if (amount <= 0.0f) return vec2(0.0f, 0.0f);
    return vec2(SDL_sinf(time * 91.0f) * amount, SDL_cosf(time * 73.0f) * amount);
}

/* The table variant: a capped clamp, the other decay order, the layered wobble
 * on the tick clock, the table combo and its extra lives. */
static void old_table_add_trauma(Mini *w, float amount, float cap)
{
    w->trauma = clampf(w->trauma + amount, 0.0f, cap);
}

static Vec2 old_table_shake_offset(const Mini *w, Uint64 tick, float alpha, float max, float strength)
{
    float amount = w->trauma * w->trauma * max * strength;
    if (amount <= 0.0f) {
        return vec2(0.0f, 0.0f);
    }
    float t = ((float)tick + alpha) * DT;
    float x = SDL_sinf(t * 47.0f) + 0.5f * SDL_sinf(t * 93.0f + 1.3f);
    float y = SDL_sinf(t * 53.0f + 2.1f) + 0.5f * SDL_sinf(t * 101.0f + 0.7f);
    return vec2(x * amount / 1.5f, y * amount / 1.5f);
}

static int old_table_register_kill(Mini *w)
{
    w->combo_kills = (w->combo_time > 0.0f) ? w->combo_kills + 1 : 1;
    w->combo_time = COMBO_WINDOW;
    int level = 1;
    while (level < TABLE_MAX && w->combo_kills >= HITS_FOR[level + 1]) level++;
    if (level != w->combo) {
        w->combo = level;
        log_event(w, EV_COMBO, level);
    }
    return w->combo;
}

static void old_table_run_timers(Mini *w, float dt)
{
    if (w->combo_time > 0.0f) {
        w->combo_time -= dt;
        if (w->combo_time <= 0.0f) {
            w->combo_time = 0.0f;
            w->combo_kills = 0;
            if (w->combo > 1) {
                w->combo = 1;
                log_event(w, EV_COMBO, 1);
            }
        }
    }
}

static void old_table_on_death(Mini *w)
{
    w->combo_kills = 0;
    w->combo_time = 0.0f;
    if (w->combo > 1) {
        w->combo = 1;
        log_event(w, EV_COMBO, 1);
    }
}

static void old_table_add_score(Mini *w, int points)
{
    int scaled = (int)((float)points * MULT + 0.5f);
    w->score += scaled;
    log_event(w, EV_SCORE, scaled);
    while (w->score >= w->next_extra_life) {
        w->next_extra_life += LIFE_EVERY;
        if (w->lives < LIVES_MAX) {
            w->lives++;
            log_event(w, EV_LIFE, 0);
        }
    }
}

/* ---- The same rules through the engine ---------------------------------- */

static void new_add_score(Mini *w, int points, float surge)
{
    /* Both forms through run_points (the old side writes its arithmetic out,
     * so the two sides are different code). With a surge the multiplier is
     * the product MULT * surge: 1.5 * 1.25 = 1.875, and every product here
     * is a number a float holds exactly, so (points * MULT) * surge on the
     * old side and points * (MULT * surge) here round alike. */
    const int gained = run_points(points, surge > 0.0f ? MULT * surge : MULT);
    if (gained <= 0) return;
    w->score += gained;
    log_event(w, EV_SCORE, gained);
    for (int due = run_lives_due(w->score, &w->next_extra_life, LIFE_EVERY); due > 0; due--) {
        if (run_life_won(&w->lives, LIVES_MAX)) log_event(w, EV_LIFE, 0);
    }
}

static void new_bul_add_score(Mini *w, int points)
{
    const int scaled = run_points(points, MULT);
    w->score += scaled;
    log_event(w, EV_SCORE, scaled);
    for (int due = run_lives_due(w->score, &w->next_extra_life, LIFE_EVERY); due > 0; due--) {
        if (run_life_won(&w->lives, LIVES_MAX)) log_event(w, EV_LIFE, 0);
    }
}

/* ---- Comparing the two sides -------------------------------------------- */

static bool same_minis(const Mini *a, const Mini *b, bool table)
{
    if (a->score != b->score || a->lives != b->lives || a->next_extra_life != b->next_extra_life) return false;
    if (a->combo != b->run.level || !same_float(a->combo_time, b->run.time)) return false;
    if (table && a->combo_kills != b->run.hits) return false;
    if (!same_float(a->trauma, b->shake.trauma) || a->count != b->count) return false;
    for (int i = 0; i < a->count; i++) {
        const Ev *x = &a->log[i], *y = &b->log[i];
        if (x->type != y->type || x->value != y->value || x->lives != y->lives || x->score != y->score) return false;
    }
    return true;
}

static bool same_vec2(Vec2 a, Vec2 b) { return same_float(a.x, b.x) && same_float(a.y, b.y); }

/* Two fresh sides, as a game starts them. 'static': too big for the stack. */
static Mini g_old, g_new;
static void start_both(int lives)
{
    SDL_memset(&g_old, 0, sizeof g_old);
    SDL_memset(&g_new, 0, sizeof g_new);
    g_old.lives = g_new.lives = lives;
    g_old.next_extra_life = g_new.next_extra_life = LIFE_EVERY;
    g_old.combo = 1;
    run_combo_reset(&g_new.run);
}

/* The sample's (and arena, rooms, orbit) rules: 6000 steps of a random
 * mix. 'surge' > 0 scores the OVERDRIVE way. */
static void test_classic_rules(float surge)
{
    start_both(2);
    bool same = true;
    float time = 0.0f;
    for (int step = 0; step < 6000 && same; step++) {
        const int what = roll(10);
        const float knock = (float)roll(70) * 0.01f;
        if (what <= 2) {          /* a hit: the combo, then points times it */
            old_combo_hit(&g_old);
            if (run_combo_hit(&g_new.run, COMBO_WINDOW, COMBO_MAX)) log_event(&g_new, EV_COMBO, g_new.run.level);
            const int points = 10 + roll(300);
            old_add_score(&g_old, points * g_old.combo, surge);
            new_add_score(&g_new, points * g_new.run.level, surge);
            old_add_trauma(&g_old, knock);
            shake_add(&g_new.shake, knock, 1.0f);
        } else if (what == 3) {   /* a life lost */
            old_combo_break(&g_old);
            if (run_combo_break(&g_new.run)) log_event(&g_new, EV_COMBO, 1);
            if (g_old.lives > 0) { g_old.lives--; g_new.lives--; }
            old_add_trauma(&g_old, 0.6f);
            shake_add(&g_new.shake, 0.6f, 1.0f);
        } else if (what == 4) {   /* a bonus of an odd size (and nothing, or less than half a point) */
            const int points = roll(5000) - 2;
            old_add_score(&g_old, points, surge);
            new_add_score(&g_new, points, surge);
        } else {                  /* ticks go by */
            for (int t = roll(40); t >= 0; t--) {
                time += DT;
                g_old.trauma = SDL_max(0.0f, g_old.trauma - 1.7f * DT);
                old_combo_tick(&g_old, DT);
                shake_decay(&g_new.shake, 1.7f, DT);
                if (run_combo_tick(&g_new.run, DT)) log_event(&g_new, EV_COMBO, 1);
            }
        }
        same = same_minis(&g_old, &g_new, false) &&
               same_vec2(old_shake_offset(&g_old, time, 24.0f, 0.75f), shake_offset(&g_new.shake, 24.0f, 0.75f, time));
    }
    CHECK(same);
    CHECK(g_new.count > 1000 && g_new.lives == g_old.lives);   /* the script did reach the rules (events, lives) */
}

/* The table variant: the table combo, a trauma cap below 1 with a
 * clamp, the layered wobble on the tick clock, and its extra lives. */
static void test_table_rules(void)
{
    start_both(3);
    g_new.shake.wobble = SHAKE_WOBBLE_LAYERED;
    g_new.shake.floor_zero = true;
    const float cap = 0.85f;
    bool same = true;
    Uint64 tick = 0;
    int top = 1;
    for (int step = 0; step < 6000 && same; step++) {
        const int what = roll(10);
        const float knock = (float)(roll(90) - 10) * 0.01f;   /* a few negative, to reach the clamp's floor */
        if (what <= 3) {
            const int old_level = old_table_register_kill(&g_old);
            if (run_combo_hit_table(&g_new.run, COMBO_WINDOW, HITS_FOR, TABLE_MAX)) log_event(&g_new, EV_COMBO, g_new.run.level);
            const int points = 25 + roll(200);
            old_table_add_score(&g_old, points * old_level);
            new_bul_add_score(&g_new, points * g_new.run.level);
            old_table_add_trauma(&g_old, knock, cap);
            shake_add(&g_new.shake, knock, cap);
            top = SDL_max(top, g_new.run.level);
        } else if (what == 4) {
            old_table_on_death(&g_old);
            if (run_combo_break(&g_new.run)) log_event(&g_new, EV_COMBO, 1);
            if (g_old.lives > 0) { g_old.lives--; g_new.lives--; }
        } else {
            for (int t = roll(20); t >= 0; t--) {
                tick++;
                g_old.trauma = SDL_max(g_old.trauma - 1.6f * DT, 0.0f);
                old_table_run_timers(&g_old, DT);
                shake_decay(&g_new.shake, 1.6f, DT);
                if (run_combo_tick(&g_new.run, DT)) log_event(&g_new, EV_COMBO, 1);
            }
        }
        const float alpha = (float)roll(100) * 0.01f;
        same = same_minis(&g_old, &g_new, true) &&
               same_vec2(old_table_shake_offset(&g_old, tick, alpha, 30.0f, 1.0f),
                         shake_offset(&g_new.shake, 30.0f, 1.0f, ((float)tick + alpha) * DT));
    }
    CHECK(same);
    CHECK(top >= 4 && g_new.count > 1000);   /* chains long enough to climb the table */
}

/* The 3D form (orbit's eye shake) against orbit's old code. */
static void test_shake3d(void)
{
    const Vec3 right = vec3(0.6f, 0.0f, -0.8f), up = vec3(0.0f, 1.0f, 0.0f);
    Shake s = {0};
    bool same = true;
    for (int i = 0; i < 400 && same; i++) {
        s.trauma = (float)roll(101) * 0.01f;
        const float time = (float)i * 0.0137f;
        const float amount = s.trauma * s.trauma * 3.0f * 0.5f;
        Vec3 old = vec3(0.0f, 0.0f, 0.0f);
        if (amount > 0.0f) old = vec3_add(vec3_scale(right, SDL_sinf(time * 91.0f) * amount), vec3_scale(up, SDL_cosf(time * 73.0f) * amount));
        const Vec3 now = shake_offset3(&s, 3.0f, 0.5f, time, right, up);
        same = same_float(old.x, now.x) && same_float(old.y, now.y) && same_float(old.z, now.z);
    }
    CHECK(same);
    /* No trauma, or the shake setting at 0: no offset at all. */
    s.trauma = 0.0f;
    CHECK(same_vec2(shake_offset(&s, 3.0f, 1.0f, 2.0f), vec2(0.0f, 0.0f)));
    s.trauma = 1.0f;
    CHECK(same_vec2(shake_offset(&s, 3.0f, 0.0f, 2.0f), vec2(0.0f, 0.0f)));
    shake_add(&s, 0.5f, 1.0f);
    CHECK(s.trauma == 1.0f);   /* the cap */
}

/* The small rules: a slowed run stays slowed, a cheat marks the run,
 * autofire's two styles, and the cases at the edges. */
static void test_small_rules(void)
{
    CHECK(run_speed_percent(100, 85) == 85 && run_speed_percent(85, 100) == 85);
    bool cheat = false, cheated = false;
    run_cheat_switch(&cheat, &cheated, true);
    run_cheat_switch(&cheat, &cheated, false);
    CHECK(!cheat && cheated);

    /* Autofire holds any action. This test is built with every game's own
     * action list (game/actions.def), so it names one of the ENGINE's
     * actions, which every game has, rather than a game's FIRE. */
    const Action held = ACTION_CONFIRM;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    input_autofire(&in, held, false);
    CHECK(in.down[held] && in.pressed[held]);
    in.was_down[held] = true;
    input_autofire(&in, held, false);
    CHECK(in.down[held] && !in.pressed[held]);   /* held, not pressed again */
    input_autofire(&in, held, true);
    CHECK(in.pressed[held]);                     /* a press every tick */

    int next = 100;
    CHECK(run_lives_due(350, &next, 100) == 3 && next == 400);   /* one jump past three thresholds */
    CHECK(run_lives_due(5000, &next, 0) == 0 && next == 400);    /* 0: no extra lives */
    int lives = 4;
    CHECK(run_life_won(&lives, 5) && !run_life_won(&lives, 5) && lives == 5);
    CHECK(run_points(3, 0.5f) == 2 && run_points(1, 0.4f) == 0);   /* rounds half up */

    RunCombo c = {0};   /* a cleared struct counts as level 1 */
    CHECK(!run_combo_hit(&c, 1.0f, 4) && c.level == 1);
    CHECK(run_combo_hit(&c, 1.0f, 4) && c.level == 2);
    CHECK(!run_combo_tick(&c, 0.5f) && run_combo_tick(&c, 0.5f) && c.level == 1 && c.time == 0.0f);
}

/* Fixes from reading the headers: each of these failed (or was undefined
 * behaviour, which the sanitizers report) before. */
static void test_header_fixes(void)
{
    /* The table combo counts a cleared struct's level 0 as 1, like
     * run_combo_hit: the first hit of a chain is no change. */
    static const int STEPS[4] = { 0, 0, 3, 6 };   /* level 2 at 3 hits, level 3 at 6 */
    RunCombo c = {0};
    CHECK(!run_combo_hit_table(&c, 1.0f, STEPS, 3) && c.level == 1 && c.hits == 1);
    run_combo_hit_table(&c, 1.0f, STEPS, 3);
    CHECK(run_combo_hit_table(&c, 1.0f, STEPS, 3) && c.level == 2);   /* the third hit: level 2 */

    /* rng_range over the widest ranges: no signed overflow, always in range. */
    Rng rng;
    rng_seed(&rng, 99u, 1u);
    bool in_range = true, negative = false, positive = false;
    for (int i = 0; i < 2000; i++) {
        const int v = rng_range(&rng, INT_MIN, INT_MAX);
        in_range = in_range && v < INT_MAX;
        negative = negative || v < 0;
        positive = positive || v > 0;
        const int w = rng_range(&rng, -2000000000, 2000000000);
        in_range = in_range && w >= -2000000000 && w < 2000000000;
    }
    CHECK(in_range && negative && positive);
    CHECK(rng_range(&rng, 5, 5) == 5 && rng_range(&rng, 7, 3) == 7);

    /* input_down, input_pressed and input_autofire are range-checked like
     * their neighbours: an action outside 0 .. ACTION_COUNT - 1 is never
     * read or written (the arrays beside 'down' and 'pressed' are all set
     * here, so a read past the end would answer true). */
    Input in;
    SDL_memset(&in, 0, sizeof in);
    SDL_memset(in.was_down, 1, sizeof in.was_down);
    SDL_memset(in.latched, 1, sizeof in.latched);
    CHECK(!input_down(&in, ACTION_COUNT) && !input_down(&in, (Action)-1));
    CHECK(!input_pressed(&in, ACTION_COUNT) && !input_pressed(&in, (Action)-1));
    Input before;
    SDL_memcpy(&before, &in, sizeof in);   /* every byte, padding too: the check below compares bytes */
    input_autofire(&in, ACTION_COUNT, true);
    input_autofire(&in, (Action)-1, true);
    CHECK(same_bytes(&before, &in, sizeof in));
}

int main(void)
{
    test_header_fixes();
    test_classic_rules(0.0f);
    test_classic_rules(SURGE);
    test_table_rules();
    test_shake3d();
    test_small_rules();
    return test_finish();
}
