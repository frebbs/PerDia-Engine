/* =============================================================================
 * tests/test_world_open.c: the game's World laid open (core/world_open.h):
 * its description fits it, and looking changes nothing
 *
 * What must hold, for any game:
 *   - a run played with a why log attached and the World dumped and hashed
 *     after every tick has the same fingerprint as the same run with none
 *     (core/players.h, players_play): a dump and a note only observe;
 * and for a game that describes its World (GAME_WORLD_DESC):
 *   - its description passes desc_check (every byte a field or padding),
 *     all the way down;
 *   - two Worlds started alike, one of them after a run was played in it
 *     and with every byte between the fields scribbled on, dump and hash
 *     the same, and a dump names something;
 *   - a run's fingerprint follows the World: two runs that differ only in a
 *     field no event shows (the World's own random stream) print apart.
 * Built for each game (PERDIA_ENGINE_TESTS_PER_GAME).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/dump.h"
#include "core/players.h"
#include "core/why.h"
#include "core/world_open.h"

enum { TICKS = GAME_TICK_RATE * 6 };   /* six seconds of play */

static const GameSetup SETUP = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 31337 };

/* The run players_play makes, with everything looked at between the ticks. */
static Uint64 play_looked_at(Players *p, World *w, int ticks)
{
    static WhyLog log;
    static char text[1 << 20];   /* a dump's text, written each tick and thrown away */
    why_reset(&log);
    why_attach(&log);
    world_start(w, &SETUP);
    Uint64 print = players_print(PLAYERS_PRINT_START, NULL, w);
    for (int t = 0; t < ticks; t++) {
        const Input *in = players_tick(p, NULL, w);
        world_update(w, in, p->count, GAME_TICK_DT);
        print = players_print(print, p, w);
        if (world_open_desc() != NULL) {
            DumpBuffer b = { text, sizeof text, 0, false };
            (void)dump_write(world_open_desc(), w, NULL, DUMP_TEXT, dump_to_buffer(&b));
            (void)dump_hash(DUMP_HASH_START, world_open_desc(), w);
        }
    }
    why_attach(NULL);
    return print;
}

static void test_looking_changes_nothing(void)
{
    static World w;
    static Players p;
    players_start(&p, 1);
    players_seat(&p, 0, players_bot());
    const Uint64 plain = players_play(&p, &w, &SETUP, TICKS);
    players_start(&p, 1);
    players_seat(&p, 0, players_bot());
    const Uint64 looked = play_looked_at(&p, &w, TICKS);
    CHECK(plain == looked);
}

static void test_description_fits(void)
{
    const DescType *d = world_open_desc();
    if (d == NULL) return;   /* a game that describes nothing: nothing to fit */
    char why[200] = "";
    CHECK(desc_check(d, why, sizeof why));
    if (why[0] != '\0') fprintf(stderr, "  %s\n", why);
    CHECK(d->size == sizeof(World));
}

static void test_padding_never_counts(void)
{
    const DescType *d = world_open_desc();
    if (d == NULL) return;
    static World a, b;
    static Players p;
    static char ta[1 << 20], tb[1 << 20];
    world_start(&a, &SETUP);
    /* 'b' by another way: a run played in it first, then started afresh, then its padding scribbled on. */
    players_start(&p, 1);
    players_seat(&p, 0, players_bot());
    (void)players_play(&p, &b, &SETUP, GAME_TICK_RATE);
    world_start(&b, &SETUP);
    desc_fill_padding(d, &b, 0xA5);
    CHECK(dump_hash(DUMP_HASH_START, d, &a) == dump_hash(DUMP_HASH_START, d, &b));
    DumpBuffer ba = { ta, sizeof ta, 0, false }, bb = { tb, sizeof tb, 0, false };
    CHECK(dump_write(d, &a, NULL, DUMP_TEXT, dump_to_buffer(&ba)) > 0 && !ba.full);
    (void)dump_write(d, &b, NULL, DUMP_TEXT, dump_to_buffer(&bb));
    CHECK(SDL_strcmp(ta, tb) == 0);
}

/* A change no event shows still changes the print, when the World is described. */
static void test_print_sees_the_world(void)
{
    const DescType *d = world_open_desc();
    if (d == NULL) return;
    static World a, b;
    world_start(&a, &SETUP);
    world_start(&b, &SETUP);
    const Uint64 pa = players_print(PLAYERS_PRINT_START, NULL, &a);
    CHECK(pa == players_print(PLAYERS_PRINT_START, NULL, &b));
    const DescField *rng = desc_find(d, "rng");
    if (rng != NULL) {   /* the World's own stream, a step on: nothing emitted says so */
        unsigned char *bytes = (unsigned char *)&b + rng->offset;
        bytes[0] ^= 1;
        CHECK(pa != players_print(PLAYERS_PRINT_START, NULL, &b));
    }
}

int main(void)
{
    printf("test_world_open\n");
    test_description_fits();
    test_padding_never_counts();
    test_print_sees_the_world();
    test_looking_changes_nothing();
    return test_finish();
}
