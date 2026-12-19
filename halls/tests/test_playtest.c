/* =============================================================================
 * tests/test_playtest.c: playtests of the halls (core/playtest.h,
 * game/playtest.c, systems/seeker3d.h), headless
 *
 * What must hold:
 *   - the seeker meets each of the halls' goals from the spawn (the exit
 *     through the red door, the key, every walker, a minute alive), well
 *     inside its time, and better than chance: the random agent does not
 *     reach the exit;
 *   - a run is a pure function of its spec: the same seed gives the same
 *     report, byte for byte, as text and as JSON;
 *   - the run's tape, written and read back, played again gives the same
 *     fingerprint and the same report (the report comes from the World,
 *     never from the agent);
 *   - a player that does nothing is found stuck, with the reason that a way
 *     existed, and dies to the walkers with the cause named;
 *   - a tape of another game is refused, and so is one made with another
 *     description of the World (its print folds other fields);
 *   - a run asked to dump the World where it ends (PlaytestSpec.dump)
 *     writes the dump and the decisions, and ends with the same print as
 *     the same run without.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/playtest.h"
#include "game/game_info.h"
#include "input/tape_file.h"

enum { TEXT_MAX = 64 * 1024 };

static const PlaytestGame *game(void)
{
    return GAME_PLAYTEST();
}

/* One run of 'agent' towards 'goal' from level 'level', recorded into 'tape' (may be NULL). */
static Uint64 run(const char *level, const char *goal, const char *agent, Uint64 seed, int seconds, PlaytestWatch *watch, InputTape *tape)
{
    PlaytestSpec spec = playtest_spec(game(), level, goal, agent, seed);
    spec.max_ticks = seconds * GAME_TICK_RATE;
    return playtest_run(game(), &spec, watch, tape);
}

/* The seeker meets every goal from the spawn; chance does not reach the exit. */
static void test_goals_met(void)
{
    static PlaytestWatch watch;
    static const char *const GOALS[] = { "exit", "key", "clear", "survive" };
    for (int g = 0; g < (int)SDL_arraysize(GOALS); g++) {
        (void)run("halls", GOALS[g], "seeker", 3, 90, &watch, NULL);
        CHECK(watch.report.result == PLAYTEST_MET && watch.report.end == PLAYTEST_END_MET);
        if (watch.report.result != PLAYTEST_MET) fprintf(stderr, "  the seeker did not meet \"%s\"\n", GOALS[g]);
        CHECK(watch.report.death_count == 0 && watch.report.stuck_count == 0);
    }
    (void)run("halls", "exit", "seeker", 3, 90, &watch, NULL);
    const int seeker_ticks = watch.report.result_tick;
    CHECK(watch.report.route_count >= 4 && SDL_strcmp(watch.report.route[0].place, "entry hall") == 0);
    CHECK(SDL_strcmp(watch.report.route[watch.report.route_count - 1].place, "courtyard") == 0);
    CHECK(watch.report.goals[1].state == PLAYTEST_MET && watch.report.goals[1].tick < seeker_ticks);   /* the key before the exit */
    CHECK(watch.report.shots > 0 && watch.report.hits > 0 && watch.report.kills > 0 && watch.report.damage_given > 0);
    (void)run("courtyard", "exit", "seeker", 3, 90, &watch, NULL);
    CHECK(watch.report.result == PLAYTEST_MET && watch.report.result_tick < seeker_ticks);
    (void)run("halls", "exit", "random", 3, 90, &watch, NULL);
    CHECK(watch.report.result != PLAYTEST_MET);
}

/* The same seed: the same report, byte for byte. */
static void test_same_seed_same_report(void)
{
    static PlaytestWatch watch;
    static char a[TEXT_MAX], b[TEXT_MAX], ja[TEXT_MAX], jb[TEXT_MAX];
    const Uint64 first = run("halls", "exit", "seeker", 11, 60, &watch, NULL);
    const size_t na = playtest_report_text(&watch.report, a, sizeof a), nja = playtest_report_json(&watch.report, ja, sizeof ja);
    const Uint64 second = run("halls", "exit", "seeker", 11, 60, &watch, NULL);
    const size_t nb = playtest_report_text(&watch.report, b, sizeof b), njb = playtest_report_json(&watch.report, jb, sizeof jb);
    CHECK(first == second && first != 0);
    CHECK(na > 0 && na == nb && SDL_memcmp(a, b, na) == 0);
    CHECK(nja > 0 && nja == njb && SDL_memcmp(ja, jb, nja) == 0);
    CHECK(SDL_strstr(ja, "\"result\": \"met\"") != NULL && SDL_strstr(a, "goal      exit: met") != NULL);
}

/* The run's tape through a file, replayed: the same World, the same report. */
static void test_tape_replays_report(void)
{
    static PlaytestWatch watch;
    static InputTick buffer[GAME_TICK_RATE * 60];
    static char a[TEXT_MAX], b[TEXT_MAX];
    InputTape tape;
    input_tape_init(&tape, buffer, (int)SDL_arraysize(buffer), 1);
    const Uint64 played = run("halls", "exit", "seeker", 5, 60, &watch, &tape);
    REQUIRE(tape.count == watch.report.ticks);
    const size_t na = playtest_report_text(&watch.report, a, sizeof a);

    GameSetup setup;
    playtest_setup(&setup, 5);
    TapeInfo info;
    tape_info_here(&info, 1, &setup);
    SDL_strlcpy(info.level, "halls", sizeof info.level);
    SDL_strlcpy(info.goal, "exit", sizeof info.goal);
    SDL_strlcpy(info.agent, "seeker", sizeof info.agent);
    info.ticks = tape.count;
    info.print = played;
    const char *path = "test_playtest_replay.tape";
    REQUIRE(tape_write(path, &info, &tape));
    static TapeFile f;
    char why[256];
    REQUIRE(tape_load(path, &f, why, sizeof why));
    (void)SDL_RemovePath(path);
    CHECK(tape_fits(&f.info, why, sizeof why));
    PlaytestSpec spec = playtest_spec(game(), f.info.level, f.info.goal, f.info.agent, f.info.setup.seed);
    spec.replay = &f.tape;
    const Uint64 replayed = playtest_run(game(), &spec, &watch, NULL);
    const size_t nb = playtest_report_text(&watch.report, b, sizeof b);
    CHECK(replayed == played && replayed == f.info.print);
    CHECK(na > 0 && na == nb && SDL_memcmp(a, b, na) == 0);
    tape_free(&f);

    SDL_strlcpy(info.game, "perdia-labs", sizeof info.game);   /* the same tape, said to be another game's */
    CHECK(!tape_fits(&info, why, sizeof why) && SDL_strstr(why, "another game") != NULL);
    SDL_strlcpy(info.game, GAME_SAVE_APP, sizeof info.game);   /* its own game again */
    info.world ^= 1;   /* the World described otherwise since the tape was made */
    CHECK(!tape_fits(&info, why, sizeof why) && SDL_strstr(why, "description of the World") != NULL);
}

/* A run that dumps the World where it ends: the files, and the same print. */
static void test_dump_where_it_ends(void)
{
    static PlaytestWatch watch;
    const Uint64 plain = run("halls", "exit", "idle", 2, 20, &watch, NULL);
    PlaytestSpec spec = playtest_spec(game(), "halls", "exit", "idle", 2);
    spec.max_ticks = 20 * GAME_TICK_RATE;
    spec.dump = "test_playtest_dump";
    const Uint64 dumped = playtest_run(game(), &spec, &watch, NULL);
    CHECK(dumped == plain);
    char path[128];
    SDL_snprintf(path, sizeof path, "%s/world-%d.txt", spec.dump, watch.report.ticks);
    size_t size = 0;
    char *text = SDL_LoadFile(path, &size);   /* OWNED: freed below */
    CHECK(text != NULL && SDL_strstr(text, "walkers.items[") != NULL && SDL_strstr(text, "player.health = ") != NULL);
    SDL_free(text);
    SDL_snprintf(path, sizeof path, "%s/why-%d.txt", spec.dump, watch.report.ticks);
    text = SDL_LoadFile(path, &size);
    CHECK(text != NULL && SDL_strstr(text, "mind: WALKER3_CHASE because SAW_TARGET") != NULL);   /* the walkers came for it */
    SDL_free(text);
    static const char *const FILES[] = { "world-%d.txt", "world-%d.json", "why-%d.txt" };
    for (size_t i = 0; i < SDL_arraysize(FILES); i++) {
        char name[64];
        SDL_snprintf(name, sizeof name, FILES[i], watch.report.ticks);
        SDL_snprintf(path, sizeof path, "%s/%s", spec.dump, name);
        (void)SDL_RemovePath(path);
    }
    (void)SDL_RemovePath(spec.dump);
}

/* A player who does nothing: stuck where a way existed, killed by the walkers. */
static void test_idle_is_stuck(void)
{
    static PlaytestWatch watch;
    (void)run("halls", "exit", "idle", 1, 120, &watch, NULL);
    const PlaytestReport *r = &watch.report;
    CHECK(r->result != PLAYTEST_MET && r->stuck_count >= 1);
    REQUIRE(r->stuck_count >= 1);
    CHECK(SDL_strstr(r->stuck[0].why, "a way leads there") != NULL && SDL_strcmp(r->stuck[0].place, "entry hall") == 0);
    CHECK(r->stuck[0].ticks >= (int)(PLAYTEST_STUCK_SECONDS * (float)GAME_TICK_RATE));
    CHECK(r->death_count >= 1 && r->damage_taken > 0);
    REQUIRE(r->death_count >= 1);
    CHECK(SDL_strstr(r->deaths[0].cause, "shambler") != NULL || SDL_strstr(r->deaths[0].cause, "hound") != NULL);
}

/* Names: what the command takes, and what it refuses. */
static void test_names(void)
{
    const PlaytestGame *g = game();
    CHECK(playtest_find_level(g, "halls") == 0 && playtest_find_level(g, "nowhere") < 0);
    CHECK(playtest_find_goal(g, "exit") >= 0 && playtest_find_goal(g, "fly") < 0);
    CHECK(playtest_agent_known(g, "seeker") && playtest_agent_known(g, "bot") && playtest_agent_known(g, "random"));
    CHECK(playtest_agent_known(g, "idle") && !playtest_agent_known(g, "genius"));
    static PlaytestWatch watch;
    CHECK(run("halls", "exit", "genius", 1, 5, &watch, NULL) == 0);   /* an unknown agent: no run */
}

int main(void)
{
    printf("test_playtest\n");
    test_names();
    test_goals_met();
    test_same_seed_same_report();
    test_tape_replays_report();
    test_idle_is_stuck();
    test_dump_where_it_ends();
    return test_finish();
}
