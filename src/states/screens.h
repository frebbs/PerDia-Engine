/* =============================================================================
 * states/screens.h: each screen's own data (M13 stage 0, TD-019)
 *
 * Every screen (state) keeps a little data of its own between ticks: its
 * menu and selection, a scroll position, a page number... Before M13 these
 * were loose fields in App (title_menu, controls_slot, demo_time...). Now
 * each screen has ONE struct here, and App holds them all in one 'Screens'
 * struct (app->screens.title, app->screens.scores...). A screen only
 * touches its own struct, which makes it clear what belongs to whom.
 *
 * Ownership: all of these are plain values embedded in App, so they live
 * exactly as long as App does and need no clean-up. They keep their values
 * when a screen is covered and uncovered (a menu remembers its selection).
 * The one thing that holds pointers, the demo's Input, only BORROWS gamepads
 * and has none (it's zeroed), so it never needs input_shutdown.
 *
 * Engine-only: the engine's own screens (the .c files in states/) read and write these; a
 * game does not. The pattern: plain value structs, one per screen, all
 * embedded in one Screens struct inside App.
 *
 * Example (from states/title.c):
 *     app->screens.title.idle = 0.0f;
 *     menu_init(&app->screens.title.menu, ITEM_COUNT, SDL_min(app->screens.title.menu.selected, ITEM_COUNT - 1));
 *     ScoresScreen *s = &app->screens.scores;   // a pointer to save typing; App owns it
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "ui/menu.h"
#include "ui/front_menu.h"   /* FrontMenu: the title's rows */
#include "ui/screen_layout.h" /* ScreenLayout: a screen's parts */
#include "input/input.h"
#include "core/game_mode.h"
#include "core/difficulty.h"
#include "systems/scores.h"   /* SCORES_INITIALS */
#include "ui/slot_list.h"     /* SlotList */

/* The title screen: its menu and how long it has sat idle. */
typedef struct TitleScreen {
    Menu      menu;
    FrontMenu front;          /* its rows, made when it opens (app_front_menu: the game may choose them) */
    ScreenLayout layout;      /* its parts and where they are, made when it opens (app_screen_layout: the game may change them) */
    float idle;               /* seconds with no input (attract mode after tune.title_idle_seconds) */
} TitleScreen;

/* Screens whose only state is their menu (and so its selection) and
 * their table of parts ('layout': made when the screen opens, by
 * app_screen_layout, as the title's; every screen below has one). Launch:
 * mode, difficulty, start. */
typedef struct LaunchScreen     { Menu menu; ScreenLayout layout; } LaunchScreen;      /* mode, difficulty, start */
/* The pause menu over a game. */
typedef struct PauseScreen      { Menu menu; ScreenLayout layout; } PauseScreen;
/* The settings menu. */
typedef struct SettingsScreen   { Menu menu; ScreenLayout layout; } SettingsScreen;
/* The accessibility options. */
typedef struct AccessScreen     { Menu menu; ScreenLayout layout; } AccessScreen;      /* M10: accessibility options */

/* The achievements list (or the STATS page) and how far it is scrolled. */
typedef struct AchievementsScreen {
    Menu menu;
    ScreenLayout layout;      /* its parts (both pages') */
    int  scroll;              /* first row shown */
    bool show_stats;          /* M10: showing the STATS page instead */
} AchievementsScreen;

/* Key rebinding: which binding is selected and whether a key is awaited. */
typedef struct ControlsScreen {   /* M10: key rebinding */
    Menu menu;
    ScreenLayout layout;      /* its parts */
    int  slot;                /* which of the two key slots is selected */
    bool listening;           /* waiting for the new key */
    bool pad;                 /* showing the gamepad bindings (else the keyboard) */
} ControlsScreen;

/* Attract mode: the bot's run and its pretend controller. */
typedef struct DemoScreen {       /* attract mode */
    float time;               /* seconds the current demo has run */
    Uint64 ticks;             /* ticks the current demo has run: the bot's clock (0 when a demo starts, so a seed plays the same game every time) */
    int   count;              /* demos shown so far (picks the next one's seed) */
    Input input;              /* the bot's "controller" (zeroed: owns no gamepads, never shut down) */
} DemoScreen;

/* Playing: what the play screen remembers across ticks. */
typedef struct PlayScreen {       /* M13 */
    bool score_checked;       /* this game over has been looked at for the tables */
} PlayScreen;

/* The high-score tables: which table is shown and what to light up. */
typedef struct ScoresScreen {     /* M13: the high-score tables */
    GameMode   mode;          /* the table shown */
    Difficulty difficulty;
    int        highlight;     /* row to light up (a new entry), -1 = none */
    bool       after_game;    /* opened after a game over: back returns to it */
    ScreenLayout layout;      /* its parts */
} ScoresScreen;

/* Typing initials for a new high score. */
typedef struct NameEntryScreen {  /* M13: typing initials for a new high score */
    char  initials[SCORES_INITIALS + 1];   /* + 1 for the '\0' that ends a C string */
    int   cursor;             /* which letter is being chosen (0 .. SCORES_INITIALS-1) */
    int   rank;               /* the place the score will take (0 = first) */
    ScoreEntry run;           /* the run's entry, without initials (app_score_rank: the game's GAME_SCORE_RUN) */
    float time;               /* seconds open (blinking cursor) */
    float hold;               /* seconds UP or DOWN has been held (key repeat) */
    ScreenLayout layout;      /* its parts */
} NameEntryScreen;

/* HOW TO PLAY: which page is shown. */
typedef struct HowtoScreen {      /* M13: HOW TO PLAY */
    Menu menu;                /* only for the key handling */
    int  page;                /* 0 .. howto_page_count() - 1 */
    ScreenLayout layout;      /* its parts */
} HowtoScreen;

/* The list of save slots (states/slots.c): the list itself and which of the
 * game's title rows opened it. */
typedef struct SlotsScreen {
    SlotList     list;        /* rows, cursor and question (ui/slot_list.h): filled by the game's GAME_SLOTS_OPEN */
    int          action;      /* the game's own action that opened it: handed to GAME_SLOTS_OPEN and GAME_SLOTS_CHOSEN */
    ScreenLayout layout;      /* its parts */
} SlotsScreen;

/* All the screens' data together: one value in App (app->screens). */
typedef struct Screens {
    TitleScreen        title;
    LaunchScreen       launch;
    PlayScreen         play;
    PauseScreen        pause;
    SettingsScreen     settings;
    AchievementsScreen achievements;
    ControlsScreen     controls;
    AccessScreen       access;
    DemoScreen         demo;
    ScoresScreen       scores;
    NameEntryScreen    name_entry;
    HowtoScreen        howto;
    SlotsScreen        slots;
} Screens;
