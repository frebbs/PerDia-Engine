/* =============================================================================
 * core/project.h: what kind of project this program is: a WORLD, a GAME or
 * a CAMPAIGN
 *
 * The engine builds worlds first (decided 2026-12-03): a place one ENTERS
 * and explores, with no score to beat. A project that wants the arcade
 * flow (a score, lives, high-score tables, the name entry after a run, the
 * attract-mode demo) DECLARES itself a game in its game/game_info.h, and
 * one that is played through (missions, health, saved progress; nothing to
 * beat on a table) a campaign:
 *
 *     #define GAME_KIND_GAME 1         // or:
 *     #define GAME_KIND_CAMPAIGN 1
 *
 * Without either the engine treats the project as a world. Its own screens
 * follow the kind:
 *
 *                               WORLD            CAMPAIGN         GAME
 *   the title's first row       ENTER            PLAY             PLAY
 *   HIGH SCORES, the hi-score
 *   line, the name entry        no               no               with GAME_SCORE_RUN
 *   the attract-mode demo       no               no               yes
 *   ACHIEVEMENTS row, screen    only if asked    yes              yes
 *   the launch screen           if a choice      if a choice      yes
 *   the pause menu's way out    LEAVE            QUIT TO TITLE    QUIT TO TITLE
 *   the title's corner label    WORLD 0.7        VER 0.7          VER 0.7
 *
 * "no" holds even for a project with a GAME_SCORE_RUN hook
 * (FrontFlags.no_scores, .no_demo); "only if asked": with
 * GAME_WORLD_ACHIEVEMENTS (FrontFlags.no_achievements); "if a choice": only
 * with more than one craft in game/ship.h (FrontFlags.no_launch). The
 * words are core/words.h's: GAME_WORD_ENTER and GAME_WORD_LEAVE, a world's;
 * GAME_WORD_PLAY and GAME_WORD_QUIT_TO_TITLE, the other two's; and
 * GAME_WORD_VERSION, which replaces the corner label's word in any kind.
 * A game (GAME_KIND_GAME) keeps every one of those as it always was. A
 * campaign is a kind and not a set of switches because the pieces go
 * together: each alone can still be had (GAME_FRONT_NO_DEMO,
 * GAME_FRONT_NO_LAUNCH, a game without GAME_SCORE_RUN), and the kind is the
 * one line that asks for all of them.
 *
 * THE ONE PLACE: screens and the HUD ask project_kind() or
 * project_is_world() (or the FrontFlags app_front_flags makes from them),
 * never the macros: so what a kind means is decided here and in
 * core/app_front.c only. A project that names both kinds does not build.
 *
 * Pure: the answer is fixed when the program is compiled (the macro is the
 * game's); nothing to own or free.
 *
 * Example (from src/core/app_front.c, app_front_flags):
 *     if (project_kind() != PROJECT_GAME) {
 *         f.no_scores = true;   // a world and a campaign keep no table
 *         f.no_demo = true;     // and play no demo
 *         if (SHIP_COUNT <= 1) f.no_launch = true;
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* The three kinds. PROJECT_WORLD is the default: a project that names
 * neither GAME_KIND_GAME nor GAME_KIND_CAMPAIGN. */
typedef enum ProjectKind {
    PROJECT_WORLD,      /* a place to enter: no score, no lives, no tables, no demo */
    PROJECT_GAME,       /* the arcade flow: GAME_KIND_GAME in game/game_info.h */
    PROJECT_CAMPAIGN,   /* played through: GAME_KIND_CAMPAIGN. No tables, no name entry, no demo; achievements; PLAY and QUIT TO TITLE */
} ProjectKind;

/* This program's kind, from the game's GAME_KIND_GAME or GAME_KIND_CAMPAIGN
 * (neither: a world). */
ProjectKind project_kind(void);

/* True for a world (the default): the same as project_kind() == PROJECT_WORLD. */
bool project_is_world(void);

/* The words the title's corner label shows (ui/theme.h, corner_label): the
 * project's version after a word, "VER 0.66" for a game or a campaign and
 * "WORLD 0.66" for a world; the game's GAME_WORD_VERSION replaces the word
 * (#define GAME_WORD_VERSION "BUILD": "BUILD 0.66"). The string is static,
 * made once: read it, do not free it. */
const char *project_version_label(void);
