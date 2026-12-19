/* =============================================================================
 * tests/test_front.c: the title's menu table and its routes (ui/front_menu.h)
 *
 * Headless: no window, no App. Checks the table (adding, cutting long
 * words, a full menu, finding a row), every route of the engine's actions
 * with and without each flag, a game's answers held to the flags, and, for
 * the game this test is built with, the rows and flags its title will
 * have (core/app_front.c): a game naming no front-end hook gets exactly
 * the arcade rows the title has always had.
 *
 * Names carry an fr_ prefix: this test is built with every game, and
 * test_common.h brings in that game's own headers.
 * ============================================================================= */

#include "test_common.h"

#include "core/app.h"          /* app_front_flags, app_front_menu */
#include "core/project.h"      /* project_is_world: a world's front end */
#include "core/words.h"        /* GAME_WORD_ENTER */
#include "game/ship.h"         /* SHIP_COUNT: a world with one craft has no launch screen */
#include "game/game_info.h"    /* which front-end hooks this game names */
#include "ui/front_menu.h"

/* A story game's actions, as a game would number its own. */
enum { FR_NEW = FRONT_ACTION_GAME, FR_CONTINUE, FR_LOAD };

static void test_table(void)
{
    FrontMenu m;
    front_menu_clear(&m);
    CHECK(m.count == 0);
    CHECK(front_menu_action(&m, 0) == -1);
    CHECK(front_menu_add(&m, "NEW GAME", NULL, FR_NEW));
    CHECK(front_menu_add(&m, "CONTINUE", "SCENE 1.3", FR_CONTINUE));
    CHECK(m.count == 2);
    CHECK(strcmp(m.items[0].words, "NEW GAME") == 0 && m.items[0].value[0] == '\0');
    CHECK(strcmp(m.items[1].value, "SCENE 1.3") == 0);
    CHECK(front_menu_action(&m, 1) == FR_CONTINUE);
    CHECK(front_menu_action(&m, 2) == -1 && front_menu_action(&m, -1) == -1);
    CHECK(front_menu_find(&m, FR_CONTINUE) == 1);
    CHECK(front_menu_find(&m, FRONT_ACTION_QUIT) == -1);

    /* Words longer than the row holds are cut, and still end in '\0'. */
    char long_words[FRONT_WORDS_LEN * 2];
    memset(long_words, 'A', sizeof long_words - 1);
    long_words[sizeof long_words - 1] = '\0';
    CHECK(front_menu_add(&m, long_words, long_words, FR_LOAD));
    CHECK(strlen(m.items[2].words) == FRONT_WORDS_LEN - 1);
    CHECK(strlen(m.items[2].value) == FRONT_VALUE_LEN - 1);

    /* A full menu refuses more, and keeps what it has. */
    while (m.count < FRONT_MENU_MAX) CHECK(front_menu_add(&m, "MORE", NULL, FR_LOAD));
    CHECK(!front_menu_add(&m, "ONE TOO MANY", NULL, FR_NEW));
    CHECK(m.count == FRONT_MENU_MAX);
}

static void test_insert(void)
{
    FrontMenu m;
    front_menu_clear(&m);
    CHECK(front_menu_insert(&m, 5, "B", NULL, 2));    /* past the end: clamped, the only row */
    CHECK(front_menu_insert(&m, 0, "A", "v", 1));     /* at the top */
    CHECK(front_menu_insert(&m, -3, "Z", NULL, 0));   /* below 0: clamped to the top */
    CHECK(front_menu_insert(&m, 2, "C", NULL, 3));    /* between rows */
    CHECK(m.count == 4);
    CHECK(strcmp(m.items[0].words, "Z") == 0 && strcmp(m.items[1].words, "A") == 0);
    CHECK(strcmp(m.items[2].words, "C") == 0 && strcmp(m.items[3].words, "B") == 0);
    CHECK(strcmp(m.items[1].value, "v") == 0 && front_menu_action(&m, 3) == 2);
    while (m.count < FRONT_MENU_MAX) CHECK(front_menu_insert(&m, 0, "MORE", NULL, 9));
    CHECK(!front_menu_insert(&m, 0, "ONE TOO MANY", NULL, 9) && m.count == FRONT_MENU_MAX);
    CHECK(strcmp(m.items[0].words, "MORE") == 0);
}

static void test_default_rows(void)
{
    FrontMenu m;
    front_menu_default(&m, NULL);
    static const int ARCADE[] = { FRONT_ACTION_PLAY, FRONT_ACTION_HOWTO, FRONT_ACTION_SCORES,
                                  FRONT_ACTION_ACHIEVEMENTS, FRONT_ACTION_SETTINGS, FRONT_ACTION_QUIT };
    static const char *const WORDS[] = { "PLAY", "HOW TO PLAY", "HIGH SCORES", "ACHIEVEMENTS", "SETTINGS", "QUIT" };
    enum { N = sizeof ARCADE / sizeof ARCADE[0] };
    REQUIRE(m.count == N);
    for (int i = 0; i < N; i++) {
        CHECK(m.items[i].action == ARCADE[i]);
        CHECK(strcmp(m.items[i].words, WORDS[i]) == 0);
        CHECK(m.items[i].value[0] == '\0');
    }
    const FrontFlags no_scores = { .no_scores = true };
    front_menu_default(&m, &no_scores);
    CHECK(m.count == N - 1);
    CHECK(front_menu_find(&m, FRONT_ACTION_SCORES) == -1);
    CHECK(front_menu_find(&m, FRONT_ACTION_QUIT) == N - 2);

    /* A world's rows (core/project.h): ENTER goes in, no HIGH SCORES, no ACHIEVEMENTS. */
    const FrontFlags world = { .world = true, .no_scores = true, .no_demo = true, .no_achievements = true };
    front_menu_default(&m, &world);
    CHECK(m.count == N - 2 && strcmp(m.items[0].words, GAME_WORD_ENTER) == 0 && m.items[0].action == FRONT_ACTION_PLAY);
    CHECK(front_menu_find(&m, FRONT_ACTION_SCORES) == -1 && front_menu_find(&m, FRONT_ACTION_ACHIEVEMENTS) == -1);
    CHECK(front_menu_find(&m, FRONT_ACTION_SETTINGS) >= 0 && front_menu_find(&m, FRONT_ACTION_QUIT) == m.count - 1);
    CHECK(front_route(FRONT_ACTION_ACHIEVEMENTS, &world, FRONT_ROUTE_NONE) == FRONT_ROUTE_NONE);
    CHECK(front_route(FRONT_ACTION_SCORES, &world, FRONT_ROUTE_NONE) == FRONT_ROUTE_NONE);
    CHECK(front_route(FRONT_ACTION_PLAY, &world, FRONT_ROUTE_NONE) == FRONT_ROUTE_LAUNCH);   /* a craft to choose: the launch screen */
}

static void test_engine_routes(void)
{
    const FrontFlags none = { 0 };
    CHECK(front_route(FRONT_ACTION_PLAY, NULL, FRONT_ROUTE_NONE) == FRONT_ROUTE_LAUNCH);
    CHECK(front_route(FRONT_ACTION_PLAY, &none, FRONT_ROUTE_NONE) == FRONT_ROUTE_LAUNCH);
    CHECK(front_route(FRONT_ACTION_HOWTO, &none, FRONT_ROUTE_NONE) == FRONT_ROUTE_HOWTO);
    CHECK(front_route(FRONT_ACTION_SCORES, &none, FRONT_ROUTE_NONE) == FRONT_ROUTE_SCORES);
    CHECK(front_route(FRONT_ACTION_ACHIEVEMENTS, &none, FRONT_ROUTE_NONE) == FRONT_ROUTE_ACHIEVEMENTS);
    CHECK(front_route(FRONT_ACTION_SETTINGS, &none, FRONT_ROUTE_NONE) == FRONT_ROUTE_SETTINGS);
    CHECK(front_route(FRONT_ACTION_QUIT, &none, FRONT_ROUTE_NONE) == FRONT_ROUTE_QUIT);
    /* The game's answer means nothing for an engine action. */
    CHECK(front_route(FRONT_ACTION_HOWTO, &none, FRONT_ROUTE_QUIT) == FRONT_ROUTE_HOWTO);
    /* Not an action at all. */
    CHECK(front_route(-1, &none, FRONT_ROUTE_PLAY) == FRONT_ROUTE_NONE);
    CHECK(front_route(FRONT_ACTION_GAME - 1, &none, FRONT_ROUTE_PLAY) == FRONT_ROUTE_NONE);

    const FrontFlags story = { .no_launch = true, .no_scores = true, .no_demo = true };
    CHECK(front_route(FRONT_ACTION_PLAY, &story, FRONT_ROUTE_NONE) == FRONT_ROUTE_PLAY);
    CHECK(front_route(FRONT_ACTION_SCORES, &story, FRONT_ROUTE_NONE) == FRONT_ROUTE_NONE);
    CHECK(front_route(FRONT_ACTION_SETTINGS, &story, FRONT_ROUTE_NONE) == FRONT_ROUTE_SETTINGS);
}

static void test_game_routes(void)
{
    const FrontFlags none = { 0 };
    const FrontFlags story = { .no_launch = true, .no_scores = true };
    CHECK(front_route(FR_NEW, &story, FRONT_ROUTE_PLAY) == FRONT_ROUTE_PLAY);
    CHECK(front_route(FR_LOAD, &story, FRONT_ROUTE_SETTINGS) == FRONT_ROUTE_SETTINGS);
    CHECK(front_route(FR_CONTINUE, &story, FRONT_ROUTE_NONE) == FRONT_ROUTE_NONE);   /* nothing to continue */
    /* Held to the flags: no launch screen, no tables. */
    CHECK(front_route(FR_NEW, &story, FRONT_ROUTE_LAUNCH) == FRONT_ROUTE_PLAY);
    CHECK(front_route(FR_NEW, &story, FRONT_ROUTE_SCORES) == FRONT_ROUTE_NONE);
    CHECK(front_route(FR_NEW, &none, FRONT_ROUTE_LAUNCH) == FRONT_ROUTE_LAUNCH);
    CHECK(front_route(FR_NEW, &none, FRONT_ROUTE_SCORES) == FRONT_ROUTE_SCORES);
    /* An answer that is no route. */
    CHECK(front_route(FR_NEW, &none, FRONT_ROUTE_COUNT) == FRONT_ROUTE_NONE);
    CHECK(front_route(FR_NEW, NULL, FRONT_ROUTE_QUIT) == FRONT_ROUTE_QUIT);
    /* The title route is kept like the others (a game's play hook answers it to go back to the title). */
    CHECK(front_route(FR_NEW, &none, FRONT_ROUTE_TITLE) == FRONT_ROUTE_TITLE);
    CHECK(front_route(FR_NEW, &story, FRONT_ROUTE_TITLE) == FRONT_ROUTE_TITLE);
    CHECK(strcmp(front_route_name(FRONT_ROUTE_TITLE), "TITLE SCREEN") == 0);
    /* The question route is kept like the others, and is held to no flag. */
    CHECK(front_route(FR_NEW, &none, FRONT_ROUTE_ASK) == FRONT_ROUTE_ASK);
    CHECK(front_route(FR_NEW, &story, FRONT_ROUTE_ASK) == FRONT_ROUTE_ASK);
    CHECK(front_route(FRONT_ACTION_HOWTO, &story, FRONT_ROUTE_ASK) == FRONT_ROUTE_HOWTO);   /* an engine action keeps its own route */
    CHECK(strcmp(front_route_name(FRONT_ROUTE_ASK), "ASK") == 0);
    FrontQuestion q;
    front_question_set(&q, "NEW GAME", "START A NEW GAME?", NULL, FR_NEW + 1);
    CHECK(strcmp(q.heading, "NEW GAME") == 0 && strcmp(q.line, "START A NEW GAME?") == 0 && q.note[0] == '\0' && q.yes_action == FR_NEW + 1);
    front_question_set(&q, "A VERY LONG HEADING THAT CANNOT POSSIBLY FIT IN ITS FIELD", NULL, NULL, 0);
    CHECK(strlen(q.heading) == FRONT_WORDS_LEN - 1 && q.line[0] == '\0');

    CHECK(strcmp(front_route_name(FRONT_ROUTE_PLAY), "PLAY") == 0);
    CHECK(strcmp(front_route_name(FRONT_ROUTE_LAUNCH), "LAUNCH SCREEN") == 0);
    CHECK(strcmp(front_route_name(FRONT_ROUTE_COUNT), "NOTHING") == 0);
    for (int r = 0; r < FRONT_ROUTE_COUNT; r++) CHECK(front_route_name((FrontRoute)r)[0] != '\0');
}

/* This game's own front end, as its title will have it. */
static void test_this_game(void)
{
    /* Each flag is on exactly when the game defines its macro; a world
     * (no kind named) and a campaign (GAME_KIND_CAMPAIGN) turn the arcade
     * parts off as well, and a world alone the achievements. */
    FrontFlags want = { 0 };
    ProjectKind kind = PROJECT_WORLD;
    /* The corner label's word, then a space: the game's own word, else by kind. */
#if defined(GAME_WORD_VERSION)
    const char *label = GAME_WORD_VERSION " ";
#elif defined(GAME_KIND_GAME) || defined(GAME_KIND_CAMPAIGN)
    const char *label = "VER ";
#else
    const char *label = "WORLD ";
#endif
#ifdef GAME_FRONT_NO_LAUNCH
    want.no_launch = true;
#endif
#ifndef GAME_SCORE_RUN
    want.no_scores = true;   /* a game that keeps no score */
#endif
#ifdef GAME_FRONT_NO_DEMO
    want.no_demo = true;
#endif
#if defined(GAME_KIND_GAME)
    kind = PROJECT_GAME;
#else
    want.no_scores = true;   /* a world and a campaign keep no table ... */
    want.no_demo = true;     /* ... and play no demo */
    if (SHIP_COUNT <= 1) want.no_launch = true;
#if defined(GAME_KIND_CAMPAIGN)
    kind = PROJECT_CAMPAIGN;   /* PLAY, QUIT TO TITLE, the achievements shown */
#else
    want.world = true;
#ifndef GAME_WORLD_ACHIEVEMENTS
    want.no_achievements = true;
#endif
#endif
#endif
    const FrontFlags f = app_front_flags();
    CHECK(f.no_launch == want.no_launch && f.no_scores == want.no_scores && f.no_demo == want.no_demo);
    CHECK(f.world == want.world && f.no_achievements == want.no_achievements);
    CHECK(project_kind() == kind && f.world == project_is_world() && project_is_world() == (kind == PROJECT_WORLD));
    CHECK(strncmp(project_version_label(), label, strlen(label)) == 0 && strlen(project_version_label()) > strlen(label));
    FrontMenu m;
    app_front_menu(&m);
    CHECK(m.count > 0 && m.count <= FRONT_MENU_MAX);   /* never an empty title */
#if !defined(GAME_FRONT_MENU)
    /* A world's title: ENTER, no HIGH SCORES; a game's says PLAY. */
    CHECK(strcmp(m.items[0].words, f.world ? GAME_WORD_ENTER : GAME_WORD_PLAY) == 0);
    CHECK(kind == PROJECT_GAME || front_menu_find(&m, FRONT_ACTION_SCORES) < 0);
    CHECK(kind != PROJECT_CAMPAIGN || front_menu_find(&m, FRONT_ACTION_ACHIEVEMENTS) >= 0);
#endif
#if !defined(GAME_FRONT_MENU) && defined(GAME_SCORE_RUN) && defined(GAME_KIND_GAME)
    /* No hook: exactly the arcade rows, in order. */
    FrontMenu arcade;
    front_menu_default(&arcade, NULL);
    CHECK(same_bytes(&m, &arcade, sizeof m));   /* both zeroed by front_menu_clear first: no stray padding */
    CHECK(f.no_launch || front_route(m.items[0].action, &f, FRONT_ROUTE_NONE) == FRONT_ROUTE_LAUNCH);
#endif
}

int main(void)
{
    printf("test_front\n");
    test_table();
    test_insert();
    test_default_rows();
    test_engine_routes();
    test_game_routes();
    test_this_game();
    return test_finish();
}
