/* =============================================================================
 * tests/test_script.c: the scene script (systems/script.h), no window
 *
 * The parser, the runner and the game's verbs, played headless: a script
 * is parsed from a string, and a scene is played by handing the runner
 * made-up input (advance, a choice, "done") with a fixed dt, as a World
 * does each tick. Also the two pieces of systems/lineparse.h added for it
 * (a quoted text, and a '#' inside quotes kept as text).
 *
 * 'static Script': a Script is about 150 KB, too big to be comfortable on
 * the stack, so it lives in the program's static memory.
 * ============================================================================= */

#include <SDL3/SDL.h>
#include "systems/lineparse.h"
#include "systems/script.h"
#include "test_common.h"

static Script g_script;   /* the script every test parses into */

/* A run's flags: as many as a script can name. */
static int g_flags[SCRIPT_MAX_NAMES];

#define DT (1.0f / 60.0f)

/* The verbs of a story game (its walk, face, sound, bark, objective,
 * complete and journal, and its four goals). The enum is the array's
 * order: a command's 'verb' is one of these. */
enum { V_WALK, V_FACE, V_SOUND, V_BARK, V_OBJECTIVE, V_COMPLETE, V_JOURNAL, V_SCORE,
       V_TALK_TO, V_GO_TO, V_USE, V_EVENT, VERB_COUNT };
static const ScriptVerb VERBS[VERB_COUNT] = {
    [V_WALK] = { "walk", "actor mark", false },
    [V_FACE] = { "face", "actor actor", false },
    [V_SOUND] = { "sound", "event", false },
    [V_BARK] = { "bark", "actor text", false },
    [V_OBJECTIVE] = { "objective", "objective? text", false },
    [V_COMPLETE] = { "complete", "objective?", false },
    [V_JOURNAL] = { "journal", "text", false },
    [V_SCORE] = { "score", "number? event?", false },
    [V_TALK_TO] = { "talk_to", "actor", true },
    [V_GO_TO] = { "go_to", "mark", true },
    [V_USE] = { "use", "mark", true },
    [V_EVENT] = { "event", "event", true },
};

/* ---- Helpers ------------------------------------------------------------- */

/* Parses 'text' into g_script with the story verbs; prints the mistake if there is one. */
static bool parse(const char *text)
{
    ScriptError err;
    const bool ok = script_parse(&g_script, text, VERBS, VERB_COUNT, &err);
    if (!ok) fprintf(stderr, "  (parse: %s)\n", err.message);
    return ok;
}

/* The line a bad script's mistake is reported on, or 0 if it parsed. */
static int error_line(const char *text)
{
    ScriptError err;
    if (script_parse(&g_script, text, VERBS, VERB_COUNT, &err)) return 0;
    CHECK(err.message[0] != '\0');
    return err.line;
}

/* One update with the given input. */
static void step(ScriptRun *run, bool advance, int choice, bool done)
{
    const ScriptInput in = { .advance = advance, .choice = choice, .done = done };
    script_run_update(run, &g_script, g_flags, SCRIPT_MAX_NAMES, &in, DT);
}

/* Plays scene 'id' with every input given every tick (advance, 'choice',
 * done) until it finishes. Returns the updates it took, or -1 if it did
 * not finish in 'limit'. */
static int play(const char *id, int choice, int limit)
{
    ScriptRun run;
    script_run_start(&run, &g_script, script_find_scene(&g_script, id));
    for (int i = 1; i <= limit; i++) {
        step(&run, true, choice, true);
        if (script_run_finished(&run)) return i;
    }
    return -1;
}

/* The flag's value, by name (-1 if the script has no such flag). */
static int flag(const char *name)
{
    const int f = script_find_name(&g_script, SCRIPT_TABLE_FLAG, name);
    return f < 0 ? -1 : g_flags[f];
}

/* A name's number in the table called 'kind'. */
static int name_in(const char *kind, const char *name)
{
    return script_find_name(&g_script, script_table(&g_script, kind), name);
}

static bool same(const char *a, const char *b)
{
    return SDL_strcmp(a, b) == 0;
}

/* ---- systems/lineparse.h: quoted text ------------------------------------ */

static void test_lineparse_quoted(void)
{
    char error[96];
    LineParse lp;
    lineparse_init(&lp, error, sizeof error);
    const char *text = "say a \"Room #4, \\\"the\\\" \\\\ end\"  # a comment\nnext";
    char line[128];
    bool too_long = false;
    REQUIRE(lineparse_next_line(&lp, &text, line, sizeof line, &too_long));
    CHECK(same(line, "say a \"Room #4, \\\"the\\\" \\\\ end\"  "));   /* the '#' in quotes stays, the comment goes */
    char *rest = line;
    CHECK(same(lineparse_word(&rest), "say") && same(lineparse_word(&rest), "a"));
    CHECK(lineparse_peek(rest) == '"');
    CHECK(same(lineparse_quoted(&lp, &rest), "Room #4, \"the\" \\ end"));
    CHECK(lineparse_peek(rest) == '\0' && !lp.failed);

    char bad1[] = "no quote";
    rest = bad1;
    CHECK(lineparse_quoted(&lp, &rest) == NULL && lp.failed);
    lineparse_init(&lp, error, sizeof error);
    char bad2[] = "\"never closed";
    rest = bad2;
    CHECK(lineparse_quoted(&lp, &rest) == NULL && lp.failed);
    lineparse_init(&lp, error, sizeof error);
    char bad3[] = "\"bad \\n escape\"";
    rest = bad3;
    CHECK(lineparse_quoted(&lp, &rest) == NULL && lp.failed);
    CHECK(lineparse_peek(NULL) == '\0');
}

/* ---- Parsing ------------------------------------------------------------- */

static void test_parse_small(void)
{
    const char *text =
        "# a comment line\n"
        "scene 9.1 small   # a comment after a step\n"
        "say   hex  \"Hello, \\\"father\\\". # not a comment\"\n"
        "walk  hex  door wait\n"
        "\n"
        "  set  seen 3\n"
        "say \"Narration has no speaker.\"\n"
        "end\n";
    REQUIRE(parse(text));
    CHECK(g_script.scene_count == 1);
    CHECK(script_find_scene(&g_script, "9.1") == 0 && script_find_scene(&g_script, "small") == 0);
    CHECK(script_find_scene(&g_script, "nothing") == -1);
    CHECK(g_script.step_count == 5 && g_script.scenes[0].step_count == 5);
    CHECK(g_script.steps[0].op == SCRIPT_OP_SAY && g_script.steps[0].line == 3);
    CHECK(same(script_text(&g_script, g_script.steps[0].text), "Hello, \"father\". # not a comment"));
    CHECK(script_find_name(&g_script, SCRIPT_TABLE_ACTOR, "hex") == 0);
    CHECK(script_table(&g_script, "actor") == SCRIPT_TABLE_ACTOR && script_table(&g_script, "flag") == SCRIPT_TABLE_FLAG);
    CHECK(script_table(&g_script, "mark") >= 2 && name_in("mark", "door") == 0);
    CHECK(same(script_name(&g_script, SCRIPT_TABLE_FLAG, 0), "seen"));
    const ScriptStep *walk = &g_script.steps[1];
    CHECK(walk->op == SCRIPT_OP_ACTION && walk->value == 1 && walk->cmd.verb == V_WALK && walk->cmd.arg_count == 2);
    CHECK(same(script_arg_name(&g_script, &walk->cmd, 0), "hex") && same(script_arg_name(&g_script, &walk->cmd, 1), "door"));
    CHECK(g_script.steps[2].op == SCRIPT_OP_SET && g_script.steps[2].value == 3);
    CHECK(g_script.steps[3].op == SCRIPT_OP_SAY && g_script.steps[3].who == -1);
    CHECK(g_script.steps[4].op == SCRIPT_OP_END);
}

static void test_bad_lines(void)
{
    static const struct { const char *text; int line; } BAD[] = {
        { "scene a\nsay hex hello\nend\n", 2 },                        /* no quotes */
        { "scene a\nsay hex \"no end\nend\n", 2 },                     /* no closing quote */
        { "scene a\nsay hex \"\"\nend\n", 2 },                         /* empty line */
        { "scene a\nsay hex \"x\" extra\nend\n", 2 },
        { "scene a\njump hex\nend\n", 2 },                             /* not a step or verb */
        { "say hex \"x\"\n", 1 },                                      /* before a scene */
        { "scene a\nopt \"x\"\nend\n", 2 },                            /* opt without choose */
        { "scene a\nchoose hex\nend\n", 3 },                           /* choose with no opt */
        { "scene a\nchoose hex\nopt \"x\" sett f\nend\n", 3 },
        { "scene a\nwait soon\nend\n", 2 },
        { "scene a\nwait -1\nend\n", 2 },
        { "scene a\nset f 1x\nend\n", 2 },
        { "scene a\nadd\nend\n", 2 },
        { "scene a\nif f >> 2\nendif\nend\n", 2 },
        { "scene a\nelse\nend\n", 2 },
        { "scene a\nendif\nend\n", 2 },
        { "scene a\nif f\nelse\nelse\nendif\nend\n", 4 },
        { "scene a\nif f\nsay hex \"x\"\nend\n", 4 },                  /* if never closed */
        { "scene a\ngoal fly hex\nend\n", 2 },                         /* not a goal verb */
        { "scene a\ngoal walk hex door\nend\n", 2 },                   /* an action, not a goal */
        { "scene a\ntalk_to hex\nend\n", 2 },                          /* a goal without 'goal' */
        { "scene a\ngoal talk_to\nend\n", 2 },
        { "scene a\ngoal talk_to hex wait\nend\n", 2 },                /* a goal always waits */
        { "scene a\nwalk hex\nend\n", 2 },
        { "scene a\nwalk hex wait\nend\n", 2 },
        { "scene a\nwalk hex door run\nend\n", 2 },
        { "scene a\nbark hex\nend\n", 2 },
        { "scene a\nbark \"no actor\"\nend\n", 2 },
        { "scene a\nsay hex \"x\"\nscene b\nend\n", 3 },               /* scene a has no end */
        { "scene a\nend\nscene a\nend\n", 3 },                         /* named twice */
        { "scene a\nsay he\"x \"y\"\nend\n", 2 },
        { "scene a\nsay hex \"bad \\n escape\"\nend\n", 2 },
        { "scene a\ngoto nowhere\nend\n", 2 },                         /* no such label */
        { "scene a\nlabel x\nlabel x\nend\n", 3 },                     /* a label twice */
        { "scene a\nlabel top\nend\nscene b\ngoto top\nend\n", 5 },    /* labels belong to their scene */
        { "scene a\nend\nlabel late\n", 3 },                           /* a label after the last end */
        { "", 1 },                                                     /* no scene at all */
        { "# only a comment\n", 1 },
        { "scene a\n", 1 },                                            /* no end */
    };
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        const int line = error_line(BAD[i].text);
        if (line != BAD[i].line) fprintf(stderr, "  bad script %zu: line %d, expected %d\n", i, line, BAD[i].line);
        CHECK(line == BAD[i].line);
    }
    /* "score x1" parses: an optional number left out, then the event x1. */
    CHECK(parse("scene a\nscore x1\nscore 5\nscore\nscore 5 x1\nend\n"));

    /* A name too long, a line too long. */
    char text[SCRIPT_MAX_LINE * 2];
    (void)SDL_snprintf(text, sizeof text, "scene a\nsay %040d \"x\"\nend\n", 0);
    CHECK(error_line(text) == 2);
    SDL_memset(text, 'x', sizeof text);
    SDL_memcpy(text, "scene a\nsay hex \"", 17);
    text[sizeof text - 1] = '\0';
    CHECK(error_line(text) == 2);

    /* The message says the line and why, ready to show. */
    ScriptError err;
    CHECK(!script_parse(&g_script, "scene a\nopt \"x\"\nend\n", VERBS, VERB_COUNT, &err));
    CHECK(err.line == 2 && SDL_strstr(err.message, "line 2: ") == err.message && SDL_strstr(err.message, "choose") != NULL);
    CHECK(!script_parse(&g_script, NULL, NULL, 0, NULL));   /* no text, no error struct: no crash */
}

/* The game's verb list is checked before the text: its mistakes have line 0. */
static void test_bad_verbs(void)
{
    static const ScriptVerb BUILT[] = { { "say", "", false } };
    static const ScriptVerb TWICE[] = { { "go", "", false }, { "go", "mark", false } };
    static const ScriptVerb BAD_WORD[] = { { "two words", "", false } };
    static const ScriptVerb BAD_KIND[] = { { "go", "mark \"x\"", false } };
    static const ScriptVerb TOO_MANY[] = { { "go", "a b c d e", false } };
    static const ScriptVerb TABLES[] = { { "go", "t1 t2 t3 t4", false }, { "do", "t5 t6 t7", false } };
    const struct { const ScriptVerb *verbs; int count; } BAD[] = {
        { BUILT, 1 }, { TWICE, 2 }, { BAD_WORD, 1 }, { BAD_KIND, 1 }, { TOO_MANY, 1 }, { TABLES, 2 }, { NULL, 3 },
        { BUILT, SCRIPT_MAX_VERBS + 1 },
    };
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        ScriptError err;
        const bool ok = script_parse(&g_script, "scene a\nend\n", BAD[i].verbs, BAD[i].count, &err);
        CHECK(!ok && err.line == 0 && err.message[0] != '\0');
        if (ok) fprintf(stderr, "  bad verb list %zu parsed\n", i);
    }
    /* Six tables of the game's own fit (eight with actor and flag). */
    static const ScriptVerb SIX[] = { { "go", "t1 t2 t3 t4", false }, { "do", "t5 t6 t1", false } };
    CHECK(script_parse(&g_script, "scene a\ngo a b c d\ndo e f g\nend\n", SIX, 2, NULL));
    CHECK(g_script.table_count == SCRIPT_MAX_TABLES);
    /* No verbs at all: only the engine's steps. */
    CHECK(script_parse(&g_script, "scene a\nsay x \"y\"\nend\n", NULL, 0, NULL));
}

/* The next number below 'below' of a fixed sequence (a linear congruential
 * generator): the same "random" scripts on every run and every computer. */
static unsigned int fuzz_next(unsigned int *seed, unsigned int below)
{
    *seed = *seed * 1103515245u + 12345u;
    return (*seed >> 16) % below;
}

/* Appends 'piece' to 'text' ('size' bytes, '\0'-ended) if it fits whole. */
static void fuzz_append(char *text, size_t size, const char *piece)
{
    const size_t used = SDL_strlen(text), len = SDL_strlen(piece);
    if (used + len + 1 <= size) SDL_memcpy(text + used, piece, len + 1);   /* + 1: the '\0' too */
}

/* Scripts put together from whole LINES and whole WORDS by a fixed
 * sequence: bad input of every kind must give an error or a Script, never
 * a crash. (Single random bytes almost never spell "scene", so they would
 * only ever test the first word.) Most lines are sound on their own, so a
 * good share of the scripts parse and are then played; the rest fail on
 * some later line: an 'if' never closed, a label twice, a stray word. Both
 * are counted, so the test fails if it stops reaching either. */
static void test_garbage_never_crashes(void)
{
    static const char *const LINES[] = {
        "say a \"one\"\n", "say \"two\"\n", "set f 1\n", "set g 7\n", "wait 0.1\n", "checkpoint\n",
        "walk a door\n", "walk b door wait\n", "face a b\n", "sound bell\n", "bark a \"hey\"\n",
        "objective \"find it\"\n", "complete\n", "journal \"a note\"\n", "score 5 x1\n",
        "goal talk_to a\n", "goal go_to door\n", "# a comment\n", "\n",
        "if f\n", "if f >= 3\n", "else\n", "endif\n", "label top\n", "goto top\n",
        "choose a\n", "opt \"yes\" set f 2\n", "opt \"no\"\n", "end\n", "scene b\n",
    };
    static const char *const WORDS[] = {
        "scene", "say", "choose", "opt", "if", "else", "endif", "end", "goal", "set", "label", "goto", "walk",
        "bark", "wait", "a", "f", "top", "door", "\"", "\"x\"", "\\", "#", "=", "<", ">=", "!", "0", "-1", "9999999999",
        "\t", "\r", "\x01", "\n",
    };
    unsigned int seed = 12345u;
    int parsed = 0, failed_late = 0;
    char text[1024];
    for (int round = 0; round < 2000; round++) {
        text[0] = '\0';
        if (fuzz_next(&seed, 8) != 0) fuzz_append(text, sizeof text, "scene a\n");   /* most start as a script must */
        const int pieces = (int)fuzz_next(&seed, 12);
        for (int i = 0; i < pieces; i++) {
            if (fuzz_next(&seed, 10) != 0) {
                fuzz_append(text, sizeof text, LINES[fuzz_next(&seed, SDL_arraysize(LINES))]);
            } else {   /* now and then a word on its own, with a space or a new line after it */
                fuzz_append(text, sizeof text, WORDS[fuzz_next(&seed, SDL_arraysize(WORDS))]);
                fuzz_append(text, sizeof text, fuzz_next(&seed, 2) != 0 ? " " : "\n");
            }
        }
        if (fuzz_next(&seed, 4) != 0) fuzz_append(text, sizeof text, "end\n");
        ScriptError err;
        if (!script_parse(&g_script, text, VERBS, VERB_COUNT, &err)) {
            CHECK(err.line >= 1);
            if (err.line > 1) failed_late++;
        } else {
            /* It parsed: playing every scene must not crash either. */
            parsed++;
            for (int sc = 0; sc < g_script.scene_count; sc++) (void)play(g_script.scenes[sc].id, 0, 50);
        }
    }
    /* The sequence is fixed, so these counts are the same every run; the
     * bounds only say "a real share of each". */
    if (parsed < 100 || failed_late < 100) fprintf(stderr, "  fuzz: %d parsed, %d failed past line 1\n", parsed, failed_late);
    CHECK(parsed >= 100);
    CHECK(failed_late >= 100);
}

/* ---- Running ------------------------------------------------------------- */

static void test_scene_runs(void)
{
    REQUIRE(parse("scene s\n"
                  "checkpoint\n"
                  "say a \"one\"\n"
                  "face a b\n"
                  "sound bell\n"
                  "say b \"two\"\n"
                  "end\n"));
    ScriptRun run;
    script_run_start(&run, &g_script, 0);
    CHECK(run.state == SCRIPT_STATE_RUNNING);

    step(&run, false, -1, false);
    CHECK(run.state == SCRIPT_STATE_SAYING && run.line == 3);
    CHECK(same(script_run_text(&run, &g_script), "one") && same(script_run_speaker(&run, &g_script), "a"));
    CHECK(run.cmd_count == 1 && run.cmds[0].verb == SCRIPT_VERB_CHECKPOINT && run.cmds[0].line == 2);

    /* No advance: the line stays. */
    for (int i = 0; i < 100; i++) step(&run, false, -1, true);
    CHECK(run.state == SCRIPT_STATE_SAYING && same(script_run_text(&run, &g_script), "one"));
    CHECK(run.cmd_count == 0);

    step(&run, true, -1, false);
    CHECK(same(script_run_text(&run, &g_script), "two"));
    REQUIRE(run.cmd_count == 2);
    CHECK(run.cmds[0].verb == V_FACE);
    CHECK(script_arg_value(&run.cmds[0], 0, -1) == script_find_name(&g_script, SCRIPT_TABLE_ACTOR, "a"));
    CHECK(script_arg_value(&run.cmds[0], 1, -1) == script_find_name(&g_script, SCRIPT_TABLE_ACTOR, "b"));
    CHECK(run.cmds[1].verb == V_SOUND && same(script_arg_name(&g_script, &run.cmds[1], 0), "bell"));
    CHECK(run.cmds[1].args[0].table == script_table(&g_script, "event"));

    step(&run, true, -1, false);
    CHECK(script_run_finished(&run));
    CHECK(same(script_run_text(&run, &g_script), "") && same(script_run_speaker(&run, &g_script), ""));
    step(&run, true, -1, false);   /* a finished run stays finished */
    CHECK(script_run_finished(&run) && run.cmd_count == 0);

    /* A bad scene number leaves the run idle; updating it does nothing. */
    script_run_start(&run, &g_script, 7);
    step(&run, true, 0, true);
    CHECK(run.state == SCRIPT_STATE_IDLE);
    script_run_update(&run, &g_script, NULL, 0, NULL, DT);   /* no flags, no input: no crash */
}

static void test_choice_sets_flag(void)
{
    REQUIRE(parse("scene s\n"
                  "choose a\n"
                  "  opt \"harsh\" set harsh\n"
                  "  opt \"kind\"  set kind 5\n"
                  "  opt \"say nothing\"\n"
                  "say b \"after\"\n"
                  "end\n"));
    for (int pick = 0; pick < 3; pick++) {
        SDL_memset(g_flags, 0, sizeof g_flags);
        ScriptRun run;
        script_run_start(&run, &g_script, 0);
        step(&run, false, -1, false);
        REQUIRE(run.state == SCRIPT_STATE_CHOOSING);
        CHECK(run.option_count == 3 && same(script_run_speaker(&run, &g_script), "a"));
        CHECK(same(script_run_option(&run, &g_script, 1), "kind"));
        CHECK(same(script_run_option(&run, &g_script, 3), ""));
        step(&run, true, 7, true);   /* out of range: ignored */
        CHECK(run.state == SCRIPT_STATE_CHOOSING);

        step(&run, false, pick, false);
        CHECK(run.chosen == pick);
        /* The chosen line is not said again: the scene goes straight on to its next line. */
        CHECK(run.state == SCRIPT_STATE_SAYING && same(script_run_text(&run, &g_script), "after"));
        CHECK(flag("harsh") == (pick == 0 ? 1 : 0));
        CHECK(flag("kind") == (pick == 1 ? 5 : 0));
        step(&run, true, -1, false);
        CHECK(script_run_finished(&run));
    }
}

/* Sets the flag called 'name' to 'value'. False (and a FAIL line) if the
 * script has no such flag: script_find_name gives -1 then, which must
 * never be used as an index. */
static bool set_flag(const char *name, int value)
{
    const int f = script_find_name(&g_script, SCRIPT_TABLE_FLAG, name);
    CHECK(f >= 0);
    if (f < 0) return false;
    g_flags[f] = value;
    return true;
}

/* The line said after the flag is set to 'value'. */
static const char *branch_line(int value)
{
    SDL_memset(g_flags, 0, sizeof g_flags);
    if (!set_flag("f", value)) return "(no flag)";
    ScriptRun run;
    script_run_start(&run, &g_script, 0);
    step(&run, false, -1, false);
    return run.state == SCRIPT_STATE_SAYING ? script_run_text(&run, &g_script) : "(none)";
}

static void test_if_else(void)
{
    REQUIRE(parse("scene s\n"
                  "if f\n"
                  "  if f >= 3\n"
                  "    say a \"high\"\n"
                  "  else\n"
                  "    say a \"some\"\n"
                  "  endif\n"
                  "else\n"
                  "  say a \"none\"\n"
                  "endif\n"
                  "if not f\n"
                  "  say a \"really none\"\n"
                  "endif\n"
                  "if f = 2\n"
                  "  say a \"two\"\n"
                  "endif\n"
                  "end\n"));
    CHECK(same(branch_line(0), "none"));
    CHECK(same(branch_line(1), "some"));
    CHECK(same(branch_line(5), "high"));

    /* Each value through to the end: the lines that follow. */
    SDL_memset(g_flags, 0, sizeof g_flags);
    CHECK(play("s", -1, 10) == 3);   /* "none", "really none", end */
    REQUIRE(set_flag("f", 2));
    CHECK(play("s", -1, 10) == 3);   /* "some", "two", end */
    REQUIRE(set_flag("f", 3));
    CHECK(play("s", -1, 10) == 2);   /* "high", end */
}

static void test_goals_and_waits(void)
{
    REQUIRE(parse("scene s\n"
                  "goal talk_to b\n"
                  "wait 0.5\n"
                  "walk a hall wait\n"
                  "walk b door\n"
                  "goal event lesson_round\n"
                  "end\n"));
    ScriptRun run;
    script_run_start(&run, &g_script, 0);
    step(&run, false, -1, false);
    CHECK(run.state == SCRIPT_STATE_GOAL && run.cmd_count == 0);
    CHECK(run.waiting.verb == V_TALK_TO && same(script_arg_name(&g_script, &run.waiting, 0), "b"));
    for (int i = 0; i < 300; i++) step(&run, true, 0, false);   /* advance does not reach a goal */
    CHECK(run.state == SCRIPT_STATE_GOAL);

    step(&run, false, -1, true);
    CHECK(run.state == SCRIPT_STATE_WAITING && run.waiting.verb == -1);
    int ticks = 0;
    while (run.state == SCRIPT_STATE_WAITING && ticks < 1000) {
        step(&run, false, -1, false);
        ticks++;
    }
    CHECK(ticks == 30 || ticks == 31);   /* 0.5 s at 60 ticks a second (float rounding) */
    CHECK(run.state == SCRIPT_STATE_ACTION);
    CHECK(run.cmd_count == 1 && run.cmds[0].verb == V_WALK && run.waiting.verb == V_WALK);
    CHECK(script_arg_value(&run.waiting, 1, -1) == name_in("mark", "hall"));

    step(&run, false, -1, true);   /* arrived: the next walk does not wait */
    CHECK(run.state == SCRIPT_STATE_GOAL && run.waiting.verb == V_EVENT);
    CHECK(run.cmd_count == 1 && script_arg_value(&run.cmds[0], 1, -1) == name_in("mark", "door"));
    step(&run, false, -1, true);
    CHECK(script_run_finished(&run));

    /* A wait of 0 seconds goes straight on. */
    REQUIRE(parse("scene s\nwait 0\nsay a \"x\"\nend\n"));
    script_run_start(&run, &g_script, 0);
    step(&run, false, -1, false);
    CHECK(run.state == SCRIPT_STATE_SAYING);
}

/* More commands than one update holds: the rest come on the next update. */
static void test_many_commands(void)
{
    char text[2048] = "scene s\n";
    for (int i = 0; i < SCRIPT_MAX_CMDS + 4; i++) SDL_strlcat(text, "sound bell\n", sizeof text);
    SDL_strlcat(text, "end\n", sizeof text);
    REQUIRE(parse(text));
    ScriptRun run;
    script_run_start(&run, &g_script, 0);
    step(&run, false, -1, false);
    CHECK(run.cmd_count == SCRIPT_MAX_CMDS && !script_run_finished(&run));
    step(&run, false, -1, false);
    CHECK(run.cmd_count == 4 && script_run_finished(&run));
}

/* Optional arguments are filled by what the next word looks like; the
 * left-out ones read as NONE. A story game's guidance verbs, as verbs. */
static void test_optional_args(void)
{
    REQUIRE(parse("scene s\n"
                  "objective \"Go to the hall\"\n"
                  "objective sword \"Find the sword\"   # an optional one\n"
                  "journal \"It began at home.\"\n"
                  "bark son_1 \"I got you!\"\n"
                  "complete\n"
                  "complete sword\n"
                  "score 50 bell\n"
                  "score bell\n"
                  "end\n"));
    ScriptRun run;
    script_run_start(&run, &g_script, 0);
    step(&run, false, -1, false);
    CHECK(script_run_finished(&run));
    REQUIRE(run.cmd_count == 8);
    const ScriptCmd *c = run.cmds;
    CHECK(c[0].verb == V_OBJECTIVE && !script_arg_given(&c[0], 0) && same(script_arg_text(&g_script, &c[0], 1), "Go to the hall"));
    CHECK(script_arg_value(&c[0], 0, -1) == -1 && c[0].args[0].type == SCRIPT_ARG_NONE);
    CHECK(same(script_arg_name(&g_script, &c[1], 0), "sword") && same(script_arg_text(&g_script, &c[1], 1), "Find the sword"));
    CHECK(c[1].args[0].table == script_table(&g_script, "objective") && name_in("mark", "sword") == -1);
    CHECK(c[2].verb == V_JOURNAL && same(script_arg_text(&g_script, &c[2], 0), "It began at home."));
    CHECK(c[3].verb == V_BARK && same(script_arg_name(&g_script, &c[3], 0), "son_1"));
    CHECK(c[4].verb == V_COMPLETE && !script_arg_given(&c[4], 0) && script_arg_given(&c[5], 0));
    CHECK(script_arg_value(&c[6], 0, 0) == 50 && same(script_arg_name(&g_script, &c[6], 1), "bell"));
    CHECK(!script_arg_given(&c[7], 0) && same(script_arg_name(&g_script, &c[7], 1), "bell"));
    /* Asking past the shape, or for the wrong kind, gives nothing. */
    CHECK(!script_arg_given(&c[7], 2) && !script_arg_given(&c[7], -1) && same(script_arg_text(&g_script, &c[7], 1), ""));
    CHECK(c[6].line == 8);
}

/* Labels and goto: forward and back, a counter, and a loop that never
 * waits still ends each update. */
static void test_labels_and_loops(void)
{
    REQUIRE(parse("scene s\n"
                  "label top\n"
                  "add laps\n"
                  "if laps < 3\n"
                  "  say a \"again\"\n"
                  "  goto top\n"
                  "endif\n"
                  "goto out\n"
                  "say a \"never said\"\n"
                  "label out\n"
                  "add laps 10\n"
                  "end\n"));
    SDL_memset(g_flags, 0, sizeof g_flags);
    ScriptRun run;
    script_run_start(&run, &g_script, 0);
    int said = 0;
    for (int i = 0; i < 20 && !script_run_finished(&run); i++) {
        step(&run, true, -1, false);
        if (run.state == SCRIPT_STATE_SAYING) {
            CHECK(same(script_run_text(&run, &g_script), "again"));
            said++;
        }
    }
    CHECK(script_run_finished(&run) && said == 2 && flag("laps") == 13);

    /* A loop with nothing that waits: each update runs SCRIPT_RUN_BUDGET steps. */
    REQUIRE(parse("scene s\nlabel spin\nadd n\ngoto spin\nend\n"));
    SDL_memset(g_flags, 0, sizeof g_flags);
    script_run_start(&run, &g_script, 0);
    step(&run, false, -1, false);
    CHECK(run.state == SCRIPT_STATE_RUNNING && flag("n") == SCRIPT_RUN_BUDGET / 2);
    step(&run, false, -1, false);
    CHECK(flag("n") == SCRIPT_RUN_BUDGET);

    /* An 'end' inside an if ends early; a step after it is reached by a goto. */
    REQUIRE(parse("scene s\ngoto later\nend\nlabel later\nsay a \"late\"\nend\n"));
    script_run_start(&run, &g_script, 0);
    step(&run, false, -1, false);
    CHECK(same(script_run_text(&run, &g_script), "late"));
}

/* Several scenes in one file; a run copied is a checkpoint. */
static void test_scenes_and_copies(void)
{
    REQUIRE(parse("scene one first\nsay a \"1\"\nend\n"
                  "scene two\nsay a \"2a\"\nsay a \"2b\"\nend\n"));
    CHECK(g_script.scene_count == 2 && script_find_scene(&g_script, "first") == 0 && script_find_scene(&g_script, "two") == 1);
    CHECK(same(g_script.scenes[1].title, "") && g_script.scenes[1].first_step == 2);
    ScriptRun run;
    script_run_start(&run, &g_script, 1);
    step(&run, false, -1, false);
    const ScriptRun saved = run;   /* plain data: the copy is the scene's progress */
    step(&run, true, -1, false);
    CHECK(same(script_run_text(&run, &g_script), "2b"));
    run = saved;
    CHECK(same(script_run_text(&run, &g_script), "2a"));
    CHECK(play("first", 0, 10) == 2 && play("two", 0, 10) == 3);
}

int main(void)
{
    test_lineparse_quoted();
    test_parse_small();
    test_bad_lines();
    test_bad_verbs();
    test_garbage_never_crashes();
    test_scene_runs();
    test_choice_sets_flag();
    test_if_else();
    test_goals_and_waits();
    test_many_commands();
    test_optional_args();
    test_labels_and_loops();
    test_scenes_and_copies();
    return test_finish();
}
