/* =============================================================================
 * core/playtest.h: playtests by agents: a goal, a player that pursues it,
 * and a report of what happened
 *
 * A PLAYTEST runs a game's World headless (no window, no GPU, no sound) from
 * a named LEVEL, with a player seated by a named AGENT (input/agent.h: it
 * gives the same Input a person does) pursuing a named GOAL, until the goal
 * is met or failed, the game is over, or its time runs out. Every tick is
 * recorded on a tape (input/tape_file.h), so any run can be played again,
 * in a window too (PERDIA_REPLAY), and looked at.
 *
 * WHAT THE GAME SAYS (a PlaytestGame, returned by the game's GAME_PLAYTEST
 * hook in game/game_info.h; a game without it offers no playtest, and its
 * tapes still record and replay):
 *   its LEVELS by name, each a way to start the World ("halls", "courtyard");
 *   its GOALS by name, each with a check of the World (met, failed, going)
 *     and a time limit ("exit": the exit pad reached, failed at game over);
 *   its own AGENTS by name, made for a goal and a seed (a first-person game
 *     seats systems/seeker3d.h's walker); the engine adds "bot" (the game's
 *     attract-mode bot), "random" (chance: presses and turns at random) and
 *     "idle" (nothing held), so every game can compare against them;
 *   a READOUT of each tick for the report (PlaytestState: alive, where,
 *     health, the foes' health, the place's name, the walk left to the
 *     goal), what its events count as (a kill, a pickup, a harm), and,
 *     optionally, why no way leads on (for a stuck run).
 *
 * WHAT THE REPORT HOLDS (PlaytestReport), all from the World and its
 * events, never from the agent, so a replay of the tape gives the same
 * report byte for byte: the ticks, whether each of the game's goals was met
 * or failed and when, the deaths and what caused each (the last harm before
 * the health fell), damage taken and given, shots and hits, kills,
 * pickups, the route (each place entered, and when), a track of the
 * player's position once a second, where it got STUCK, and the run's
 * fingerprint (core/players.h) and its tape's name.
 *
 * STUCK (decided 2026-12-19): the goal's remaining walk (the readout's
 * 'remaining') has not fallen PLAYTEST_STUCK_GAIN metres below its best for
 * PLAYTEST_STUCK_SECONDS while the player is alive, the game going and the
 * goal still open. A jump of the walk upwards (a new target: the key taken,
 * a respawn) starts a new best. When no way leads to the goal at all, the
 * walk is PLAYTEST_FAR, which never gets shorter: stuck after the same
 * time (a moment off the map, in the air, is no finding). Each stuck episode is
 * kept with its place and the game's reason (nav3d_why's words, for a game
 * on the walking map). The numbers are tuned, not derived: 8 s is longer
 * than a door takes to open and a walker's chase lasts round a corner.
 *
 * Determinism: nothing here reads a clock, the frame rate or thread timing;
 * the report is not game state and is never read by a World. The command's
 * speed (ticks a second) is printed beside the summary, never written into
 * a report.
 *
 * Ownership: a PlaytestGame is the game's static data (its functions and
 * tables live as long as the program). A PlaytestWatch and its report are
 * plain data the caller owns (large: keep them static). playtest_run uses
 * a static World of its own: one run at a time.
 *
 * Example (from src/core/playtest_command.c: a tape played again, its report printed):
 *     PlaytestSpec spec = playtest_spec(g, f.info.level, f.info.goal, f.info.agent, f.info.setup.seed);
 *     spec.replay = &f.tape;
 *     print = playtest_run(g, &spec, &watch, NULL);
 *     if (playtest_report_text(&watch.report, text, sizeof text) > 0) printf("%s", text);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "core/events.h"
#include "input/agent.h"
#include "render3d/math3d.h"   /* Vec3 (header-only arithmetic, in core) */

struct World;
struct GameSetup;

/* ---- What the game offers -------------------------------------------------------- */

/* A goal's state at a tick. */
typedef enum PlaytestGoalState { PLAYTEST_GOING, PLAYTEST_MET, PLAYTEST_FAILED } PlaytestGoalState;

/* One of the game's goals: its name, a line saying what it means, the run's
 * time limit for it, and its check: asked after every tick with the World
 * (only read) and the seconds run. Met once is met: the report keeps the
 * first tick it was. */
typedef struct PlaytestGoal {
    const char *name;     /* a word: "exit" (string literals: never freed) */
    const char *what;     /* "reach the exit pad (the red key opens the way)" */
    float       seconds;  /* the run's time limit for this goal */
    PlaytestGoalState (*check)(const struct World *w, float seconds);
} PlaytestGoal;

/* One of the game's levels: a way to start the World from a setup. */
typedef struct PlaytestLevel {
    const char *name;
    const char *what;
    void (*start)(struct World *w, const struct GameSetup *setup);
} PlaytestLevel;

/* One of the game's own agents, made for goal 'goal' (an index into the
 * game's goals) and the run's seed. The Agent's state is the game's (a
 * static of its own): one run at a time. */
typedef struct PlaytestAgentKind {
    const char *name;
    const char *what;
    Agent (*make)(int goal, Uint64 seed);
} PlaytestAgentKind;

/* What an event counts as in a report (PlaytestGame.event). */
typedef enum PlaytestCount {
    PLAYTEST_COUNT_NONE,
    PLAYTEST_COUNT_KILL,     /* a foe defeated */
    PLAYTEST_COUNT_PICKUP,   /* something picked up */
    PLAYTEST_COUNT_SECRET,   /* a secret found */
    PLAYTEST_COUNT_HARM,     /* something that may hurt the player: its label names a death's cause */
} PlaytestCount;

/* The less a walk is, metres (PlaytestState.remaining): this or more means
 * no way leads there. */
#define PLAYTEST_FAR 1.0e29f

/* The game's readout of one tick, for the report only. */
typedef struct PlaytestState {
    bool        playing;      /* the run goes on (false: the game is over) */
    bool        alive;        /* the player can act */
    Vec3        at;           /* the player's feet */
    int         health;       /* the player's health: a fall counts as damage taken */
    int         foes_health;  /* every foe's health added up: a fall counts as damage given */
    const char *place;        /* the place's name (a string literal), or NULL */
    float       remaining;    /* metres of walk left to where the goal wants the player now; < 0: nowhere now (no stuck); PLAYTEST_FAR: no way */
} PlaytestState;

/* A game's playtest: its tables and hooks. 'event' and 'why' and 'begin'
 * may be NULL; the rest are needed. */
typedef struct PlaytestGame {
    const PlaytestLevel     *levels;
    int                      level_count;
    const PlaytestGoal      *goals;
    int                      goal_count;
    const PlaytestAgentKind *agents;
    int                      agent_count;
    void (*begin)(const struct World *w);                                     /* after a level has started: the game's readout gets ready */
    void (*read)(const struct World *w, int goal, PlaytestState *out);        /* after every tick */
    PlaytestCount (*event)(const GameEvent *e, const char **label);          /* what an event counts as; '*label' a harm's name */
    void (*why)(const struct World *w, int goal, char *text, size_t size);    /* why the goal's walk does not get shorter */
} PlaytestGame;

/* ---- The report --------------------------------------------------------------------- */

enum {
    PLAYTEST_WORD = 32,
    PLAYTEST_WHY = 160,
    PLAYTEST_GOALS_MAX = 8,
    PLAYTEST_DEATHS_MAX = 16,
    PLAYTEST_STUCK_MAX = 16,
    PLAYTEST_ROUTE_MAX = 64,
    PLAYTEST_TRACK_MAX = 900,   /* one position a second: 15 minutes */
};

#define PLAYTEST_STUCK_SECONDS 8.0f   /* no progress this long: stuck (tuned) */
#define PLAYTEST_STUCK_GAIN    0.5f   /* metres the walk must fall to count as progress (tuned) */
#define PLAYTEST_NEW_LEG       4.0f   /* metres the walk may rise before it counts as a new target (tuned) */
#define PLAYTEST_HARM_SECONDS  2.0f   /* a harm this recent is the cause of a fall in health */

/* How a run ended. */
typedef enum PlaytestEnd { PLAYTEST_END_RUNNING, PLAYTEST_END_MET, PLAYTEST_END_FAILED, PLAYTEST_END_GAME_OVER, PLAYTEST_END_TIME } PlaytestEnd;

typedef struct PlaytestGoalResult {
    char              name[PLAYTEST_WORD];
    PlaytestGoalState state;
    int               tick;   /* when it was met or failed; -1 going */
} PlaytestGoalResult;

typedef struct PlaytestDeath {
    int  tick;
    Vec3 at;
    char place[PLAYTEST_WORD];
    char cause[PLAYTEST_WORD * 2];
} PlaytestDeath;

typedef struct PlaytestStuck {
    int  tick;      /* when it began: the last progress was PLAYTEST_STUCK_SECONDS before */
    int  ticks;     /* how long it lasted (to the run's end if it did not end) */
    Vec3 at;
    char place[PLAYTEST_WORD];
    char why[PLAYTEST_WHY];
} PlaytestStuck;

typedef struct PlaytestVisit {
    int  tick;
    char place[PLAYTEST_WORD];
} PlaytestVisit;

/* What happened in one run. Plain data, every byte written (zeroed first). */
typedef struct PlaytestReport {
    char   game[PLAYTEST_WORD * 2], game_version[PLAYTEST_WORD], engine[PLAYTEST_WORD];
    char   level[PLAYTEST_WORD], goal[PLAYTEST_WORD], agent[PLAYTEST_WORD];
    Uint64 seed;
    int    tick_rate;
    int    ticks;                  /* ticks run */
    PlaytestGoalState result;      /* the pursued goal's */
    int    result_tick;            /* when it was met or failed; -1 */
    PlaytestEnd end;
    PlaytestGoalResult goals[PLAYTEST_GOALS_MAX];   /* every goal of the game, checked on every tick */
    int    goal_count;
    PlaytestDeath deaths[PLAYTEST_DEATHS_MAX];
    int    death_count;            /* all of them; the first PLAYTEST_DEATHS_MAX are kept */
    int    damage_taken, damage_given, shots, hits, kills, pickups, secrets;
    PlaytestVisit route[PLAYTEST_ROUTE_MAX];
    int    route_count;            /* all of them; the first PLAYTEST_ROUTE_MAX are kept */
    PlaytestStuck stuck[PLAYTEST_STUCK_MAX];
    int    stuck_count;            /* all of them; the first PLAYTEST_STUCK_MAX are kept */
    int    stuck_ticks;            /* ticks spent stuck in all */
    Vec3   track[PLAYTEST_TRACK_MAX];
    int    track_count;
    int    events_dropped;         /* events the World's queue had no room for */
    Uint64 print;                  /* the run's fingerprint */
    char   tape[PLAYTEST_WORD * 2];/* the tape's file name, or "" */
} PlaytestReport;

/* The observer that fills a report, tick by tick, from the readout and the
 * events (never from the agent). 'report' is public; the rest is its own. */
typedef struct PlaytestWatch {
    PlaytestReport report;
    int    goal;                 /* the pursued goal's index */
    bool   had_state;
    PlaytestState last;          /* the last tick's readout ('place' borrowed from the game) */
    bool   have_best;            /* a leg is being judged */
    float  best;                 /* the best remaining walk of this leg */
    int    best_tick;
    bool   stuck_open;           /* a stuck episode is going on */
    const char *harm;            /* the last harm's label (borrowed from the game) */
    int    harm_tick;
    const char *hurt_by;         /* what last took health */
} PlaytestWatch;

/* Empties 'watch' and its report for a run: the game's goals' names (only
 * read), the pursued goal 'goal', and the head's words (copied). */
void playtest_watch_start(PlaytestWatch *watch, const PlaytestGame *game, int goal, const char *level, const char *agent, Uint64 seed);

/* One tick seen: the readout 'st', the tick's 'count' events (only read),
 * every goal's state now (game->goal_count of them). Returns true when a
 * stuck episode began this tick: the caller then hands the game's reason
 * to playtest_watch_why. */
bool playtest_watch_tick(PlaytestWatch *watch, const PlaytestGame *game, const PlaytestState *st, const GameEvent *events, int count,
                         const PlaytestGoalState *goals);

/* The reason for the stuck episode that just began ('text' copied). */
void playtest_watch_why(PlaytestWatch *watch, const char *text);

/* The end: how the run ended, and its fingerprint. */
void playtest_watch_end(PlaytestWatch *watch, PlaytestEnd end, Uint64 print);

/* ---- Running ------------------------------------------------------------------------- */

/* One run's choices. */
typedef struct PlaytestSpec {
    int    level, goal;           /* indices into the game's tables */
    char   agent[PLAYTEST_WORD];  /* the agent's name: the game's, "bot", "random" or "idle" */
    Uint64 seed;
    int    max_ticks;             /* 0: the goal's time limit */
    const InputTape *replay;      /* not NULL: player 0 plays this tape (BORROWED) instead of the agent */
    const char *dump;             /* not NULL: a folder (BORROWED) where the World is dumped as the run ends, with the
                                   * walkers' decisions (core/world_open.h, world_open_write: a game that describes its World) */
} PlaytestSpec;

/* The index of the level, goal or agent named 'name' in the game's tables
 * (agents: the game's, then "bot", "random", "idle" after them), or -1. */
int playtest_find_level(const PlaytestGame *game, const char *name);
int playtest_find_goal(const PlaytestGame *game, const char *name);
bool playtest_agent_known(const PlaytestGame *game, const char *name);

/* A spec from names (an unknown name: index -1 or an unknown agent;
 * playtest_run refuses it). */
PlaytestSpec playtest_spec(const PlaytestGame *game, const char *level, const char *goal, const char *agent, Uint64 seed);

/* The setup a playtest starts from for 'seed': the game's first mode, normal
 * difficulty, full speed, no cheat ('out' zeroed first). */
void playtest_setup(struct GameSetup *out, Uint64 seed);

/* The ticks a spec runs at most. */
int playtest_ticks(const PlaytestGame *game, const PlaytestSpec *spec);

/* Plays one run headless: starts the level, seats the agent (or the replay),
 * and ticks until the pursued goal is met or failed, the game is over, or
 * playtest_ticks; the watch fills its report. A replay plays every tick of
 * its tape (a run recorded in the window may have gone on past its goal),
 * and its report's end is the first the run reached. 'record' (may be NULL) gets
 * every tick's inputs (its 'players' must be 1). Returns the fingerprint
 * (also in the report); 0 for a spec that names nothing known. */
Uint64 playtest_run(const PlaytestGame *game, const PlaytestSpec *spec, PlaytestWatch *watch, InputTape *record);

/* ---- The report as text ---------------------------------------------------------------- */

/* The report for a person (and an agent) to read, into 'out' ('size'
 * bytes); and the same as JSON for a program. Each returns its length, 0
 * when it did not fit. Only reads the report. */
size_t playtest_report_text(const PlaytestReport *r, char *out, size_t size);
size_t playtest_report_json(const PlaytestReport *r, char *out, size_t size);

/* The words of a goal state and of an end ("met", "failed", "going";
 * "goal met", "game over", "time up"...). */
const char *playtest_state_name(PlaytestGoalState s);
const char *playtest_end_name(PlaytestEnd e);

/* ---- The command ------------------------------------------------------------------------- */

/* The game's program run as a tool (src/main.c, before any window):
 *   --playtest [--level L] [--goal G] [--agent A] [--seeds N] [--seed S]
 *              [--seconds T] [--out DIR]   N runs, reports and tapes in DIR, a summary;
 *   --playtest --list                       the levels, goals and agents;
 *   --replay FILE                           a tape played headless, its fingerprint compared.
 * Returns the program's exit code (0 done; 1 a replay that ended in another
 * World; 2 a usage mistake; 3 a file that could not be read or written; 4 a
 * tape refused: it does not fit this program, the reason printed). */
int playtest_main(int argc, char **argv);
