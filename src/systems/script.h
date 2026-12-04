/* =============================================================================
 * systems/script.h: dialogue, choices and cut-scenes as text, and the runner
 *                   that plays them
 *
 * A game with talk, choices or cut-scenes keeps them as data, in a text
 * file of scenes (the format: docs/script_format.md):
 *
 *     scene 1.3 the_warning
 *     say    mother  "What is this about the window?"
 *     choose son
 *       opt  "It was the ball."          set honest
 *       opt  "It was like that."
 *     if honest
 *       say  mother  "Thank you for telling me."
 *     endif
 *     walk   son  his_room  wait         # a verb of the GAME's own
 *     end
 *
 * Two parts:
 *
 *   script_parse   reads that text (a string in memory) into a Script: an
 *                  array of steps, one pool of the lines' text, and tables
 *                  of NAMES (speakers, flags, and any table the game's
 *                  verbs name) turned into small integers ("interned"), so
 *                  the runner and the game compare numbers, never strings,
 *                  while they play. A mistake is reported as a line number
 *                  and a reason; bad input never crashes it.
 *
 *   ScriptRun      plays ONE scene of a Script, a step at a time. Each tick
 *                  the game hands it a ScriptInput (advance pressed, a
 *                  choice picked, "what you wait for is done") and dt; the
 *                  runner then says what to show and do now: a line and its
 *                  speaker, a list of choices, a goal the player must reach,
 *                  and a short list of COMMANDS for the game to carry out.
 *
 * THE RUNNER OWNS THE CONTROL FLOW; THE GAME OWNS ITS VERBS. The engine's
 * steps are say, choose / opt, wait, set, add, if / else / endif, label /
 * goto, goal, checkpoint and end. Everything else a scene asks of the
 * game (walk, face, a sound, an objective, a journal entry, a camera move)
 * is a VERB the game lists when it parses, with the shape of its arguments:
 *
 *     static const ScriptVerb VERBS[] = {
 *         { "walk",  "actor mark", false },   // walk <actor> <mark> [wait]
 *         { "sound", "event",      false },   // sound <event>
 *         { "bark",  "actor text", false },   // bark <actor> "a line in passing"
 *         { "talk_to", "actor",    true  },   // goal talk_to <actor>
 *     };
 *
 * The parser checks every use of a verb against its shape (a missing or
 * extra argument is an error on its line), interns its names into the
 * tables its shape names ("mark", "event": a table per word), and the
 * runner hands each use to the game as a ScriptCmd: the verb's place in
 * that array and its arguments. A game adds verbs without changing the
 * engine.
 *
 * It is a pure function of the Script, the flags and the inputs (no SDL
 * clock, no drawing, no malloc): the same inputs always give the same
 * scene, so a test plays it headless and a World keeps it in its rules.
 *
 * Who owns what: the Script is filled by script_parse and only READ by the
 * runner (hence 'const Script *'). It is big (about 150 KB): keep it
 * 'static' or in a static World, never on the stack. The verb array is
 * only read during script_parse; nothing in the Script points at it or at
 * the text. The flags (an int per flag name) are an array the CALLER owns;
 * the runner reads and writes them, handed in on each call rather than
 * kept as a pointer, so a ScriptRun is plain data a World can copy (a
 * checkpoint) without the copy pointing into the original.
 *
 * A game's own commands (a story game's walk, face, sound, bark,
 * objective, complete and journal, say) are its verbs.
 *
 * Example (from labs/game/lab_script.c):
 *     s->parsed = script_parse(&g_script, LAB_SCRIPT, VERBS, VERB_COUNT, &err);
 *     script_run_start(&s->run, &g_script, script_find_scene(&g_script, "lab"));
 *     ...each tick, the controls made into a ScriptInput 'si':
 *     script_run_update(run, &g_script, s->flags, SCRIPT_MAX_NAMES, &si, t->dt);
 *     for (int i = 0; i < run->cmd_count; i++) carry_out(s, &run->cmds[i], t);
 *     ...and in carry_out, the game's side of a verb:
 *     } else if (c->verb == VERB_GLOW) {
 *         const int k = lineparse_key(script_arg_name(&g_script, c, 0), GLOW_NAMES, GLOW_COUNT);
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* ---- Sizes ---------------------------------------------------------------
 * Fixed sizes, so a Script is one plain struct (no malloc). */
#define SCRIPT_MAX_STEPS    1024   /* steps in one file, all scenes together */
#define SCRIPT_TEXT_SIZE    32768  /* bytes of quoted text, each '\0'-ended */
#define SCRIPT_MAX_TABLES   8      /* tables of names: actor, flag and the verbs' own */
#define SCRIPT_MAX_NAMES    64     /* names in each table */
#define SCRIPT_NAME_LEN     32     /* a name's bytes, '\0' included */
#define SCRIPT_MAX_SCENES   64     /* scenes in one file */
#define SCRIPT_MAX_OPTIONS  6      /* options in one choice */
#define SCRIPT_MAX_DEPTH    8      /* if inside if, at most this deep */
#define SCRIPT_MAX_LABELS   32     /* labels in one scene */
#define SCRIPT_MAX_LINE     512    /* bytes in one line of the file */
#define SCRIPT_MAX_VERBS    32     /* verbs a game may list */
#define SCRIPT_MAX_ARGS     4      /* arguments of one verb */
#define SCRIPT_MAX_CMDS     16     /* commands handed to the game in one update */
#define SCRIPT_RUN_BUDGET   256    /* steps one update runs at most (a goto loop never hangs) */
#define SCRIPT_ERROR_SIZE   160    /* bytes of an error's message */

/* The two tables every Script has, at these numbers. Others come from the
 * verbs' shapes, in the order they are first named (script_table). */
enum {
    SCRIPT_TABLE_ACTOR = 0,   /* speakers of say and choose ("actor" in a verb's shape) */
    SCRIPT_TABLE_FLAG  = 1    /* story flags: set, add, if, opt ... set ("flag") */
};

/* The verb of a checkpoint's command (ScriptCmd.verb): not a game verb. */
#define SCRIPT_VERB_CHECKPOINT (-1)

/* ---- The game's verbs ---------------------------------------------------- */

/* One verb of the game's own, listed in an array handed to script_parse.
 * 'args' is its shape: one word per argument, separated by spaces:
 *     text      a line in "double quotes"
 *     number    a whole number
 *     <table>   any other word: a NAME, interned into the table of that
 *               name ("actor" and "flag" are the built-in two; "mark",
 *               "event" or any word make a table of the game's)
 * and a '?' at a word's end makes that argument optional ("objective? text":
 * an optional name, then a text). An optional argument is filled when the
 * next word fits it (a quote for a text, a number for a number, any other
 * word for a name) and left out (SCRIPT_ARG_NONE) when it does not.
 * The strings are only read during script_parse. */
typedef struct ScriptVerb {
    const char *word;   /* the step's word: "walk" (letters, digits, _ . -) */
    const char *args;   /* its shape: "actor mark", "text", "" for none */
    bool        goal;   /* true: used only after 'goal' (the player does it, the
                         * scene waits); false: a line of its own (it may end
                         * in 'wait' to wait until the game says it is done) */
} ScriptVerb;

/* What one argument of a command is. */
typedef enum ScriptArgType {
    SCRIPT_ARG_NONE,     /* an optional argument left out */
    SCRIPT_ARG_NAME,     /* value: the name's number in table 'table' */
    SCRIPT_ARG_NUMBER,   /* value: the number */
    SCRIPT_ARG_TEXT      /* value: the text's offset (script_text) */
} ScriptArgType;

/* One argument: plain ints, so a command is plain data (copied, compared). */
typedef struct ScriptArg {
    ScriptArgType type;
    int           table;   /* NAME: which table (script_table); else -1 */
    int           value;   /* see ScriptArgType */
} ScriptArg;

/* One use of a verb: what the game is asked to do. 'verb' is the verb's
 * place in the array the game handed to script_parse (so the game switches
 * on its own enum), or SCRIPT_VERB_CHECKPOINT. */
typedef struct ScriptCmd {
    int       verb;
    int       line;                    /* the file's line it came from (for messages) */
    int       arg_count;               /* the verb's shape's length (left-out ones are NONE) */
    ScriptArg args[SCRIPT_MAX_ARGS];
} ScriptCmd;

/* ---- The steps ----------------------------------------------------------- */

/* What a step does. The comments say which fields of ScriptStep it uses. */
typedef enum ScriptOp {
    SCRIPT_OP_SAY,         /* who: actor or -1; text: the line              (waits) */
    SCRIPT_OP_CHOOSE,      /* who: actor or -1; value: how many OPT steps follow (waits) */
    SCRIPT_OP_OPT,         /* text; who: flag to set or -1; value: its value  */
    SCRIPT_OP_WAIT,        /* seconds                                       (waits) */
    SCRIPT_OP_SET,         /* who: flag; value                                */
    SCRIPT_OP_ADD,         /* who: flag; value: added to it                   */
    SCRIPT_OP_IF,          /* who: flag; cmp, value; jump: where to go if false */
    SCRIPT_OP_ELSE,        /* jump: past the endif (reached at the then-part's end) */
    SCRIPT_OP_GOTO,        /* jump: the label's step                          */
    SCRIPT_OP_GOAL,        /* cmd: the goal verb and its arguments           (waits) */
    SCRIPT_OP_ACTION,      /* cmd: the verb; value: 1 = wait until done (waits if so) */
    SCRIPT_OP_CHECKPOINT,  /* nothing                                         */
    SCRIPT_OP_END          /* the scene is over                               */
} ScriptOp;

/* How an 'if' compares its flag with its value. "if flag" is flag != 0,
 * "if not flag" is flag == 0. */
typedef enum ScriptCmp {
    SCRIPT_CMP_EQ, SCRIPT_CMP_NE, SCRIPT_CMP_LT, SCRIPT_CMP_LE, SCRIPT_CMP_GT, SCRIPT_CMP_GE
} ScriptCmp;

/* One step: a line of the file, made into numbers. Fields a step does not
 * use are -1 (or 0). */
typedef struct ScriptStep {
    ScriptOp  op;
    int       line;     /* the file's line it came from (for messages) */
    int       who;      /* an actor or a flag (see ScriptOp) */
    int       value;    /* a flag's value, an option count, an action's wait */
    ScriptCmp cmp;      /* if: the comparison */
    int       text;     /* an offset into Script.text, or -1 */
    int       jump;     /* if / else / goto: the step to go to */
    float     seconds;  /* wait */
    ScriptCmd cmd;      /* goal and action: the verb and its arguments */
} ScriptStep;

/* One table of names: name[i] is the name whose number is i. */
typedef struct ScriptNames {
    char kind[SCRIPT_NAME_LEN];                    /* the table's own name: "actor", "mark" */
    char name[SCRIPT_MAX_NAMES][SCRIPT_NAME_LEN];
    int  count;
} ScriptNames;

/* A scene: a name and where its steps start. Its steps run up to its last 'end'. */
typedef struct ScriptScene {
    char id[SCRIPT_NAME_LEN];      /* "1.3": how the game asks for it */
    char title[SCRIPT_NAME_LEN];   /* "the_warning" (may be empty) */
    int  first_step;
    int  step_count;               /* its steps: first_step .. first_step + step_count - 1 */
} ScriptScene;

/* A whole parsed file. Filled by script_parse, then read only. */
typedef struct Script {
    ScriptStep  steps[SCRIPT_MAX_STEPS];
    int         step_count;
    char        text[SCRIPT_TEXT_SIZE];   /* every quoted text, back to back */
    int         text_used;
    ScriptNames tables[SCRIPT_MAX_TABLES];
    int         table_count;
    ScriptScene scenes[SCRIPT_MAX_SCENES];
    int         scene_count;
} Script;

/* The first mistake script_parse found: its line (from 1; 0 for a mistake
 * in the verb list itself) and the message, "line 12: why", ready to show. */
typedef struct ScriptError {
    int  line;
    char message[SCRIPT_ERROR_SIZE];
} ScriptError;

/* ---- Parsing ------------------------------------------------------------- */

/* Reads 'text' (a '\0'-ended string, the whole file) into '*out', with the
 * game's 'verb_count' verbs (an array; NULL and 0 for none). Returns true
 * on success. On a mistake returns false, fills '*err' (may be NULL) and
 * leaves '*out' unusable. 'text' and 'verbs' are only read; nothing in
 * '*out' points into them. */
bool script_parse(Script *out, const char *text, const ScriptVerb *verbs, int verb_count, ScriptError *err);

/* The number of the table called 'kind' ("actor", "flag", "mark"), or -1. */
int script_table(const Script *s, const char *kind);

/* A name's number in table 'table', or -1 if the file never used it. */
int script_find_name(const Script *s, int table, const char *name);

/* The text of name 'index' of table 'table', or "" if out of range. */
const char *script_name(const Script *s, int table, int index);

/* A scene's number, found by its id ("1.3") or its title, or -1. */
int script_find_scene(const Script *s, const char *id_or_title);

/* The text at an offset (a step's or an argument's 'text'), or "" for -1. */
const char *script_text(const Script *s, int offset);

/* ---- A command's arguments ----------------------------------------------- */

/* True if argument 'i' was given (not left out, not past the shape's end). */
bool script_arg_given(const ScriptCmd *cmd, int i);

/* Argument 'i' as a name's text ("" if it is not a name). */
const char *script_arg_name(const Script *s, const ScriptCmd *cmd, int i);

/* Argument 'i' as a text ("" if it is not a text). */
const char *script_arg_text(const Script *s, const ScriptCmd *cmd, int i);

/* Argument 'i's value: a name's number, a number, a text's offset; or
 * 'fallback' if it was left out. */
int script_arg_value(const ScriptCmd *cmd, int i, int fallback);

/* ---- Running ------------------------------------------------------------- */

/* What the runner is doing now: what the game shows, what it waits for. */
typedef enum ScriptState {
    SCRIPT_STATE_IDLE,       /* no scene started */
    SCRIPT_STATE_RUNNING,    /* started; the next update runs its steps */
    SCRIPT_STATE_SAYING,     /* show 'speaker' saying 'text'; waits for advance */
    SCRIPT_STATE_CHOOSING,   /* show the options (script_run_option); waits for a choice */
    SCRIPT_STATE_WAITING,    /* waits 'wait_left' seconds */
    SCRIPT_STATE_ACTION,     /* waits for the game to finish 'waiting' (an action ending in 'wait'): done */
    SCRIPT_STATE_GOAL,       /* waits for the player to do 'waiting' (a goal): done */
    SCRIPT_STATE_FINISHED    /* the scene reached an 'end' */
} ScriptState;

/* What the game tells the runner each update. All false / -1: nothing. */
typedef struct ScriptInput {
    bool advance;   /* page on (the confirm button was pressed) */
    int  choice;    /* the option picked (0 = the first), or -1 */
    bool done;      /* the goal, or the action waited on, is done */
} ScriptInput;

/* One scene being played. Plain data: copying it copies the scene's
 * progress (a checkpoint). The fields are READ by the game; only the
 * script_run_* functions change them. */
typedef struct ScriptRun {
    ScriptState state;
    int   scene;            /* the scene being played, or -1 */
    int   pc;               /* the current step (index into Script.steps) */
    int   speaker;          /* SAYING / CHOOSING: the actor, or -1 (no speaker) */
    int   text;             /* SAYING: the line's offset (script_text), or -1 */
    int   line;             /* the file's line of the step it waits on (a lab shows it) */
    int   options_step;     /* CHOOSING: the CHOOSE step; its options follow it */
    int   option_count;     /* CHOOSING: how many options */
    int   chosen;           /* the last option picked in this scene, or -1 */
    float wait_left;        /* WAITING: seconds still to wait */
    ScriptCmd waiting;      /* ACTION / GOAL: what it waits on (verb -1 otherwise) */
    ScriptCmd cmds[SCRIPT_MAX_CMDS];   /* this update's commands, in the file's order */
    int   cmd_count;
} ScriptRun;

/* Starts scene number 'scene' (script_find_scene) from its first step. A
 * bad number leaves the run IDLE. Steps run on the next update. */
void script_run_start(ScriptRun *run, const Script *s, int scene);

/* Moves the scene on by one tick: applies 'in' (may be NULL: no input) to
 * what it was waiting for, counts 'dt' seconds off a wait, then runs steps
 * until one waits, the scene ends, or SCRIPT_RUN_BUDGET steps have run (a
 * loop of gotos with nothing that waits goes on next update: it never
 * hangs). 'flags' holds 'flag_count' ints (at least as many as the flag
 * table's names, or the extra flags read as 0 and are not written).
 * cmds[] holds this update's commands; more than SCRIPT_MAX_CMDS wait for
 * the next update (nothing is lost). An input only answers what was
 * showing BEFORE the update: one press never pages past a line just shown. */
void script_run_update(ScriptRun *run, const Script *s, int *flags, int flag_count,
                       const ScriptInput *in, float dt);

/* SAYING: the line being said; otherwise "". */
const char *script_run_text(const ScriptRun *run, const Script *s);

/* SAYING / CHOOSING: the speaker's name, or "" (none, or another state). */
const char *script_run_speaker(const ScriptRun *run, const Script *s);

/* The text of option 'i' of the current choice, or "" (not choosing / out of range). */
const char *script_run_option(const ScriptRun *run, const Script *s, int i);

/* True once the scene has reached an 'end'. */
bool script_run_finished(const ScriptRun *run);
