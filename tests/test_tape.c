/* =============================================================================
 * tests/test_tape.c: tapes as files (input/tape_file.h), no window
 *
 * What must hold for a recorded run to be kept and played again:
 *   - a tape written and read back is the same tape, every tick of every
 *     player byte for byte, its head word for word (through memory and
 *     through a file on disk);
 *   - a tape that does not fit the program (another game, another version
 *     of it or of the engine, more players than it seats, another tick
 *     rate, ticks of another shape, other tuning numbers, another
 *     description of the World) is refused, and
 *     the refusal says which;
 *   - a damaged file (cut short, too long, another format, not a tape) is
 *     refused, never half read;
 *   - the tuning's key changes when a tuning number does.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/players.h"    /* GAME_PLAYERS */
#include "core/tuning.h"
#include "input/tape_file.h"

enum { PLAYERS = 2, RUN = 40 };

/* A run of two players whose ticks change in many fields, and now and then not at all. */
static void make_run(InputTape *tape, InputTick *buffer)
{
    static Input in[PLAYERS];
    input_tape_init(tape, buffer, PLAYERS * RUN, PLAYERS);
    for (int t = 0; t < RUN; t++) {
        if (t % 5 != 4) {   /* every fifth tick: the same as the one before */
            for (int p = 0; p < PLAYERS; p++) {
                Input *i = &in[p];
                SDL_zerop(i);
                for (int a = 0; a < ACTION_COUNT; a++) {
                    i->down[a] = ((t + a + p) % 3) == 0;
                    i->amount[a] = 0.1f * (float)((t * a) % 7) - 0.3f;
                }
                for (int k = 0; k <= AXIS_COUNT; k++) i->axis[k] = (float)((t + k) % 3) - 1.0f;
                i->mouse_dx = 0.5f * (float)t - 3.25f;
                i->move_x = p == 0 ? 1.0f : -1.0f;
                i->mouse_down[0] = (t % 2) == 0;
                i->typed[0] = (Uint16)(300 + t);
                i->typed_count = t % 3;
                i->shift = (t % 4) == 0;
            }
        }
        CHECK(input_tape_add(tape, in));
    }
}

/* A head with every word and number set. */
static void make_info(TapeInfo *info)
{
    const GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 0x1234567890ull, .speed_percent = 85 };
    tape_info_here(info, PLAYERS, &setup);
    SDL_strlcpy(info->level, "halls", sizeof info->level);
    SDL_strlcpy(info->goal, "exit", sizeof info->goal);
    SDL_strlcpy(info->agent, "seeker", sizeof info->agent);
    info->ticks = RUN;
    info->print = 0xFEDCBA9876543210ull;
    info->faithful = false;
    SDL_strlcpy(info->note, "a dev cheat was used during the run", sizeof info->note);
}

static bool same_info(const TapeInfo *a, const TapeInfo *b)
{
    return a->format == b->format && SDL_strcmp(a->engine, b->engine) == 0 && SDL_strcmp(a->game, b->game) == 0 &&
           SDL_strcmp(a->game_name, b->game_name) == 0 && SDL_strcmp(a->game_version, b->game_version) == 0 && a->players == b->players &&
           a->tick_rate == b->tick_rate && SDL_memcmp(a->shape, b->shape, sizeof a->shape) == 0 && a->tuning == b->tuning && a->world == b->world &&
           a->setup.mode == b->setup.mode && a->setup.seed == b->setup.seed && a->setup.speed_percent == b->setup.speed_percent &&
           SDL_strcmp(a->level, b->level) == 0 && SDL_strcmp(a->goal, b->goal) == 0 && SDL_strcmp(a->agent, b->agent) == 0 &&
           a->ticks == b->ticks && a->print == b->print && a->faithful == b->faithful && SDL_strcmp(a->note, b->note) == 0;
}

static bool same_ticks(const InputTape *a, const InputTape *b)
{
    if (a->count != b->count || a->players != b->players) return false;
    return same_bytes(a->ticks, b->ticks, (size_t)a->count * (size_t)a->players * sizeof(InputTick));
}

/* Written and read back: the same tape, through memory and through a file. */
static void test_round_trip(void)
{
    static InputTick buffer[PLAYERS * RUN];
    static unsigned char bytes[PLAYERS * RUN * 512 + 4096];
    InputTape tape;
    TapeInfo info;
    make_run(&tape, buffer);
    make_info(&info);
    CHECK(tape_encoded_max(&tape) <= sizeof bytes);
    const size_t len = tape_encode(&info, &tape, bytes, sizeof bytes);
    REQUIRE(len > 0);
    CHECK(SDL_strncmp((const char *)bytes, "PERDIA TAPE 1\n", 14) == 0);   /* a head a person can read */
    TapeFile f;
    char why[256];
    REQUIRE(tape_parse(bytes, len, &f, why, sizeof why));
    CHECK(same_info(&info, &f.info) && same_ticks(&tape, &f.tape));
    TapeInfo here = f.info;
    here.players = 1;   /* two players are more than a game of one seats (refused below); one fits */
    CHECK(tape_fits(&here, why, sizeof why));   /* made here: it fits here */
    tape_free(&f);
    CHECK(f.ticks == NULL && f.tape.count == 0);
    CHECK(tape_encode(&info, &tape, bytes, len - 1) == 0);   /* one byte short: refused, not cut */

    const char *path = "test_tape_round_trip.tape";   /* in the test's folder (ctest runs it in the build folder) */
    REQUIRE(tape_write(path, &info, &tape));
    REQUIRE(tape_load(path, &f, why, sizeof why));
    CHECK(same_info(&info, &f.info) && same_ticks(&tape, &f.tape));
    tape_free(&f);
    (void)SDL_RemovePath(path);
    CHECK(!tape_load(path, &f, why, sizeof why) && SDL_strstr(why, "cannot be read") != NULL);
}

/* 'info' changed by 'change' is refused, and the reason names 'word'. */
static void check_refused(void (*change)(TapeInfo *), const char *word)
{
    TapeInfo info;
    make_info(&info);
    info.players = 1;
    char why[256];
    CHECK(tape_fits(&info, why, sizeof why));
    change(&info);
    why[0] = '\0';
    CHECK(!tape_fits(&info, why, sizeof why) && SDL_strstr(why, word) != NULL);
    if (SDL_strstr(why, word) == NULL) fprintf(stderr, "  refused for \"%s\", not \"%s\"\n", why, word);
}

static void other_game(TapeInfo *i) { SDL_strlcpy(i->game, "perdia-another", sizeof i->game); }
static void other_version(TapeInfo *i) { SDL_strlcpy(i->game_version, "0.1", sizeof i->game_version); }
static void other_engine(TapeInfo *i) { SDL_strlcpy(i->engine, "0.1", sizeof i->engine); }
static void too_many(TapeInfo *i) { i->players = GAME_PLAYERS + 1; }
static void other_rate(TapeInfo *i) { i->tick_rate = 30; }
static void other_shape(TapeInfo *i) { i->shape[0]++; }
static void other_tuning(TapeInfo *i) { i->tuning ^= 1; }
static void other_world(TapeInfo *i) { i->world ^= 1; }   /* the World described otherwise (or a tape from before it was) */

static void test_refusals(void)
{
    check_refused(other_game, "another game");
    check_refused(other_version, "version");
    check_refused(other_engine, "engine");
    check_refused(too_many, "players");
    check_refused(other_rate, "times a second");
    check_refused(other_shape, "shape");
    check_refused(other_tuning, "tuning");
    check_refused(other_world, "description of the World");
}

/* Damaged files are refused whole. */
static void test_damaged(void)
{
    static InputTick buffer[PLAYERS * RUN];
    static unsigned char bytes[PLAYERS * RUN * 512 + 4096];
    InputTape tape;
    TapeInfo info;
    make_run(&tape, buffer);
    make_info(&info);
    const size_t len = tape_encode(&info, &tape, bytes, sizeof bytes);
    REQUIRE(len > 100);
    TapeFile f;
    char why[256];
    CHECK(!tape_parse(bytes, len - 1, &f, why, sizeof why) && SDL_strstr(why, "cut short") != NULL && f.ticks == NULL);
    bytes[len] = 0;
    CHECK(!tape_parse(bytes, len + 1, &f, why, sizeof why) && SDL_strstr(why, "longer") != NULL);
    CHECK(!tape_parse("hello\nworld\n", 12, &f, why, sizeof why) && SDL_strstr(why, "not a tape") != NULL);
    /* Another game's tape, whose ticks are of another size too: refused as another game's. */
    TapeInfo other = info;
    SDL_strlcpy(other.game, "perdia-another", sizeof other.game);
    const size_t olen = tape_encode(&other, &tape, bytes, sizeof bytes);
    char *size_line = SDL_strstr((char *)bytes, "tick_shape ");
    REQUIRE(olen > 0 && size_line != NULL);
    char *bytes_field = size_line + 11;
    for (int k = 0; k < 4; k++) bytes_field = SDL_strchr(bytes_field, ' ') + 1;   /* the fifth number: bytes a tick */
    bytes_field[0] = bytes_field[0] == '9' ? '1' : '9';   /* the same length, another number */
    CHECK(!tape_parse(bytes, olen, &f, why, sizeof why) && f.refused && SDL_strstr(why, "another game") != NULL);
    CHECK(f.ticks == NULL && SDL_strcmp(f.info.game, "perdia-another") == 0);
    (void)tape_encode(&info, &tape, bytes, sizeof bytes);
    bytes[12] = '9';   /* "PERDIA TAPE 9" */
    CHECK(!tape_parse(bytes, len, &f, why, sizeof why) && SDL_strstr(why, "format 9") != NULL);
}

/* The tuning's key follows every number. */
static void test_tuning_key(void)
{
    const Uint64 before = tape_tuning_key();
    CHECK(tape_tuning_key() == before);
    const TuneInfo *row = NULL;
    for (int i = 0; i < tuning_count() && row == NULL; i++) {
        if (tuning_info(i)->type == TUNE_FLOAT) row = tuning_info(i);
    }
    REQUIRE(row != NULL);
    float *value = (float *)(void *)((unsigned char *)&tune + row->offset);
    const float kept = *value;
    *value += 1.0f;
    CHECK(tape_tuning_key() != before);
    *value = kept;
    CHECK(tape_tuning_key() == before);
}

int main(void)
{
    printf("test_tape\n");
    test_round_trip();
    test_refusals();
    test_damaged();
    test_tuning_key();
    return test_finish();
}
