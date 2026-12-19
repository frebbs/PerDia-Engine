/* =============================================================================
 * ui/front_menu.h: the title's menu as a table, and where each choice leads
 *
 * The FRONT END is what a player sees before playing: the title's menu and
 * the screens it opens. Out of the box it is an arcade run's:
 *
 *     PLAY  HOW TO PLAY  HIGH SCORES  ACHIEVEMENTS  SETTINGS  QUIT
 *
 * with PLAY opening the launch screen (mode, difficulty, craft), and a game
 * over asking for initials and showing the high scores. A story game wants
 * NEW GAME, CONTINUE, LOAD (and in a Debug build CHAPTERS), straight into
 * play, with no launch screen, no high scores and no name entry. This
 * module lets a game choose, while the engine keeps its screens.
 *
 * THE TABLE: a FrontMenu is the title's rows, each a FrontItem of words, an
 * optional value on the right ("SCENE 1.3") and an ACTION id. Actions below
 * FRONT_ACTION_GAME are the engine's own (PLAY, HOW TO PLAY...); a game's
 * own start at FRONT_ACTION_GAME (FRONT_ACTION_GAME + 0, + 1...).
 *
 * THE ROUTE: choosing a row turns its action into a FrontRoute, what the
 * title does: start play, open one of the engine's screens, quit, or
 * nothing. front_route is that decision, a PURE function: the engine's
 * actions have fixed routes (bent by the FrontFlags: PLAY with no launch
 * screen starts play at once); a game's action takes the route its hook
 * answered, checked against the same flags. The title (states/title.c) and
 * the story_frontend lab both call it, and tests/test_front.c drives it.
 *
 * A QUESTION (FRONT_ROUTE_ASK) is a plain yes/no the title shows before going
 * on: "START A NEW GAME? THE SAVED LEVEL IS LOST". The game's action answers
 * FRONT_ROUTE_ASK, GAME_FRONT_ASK fills a FrontQuestion with its words and
 * with 'yes_action', another of the game's actions. The screen is the save
 * slots' own (the same panel and keys, states/slots.c): NO is chosen to start
 * with; YES runs 'yes_action' as if its title row had been chosen (it need not
 * be a row: GAME_FRONT_CHOSEN answers it with the route to follow); NO, BACK
 * and Esc go straight back to the title, one press. Only a title row asks.
 *
 * A LIST OF SAVE SLOTS (NEW GAME, LOAD) is an engine screen (ui/slot_list.h,
 * states/slots.c): a game's action answers FRONT_ROUTE_SLOTS, the screen
 * asks the game's GAME_SLOTS_OPEN to fill its rows, and once a slot is
 * chosen the game's GAME_SLOTS_CHOSEN fills the GameSetup play starts with;
 * Esc or BACK goes back to the title. Any other screen of the game's
 * own (a chapter list) is not an engine state (states/state.h): the route
 * is PLAY, with the game's GameSetup asking its World to open that screen
 * first (decided 2026-12-01: a game supplies no states, so its own screens
 * live in its World).
 *
 * THE HOOKS (game/game_info.h, all optional; ARCHITECTURE.md lists them):
 *   GAME_FRONT_MENU(menu, flags)       fills the title's rows; handed
 *                                      today's rows (front_menu_default),
 *                                      it may add to them or clear them
 *   GAME_FRONT_CHOSEN(action, setup)   a game's action was chosen: returns
 *                                      its route; for FRONT_ROUTE_PLAY it
 *                                      changes the GameSetup it is handed
 *                                      (filled as PLAY would start)
 *   GAME_FRONT_ASK(action, question)   the route was FRONT_ROUTE_ASK: fills the
 *                                      FrontQuestion (front_question_set) for
 *                                      'action'; without the hook asking is
 *                                      denied
 *   GAME_SLOTS_OPEN(action, list)      the route was FRONT_ROUTE_SLOTS: fills
 *                                      the list of save slots for 'action'
 *                                      (slot_list_open with the rows); a game
 *                                      that answers the route needs it
 *   GAME_SLOTS_CHOSEN(action, number, overwrite, setup)
 *                                      a row of that list was chosen (its
 *                                      slot 'number'; 'overwrite': it held
 *                                      something and the question was
 *                                      answered YES): changes the GameSetup
 *                                      play starts with
 *   GAME_PLAY_LEAVES(world, &action)   asked after every tick of play: a
 *                                      FrontRoute other than NONE leaves
 *                                      play for the title (FRONT_ROUTE_TITLE
 *                                      says only that); FRONT_ROUTE_SLOTS
 *                                      also opens the list of save slots
 *                                      over it, for the game's own action
 *                                      written to 'action' (a finished
 *                                      story: "where to keep the next?")
 *   GAME_FRONT_NO_LAUNCH               (no function) PLAY starts at once
 *   (no GAME_SCORE_RUN)                the game keeps no score: no HIGH
 *                                      SCORES row, no hi-score line, no
 *                                      name entry (FrontFlags.no_scores)
 *   GAME_FRONT_NO_DEMO                 (no function) an idle title stays
 *   (no GAME_KIND_GAME)                a world (core/project.h): ENTER for
 *                                      PLAY, no scores, no demo, no
 *                                      achievements, no launch screen with
 *                                      only one craft
 *   GAME_KIND_CAMPAIGN                 (no function) a campaign: PLAY, no
 *                                      scores, no demo, the achievements,
 *                                      no launch screen with only one craft
 * A game (GAME_KIND_GAME) naming none of the others has exactly the arcade
 * front end above.
 *
 * Ownership: plain data. A FrontMenu holds its words in arrays inside it
 * (no pointers), so copying it copies everything, and the strings handed
 * to front_menu_add may go away after the call. Nothing is allocated.
 *
 * Example (from labs/game/lab_story_frontend.c):
 *     front_menu_clear(&s->menu);
 *     if (s->has_save) front_menu_add(&s->menu, "CONTINUE", SAVE_LABEL, STORY_CONTINUE);
 *     front_menu_add(&s->menu, "NEW GAME", "", STORY_NEW);
 *     front_menu_add(&s->menu, "LOAD", s->has_save ? "1 SAVE" : "NO SAVES", STORY_LOAD);
 *     front_menu_add(&s->menu, "CHAPTERS", "DEBUG", STORY_CHAPTERS);
 *     front_menu_add(&s->menu, "HOW TO PLAY", "", FRONT_ACTION_HOWTO);
 *     front_menu_add(&s->menu, "SETTINGS", "", FRONT_ACTION_SETTINGS);
 *     front_menu_add(&s->menu, "QUIT", "", FRONT_ACTION_QUIT);
 *     // on FIRE (story_answer is what the game's GAME_FRONT_CHOSEN would answer):
 *     const int action = front_menu_action(&s->menu, s->cursor);
 *     const FrontRoute answer = action >= FRONT_ACTION_GAME ? story_answer(action, s->has_save, &s->opening) : FRONT_ROUTE_NONE;
 *     s->route = front_route(action, &STORY_FLAGS, answer);
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* Capacities (not tuning): at most FRONT_MENU_MAX rows; a row's words hold
 * at most FRONT_WORDS_LEN - 1 characters and its value FRONT_VALUE_LEN - 1
 * (longer ones are cut), plus the '\0' that ends each. */
enum { FRONT_MENU_MAX = 10, FRONT_WORDS_LEN = 32, FRONT_VALUE_LEN = 40 };

/* The engine's actions, and where the game's begin. The numbers are only
 * names: a game never stores them in a file. */
typedef enum FrontAction {
    FRONT_ACTION_PLAY,           /* PLAY: the launch screen, or play at once with GAME_FRONT_NO_LAUNCH */
    FRONT_ACTION_HOWTO,          /* HOW TO PLAY */
    FRONT_ACTION_SCORES,         /* HIGH SCORES (nothing for a game without GAME_SCORE_RUN) */
    FRONT_ACTION_ACHIEVEMENTS,   /* ACHIEVEMENTS (the title shows the count on the right) */
    FRONT_ACTION_SETTINGS,       /* SETTINGS */
    FRONT_ACTION_QUIT,           /* QUIT (Esc on the title jumps to this row) */
    FRONT_ACTION_GAME = 100,     /* the game's first own action; GAME_FRONT_CHOSEN answers for these */
} FrontAction;

/* What choosing a row does. */
typedef enum FrontRoute {
    FRONT_ROUTE_NONE,            /* nothing (the "denied" sound): an unknown action, or one the flags turn off */
    FRONT_ROUTE_PLAY,            /* start play now, with the GameSetup (the game's hook may have changed it) */
    FRONT_ROUTE_LAUNCH,          /* the engine's launch screen */
    FRONT_ROUTE_HOWTO,           /* the engine's HOW TO PLAY */
    FRONT_ROUTE_SCORES,          /* the engine's high-score tables */
    FRONT_ROUTE_ACHIEVEMENTS,    /* the engine's achievements */
    FRONT_ROUTE_SETTINGS,        /* the engine's settings */
    FRONT_ROUTE_QUIT,            /* quit the program */
    FRONT_ROUTE_SLOTS,           /* the engine's list of save slots (ui/slot_list.h, states/slots.c), for a game's own action: the game's GAME_SLOTS_OPEN fills it, GAME_SLOTS_CHOSEN starts play from the row chosen */
    FRONT_ROUTE_ASK,             /* a yes/no question first (a FrontQuestion filled by the game's GAME_FRONT_ASK); YES follows its yes_action, NO is the title again. Title rows only: GAME_PLAY_LEAVES answering it just leaves play */
    FRONT_ROUTE_TITLE,           /* the title screen: from play (GAME_PLAY_LEAVES) it leaves play for the title; answered for a title row it stays on the title, with the select sound */
    FRONT_ROUTE_COUNT            /* how many there are (not a route) */
} FrontRoute;

/* The parts of the arcade front end a project turns off (from its
 * GAME_FRONT_NO_* macros and its kind, core/project.h: app_front_flags,
 * core/app.h; a world turns off the scores, the demo, the achievements and
 * a launch screen with nothing to choose; a campaign all of those but the
 * achievements). All false: a game's front end. */
typedef struct FrontFlags {
    bool no_launch;   /* PLAY starts play at once; no route leads to the launch screen */
    bool no_scores;   /* no high-score tables: no row for them, no hi-score line, no name entry after a game */
    bool no_demo;     /* an idle title never starts the attract-mode demo */
    bool no_achievements;   /* no ACHIEVEMENTS row, and the route to them leads nowhere */
    bool world;       /* a world (core/project.h): the first row reads GAME_WORD_ENTER, not PLAY */
} FrontFlags;

/* One row of the title's menu. */
typedef struct FrontItem {
    char words[FRONT_WORDS_LEN];   /* the row's words, "NEW GAME" */
    char value[FRONT_VALUE_LEN];   /* the words on its right ("SCENE 1.3"), "" for none */
    int  action;                   /* a FrontAction, or the game's own (FRONT_ACTION_GAME and up) */
} FrontItem;

/* The title's rows, top to bottom. A plain value. */
typedef struct FrontMenu {
    FrontItem items[FRONT_MENU_MAX];
    int       count;               /* rows in use: items[0 .. count-1] */
} FrontMenu;

/* Capacity of a question's lines (not tuning): '\0' included, longer is cut. */
enum { FRONT_QUESTION_LEN = 64 };

/* A yes/no question the title asks (FRONT_ROUTE_ASK). Plain data, no pointer
 * inside: copying it copies the words. */
typedef struct FrontQuestion {
    char heading[FRONT_WORDS_LEN];     /* the screen's heading ("NEW GAME") */
    char line[FRONT_QUESTION_LEN];     /* the question ("START A NEW GAME?") */
    char note[FRONT_QUESTION_LEN];     /* the line under it ("THE SAVED LEVEL IS LOST"), "" for none */
    int  yes_action;                   /* YES: this action of the game's is taken as if its row was chosen (GAME_FRONT_CHOSEN answers its route) */
} FrontQuestion;

/* Fills '*q' (everything else cleared): the words are copied (any may be
 * NULL: ""), so they may go away after the call. */
void front_question_set(FrontQuestion *q, const char *heading, const char *line, const char *note, int yes_action);

/* Empties the menu (every row and word cleared). */
void front_menu_clear(FrontMenu *m);

/* Adds a row at the bottom: 'words' and 'value' are copied in (either may
 * be NULL: ""). Returns false, adding nothing, when the menu is full. */
bool front_menu_add(FrontMenu *m, const char *words, const char *value, int action);

/* Inserts a row so that it becomes row 'index' (0 = the top); the rows from
 * 'index' down move one place down. 'index' is clamped to 0 .. count (count
 * is the same as front_menu_add). 'words', 'value' and 'action' as
 * front_menu_add. Returns false, changing nothing, when the menu is full. */
bool front_menu_insert(FrontMenu *m, int index, const char *words, const char *value, int action);

/* Clears the menu and fills it with the front end's rows: a game's, as the
 * title has always had them: PLAY, HOW TO PLAY, HIGH SCORES, ACHIEVEMENTS,
 * SETTINGS, QUIT; without HIGH SCORES when 'flags' says no_scores, without
 * ACHIEVEMENTS when it says no_achievements, and with GAME_WORD_ENTER
 * ("ENTER") for PLAY when it says world ('flags' may be NULL: none). */
void front_menu_default(FrontMenu *m, const FrontFlags *flags);

/* The first row whose action is 'action', or -1 if none. */
int front_menu_find(const FrontMenu *m, int action);

/* Row 'row''s action, or -1 for a row that is not there. */
int front_menu_action(const FrontMenu *m, int row);

/* Where choosing 'action' leads (pure: the same arguments, the same
 * answer). The engine's actions have their own routes: PLAY the launch
 * screen (with no_launch: play), HIGH SCORES the tables (with no_scores:
 * nothing), and so on. A game's action (FRONT_ACTION_GAME and up) leads
 * where 'game_answer' says (its GAME_FRONT_CHOSEN hook's answer), held to
 * the same flags: LAUNCH with no_launch becomes PLAY, SCORES with no_scores
 * becomes NONE, a value out of range NONE. Any other action is NONE.
 * 'flags' may be NULL: none. */
FrontRoute front_route(int action, const FrontFlags *flags, FrontRoute game_answer);

/* The route's name for a log line or a lab ("PLAY", "LAUNCH SCREEN"...);
 * "NOTHING" for NONE or a value out of range. The string is static. */
const char *front_route_name(FrontRoute route);
