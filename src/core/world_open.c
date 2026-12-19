/* =============================================================================
 * core/world_open.c: dumps and "why" asked for from outside: a headless run,
 * a diff of two dumps, and the App's PERDIA_DUMP (see world_open.h)
 *
 * Compiled once for each game (it includes the game's World). A headless run
 * plays exactly as core/players.h's players_play: world_start, the start's
 * print, then for each tick players_tick, world_update and players_print;
 * the dumps are written between two ticks and read only.
 * ============================================================================= */

#include "core/world_open.h"

#include <stdio.h>   /* printf, fprintf: a headless run's words go to the terminal */
#include <SDL3/SDL.h>
#include "core/app.h"        /* PERDIA_DEV_SCENES: the builds that read PERDIA_DUMP */
#include "core/config.h"     /* GAME_TICK_DT */
#include "core/difficulty.h"
#include "core/dump.h"
#include "core/events.h"
#include "core/game_mode.h"
#include "core/players.h"
#include "core/why.h"
#include "game/game_info.h"  /* GAME_WORLD_DESC, GAME_DEMO_MODE: the game's, if it says */

enum { AT_MAX = 64, FILE_PATH_MAX = 1024 };

/* ---- The engine's events, described ------------------------------------------------ */

static const char *event_name(int value)
{
    return (value >= 0 && value < EVT_COUNT) ? event_type_name((EventType)value) : NULL;
}
static const DescNames EVENT_TYPES = { NULL, 0, event_name };
static const char *const EVENT_PLACE_NAMES[] = { "EVENT_PLACE_NONE", "EVENT_PLACE_SCREEN", "EVENT_PLACE_WORLD" };
_Static_assert(sizeof EVENT_PLACE_NAMES / sizeof EVENT_PLACE_NAMES[0] == EVENT_PLACE_WORLD + 1, "a name for every EventPlace");
static const DescNames EVENT_PLACES = DESC_NAMES(EVENT_PLACE_NAMES);

static const DescField GAME_EVENT_FIELDS[] = {
    DESC_ENUM(GameEvent, type, &EVENT_TYPES),
    DESC_FIELD(GameEvent, value),
    DESC_ENUM(GameEvent, place, &EVENT_PLACES),
    DESC_FIELD(GameEvent, screen_x),
    DESC_FIELD(GameEvent, at),
    DESC_FIELD(GameEvent, wave),
    DESC_FIELD(GameEvent, lives),
    DESC_FIELD(GameEvent, score),
    DESC_FIELD(GameEvent, difficulty),
    DESC_FIELD(GameEvent, mode),
    DESC_FIELD(GameEvent, flawless),
    DESC_FIELD(GameEvent, perfect),
    DESC_FIELD(GameEvent, cheated),
};
const DescType desc_game_event = DESC_TYPE(GameEvent, GAME_EVENT_FIELDS);

static const DescField EVENT_QUEUE_FIELDS[] = {
    DESC_STRUCTS_COUNTED(EventQueue, items, GameEvent, &desc_game_event, count),
    DESC_FIELD(EventQueue, count),
    DESC_FIELD(EventQueue, dropped),
};
const DescType desc_event_queue = DESC_TYPE(EventQueue, EVENT_QUEUE_FIELDS);

const DescType *world_open_desc(void)
{
#ifdef GAME_WORLD_DESC
    return GAME_WORLD_DESC;
#else
    return NULL;
#endif
}

/* ---- Writing the files ------------------------------------------------------------ */

/* What to dump, and when. */
typedef struct OpenAsk {
    const char *folder;        /* NULL: no files */
    Uint64      at[AT_MAX];    /* the ticks to dump at */
    int         at_count;
    DumpOptions dump;
} OpenAsk;

/* Reads "600,1200,..." into 'ask' (at most AT_MAX); false when a word is not a number above 0. */
static bool parse_ticks(OpenAsk *ask, const char *text)
{
    ask->at_count = 0;
    for (const char *at = text; at != NULL && *at != '\0';) {
        char *end = NULL;
        const long long t = SDL_strtoll(at, &end, 10);
        if (end == at || t <= 0) return false;
        if (ask->at_count < AT_MAX) ask->at[ask->at_count++] = (Uint64)t;
        at = (*end == ',') ? end + 1 : end;
        if (*end != ',' && *end != '\0') return false;
    }
    return ask->at_count > 0;
}

static bool asked_at(const OpenAsk *ask, Uint64 tick)
{
    for (int i = 0; i < ask->at_count; i++) {
        if (ask->at[i] == tick) return true;
    }
    return false;
}

/* One file written by 'fill' and closed; false when it could not be made or closed. */
static bool write_file(const char *folder, const char *name, const char *ext, Uint64 tick, void (*fill)(DumpOut out, const void *arg),
                       const void *arg)
{
    char path[FILE_PATH_MAX];
    SDL_snprintf(path, sizeof path, "%s/%s-%llu.%s", folder, name, (unsigned long long)tick, ext);
    SDL_IOStream *io = SDL_IOFromFile(path, "w");
    if (io == NULL) {
        SDL_Log("world_open: %s could not be written: %s", path, SDL_GetError());
        return false;
    }
    fill(dump_to_file(io), arg);
    return SDL_CloseIO(io);   /* false: the last bytes did not reach the disk */
}

/* What a file's 'fill' is handed. */
typedef struct DumpJob {
    const World       *w;
    Uint64             tick;
    const DumpOptions *dump;
} DumpJob;

static void fill_text(DumpOut out, const void *arg)
{
    const DumpJob *job = arg;
    dump_printf(out, "# %s: World at tick %llu (core/dump.h)\n", GAME_WINDOW_NAME, (unsigned long long)job->tick);
    if (job->dump->part != NULL && job->dump->part[0] != '\0') dump_printf(out, "# the part %s only\n", job->dump->part);
    if (dump_write(world_open_desc(), job->w, job->dump, DUMP_TEXT, out) == 0) dump_printf(out, "# nothing: the part names no field\n");
}

static void fill_json(DumpOut out, const void *arg)
{
    const DumpJob *job = arg;
    dump_printf(out, "{\"tick\": %llu, \"type\": \"%s\", \"fields\": ", (unsigned long long)job->tick, world_open_desc()->name);
    (void)dump_write(world_open_desc(), job->w, job->dump, DUMP_JSON, out);
    dump_printf(out, "}\n");
}

static void fill_why(DumpOut out, const void *arg)
{
    const WhyLog *log = arg;
    if (log == NULL) {
        dump_printf(out, "# no why log was attached\n");
        return;
    }
    dump_printf(out, "# decisions noted: %llu, the newest %zu kept, oldest first (core/why.h)\n", (unsigned long long)log->total, why_count(log));
    for (Uint64 age = why_count(log); age-- > 0;) {
        char line[512];
        why_text(why_at(log, age), line, sizeof line);
        dump_printf(out, "%s\n", line);
    }
}

/* The three files of one tick (see world_open.h). */
static bool write_tick(const OpenAsk *ask, const World *w, Uint64 tick, const WhyLog *log)
{
    const DumpJob job = { w, tick, &ask->dump };
    bool ok = write_file(ask->folder, "world", "txt", tick, fill_text, &job);
    ok = write_file(ask->folder, "world", "json", tick, fill_json, &job) && ok;
    return write_file(ask->folder, "why", "txt", tick, fill_why, log) && ok;
}

bool world_open_write(const char *folder, const World *w, Uint64 tick, const DumpOptions *o, const WhyLog *log)
{
    if (world_open_desc() == NULL || folder == NULL || !SDL_CreateDirectory(folder)) return false;
    OpenAsk ask;
    SDL_zero(ask);
    ask.folder = folder;
    if (o != NULL) ask.dump = *o;
    return write_tick(&ask, w, tick, log);
}

/* ---- The headless run ------------------------------------------------------------- */

/* The run's words (see world_open.h). */
typedef struct OpenArgs {
    OpenAsk     ask;
    int         ticks;
    Uint64      seed;
    const char *why_rule;
    int         why_who;
    Uint64      why_tick;
    const char *diff_a, *diff_b;
} OpenArgs;

static int usage(const char *word)
{
    if (word != NULL) fprintf(stderr, "Not understood: %s\n", word);
    fprintf(stderr, "%s, the World laid open (core/world_open.h):\n"
                    "  --dump DIR --at T1,T2  play headless; at those ticks write DIR/world-T.txt, .json and DIR/why-T.txt\n"
                    "  --ticks N --seed S --part PATH --all   how long, the seed, one part, everything\n"
                    "  --why RULE WHO TICK    print the newest decision of RULE (mind, path, reach, any) for WHO at or before TICK\n"
                    "  --diff A B             print the difference of two dumps (exit 1 when they differ)\n",
            GAME_WINDOW_NAME);
    return 2;
}

/* One word of the command line; false when it (or what follows it) is not understood. */
static bool parse_word(OpenArgs *a, int argc, char **argv, int *i)
{
    const char *w = argv[*i];
    const int left = argc - *i - 1;
    if (SDL_strcmp(w, "--dump") == 0 && left >= 1) a->ask.folder = argv[++*i];
    else if (SDL_strcmp(w, "--at") == 0 && left >= 1) return parse_ticks(&a->ask, argv[++*i]);
    else if (SDL_strcmp(w, "--ticks") == 0 && left >= 1) a->ticks = SDL_atoi(argv[++*i]);
    else if (SDL_strcmp(w, "--seed") == 0 && left >= 1) a->seed = (Uint64)SDL_strtoull(argv[++*i], NULL, 10);
    else if (SDL_strcmp(w, "--part") == 0 && left >= 1) a->ask.dump.part = argv[++*i];
    else if (SDL_strcmp(w, "--all") == 0) a->ask.dump.all = true;
    else if (SDL_strcmp(w, "--why") == 0 && left >= 3) {
        a->why_rule = argv[++*i];
        a->why_who = SDL_atoi(argv[++*i]);
        a->why_tick = (Uint64)SDL_strtoull(argv[++*i], NULL, 10);
    } else if (SDL_strcmp(w, "--diff") == 0 && left >= 2) {
        a->diff_a = argv[++*i];
        a->diff_b = argv[++*i];
    } else return false;
    return true;
}

/* Text to the terminal (a DumpOut's 'write'). */
static void stdout_write(void *user, const char *text, size_t len)
{
    (void)user;
    (void)fwrite(text, 1, len, stdout);
}

/* The difference of two dump files, printed: 0 the same values, 1 not, 3 unreadable. */
static int run_diff(const char *a_path, const char *b_path)
{
    char *a = SDL_LoadFile(a_path, NULL), *b = SDL_LoadFile(b_path, NULL);   /* OWNED: SDL_LoadFile ends each with a 0; freed below */
    int code = 3;
    if (a == NULL || b == NULL) {
        fprintf(stderr, "%s could not be read\n", a == NULL ? a_path : b_path);
    } else {
        const int differences = dump_diff(a, b, (DumpOut){ stdout_write, NULL });
        printf("# %d difference%s\n", differences, differences == 1 ? "" : "s");
        code = differences == 0 ? 0 : (differences > 0 ? 1 : 3);
    }
    SDL_free(a);
    SDL_free(b);
    return code;
}

/* The setup a headless run starts from: the attract mode's, with the seed asked for. */
static GameSetup headless_setup(Uint64 seed)
{
    GameSetup setup;
    SDL_zero(setup);   /* every field the game adds starts at 0, as a '{ ... }' initialiser would leave it */
#ifdef GAME_DEMO_MODE
    setup.mode = GAME_DEMO_MODE;
#else
    setup.mode = MODE_ENDLESS;
#endif
    setup.difficulty = DIFFICULTY_NORMAL;
    setup.seed = seed;
    setup.demo = true;
    return setup;
}

/* Plays the run (as players_play does) and writes the dumps asked for;
 * the run's fingerprint, or 0 when a file could not be written. */
static Uint64 play_headless(const OpenArgs *a, WhyLog *log)
{
    static World w;     /* static: a World can be megabytes */
    static Players p;
    players_start(&p, GAME_PLAYERS);
    for (int i = 0; i < p.count; i++) players_seat(&p, i, players_bot());
    const GameSetup setup = headless_setup(a->seed);
    why_reset(log);
    why_attach(log);
    why_clock(0);
    world_start(&w, &setup);
    Uint64 print = players_print(PLAYERS_PRINT_START, NULL, &w);
    bool ok = true;
    for (int t = 1; t <= a->ticks; t++) {
        const Input *in = players_tick(&p, NULL, &w);
        world_update(&w, in, p.count, GAME_TICK_DT);
        print = players_print(print, &p, &w);
        if (a->ask.folder != NULL && asked_at(&a->ask, p.tick)) ok = write_tick(&a->ask, &w, p.tick, log) && ok;
    }
    why_attach(NULL);
    return ok ? print : 0;
}

int world_open_main(int argc, char **argv)
{
    static OpenArgs a;   /* static: zeroed, and kept off the stack (its tick list) */
    a.seed = WORLD_OPEN_SEED;
    for (int i = 1; i < argc; i++) {
        if (!parse_word(&a, argc, argv, &i)) return usage(argv[i]);
    }
    if (a.diff_a != NULL) return run_diff(a.diff_a, a.diff_b);
    if (world_open_desc() == NULL && a.ask.folder != NULL) {
        fprintf(stderr, "%s does not describe its World (GAME_WORLD_DESC in game/game_info.h): nothing to dump\n", GAME_WINDOW_NAME);
        return 4;
    }
    for (int i = 0; i < a.ask.at_count; i++) a.ticks = SDL_max(a.ticks, (int)SDL_min(a.ask.at[i], (Uint64)SDL_MAX_SINT32));
    a.ticks = SDL_max(a.ticks, (int)SDL_min(a.why_tick, (Uint64)SDL_MAX_SINT32));
    if (a.ticks <= 0) return usage("no ticks to play (--at, --ticks or --why)");
    if (a.ask.at_count == 0) a.ask.at[a.ask.at_count++] = (Uint64)a.ticks;   /* no --at: the last tick */
    if (a.ask.folder != NULL && !SDL_CreateDirectory(a.ask.folder)) {
        fprintf(stderr, "%s could not be made: %s\n", a.ask.folder, SDL_GetError());
        return 3;
    }
    static WhyLog log;
    const Uint64 print = play_headless(&a, &log);
    if (print == 0 && a.ask.folder != NULL) return 3;
    printf("PRINT %016llx after %d ticks, seed %llu\n", (unsigned long long)print, a.ticks, (unsigned long long)a.seed);
    if (a.why_rule != NULL) {
        const WhyNote *n = why_find_named(&log, a.why_rule, a.why_who, a.why_tick);
        char line[512] = "no such decision is noted (or it was written over: the ring keeps the newest)";
        if (n != NULL) why_text(n, line, sizeof line);
        printf("WHY %s\n", line);
    }
    return 0;
}

/* ---- The App's way in ----------------------------------------------------------------- */

#ifdef PERDIA_DEV_SCENES
/* PERDIA_DUMP's settings, read at the first tick. */
typedef struct AppAsk {
    bool    read;      /* the environment was read */
    bool    on;        /* PERDIA_DUMP is set and its ticks are understood */
    OpenAsk ask;
    Uint64  last;      /* the last tick dumped (a tick handed twice, from the pause, is dumped once) */
    WhyLog  log;
} AppAsk;

static void app_ask_read(AppAsk *s)
{
    s->read = true;
    s->ask.folder = SDL_getenv("PERDIA_DUMP");   /* borrowed: owned by the environment */
    if (s->ask.folder == NULL) return;
    if (!parse_ticks(&s->ask, SDL_getenv("PERDIA_DUMP_AT"))) {
        SDL_Log("PERDIA_DUMP: PERDIA_DUMP_AT is not a list of ticks (600,1200): no dumps");
        return;
    }
    s->ask.dump.part = SDL_getenv("PERDIA_DUMP_PART");
    s->ask.dump.all = SDL_getenv("PERDIA_DUMP_ALL") != NULL;
    s->on = world_open_desc() != NULL && SDL_CreateDirectory(s->ask.folder);
    if (!s->on) SDL_Log("PERDIA_DUMP: no World description, or %s could not be made: no dumps", s->ask.folder);
    why_reset(&s->log);
    if (s->on) why_attach(&s->log);   /* kept attached for the rest of the run */
}
#endif

void world_open_tick(const World *w, Uint64 tick)
{
#ifdef PERDIA_DEV_SCENES
    static AppAsk s;   /* one App a process: its settings and its log (about 60 KB) */
    if (!s.read) app_ask_read(&s);
    if (!s.on || tick == s.last || !asked_at(&s.ask, tick)) return;
    s.last = tick;
    if (write_tick(&s.ask, w, tick, &s.log)) SDL_Log("PERDIA_DUMP: the World at tick %llu written to %s", (unsigned long long)tick, s.ask.folder);
#else
    (void)w;      /* a build without the dev scenes reads no environment: nothing to do */
    (void)tick;
#endif
}
