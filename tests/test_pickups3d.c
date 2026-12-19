/* =============================================================================
 * tests/test_pickups3d.c: the pool of pickups (systems/pickups3d.h), no window
 *
 * A body's box reaches a pickup within the radius sideways and over its
 * height; the game's answer decides whether it is taken (a full body leaves
 * a medkit); a taken one with a respawn time comes back (an event), one
 * without is gone for good; the drawing's bob stays within its range.
 * Names carry a pk_ prefix (this test is built with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/pickups3d.h"

enum { PK_HEALTH = 1, PK_AMMO = 2 };

typedef struct PkBody {
    int health, ammo, takes;
} PkBody;

static bool pk_want(void *user, int body, int pickup, int kind, int amount)
{
    PkBody *b = user;
    (void)body;
    (void)pickup;
    if (kind == PK_HEALTH) {
        if (b->health >= 100) return false;   /* full: it stays */
        b->health = SDL_min(100, b->health + amount);
    } else {
        b->ammo += amount;
    }
    b->takes++;
    return true;
}

static void test_touch(void)
{
    static Pickups3 ps;
    pickups3_init(&ps, NULL);
    const int i = pickups3_add(&ps, PK_HEALTH, 25, vec3(0, 0, 0), 0.0f);
    const Vec3 half = vec3(0.4f, 0.9f, 0.4f);
    CHECK(pickups3_touches(&ps, i, vec3(0.9f, 0.9f, 0), half));           /* 0.5 m from the box's side: in reach */
    CHECK(!pickups3_touches(&ps, i, vec3(1.2f, 0.9f, 0), half));          /* 0.8 m: not */
    CHECK(!pickups3_touches(&ps, i, vec3(0, 3.0f, 0), half));             /* over it */
    CHECK(pickups3_present(&ps, i) && !pickups3_present(&ps, i + 1));
}

static void test_collect(void)
{
    static Pickups3 ps;
    pickups3_init(&ps, NULL);
    const int med = pickups3_add(&ps, PK_HEALTH, 25, vec3(0, 0, 0), 0.0f);
    const int box = pickups3_add(&ps, PK_AMMO, 10, vec3(0.3f, 0, 0), 2.0f);
    PkBody full = { 100, 0, 0 };
    pickups3_tick(&ps, 0.1f);
    CHECK(pickups3_collect(&ps, 1, vec3(0, 0.9f, 0), vec3(0.4f, 0.9f, 0.4f), pk_want, &full) == 1);
    CHECK(pickups3_present(&ps, med) && !pickups3_present(&ps, box) && full.ammo == 10);
    CHECK(ps.event_count == 1 && ps.events[0].kind == PICKUP3_EV_TAKEN && ps.events[0].type == PK_AMMO && ps.events[0].body == 1);
    PkBody hurt = { 50, 0, 0 };
    CHECK(pickups3_collect(&ps, 2, vec3(0, 0.9f, 0), vec3(0.4f, 0.9f, 0.4f), pk_want, &hurt) == 1 && hurt.health == 75);
    CHECK(!ps.items[med].active);   /* no respawn: gone for good */
    /* The ammo box comes back after its time, with an event. */
    int back = 0;
    for (int t = 0; t < 130; t++) {
        pickups3_tick(&ps, 1.0f / 60.0f);
        back += ps.event_count;
    }
    CHECK(back == 1 && pickups3_present(&ps, box));
    /* No callback: taken whatever. */
    CHECK(pickups3_collect_ball(&ps, 3, vec3(0.3f, 0.5f, 0), 0.5f, NULL, NULL) == 1);
}

static void test_bob_and_pool(void)
{
    static Pickups3 ps;
    pickups3_init(&ps, NULL);
    (void)pickups3_add(&ps, PK_AMMO, 1, vec3(0, 0, 0), 0.0f);
    for (int t = 0; t < 100; t++) {
        const float y = pickups3_bob(&ps, 0, (float)t * 0.1f);
        CHECK(y >= ps.cfg.lift - 1e-5f && y <= ps.cfg.lift + ps.cfg.bob + 1e-5f);
    }
    CHECK(pickups3_spin(&ps, 0, 1.0f) != pickups3_spin(&ps, 0, 2.0f));
    for (int i = 1; i < PICKUPS3_MAX; i++) (void)pickups3_add(&ps, PK_AMMO, 1, vec3((float)i * 2.0f, 0, 0), 0.0f);
    CHECK(pickups3_add(&ps, PK_AMMO, 1, vec3(0, 0, 0), 0.0f) == -1 && ps.dropped == 1);
    /* The full pool (0.141: PICKUPS3_MAX is 512) ticks, and a body at the last one takes it alone. */
    pickups3_tick(&ps, 1.0f / 60.0f);
    const float last = (float)(PICKUPS3_MAX - 1) * 2.0f;
    CHECK(ps.event_count == 0 && pickups3_collect(&ps, 1, vec3(last, 0.9f, 0), vec3(0.4f, 0.9f, 0.4f), NULL, NULL) == 1);
    CHECK(ps.event_count == 1 && ps.events[0].pickup == PICKUPS3_MAX - 1 && !pickups3_present(&ps, PICKUPS3_MAX - 1));
}

/* A want callback that tells pickups apart by INDEX: it refuses the one the
 * game marked (a dropped item the body still stands on). */
static bool pk_want_not(void *user, int body, int pickup, int kind, int amount)
{
    const int *refused = user;
    (void)body;
    (void)kind;
    (void)amount;
    return pickup != *refused;
}

/* The index reaches the callback; take and remove by index; slots of pickups
 * gone for good are handed out again, lowest first, so the pool never fills
 * with them; a pickup waiting to come back keeps its slot. */
static void test_index_take_remove_reuse(void)
{
    static Pickups3 ps;
    pickups3_init(&ps, NULL);
    const int a = pickups3_add(&ps, PK_AMMO, 5, vec3(0, 0, 0), 0.0f);
    const int b = pickups3_add(&ps, PK_AMMO, 5, vec3(0, 0, 0), 0.0f);   /* the same kind, amount and spot as a */
    int refused = a;
    CHECK(pickups3_collect(&ps, 1, vec3(0, 0.9f, 0), vec3(0.4f, 0.9f, 0.4f), pk_want_not, &refused) == 1);
    CHECK(pickups3_present(&ps, a) && !pickups3_present(&ps, b));
    CHECK(ps.event_count == 1 && ps.events[0].pickup == b);
    /* A free slot is reused: b is gone for good, so the next goes there... */
    CHECK(pickups3_add(&ps, PK_HEALTH, 9, vec3(3, 0, 0), 0.0f) == b && ps.count == 2);
    CHECK(ps.items[b].kind == PK_HEALTH && pickups3_present(&ps, b));
    /* ... a pickup that is present or waiting to come back is never given away. */
    const int c = pickups3_add(&ps, PK_AMMO, 1, vec3(6, 0, 0), 4.0f);
    CHECK(c == 2 && pickups3_take(&ps, c, 7) && !pickups3_present(&ps, c) && ps.items[c].active);
    CHECK(ps.events[ps.event_count - 1].kind == PICKUP3_EV_TAKEN && ps.events[ps.event_count - 1].body == 7);
    CHECK(pickups3_add(&ps, PK_AMMO, 1, vec3(9, 0, 0), 0.0f) == 3);
    CHECK(!pickups3_take(&ps, c, 7));                  /* waiting: not present, so not taken again */
    /* Remove: present or waiting, no event; its slot is the next one handed out. */
    ps.event_count = 0;
    CHECK(pickups3_remove(&ps, c) && ps.event_count == 0 && !ps.items[c].active && !pickups3_present(&ps, c));
    CHECK(!pickups3_remove(&ps, c) && !pickups3_remove(&ps, -1) && !pickups3_remove(&ps, PICKUPS3_MAX));
    CHECK(pickups3_add(&ps, PK_AMMO, 2, vec3(12, 0, 0), 0.0f) == c);
    /* Dropping and taking one item a thousand times never fills the pool. */
    for (int n = 0; n < 1000; n++) {
        const int i = pickups3_add(&ps, PK_AMMO, 1, vec3(0, 0, 0), 0.0f);
        CHECK(i >= 0 && pickups3_take(&ps, i, 0));
        pickups3_tick(&ps, 0.0f);   /* (clears the events, which would fill their list) */
    }
    CHECK(ps.dropped == 0 && ps.count <= 5);
}

int main(void)
{
    printf("test_pickups3d\n");
    test_index_take_remove_reuse();
    test_touch();
    test_collect();
    test_bob_and_pool();
    return test_finish();
}
