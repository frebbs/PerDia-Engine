/* =============================================================================
 * core/words.h: the nouns the engine's screens use, which a game may change
 *
 * The engine's own screens (launch, high scores, name entry, statistics)
 * have to call two things something: a STAGE of the game ("WAVE 7") and the
 * thing the player CHOOSES to play as ("CRAFT"); the accessibility screen
 * explains its options in a few words of the game's (below). Those words came from the
 * shooters the engine grew out of; a game about rooms and heroes says so in
 * its game/game_info.h:
 *
 *     #define GAME_WORD_WAVE   "ROOM"
 *     #define GAME_WORD_WAVES  "ROOMS"
 *     #define GAME_WORD_CRAFT  "HERO"
 *
 * EVERY WORD A SCREEN PRINTS IS HERE: the headings, the
 * menus' rows and their values, the key hints, the stats' labels, LOCKED and
 * UNLOCKED. Each is a GAME_WORD_* with the word the screens have always
 * shown as its default, so a game that speaks another language, or of
 * missions and not of waves, changes the ones it wants and no state's code:
 *
 *     #define GAME_WORD_HEAD_PAUSE      "SUIT HELD"
 *     #define GAME_WORD_ROW_RESUME      "BACK TO THE MISSION"
 *     #define GAME_WORD_STAT_BEST_COMBO ""     // an empty label: off the stats page
 *
 * A word made from another follows it: the settings' ACCESSIBILITY row is
 * GAME_WORD_HEAD_ACCESS unless the game gives the row its own
 * (GAME_WORD_ROW_ACCESS). The states hold no word of their own: the
 * engine.words test (tools/check_words.py) fails on a capital word written
 * into src/states/, and on a GAME_WORD_* that is not defaulted here.
 * Not here, on purpose: the keys' and buttons' names (SDL's and
 * input/input.c's: "LEFT SHIFT", "D-PAD UP"), the game's own lists (its
 * actions, modes, difficulties, achievements, help pages) and the
 * developer's panels (the F1 list, the performance overlay).
 *
 * A game that defines none of them gets the words below. They are string
 * literals on purpose: C joins literals that stand side by side at compile
 * time, so "NEW " GAME_WORD_CRAFT ": %s" is ONE string ("NEW HERO: %s")
 * with no code run to build it. Use the vector font's characters only.
 * Macros only: no functions, nothing to own.
 *
 * Example (from rooms/game/game_info.h, and their use in src/systems/stats.c):
 *     #define GAME_WORD_WAVE    "ROOM"
 *     #define GAME_WORD_WAVES   "ROOMS"
 *     [STAT_BEST_WAVE] = { "best_wave", "FURTHEST " GAME_WORD_WAVE, STAT_BEST },
 * ============================================================================= */
#pragma once

#include "game/game_info.h"

#ifndef GAME_WORD_WAVE
#define GAME_WORD_WAVE "WAVE"       /* one stage: "WAVE 7" */
#endif
#ifndef GAME_WORD_WAVES
#define GAME_WORD_WAVES "WAVES"     /* several: "WAVES CLEARED" */
#endif
#ifndef GAME_WORD_CRAFT
#define GAME_WORD_CRAFT "CRAFT"     /* what the player chooses to play as */
#endif

/* A WORLD's two verbs (core/project.h: a project that names no kind):
 * the title's first row, which goes in, and the pause menu's way out. A
 * game (GAME_KIND_GAME) and a campaign (GAME_KIND_CAMPAIGN) say
 * GAME_WORD_PLAY and GAME_WORD_QUIT_TO_TITLE instead (below). The title's
 * corner label has the project's version after a word of the kind's
 * ("WORLD 0.7", "VER 0.7"): GAME_WORD_VERSION gives it another, and has no
 * default here because the kind chooses it (core/project.c). */
#ifndef GAME_WORD_ENTER
#define GAME_WORD_ENTER "ENTER"     /* the title's first row in a world */
#endif
#ifndef GAME_WORD_LEAVE
#define GAME_WORD_LEAVE "LEAVE"     /* the pause menu's way back to the title in a world */
#endif

/* ---- Words several screens share ------------------------------------------------ */
#ifndef GAME_WORD_ON
#define GAME_WORD_ON "ON"   /* a switch that is on */
#endif
#ifndef GAME_WORD_OFF
#define GAME_WORD_OFF "OFF"
#endif
#ifndef GAME_WORD_BACK
#define GAME_WORD_BACK "BACK"   /* the last row of the settings, accessibility and controls menus */
#endif
#ifndef GAME_WORD_LOCKED
#define GAME_WORD_LOCKED "LOCKED"   /* an achievement not yet earned; a craft not yet earned */
#endif
#ifndef GAME_WORD_UNLOCKED
#define GAME_WORD_UNLOCKED "UNLOCKED"   /* an achievement earned; "3 / 12 UNLOCKED" */
#endif
#ifndef GAME_WORD_HI_SCORE
#define GAME_WORD_HI_SCORE "HI SCORE"   /* the best score's line on the title and the launch screen */
#endif
#ifndef GAME_WORD_OR
#define GAME_WORD_OR "OR"   /* between an action's keys on a help page: "A OR LEFT" */
#endif
#ifndef GAME_WORD_UTC
#define GAME_WORD_UTC "UTC"   /* after a Daily run's date, unless the game keeps local days */
#endif

/* ---- The headings ---------------------------------------------------------------- */
#ifndef GAME_WORD_HEAD_PAUSE
#define GAME_WORD_HEAD_PAUSE "PAUSED"
#endif
#ifndef GAME_WORD_HEAD_SETTINGS
#define GAME_WORD_HEAD_SETTINGS "SETTINGS"
#endif
#ifndef GAME_WORD_HEAD_ACCESS
#define GAME_WORD_HEAD_ACCESS "ACCESSIBILITY"
#endif
#ifndef GAME_WORD_HEAD_CONTROLS
#define GAME_WORD_HEAD_CONTROLS "CONTROLS"
#endif
#ifndef GAME_WORD_HEAD_HOWTO
#define GAME_WORD_HEAD_HOWTO "HOW TO PLAY"
#endif
#ifndef GAME_WORD_HEAD_ACHIEVEMENTS
#define GAME_WORD_HEAD_ACHIEVEMENTS "ACHIEVEMENTS"
#endif
#ifndef GAME_WORD_HEAD_STATS
#define GAME_WORD_HEAD_STATS "STATS"
#endif
#ifndef GAME_WORD_HEAD_HISCORES
#define GAME_WORD_HEAD_HISCORES "HIGH SCORES"
#endif
#ifndef GAME_WORD_HEAD_LAUNCH
#define GAME_WORD_HEAD_LAUNCH "LAUNCH"
#endif
#ifndef GAME_WORD_HEAD_NAME_ENTRY
#define GAME_WORD_HEAD_NAME_ENTRY "NEW HIGH SCORE"
#endif

/* ---- The rows of the title and the pause menu ------------------------------------ */

/* The title's (ui/front_menu.h's front_menu_default; a game with a
 * GAME_FRONT_MENU hook writes its own rows' words there). A row that opens
 * a screen has that screen's heading unless it is given its own. */
#ifndef GAME_WORD_PLAY
#define GAME_WORD_PLAY "PLAY"   /* the title's first row in a game or a campaign (a world's: GAME_WORD_ENTER) */
#endif
#ifndef GAME_WORD_ROW_HOWTO
#define GAME_WORD_ROW_HOWTO GAME_WORD_HEAD_HOWTO
#endif
#ifndef GAME_WORD_ROW_HISCORES
#define GAME_WORD_ROW_HISCORES GAME_WORD_HEAD_HISCORES
#endif
#ifndef GAME_WORD_ROW_ACHIEVEMENTS
#define GAME_WORD_ROW_ACHIEVEMENTS GAME_WORD_HEAD_ACHIEVEMENTS
#endif
#ifndef GAME_WORD_ROW_SETTINGS
#define GAME_WORD_ROW_SETTINGS GAME_WORD_HEAD_SETTINGS   /* on the title and in the pause menu */
#endif
#ifndef GAME_WORD_ROW_QUIT
#define GAME_WORD_ROW_QUIT "QUIT"   /* the title's last row: the program ends */
#endif
#ifndef GAME_WORD_ROW_RESUME
#define GAME_WORD_ROW_RESUME "RESUME"   /* the pause menu's first row */
#endif
#ifndef GAME_WORD_QUIT_TO_TITLE
#define GAME_WORD_QUIT_TO_TITLE "QUIT TO TITLE"   /* the pause menu's way out in a game or a campaign (a world's: GAME_WORD_LEAVE) */
#endif
#ifndef GAME_WORD_ROW_ACCESS
#define GAME_WORD_ROW_ACCESS GAME_WORD_HEAD_ACCESS   /* the settings' row that opens the accessibility screen */
#endif
#ifndef GAME_WORD_ROW_CONTROLS
#define GAME_WORD_ROW_CONTROLS GAME_WORD_HEAD_CONTROLS   /* the settings' row that opens the controls */
#endif

/* ---- The settings' rows and their values (states/settings.c) --------------------- */
#ifndef GAME_WORD_SET_GRAPHICS
#define GAME_WORD_SET_GRAPHICS "GRAPHICS"
#endif
#ifndef GAME_WORD_SET_SPRITES
#define GAME_WORD_SET_SPRITES "SPRITES"   /* GRAPHICS: the pictures */
#endif
#ifndef GAME_WORD_SET_VECTOR
#define GAME_WORD_SET_VECTOR "VECTOR"   /* GRAPHICS: the vector shapes */
#endif
#ifndef GAME_WORD_SET_BACKGROUND
#define GAME_WORD_SET_BACKGROUND "BACKGROUND"
#endif
#ifndef GAME_WORD_SET_GLOW
#define GAME_WORD_SET_GLOW "GLOW"   /* the bloom */
#endif
#ifndef GAME_WORD_SET_CRT
#define GAME_WORD_SET_CRT "CRT EFFECT"
#endif
#ifndef GAME_WORD_SET_VOLUME
#define GAME_WORD_SET_VOLUME "VOLUME"
#endif
#ifndef GAME_WORD_SET_MUSIC
#define GAME_WORD_SET_MUSIC "MUSIC"
#endif
#ifndef GAME_WORD_SET_FULLSCREEN
#define GAME_WORD_SET_FULLSCREEN "FULLSCREEN"
#endif
#ifndef GAME_WORD_SET_RENDER
#define GAME_WORD_SET_RENDER "RENDER"
#endif
#ifndef GAME_WORD_SET_NATIVE
#define GAME_WORD_SET_NATIVE "NATIVE"   /* RENDER: the window's own pixels */
#endif
#ifndef GAME_WORD_SET_1080P
#define GAME_WORD_SET_1080P "1080P"
#endif
#ifndef GAME_WORD_SET_FRAME_RATE
#define GAME_WORD_SET_FRAME_RATE "FRAME RATE"
#endif
#ifndef GAME_WORD_SET_RATE_DISPLAY
#define GAME_WORD_SET_RATE_DISPLAY "DISPLAY"   /* FRAME RATE: the display's own (core/pacing.h) */
#endif
#ifndef GAME_WORD_SET_RATE_UNLIMITED
#define GAME_WORD_SET_RATE_UNLIMITED "UNLIMITED"
#endif
#ifndef GAME_WORD_SET_VSYNC
#define GAME_WORD_SET_VSYNC "VSYNC"
#endif
#ifndef GAME_WORD_SET_PERF
#define GAME_WORD_SET_PERF "PERFORMANCE"   /* the performance overlay */
#endif

/* ---- The accessibility rows (states/access.c; their notes are further down) ------- */
#ifndef GAME_WORD_ACCESS_FLASHING
#define GAME_WORD_ACCESS_FLASHING "REDUCE FLASHING"
#endif
#ifndef GAME_WORD_ACCESS_COLOUR_AID
#define GAME_WORD_ACCESS_COLOUR_AID "COLOUR AID"
#endif
#ifndef GAME_WORD_ACCESS_SPEED
#define GAME_WORD_ACCESS_SPEED "GAME SPEED"
#endif
#ifndef GAME_WORD_ACCESS_AUTOFIRE
#define GAME_WORD_ACCESS_AUTOFIRE "AUTO-FIRE"
#endif
#ifndef GAME_WORD_ACCESS_HUD_SIZE
#define GAME_WORD_ACCESS_HUD_SIZE "HUD SIZE"
#endif
#ifndef GAME_WORD_ACCESS_HUD_LARGE
#define GAME_WORD_ACCESS_HUD_LARGE "LARGE"
#endif
#ifndef GAME_WORD_ACCESS_HUD_NORMAL
#define GAME_WORD_ACCESS_HUD_NORMAL "NORMAL"
#endif
#ifndef GAME_WORD_ACCESS_SHAKE
#define GAME_WORD_ACCESS_SHAKE "SCREEN SHAKE"
#endif

/* ---- The controls screen (states/controls.c) -------------------------------------- */
#ifndef GAME_WORD_CONTROLS_DEVICE
#define GAME_WORD_CONTROLS_DEVICE "DEVICE"   /* its first row: which device's page */
#endif
#ifndef GAME_WORD_CONTROLS_KEYBOARD
#define GAME_WORD_CONTROLS_KEYBOARD "KEYBOARD AND MOUSE"
#endif
#ifndef GAME_WORD_CONTROLS_GAMEPAD
#define GAME_WORD_CONTROLS_GAMEPAD "GAMEPAD"
#endif
#ifndef GAME_WORD_CONTROLS_KEY
#define GAME_WORD_CONTROLS_KEY "KEY"   /* a column's heading: "KEY 1", "KEY 2" */
#endif
#ifndef GAME_WORD_CONTROLS_BUTTON
#define GAME_WORD_CONTROLS_BUTTON "BUTTON"   /* "BUTTON 1" on the gamepad's page */
#endif
#ifndef GAME_WORD_CONTROLS_MOUSE
#define GAME_WORD_CONTROLS_MOUSE "MOUSE"   /* the mouse slot's column */
#endif
#ifndef GAME_WORD_CONTROLS_PRESS
#define GAME_WORD_CONTROLS_PRESS "PRESS"   /* in a slot that is listening: "< PRESS >" */
#endif
#ifndef GAME_WORD_CONTROLS_CLICK
#define GAME_WORD_CONTROLS_CLICK "CLICK"   /* in the mouse slot while it listens */
#endif
#ifndef GAME_WORD_CONTROLS_RESET
#define GAME_WORD_CONTROLS_RESET "RESET DEFAULTS"
#endif
#ifndef GAME_WORD_CONTROLS_PAUSE
#define GAME_WORD_CONTROLS_PAUSE "PAUSE"   /* the row of the key that pauses (the engine's one action) */
#endif
#ifndef GAME_WORD_CONTROLS_LISTEN_KEY
#define GAME_WORD_CONTROLS_LISTEN_KEY "PRESS THE NEW KEY   ESC: CANCEL   BACKSPACE: EMPTY"
#endif
#ifndef GAME_WORD_CONTROLS_LISTEN_MOUSE
#define GAME_WORD_CONTROLS_LISTEN_MOUSE "CLICK  SCROLL OR PINCH   ESC: CANCEL   BACKSPACE: EMPTY"
#endif
#ifndef GAME_WORD_CONTROLS_LISTEN_PAD
#define GAME_WORD_CONTROLS_LISTEN_PAD "PRESS THE NEW BUTTON   B: CANCEL   BACK: EMPTY"
#endif
#ifndef GAME_WORD_CONTROLS_NOTE_KEYS
#define GAME_WORD_CONTROLS_NOTE_KEYS "MENU KEYS ARROWS ENTER ESC ALWAYS WORK"
#endif
#ifndef GAME_WORD_CONTROLS_NOTE_PAD
#define GAME_WORD_CONTROLS_NOTE_PAD "B START AND GUIDE ALWAYS WORK THE MENUS   THE STICK ALWAYS MOVES"
#endif

/* ---- Achievements and the stats page (states/achievements.c, systems/stats.c) ---- */
#ifndef GAME_WORD_ACHIEVEMENTS_NONE
#define GAME_WORD_ACHIEVEMENTS_NONE "NO ACHIEVEMENTS LOADED"   /* the list of a game whose data/achievements.cfg was not read */
#endif
#ifndef GAME_WORD_TOAST_ACHIEVEMENT
#define GAME_WORD_TOAST_ACHIEVEMENT "ACHIEVEMENT " GAME_WORD_UNLOCKED   /* the toast's header (ui/toast.c) */
#endif
#ifndef GAME_WORD_TOAST_CRAFT
#define GAME_WORD_TOAST_CRAFT "NEW " GAME_WORD_CRAFT   /* the toast for a craft just earned: "NEW CRAFT: name" */
#endif
/* The ENGINE's stats' labels. A label of "" keeps that stat OFF THE PAGE (it
 * is still counted and saved): the rule a game's own stats have in
 * game/stats.def. A project with no score, lives or combos says so:
 *     #define GAME_WORD_STAT_TOTAL_SCORE ""
 *     #define GAME_WORD_STAT_BEST_SCORE  ""
 *     #define GAME_WORD_STAT_DEATHS      ""
 *     #define GAME_WORD_STAT_BEST_COMBO  ""
 *     #define GAME_WORD_STAT_EXTRA_LIVES "" */
#ifndef GAME_WORD_STAT_GAMES
#define GAME_WORD_STAT_GAMES "GAMES PLAYED"
#endif
#ifndef GAME_WORD_STAT_GAMES_FINISHED
#define GAME_WORD_STAT_GAMES_FINISHED "GAMES FINISHED"
#endif
#ifndef GAME_WORD_STAT_PLAY_TIME
#define GAME_WORD_STAT_PLAY_TIME "TIME PLAYED"
#endif
#ifndef GAME_WORD_STAT_TOTAL_SCORE
#define GAME_WORD_STAT_TOTAL_SCORE "TOTAL SCORE"
#endif
#ifndef GAME_WORD_STAT_BEST_SCORE
#define GAME_WORD_STAT_BEST_SCORE "BEST SCORE"
#endif
#ifndef GAME_WORD_STAT_WAVES_CLEARED
#define GAME_WORD_STAT_WAVES_CLEARED GAME_WORD_WAVES " CLEARED"
#endif
#ifndef GAME_WORD_STAT_BEST_WAVE
#define GAME_WORD_STAT_BEST_WAVE "FURTHEST " GAME_WORD_WAVE
#endif
#ifndef GAME_WORD_STAT_SHOTS
#define GAME_WORD_STAT_SHOTS "SHOTS FIRED"
#endif
#ifndef GAME_WORD_STAT_ACCURACY
#define GAME_WORD_STAT_ACCURACY "SHOT ACCURACY"
#endif
#ifndef GAME_WORD_STAT_DEATHS
#define GAME_WORD_STAT_DEATHS "LIVES LOST"
#endif
#ifndef GAME_WORD_STAT_BEST_COMBO
#define GAME_WORD_STAT_BEST_COMBO "BEST COMBO"
#endif
#ifndef GAME_WORD_STAT_EXTRA_LIVES
#define GAME_WORD_STAT_EXTRA_LIVES "EXTRA LIVES EARNED"
#endif

/* ---- The arcade screens: high scores, launch, name entry, the demo ---------------- */
#ifndef GAME_WORD_SCORES_NAME
#define GAME_WORD_SCORES_NAME "NAME"   /* the table's column headings */
#endif
#ifndef GAME_WORD_SCORES_SCORE
#define GAME_WORD_SCORES_SCORE "SCORE"
#endif
#ifndef GAME_WORD_SCORES_RUN_OF
#define GAME_WORD_SCORES_RUN_OF "THE RUN OF"   /* before the Daily table's date */
#endif
#ifndef GAME_WORD_LAUNCH_MODE
#define GAME_WORD_LAUNCH_MODE "MODE"
#endif
#ifndef GAME_WORD_LAUNCH_DIFFICULTY
#define GAME_WORD_LAUNCH_DIFFICULTY "DIFFICULTY"
#endif
#ifndef GAME_WORD_LAUNCH_START
#define GAME_WORD_LAUNCH_START "START"
#endif
#ifndef GAME_WORD_LAUNCH_BEST_TODAY
#define GAME_WORD_LAUNCH_BEST_TODAY "BEST TODAY"   /* the Daily mode's best, where the others say GAME_WORD_HI_SCORE */
#endif
#ifndef GAME_WORD_LAUNCH_DEV
#define GAME_WORD_LAUNCH_DEV "DEV: EVERY " GAME_WORD_CRAFT " " GAME_WORD_UNLOCKED   /* Debug builds, F8 */
#endif
#ifndef GAME_WORD_LAUNCH_SPEED
#define GAME_WORD_LAUNCH_SPEED "SPEED"   /* a craft's default line of numbers (a game's GAME_LAUNCH_LINES writes its own) */
#endif
#ifndef GAME_WORD_LAUNCH_SHOT_SPEED
#define GAME_WORD_LAUNCH_SHOT_SPEED "SHOT SPEED"
#endif
#ifndef GAME_WORD_LAUNCH_SHOTS
#define GAME_WORD_LAUNCH_SHOTS "SHOTS"
#endif
#ifndef GAME_WORD_NAME_PROMPT
#define GAME_WORD_NAME_PROMPT "ENTER YOUR INITIALS"
#endif
#ifndef GAME_WORD_NAME_NUMBER
#define GAME_WORD_NAME_NUMBER "NUMBER"   /* "NUMBER 3 IN CLASSIC NORMAL" */
#endif
#ifndef GAME_WORD_NAME_IN
#define GAME_WORD_NAME_IN "IN"
#endif
#ifndef GAME_WORD_NAME_OK
#define GAME_WORD_NAME_OK "OK"   /* after the last letter */
#endif
#ifndef GAME_WORD_DEMO
#define GAME_WORD_DEMO "DEMO"   /* the attract mode's label */
#endif
#ifndef GAME_WORD_DEMO_PRESS
#define GAME_WORD_DEMO_PRESS "PRESS ANY KEY"
#endif

/* ---- The key hints: the line at the foot of each screen --------------------------- */

/* Whole lines, as a game with other keys in mind (a pad first, a mouse)
 * would rewrite them whole. A hint that names another page follows that
 * page's heading. */
#ifndef GAME_WORD_HINT_TITLE
#define GAME_WORD_HINT_TITLE "ARROWS: CHOOSE   SPACE / ENTER: OK   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_SETTINGS
#define GAME_WORD_HINT_SETTINGS "LEFT / RIGHT: CHANGE   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_ACCESS
#define GAME_WORD_HINT_ACCESS GAME_WORD_HINT_SETTINGS
#endif
#ifndef GAME_WORD_HINT_CONTROLS
#define GAME_WORD_HINT_CONTROLS "UP / DOWN: ACTION   LEFT / RIGHT: SLOT   ENTER: CHANGE   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_HOWTO
#define GAME_WORD_HINT_HOWTO "LEFT / RIGHT: PAGE   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_ACHIEVEMENTS
#define GAME_WORD_HINT_ACHIEVEMENTS "UP / DOWN: SCROLL   LEFT / RIGHT: " GAME_WORD_HEAD_STATS "   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_STATS
#define GAME_WORD_HINT_STATS "LEFT / RIGHT: " GAME_WORD_HEAD_ACHIEVEMENTS "   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_HISCORES
#define GAME_WORD_HINT_HISCORES "LEFT / RIGHT: MODE   UP / DOWN: DIFFICULTY   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_LAUNCH
#define GAME_WORD_HINT_LAUNCH "UP / DOWN: CHOOSE   LEFT / RIGHT: CHANGE   ENTER: START   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_NAME_ENTRY
#define GAME_WORD_HINT_NAME_ENTRY "TYPE OR UP / DOWN: LETTER   LEFT / RIGHT: MOVE   ENTER: NEXT / OK   BACKSPACE: BACK"
#endif

/* The accessibility screen's notes (states/access.c): the line under its
 * menu that says what the selected option does. The defaults are an arcade
 * game's; a game whose flashes, colours or HUD are of another kind says so
 * in its own words, and turns off the rows that mean nothing to it with
 * GAME_ACCESS_NO_AUTOFIRE, GAME_ACCESS_NO_COLOUR_AID and
 * GAME_ACCESS_NO_HUD_SIZE (no function: the row is not shown; with
 * GAME_ACCESS_NO_AUTOFIRE the engine never calls world_apply_autofire, so
 * the game needs none). The speed note speaks of high scores only in a game
 * that keeps them (GAME_SCORE_RUN). */
#ifndef GAME_ACCESS_NOTE_FLASHING
#define GAME_ACCESS_NOTE_FLASHING  "SOFTER HIT FLASHES AND EXPLOSIONS - NO FAST BLINKING"
#endif
#ifndef GAME_ACCESS_NOTE_COLOUR_AID
#define GAME_ACCESS_NOTE_COLOUR_AID "ENEMY SHOTS AND DANGER MARKS STAND OUT BY SHAPE - NOT ONLY BY COLOUR"
#endif
#ifndef GAME_ACCESS_NOTE_SPEED
#ifdef GAME_SCORE_RUN
#define GAME_ACCESS_NOTE_SPEED     "THE WHOLE GAME RUNS SLOWER - SLOWED RUNS DO NOT SET A HI SCORE"
#else
#define GAME_ACCESS_NOTE_SPEED     "THE WHOLE GAME RUNS SLOWER"
#endif
#endif
#ifndef GAME_ACCESS_NOTE_AUTOFIRE
#define GAME_ACCESS_NOTE_AUTOFIRE  "FIRE IS HELD FOR YOU WHILE PLAYING"
#endif
#ifndef GAME_ACCESS_NOTE_HUD_SIZE
#define GAME_ACCESS_NOTE_HUD_SIZE  "BIGGER SCORE - LIVES AND POWER-UP TEXT IN GAME"
#endif
#ifndef GAME_ACCESS_NOTE_SHAKE
#define GAME_ACCESS_NOTE_SHAKE     "HOW HARD THE SCREEN SHAKES ON HITS AND EXPLOSIONS"
#endif

/* The list of save slots (ui/slot_list.h, states/slots.c): its two headings
 * and the line under each, what a row says of its slot, why a slot cannot be
 * loaded, the question before one is written over and the keys. A game
 * with its own words for a saved story ("CAMPAIGN", "SUIT") changes them. */
#ifndef GAME_WORD_HEAD_SLOTS_NEW
#define GAME_WORD_HEAD_SLOTS_NEW "NEW GAME"
#endif
#ifndef GAME_WORD_HEAD_SLOTS_LOAD
#define GAME_WORD_HEAD_SLOTS_LOAD "LOAD"
#endif
#ifndef GAME_WORD_SUB_SLOTS_NEW
#define GAME_WORD_SUB_SLOTS_NEW "CHOOSE WHERE THIS GAME IS KEPT"
#endif
#ifndef GAME_WORD_SUB_SLOTS_LOAD
#define GAME_WORD_SUB_SLOTS_LOAD "CHOOSE THE GAME TO GO ON WITH"
#endif
#ifndef GAME_WORD_SLOT
#define GAME_WORD_SLOT "SLOT"                 /* "SLOT 2" */
#endif
#ifndef GAME_WORD_SLOT_TIME
#define GAME_WORD_SLOT_TIME "TIME"            /* "TIME 0:42:10" */
#endif
#ifndef GAME_WORD_SLOT_EMPTY
#define GAME_WORD_SLOT_EMPTY "EMPTY"
#endif
#ifndef GAME_WORD_SLOT_DAMAGED
#define GAME_WORD_SLOT_DAMAGED "RECORD DAMAGED"
#endif
#ifndef GAME_WORD_SLOT_OTHER_VERSION
#define GAME_WORD_SLOT_OTHER_VERSION "RECORD FROM ANOTHER VERSION"
#endif
#ifndef GAME_WORD_SLOT_NOTHING_HERE
#define GAME_WORD_SLOT_NOTHING_HERE "NOTHING IS STORED HERE"        /* LOAD refused: an empty slot */
#endif
#ifndef GAME_WORD_SLOT_CANNOT_READ
#define GAME_WORD_SLOT_CANNOT_READ "THIS RECORD CANNOT BE READ"      /* LOAD refused: a damaged or newer one */
#endif
#ifndef GAME_WORD_SLOT_OVERWRITE
#define GAME_WORD_SLOT_OVERWRITE "OVERWRITE"                         /* "OVERWRITE SLOT 2?" */
#endif
#ifndef GAME_WORD_SLOT_OVERWRITE_NOTE
#define GAME_WORD_SLOT_OVERWRITE_NOTE "WHAT IS STORED THERE IS LOST"
#endif
#ifndef GAME_WORD_SLOT_NO
#define GAME_WORD_SLOT_NO "NO"
#endif
#ifndef GAME_WORD_SLOT_YES
#define GAME_WORD_SLOT_YES "YES"
#endif
#ifndef GAME_WORD_HINT_SLOTS
#define GAME_WORD_HINT_SLOTS "UP / DOWN: SELECT   ENTER: CONFIRM   ESC: BACK"
#endif
#ifndef GAME_WORD_HINT_SLOTS_CONFIRM
#define GAME_WORD_HINT_SLOTS_CONFIRM "LEFT / RIGHT: SELECT   ENTER: CONFIRM   ESC: NO"
#endif
