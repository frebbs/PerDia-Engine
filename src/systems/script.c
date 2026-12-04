/* =============================================================================
 * systems/script.c: the scene runner, and finding names, scenes and
 *                   arguments (see script.h; the parser is script_parse.c)
 *
 * How a scene runs: 'pc' (the "program counter") is the step the runner is
 * at. Each update first applies the input to what the runner was waiting
 * for (a line to page on, a choice, a wait, an action or a goal), then runs
 * steps one after another until one of them has to wait (say, choose,
 * wait, goal, an action ending in 'wait') or the scene ends. A game's
 * action and a checkpoint go into run->cmds[] for the game to carry out.
 *
 * A goto may jump back, so a scene can loop. A loop that never waits would
 * run for ever inside one update; instead an update runs at most
 * SCRIPT_RUN_BUDGET steps and goes on from there on the next one, so an
 * update always ends, in the same number of steps for the same inputs.
 * ============================================================================= */
#include "systems/script.h"

#include <SDL3/SDL.h>

/* ---- Finding tables, names, scenes and text ------------------------------ */

int script_table(const Script *s, const char *kind)
{
    for (int i = 0; kind != NULL && i < s->table_count; i++) {
        if (SDL_strcmp(s->tables[i].kind, kind) == 0) return i;
    }
    return -1;
}

int script_find_name(const Script *s, int table, const char *name)
{
    if (table < 0 || table >= s->table_count || name == NULL) return -1;
    const ScriptNames *t = &s->tables[table];
    for (int i = 0; i < t->count; i++) {
        if (SDL_strcmp(t->name[i], name) == 0) return i;
    }
    return -1;
}

const char *script_name(const Script *s, int table, int index)
{
    if (table < 0 || table >= s->table_count || index < 0 || index >= s->tables[table].count) return "";
    return s->tables[table].name[index];
}

int script_find_scene(const Script *s, const char *id_or_title)
{
    if (id_or_title == NULL || id_or_title[0] == '\0') return -1;
    for (int i = 0; i < s->scene_count; i++) {
        if (SDL_strcmp(s->scenes[i].id, id_or_title) == 0 || SDL_strcmp(s->scenes[i].title, id_or_title) == 0) return i;
    }
    return -1;
}

const char *script_text(const Script *s, int offset)
{
    if (offset < 0 || offset >= s->text_used) return "";
    return &s->text[offset];
}

/* ---- A command's arguments ----------------------------------------------- */

bool script_arg_given(const ScriptCmd *cmd, int i)
{
    return i >= 0 && i < cmd->arg_count && i < SCRIPT_MAX_ARGS && cmd->args[i].type != SCRIPT_ARG_NONE;
}

const char *script_arg_name(const Script *s, const ScriptCmd *cmd, int i)
{
    if (!script_arg_given(cmd, i) || cmd->args[i].type != SCRIPT_ARG_NAME) return "";
    return script_name(s, cmd->args[i].table, cmd->args[i].value);
}

const char *script_arg_text(const Script *s, const ScriptCmd *cmd, int i)
{
    if (!script_arg_given(cmd, i) || cmd->args[i].type != SCRIPT_ARG_TEXT) return "";
    return script_text(s, cmd->args[i].value);
}

int script_arg_value(const ScriptCmd *cmd, int i, int fallback)
{
    return script_arg_given(cmd, i) ? cmd->args[i].value : fallback;
}

/* ---- Running ------------------------------------------------------------- */

/* A command that is none: what 'waiting' holds when nothing is waited on. */
static void clear_cmd(ScriptCmd *c)
{
    SDL_memset(c, 0, sizeof *c);
    c->verb = -1;
}

void script_run_start(ScriptRun *run, const Script *s, int scene)
{
    SDL_memset(run, 0, sizeof *run);   /* every byte: two runs of the same inputs compare equal */
    run->state = SCRIPT_STATE_IDLE;
    run->scene = -1;
    run->speaker = -1;
    run->text = -1;
    run->options_step = -1;
    run->chosen = -1;
    clear_cmd(&run->waiting);
    if (scene < 0 || scene >= s->scene_count) return;
    run->scene = scene;
    run->pc = s->scenes[scene].first_step;
    run->state = SCRIPT_STATE_RUNNING;
}

/* A flag's value; a flag outside the caller's array reads as 0. */
static int flag_get(const int *flags, int flag_count, int flag)
{
    return (flags != NULL && flag >= 0 && flag < flag_count) ? flags[flag] : 0;
}

/* Writes a flag; one outside the caller's array is not written. */
static void flag_set(int *flags, int flag_count, int flag, int value)
{
    if (flags != NULL && flag >= 0 && flag < flag_count) flags[flag] = value;
}

static bool compare(int a, ScriptCmp cmp, int b)
{
    switch (cmp) {
    case SCRIPT_CMP_EQ: return a == b;
    case SCRIPT_CMP_NE: return a != b;
    case SCRIPT_CMP_LT: return a < b;
    case SCRIPT_CMP_LE: return a <= b;
    case SCRIPT_CMP_GT: return a > b;
    case SCRIPT_CMP_GE: return a >= b;
    }
    return false;
}

/* Adds a command for the game (a copy). False if this update's list is
 * full: the step then waits for the next update (nothing is lost). */
static bool push_cmd(ScriptRun *run, const ScriptCmd *c)
{
    if (run->cmd_count >= SCRIPT_MAX_CMDS) return false;
    run->cmds[run->cmd_count++] = *c;   /* a struct of ints: copied whole */
    return true;
}

/* Applies the input to what the runner waits for; it then goes on
 * RUNNING if that wait is over. */
static void apply_input(ScriptRun *run, const Script *s, int *flags, int flag_count,
                        const ScriptInput *in, float dt)
{
    switch (run->state) {
    case SCRIPT_STATE_SAYING:
        if (in->advance) run->state = SCRIPT_STATE_RUNNING;
        break;
    case SCRIPT_STATE_CHOOSING: {
        if (in->choice < 0 || in->choice >= run->option_count) break;
        const ScriptStep *opt = &s->steps[run->options_step + 1 + in->choice];
        flag_set(flags, flag_count, opt->who, opt->value);
        run->chosen = in->choice;
        /* The scene goes straight on. The chosen line is not said again:
         * the player has just read and picked it (decided 2026-12-01). */
        run->pc = run->options_step + 1 + run->option_count;
        run->state = SCRIPT_STATE_RUNNING;
        break;
    }
    case SCRIPT_STATE_WAITING:
        run->wait_left -= dt;
        if (run->wait_left <= 0.0f) run->state = SCRIPT_STATE_RUNNING;
        break;
    case SCRIPT_STATE_ACTION:
    case SCRIPT_STATE_GOAL:
        if (in->done) run->state = SCRIPT_STATE_RUNNING;
        break;
    default:
        break;
    }
}

/* Runs one step that does not wait for the player. Returns false if the
 * runner must stop for this update (an action waits, or the command list
 * is full). 'pc' is moved past the step it ran, or to its jump. */
static bool run_step(ScriptRun *run, const ScriptStep *st, int *flags, int flag_count)
{
    static const ScriptCmd CHECKPOINT = { .verb = SCRIPT_VERB_CHECKPOINT, .line = 0, .arg_count = 0 };
    switch (st->op) {
    case SCRIPT_OP_ACTION:
        if (!push_cmd(run, &st->cmd)) return false;
        run->pc++;
        if (st->value == 0) return true;
        run->waiting = st->cmd;
        run->line = st->line;
        run->state = SCRIPT_STATE_ACTION;
        return false;
    case SCRIPT_OP_CHECKPOINT:
        if (!push_cmd(run, &CHECKPOINT)) return false;
        run->cmds[run->cmd_count - 1].line = st->line;
        break;
    case SCRIPT_OP_SET:
        flag_set(flags, flag_count, st->who, st->value);
        break;
    case SCRIPT_OP_ADD:
        flag_set(flags, flag_count, st->who, flag_get(flags, flag_count, st->who) + st->value);
        break;
    case SCRIPT_OP_IF:
        run->pc = compare(flag_get(flags, flag_count, st->who), st->cmp, st->value) ? run->pc + 1 : st->jump;
        return true;
    case SCRIPT_OP_ELSE:
    case SCRIPT_OP_GOTO:
        run->pc = st->jump;
        return true;
    default:   /* OPT is never run on its own: a choice jumps past its options */
        break;
    }
    run->pc++;
    return true;
}

/* Runs one step that may make the scene wait. True if it did (or ended):
 * the update stops there. */
static bool run_waiting_step(ScriptRun *run, const ScriptStep *st)
{
    switch (st->op) {
    case SCRIPT_OP_SAY:
        run->speaker = st->who;
        run->text = st->text;
        run->pc++;
        run->state = SCRIPT_STATE_SAYING;
        break;
    case SCRIPT_OP_CHOOSE:
        run->speaker = st->who;
        run->options_step = run->pc;
        run->option_count = st->value;
        run->state = SCRIPT_STATE_CHOOSING;
        break;
    case SCRIPT_OP_WAIT:
        run->pc++;
        if (st->seconds <= 0.0f) return false;
        run->wait_left = st->seconds;
        run->state = SCRIPT_STATE_WAITING;
        break;
    case SCRIPT_OP_GOAL:
        run->waiting = st->cmd;
        run->pc++;
        run->state = SCRIPT_STATE_GOAL;
        break;
    case SCRIPT_OP_END:
        run->state = SCRIPT_STATE_FINISHED;
        break;
    default:
        return false;
    }
    run->line = st->line;
    return true;
}

/* Runs steps from 'pc' until one waits, the scene ends, or the budget is spent. */
static void run_steps(ScriptRun *run, const Script *s, int *flags, int flag_count)
{
    run->speaker = -1;
    run->text = -1;
    clear_cmd(&run->waiting);
    for (int spent = 0; spent < SCRIPT_RUN_BUDGET; spent++) {
        if (run->pc < 0 || run->pc >= s->step_count) {
            run->state = SCRIPT_STATE_FINISHED;   /* ran off the steps: only a damaged Script can */
            return;
        }
        const ScriptStep *st = &s->steps[run->pc];
        if (run_waiting_step(run, st)) return;
        if (st->op == SCRIPT_OP_WAIT) continue;   /* a wait of 0 seconds: on at once */
        if (!run_step(run, st, flags, flag_count)) return;
    }
    /* The budget is spent: still RUNNING, the next update goes on from 'pc'. */
}

void script_run_update(ScriptRun *run, const Script *s, int *flags, int flag_count,
                       const ScriptInput *in, float dt)
{
    static const ScriptInput NO_INPUT = { .advance = false, .choice = -1, .done = false };
    run->cmd_count = 0;
    if (run->state == SCRIPT_STATE_IDLE || run->state == SCRIPT_STATE_FINISHED) return;
    apply_input(run, s, flags, flag_count, in != NULL ? in : &NO_INPUT, dt);
    if (run->state == SCRIPT_STATE_RUNNING) run_steps(run, s, flags, flag_count);
}

const char *script_run_text(const ScriptRun *run, const Script *s)
{
    return run->state == SCRIPT_STATE_SAYING ? script_text(s, run->text) : "";
}

const char *script_run_speaker(const ScriptRun *run, const Script *s)
{
    if (run->state != SCRIPT_STATE_SAYING && run->state != SCRIPT_STATE_CHOOSING) return "";
    return script_name(s, SCRIPT_TABLE_ACTOR, run->speaker);
}

const char *script_run_option(const ScriptRun *run, const Script *s, int i)
{
    if (run->state != SCRIPT_STATE_CHOOSING || i < 0 || i >= run->option_count) return "";
    return script_text(s, s->steps[run->options_step + 1 + i].text);
}

bool script_run_finished(const ScriptRun *run)
{
    return run->state == SCRIPT_STATE_FINISHED;
}
