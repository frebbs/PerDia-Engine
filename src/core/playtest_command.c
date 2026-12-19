/* =============================================================================
 * core/playtest_command.c: the game's program as a playtest tool, and a
 * tape's headless replay (see playtest.h, playtest_main)
 *
 *     ./perdia_halls --playtest --list
 *     ./perdia_halls --playtest --level halls --goal exit --agent seeker --seeds 8 --out /tmp/pt
 *     ./perdia_halls --replay /tmp/pt/exit-seeker-1.tape
 *
 * A mode of the game's own program (as PERDIA_SCENE is), so whatever an
 * agent runs, a person can run too, and watch in a window: the same tape
 * with PERDIA_REPLAY (core/app_tape.h). No window, no GPU, no sound: the
 * World alone, at the speed the computer gives.
 *
 * In the output folder, for each seed: <goal>-<agent>-<seed>.txt (the
 * report), .json (the same for a program) and .tape (the run); and
 * summary.txt, the screen the command prints. The speed (ticks a second)
 * is printed only: it depends on the machine, the files never do.
 * ============================================================================= */

#include "core/playtest.h"

#include <stdio.h>   /* printf: a tool's output is for the terminal */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/players.h"
#include "game/game_info.h"   /* GAME_PLAYTEST, if the game offers one */
#include "game/world.h"
#include "input/tape_file.h"
#include "systems/kvfile.h"   /* kv_appendf, kv_write_file */

enum { EXIT_DONE = 0, EXIT_ANOTHER_WORLD = 1, EXIT_USAGE = 2, EXIT_FILES = TAPE_EXIT_FILES, EXIT_REFUSED = TAPE_EXIT_REFUSED };   /* 3 and 4: input/tape_file.h, shared with PERDIA_REPLAY */
enum { REPORT_MAX = 96 * 1024, SUMMARY_MAX = 16 * 1024, PATH_MAX_LEN = 1024, SEEDS_MAX = 1000, PLACES_MAX = 16 };

/* The game's playtest, or NULL when it offers none. */
static const PlaytestGame *the_game(void)
{
#ifdef GAME_PLAYTEST
    return GAME_PLAYTEST();
#else
    return NULL;
#endif
}

/* ---- The choices ------------------------------------------------------------------------ */

typedef struct Choices {
    const char *level, *goal, *agent, *out, *replay;
    int         seeds, seconds;
    Uint64      seed;
    bool        list, help;
    bool        dumps;   /* --dumps: each run's World dumped where it ended (core/world_open.h) */
} Choices;

/* The value after argv[*i], moving *i past it; NULL when there is none. */
static const char *value_of(int argc, char **argv, int *i)
{
    if (*i + 1 >= argc) return NULL;
    return argv[++*i];
}

static bool parse(int argc, char **argv, Choices *c)
{
    SDL_zerop(c);
    c->seeds = 5;
    c->seed = 1;
    c->out = "playtest";
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = NULL;
        if (SDL_strcmp(a, "--playtest") == 0) continue;
        if (SDL_strcmp(a, "--list") == 0) { c->list = true; continue; }
        if (SDL_strcmp(a, "--help") == 0) { c->help = true; continue; }
        if (SDL_strcmp(a, "--dumps") == 0) { c->dumps = true; continue; }
        if (SDL_strcmp(a, "--replay") == 0 && (v = value_of(argc, argv, &i)) != NULL) c->replay = v;
        else if (SDL_strcmp(a, "--level") == 0 && (v = value_of(argc, argv, &i)) != NULL) c->level = v;
        else if (SDL_strcmp(a, "--goal") == 0 && (v = value_of(argc, argv, &i)) != NULL) c->goal = v;
        else if (SDL_strcmp(a, "--agent") == 0 && (v = value_of(argc, argv, &i)) != NULL) c->agent = v;
        else if (SDL_strcmp(a, "--out") == 0 && (v = value_of(argc, argv, &i)) != NULL) c->out = v;
        else if (SDL_strcmp(a, "--seeds") == 0 && (v = value_of(argc, argv, &i)) != NULL) c->seeds = SDL_atoi(v);
        else if (SDL_strcmp(a, "--seed") == 0 && (v = value_of(argc, argv, &i)) != NULL) c->seed = SDL_strtoull(v, NULL, 10);
        else if (SDL_strcmp(a, "--seconds") == 0 && (v = value_of(argc, argv, &i)) != NULL) c->seconds = SDL_atoi(v);
        else {
            fprintf(stderr, "playtest: not understood: %s\n", a);
            return false;
        }
    }
    return c->seeds >= 1 && c->seeds <= SEEDS_MAX && c->seconds >= 0;
}

static void print_usage(void)
{
    printf("  --playtest [--level L] [--goal G] [--agent A] [--seeds N] [--seed S] [--seconds T] [--out DIR] [--dumps]\n"
           "               plays N runs headless (seeds S, S+1, ...), writes reports and tapes to DIR\n"
           "               (--dumps: and each run's World where it ended, DIR/<run>-end/: core/world_open.h)\n"
           "  --playtest --list   the levels, goals and agents this game offers\n"
           "  --replay FILE       plays a tape headless and compares its fingerprint\n");
}

static void print_list(const PlaytestGame *g)
{
    printf("levels:\n");
    for (int i = 0; i < g->level_count; i++) printf("  %-12s %s\n", g->levels[i].name, g->levels[i].what);
    printf("goals:\n");
    for (int i = 0; i < g->goal_count; i++) printf("  %-12s %s (at most %.0f s)\n", g->goals[i].name, g->goals[i].what, (double)g->goals[i].seconds);
    printf("agents:\n");
    for (int i = 0; i < g->agent_count; i++) printf("  %-12s %s\n", g->agents[i].name, g->agents[i].what);
    printf("  %-12s the game's attract-mode bot\n  %-12s chance: random moves, turns and presses\n  %-12s nothing held\n", "bot", "random", "idle");
}

/* ---- One run's files ------------------------------------------------------------------------- */

/* The report as text and JSON, beside its tape. False: a file could not be written. */
static bool write_reports(const char *base, const PlaytestReport *r)
{
    static char text[REPORT_MAX];
    char path[PATH_MAX_LEN];
    const size_t n = playtest_report_text(r, text, sizeof text);
    SDL_snprintf(path, sizeof path, "%s.txt", base);
    if (n == 0 || !kv_write_file(path, text, n)) return false;
    const size_t j = playtest_report_json(r, text, sizeof text);
    SDL_snprintf(path, sizeof path, "%s.json", base);
    return j > 0 && kv_write_file(path, text, j);
}

/* The tape of the run just played, with its head. */
static bool write_tape(const char *path, const PlaytestSpec *spec, const PlaytestGame *g, const InputTape *tape, Uint64 print)
{
    GameSetup setup;
    playtest_setup(&setup, spec->seed);
    TapeInfo info;
    tape_info_here(&info, 1, &setup);
    SDL_strlcpy(info.level, g->levels[spec->level].name, sizeof info.level);
    SDL_strlcpy(info.goal, g->goals[spec->goal].name, sizeof info.goal);
    SDL_strlcpy(info.agent, spec->agent, sizeof info.agent);
    info.ticks = tape->count;
    info.print = print;
    return tape_write(path, &info, tape);
}

/* ---- The summary --------------------------------------------------------------------------------- */

/* Places and how many runs died or stuck there. */
typedef struct PlaceCount {
    char name[PLAYTEST_WORD];
    int  count;
} PlaceCount;

static void count_place(PlaceCount *list, int *n, const char *name)
{
    const char *key = (name != NULL && name[0] != '\0') ? name : "-";
    for (int i = 0; i < *n; i++) {
        if (SDL_strcmp(list[i].name, key) == 0) {
            list[i].count++;
            return;
        }
    }
    if (*n >= PLACES_MAX) return;
    SDL_strlcpy(list[*n].name, key, sizeof list[*n].name);
    list[(*n)++].count = 1;
}

typedef struct Summary {
    int        runs, met, deaths, stuck;
    int        met_ticks[SEEDS_MAX];
    PlaceCount died_at[PLACES_MAX], stuck_at[PLACES_MAX];
    int        died_places, stuck_places;
    char       text[SUMMARY_MAX];
    size_t     used;
} Summary;

static void summary_run(Summary *s, const PlaytestReport *r)
{
    s->runs++;
    if (r->result == PLAYTEST_MET) s->met_ticks[s->met++] = r->result_tick;
    s->deaths += r->death_count;
    s->stuck += r->stuck_count;
    for (int i = 0; i < SDL_min(r->death_count, PLAYTEST_DEATHS_MAX); i++) count_place(s->died_at, &s->died_places, r->deaths[i].place);
    for (int i = 0; i < SDL_min(r->stuck_count, PLAYTEST_STUCK_MAX); i++) count_place(s->stuck_at, &s->stuck_places, r->stuck[i].place);
    (void)kv_appendf(s->text, sizeof s->text, &s->used, "  seed %-6llu %-7s %8.2f s  deaths %d  stuck %d  kills %d  damage %d/%d  shots %d/%d\n",
                     (unsigned long long)r->seed, playtest_state_name(r->result), (double)r->ticks / (double)r->tick_rate, r->death_count,
                     r->stuck_count, r->kills, r->damage_taken, r->damage_given, r->hits, r->shots);
}

static int compare_ints(const void *a, const void *b)
{
    const int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

static void summary_places(Summary *s, const char *what, const PlaceCount *list, int n)
{
    (void)kv_appendf(s->text, sizeof s->text, &s->used, "%s", what);
    for (int i = 0; i < n; i++) (void)kv_appendf(s->text, sizeof s->text, &s->used, " %s %d%s", list[i].name, list[i].count, i + 1 < n ? "," : "");
    (void)kv_appendf(s->text, sizeof s->text, &s->used, "%s\n", n == 0 ? " nowhere" : "");
}

static void summary_end(Summary *s)
{
    (void)kv_appendf(s->text, sizeof s->text, &s->used, "met       %d of %d", s->met, s->runs);
    if (s->met > 0) {
        SDL_qsort(s->met_ticks, (size_t)s->met, sizeof s->met_ticks[0], compare_ints);
        const double median = s->met % 2 ? (double)s->met_ticks[s->met / 2] : 0.5 * (double)(s->met_ticks[s->met / 2 - 1] + s->met_ticks[s->met / 2]);
        (void)kv_appendf(s->text, sizeof s->text, &s->used, ", median time %.2f s", median / (double)GAME_TICK_RATE);
    }
    (void)kv_appendf(s->text, sizeof s->text, &s->used, "\ndeaths    %d in all; ", s->deaths);
    summary_places(s, "died in", s->died_at, s->died_places);
    (void)kv_appendf(s->text, sizeof s->text, &s->used, "stuck     %d in all; ", s->stuck);
    summary_places(s, "stuck in", s->stuck_at, s->stuck_places);
}

/* ---- The commands ---------------------------------------------------------------------------------- */

static int run_playtests(const PlaytestGame *g, const Choices *c)
{
    PlaytestSpec spec = playtest_spec(g, c->level != NULL ? c->level : g->levels[0].name, c->goal != NULL ? c->goal : g->goals[0].name,
                                      c->agent != NULL ? c->agent : (g->agent_count > 0 ? g->agents[0].name : "bot"), c->seed);
    spec.max_ticks = c->seconds * GAME_TICK_RATE;
    if (spec.level < 0 || spec.goal < 0 || !playtest_agent_known(g, spec.agent)) {
        fprintf(stderr, "playtest: no such %s (--playtest --list names them)\n", spec.level < 0 ? "level" : spec.goal < 0 ? "goal" : "agent");
        return EXIT_USAGE;
    }
    if (!SDL_CreateDirectory(c->out)) {
        fprintf(stderr, "playtest: the folder %s cannot be made (%s)\n", c->out, SDL_GetError());
        return EXIT_FILES;
    }
    const int limit = playtest_ticks(g, &spec);
    InputTick *buffer = SDL_calloc((size_t)SDL_max(limit, 1), sizeof *buffer);   /* the tapes' room, once for every seed */
    static PlaytestWatch watch;
    static Summary sum;
    SDL_zero(sum);
    (void)kv_appendf(sum.text, sizeof sum.text, &sum.used, "PLAYTEST  level %s, goal %s, agent %s, %d seed%s from %llu\n", g->levels[spec.level].name,
                     g->goals[spec.goal].name, spec.agent, c->seeds, c->seeds == 1 ? "" : "s", (unsigned long long)c->seed);
    Uint64 ticks = 0;
    const Uint64 began = SDL_GetTicksNS();   /* the speed, for the screen only: never in a file */
    int code = buffer != NULL ? EXIT_DONE : EXIT_FILES;
    for (int k = 0; k < c->seeds && code == EXIT_DONE; k++) {
        spec.seed = c->seed + (Uint64)k;
        char base[PATH_MAX_LEN], name[PLAYTEST_WORD * 2], path[PATH_MAX_LEN], dump[PATH_MAX_LEN];
        SDL_snprintf(name, sizeof name, "%s-%s-%llu", g->goals[spec.goal].name, spec.agent, (unsigned long long)spec.seed);
        SDL_snprintf(dump, sizeof dump, "%s/%s-end", c->out, name);
        spec.dump = c->dumps ? dump : NULL;   /* (the World's files, where the run ends) */
        InputTape tape;
        input_tape_init(&tape, buffer, limit, 1);
        const Uint64 print = playtest_run(g, &spec, &watch, &tape);
        SDL_snprintf(base, sizeof base, "%s/%s", c->out, name);
        SDL_snprintf(watch.report.tape, sizeof watch.report.tape, "%s.tape", name);
        SDL_snprintf(path, sizeof path, "%s.tape", base);
        if (!write_tape(path, &spec, g, &tape, print) || !write_reports(base, &watch.report)) code = EXIT_FILES;
        ticks += (Uint64)watch.report.ticks;
        summary_run(&sum, &watch.report);
    }
    SDL_free(buffer);
    summary_end(&sum);
    char path[PATH_MAX_LEN];
    SDL_snprintf(path, sizeof path, "%s/summary.txt", c->out);
    if (!kv_write_file(path, sum.text, sum.used)) code = EXIT_FILES;
    const double seconds = (double)(SDL_GetTicksNS() - began) / 1e9;
    printf("%s", sum.text);
    printf("speed     %llu ticks in %.2f s: %.0f ticks a second (%.0f times real time)\nfiles     %s/\n", (unsigned long long)ticks, seconds,
           seconds > 0.0 ? (double)ticks / seconds : 0.0, seconds > 0.0 ? (double)ticks / seconds / GAME_TICK_RATE : 0.0, c->out);
    if (code == EXIT_FILES) fprintf(stderr, "playtest: some files in %s could not be written\n", c->out);
    return code;
}

/* A person's run: the World from the tape's setup, every player's column played. */
static Uint64 replay_plain(const TapeFile *f)
{
    static World w;
    static Players p;
    GameSetup setup;
    tape_setup_to(&f->info, &setup);
    players_start(&p, f->info.players);
    for (int i = 0; i < p.count; i++) players_seat(&p, i, players_tape(&p, i, &f->tape));
    return players_play(&p, &w, &setup, f->tape.count);
}

static int run_replay(const PlaytestGame *g, const char *path)
{
    static TapeFile f;
    char why[256];
    if (!tape_load(path, &f, why, sizeof why)) {
        fprintf(stderr, "replay: %s%s\n", f.refused ? "refused: " : "", why);
        return f.refused ? EXIT_REFUSED : EXIT_FILES;
    }
    if (!tape_fits(&f.info, why, sizeof why)) {
        fprintf(stderr, "replay: refused: %s\n", why);
        tape_free(&f);
        return EXIT_REFUSED;
    }
    if (!f.info.faithful) printf("replay: the tape was not recorded faithfully (%s): it may end in another World\n", f.info.note);
    Uint64 print = 0;
    if (f.info.level[0] != '\0' && g != NULL) {
        static PlaytestWatch watch;
        static char text[REPORT_MAX];
        PlaytestSpec spec = playtest_spec(g, f.info.level, f.info.goal, f.info.agent, f.info.setup.seed);
        spec.replay = &f.tape;
        print = playtest_run(g, &spec, &watch, NULL);
        const char *slash = SDL_strrchr(path, '/');
        SDL_strlcpy(watch.report.tape, slash != NULL ? slash + 1 : path, sizeof watch.report.tape);
        if (playtest_report_text(&watch.report, text, sizeof text) > 0) printf("%s", text);
    } else if (f.info.level[0] != '\0') {
        fprintf(stderr, "replay: refused: the tape is a playtest of level %s, and this program offers no playtest\n", f.info.level);
        tape_free(&f);
        return EXIT_REFUSED;
    } else {
        print = replay_plain(&f);
    }
    const bool same = print == f.info.print;
    printf("replay    %d ticks, print %016llX; the tape's %016llX: %s\n", f.info.ticks, (unsigned long long)print,
           (unsigned long long)f.info.print, same ? "the same World" : "ANOTHER World");
    tape_free(&f);
    return same ? EXIT_DONE : EXIT_ANOTHER_WORLD;
}

int playtest_main(int argc, char **argv)
{
    Choices c;
    if (!parse(argc, argv, &c) || c.help) {
        print_usage();
        return c.help ? EXIT_DONE : EXIT_USAGE;
    }
    const PlaytestGame *g = the_game();
    if (c.replay != NULL) return run_replay(g, c.replay);
    if (g == NULL || g->level_count < 1 || g->goal_count < 1) {
        fprintf(stderr, "playtest: %s offers no playtest (no GAME_PLAYTEST hook in its game/game_info.h)\n", GAME_WINDOW_NAME);
        return EXIT_USAGE;
    }
    if (c.list) {
        print_list(g);
        return EXIT_DONE;
    }
    return run_playtests(g, &c);
}
