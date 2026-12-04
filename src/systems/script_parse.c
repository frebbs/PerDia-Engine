/* =============================================================================
 * systems/script_parse.c: reads a scene script's text into a Script
 *                         (see script.h; the format: docs/script_format.md)
 *
 * How it reads: systems/lineparse.h takes the text one line at a time into
 * a local char array (so the caller's text is never changed, and a '#'
 * comment is already cut off, except inside "quotes"), and cuts it into
 * words from the left. The first word names the step ("say", "if", or one
 * of the game's verbs); a small function per step reads the rest. Names
 * are "interned": looked up in their table, added if new, and replaced by
 * their number. A quoted text is copied into the Script's text pool and
 * replaced by its offset there.
 *
 * Mistakes: the first one stops the parse. lineparse_fail writes it, with
 * its line number, into the caller's ScriptError, and every reader returns
 * false so the mistake travels back up. No input can make it write outside
 * its arrays: every copy checks its room first.
 * ============================================================================= */
#include "systems/script.h"

#include <SDL3/SDL.h>
#include "systems/lineparse.h"

/* One argument of a verb's shape, read once from its 'args' string. */
typedef struct ArgSpec {
    ScriptArgType type;       /* NAME, NUMBER or TEXT */
    int           table;      /* NAME: the table it is interned into */
    bool          optional;   /* the word ended in '?' */
} ArgSpec;

/* Where the parse is. Lives on script_parse's stack for one call (about
 * 2 KB: the labels' names and the verbs' shapes). */
typedef struct Parser {
    Script      *s;            /* BORROWED: the caller's Script being filled */
    LineParse    lp;           /* the line number and the first mistake */
    bool         in_scene;     /* a 'scene' line has been read */
    int          choose_step;  /* the CHOOSE step whose 'opt's may follow, or -1 */
    int          depth;        /* how many 'if's are open */
    int          if_step[SCRIPT_MAX_DEPTH];     /* each open if's step */
    int          else_step[SCRIPT_MAX_DEPTH];   /* its else step, or -1 */
    /* The open scene's labels: a goto may come before its label, so each
     * goto's jump is filled in when the scene closes. */
    char         label[SCRIPT_MAX_LABELS][SCRIPT_NAME_LEN];
    int          label_step[SCRIPT_MAX_LABELS];   /* the step it names, or -1: only used by a goto so far */
    int          label_count;
    const ScriptVerb *verbs;   /* BORROWED: the game's verbs, for this call */
    int          verb_count;
    ArgSpec      spec[SCRIPT_MAX_VERBS][SCRIPT_MAX_ARGS];
    int          spec_count[SCRIPT_MAX_VERBS];
} Parser;

/* The engine's own step words: a game's verb may not take one of them. */
static const char *const BUILT_IN[] = {
    "scene", "say", "choose", "opt", "wait", "set", "add", "if", "else", "endif",
    "label", "goto", "goal", "checkpoint", "end",
};
/* sizeof BUILT_IN / sizeof BUILT_IN[0]: the array's length, worked out by the compiler. */
enum { BUILT_IN_COUNT = (int)(sizeof BUILT_IN / sizeof BUILT_IN[0]) };

/* ---- Words and names ----------------------------------------------------- */

/* A name may hold letters, digits and _ . - only (so a typo such as a
 * missing quote is caught, not taken as a strange name). */
static bool name_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '.' || c == '-';
}

/* Is 'word' a name: 1 to SCRIPT_NAME_LEN - 1 name characters? */
static bool is_name(const char *word)
{
    size_t n = 0;
    for (; word[n] != '\0'; n++) {
        if (!name_char(word[n]) || n + 1 >= SCRIPT_NAME_LEN) return false;
    }
    return n > 0;
}

/* The next word, which must be a name; NULL (and a mistake) if it is
 * missing or holds what a name may not. 'what' names it in the message.
 * The word points into the caller's line (lineparse_word cut it there). */
static const char *take_name_word(Parser *p, char **rest, const char *what)
{
    if (lineparse_peek(*rest) == '"') {
        (void)lineparse_fail(&p->lp, "%s is missing (a text in quotes came first)", what);
        return NULL;
    }
    const char *word = lineparse_word(rest);
    if (word == NULL) {
        (void)lineparse_fail(&p->lp, "%s is missing", what);
        return NULL;
    }
    if (!is_name(word)) {
        (void)lineparse_fail(&p->lp, "'%.40s' cannot be %s (letters, digits, _ . - and at most %d of them)", word,
                             what, SCRIPT_NAME_LEN - 1);
        return NULL;
    }
    return word;
}

/* Fails if anything is left on the line (the comment is already gone). */
static bool expect_end(Parser *p, char **rest)
{
    if (lineparse_peek(*rest) == '\0') return true;
    return lineparse_fail(&p->lp, "unexpected '%.20s' at the end of the line", *rest);
}

/* The number of 'name' in table 'table', added if new. -1 (and a mistake)
 * if the table is full. */
static int intern(Parser *p, int table, const char *name)
{
    ScriptNames *t = &p->s->tables[table];
    for (int i = 0; i < t->count; i++) {
        if (SDL_strcmp(t->name[i], name) == 0) return i;
    }
    if (t->count >= SCRIPT_MAX_NAMES) {
        (void)lineparse_fail(&p->lp, "more than %d names in the table '%s' ('%s')", SCRIPT_MAX_NAMES, t->kind, name);
        return -1;
    }
    /* is_name already kept the name shorter than SCRIPT_NAME_LEN. */
    SDL_strlcpy(t->name[t->count], name, SCRIPT_NAME_LEN);
    return t->count++;
}

/* Reads a name and interns it into 'table': '*index' is its number. */
static bool take_name(Parser *p, char **rest, int table, int *index, const char *what)
{
    const char *word = take_name_word(p, rest, what);
    if (word == NULL) return false;
    *index = intern(p, table, word);
    return *index >= 0;
}

/* Reads a "quoted" text into the Script's text pool; '*offset' is where it starts. */
static bool take_text(Parser *p, char **rest, int *offset)
{
    Script *s = p->s;
    const char *text = lineparse_quoted(&p->lp, rest);
    if (text == NULL) return false;
    const size_t n = SDL_strlen(text);
    if (n == 0) return lineparse_fail(&p->lp, "the text in quotes is empty");
    if ((size_t)s->text_used + n + 1 > SCRIPT_TEXT_SIZE) {
        return lineparse_fail(&p->lp, "the script's text is over %d bytes", SCRIPT_TEXT_SIZE);
    }
    SDL_memcpy(&s->text[s->text_used], text, n + 1);   /* the '\0' too */
    *offset = s->text_used;
    s->text_used += (int)n + 1;
    return true;
}

/* A whole word as an int ("12x" refused). */
static bool take_int(Parser *p, char **rest, int *out, const char *what)
{
    const char *word = lineparse_word(rest);
    if (word == NULL) return lineparse_fail(&p->lp, "%s is missing", what);
    if (!lineparse_whole(word, out)) return lineparse_fail(&p->lp, "'%.20s' is not a whole number", word);
    return true;
}

/* ---- The game's verbs ---------------------------------------------------- */

/* The table called 'kind', added if new; -1 if there is no room. */
static int table_for(Script *s, const char *kind)
{
    for (int i = 0; i < s->table_count; i++) {
        if (SDL_strcmp(s->tables[i].kind, kind) == 0) return i;
    }
    if (s->table_count >= SCRIPT_MAX_TABLES) return -1;
    SDL_strlcpy(s->tables[s->table_count].kind, kind, SCRIPT_NAME_LEN);
    return s->table_count++;
}

/* A mistake in the game's verb list: the program's, not the file's, so it
 * has no line (0) and stops the parse before the text is read. */
static bool verb_fail(Parser *p, const ScriptVerb *v, const char *why)
{
    (void)lineparse_fail(&p->lp, "verb '%.40s': %s", v->word != NULL ? v->word : "(none)", why);
    return false;
}

/* Reads every verb's 'args' into p->spec, making the tables they name. */
static bool read_verbs(Parser *p)
{
    if (p->verb_count < 0 || p->verb_count > SCRIPT_MAX_VERBS || (p->verbs == NULL && p->verb_count > 0)) {
        return lineparse_fail(&p->lp, "a game may list 0 to %d verbs", SCRIPT_MAX_VERBS);
    }
    for (int v = 0; v < p->verb_count; v++) {
        const ScriptVerb *verb = &p->verbs[v];
        if (verb->word == NULL || !is_name(verb->word)) return verb_fail(p, verb, "its word is not a name");
        if (lineparse_key(verb->word, BUILT_IN, BUILT_IN_COUNT) >= 0) return verb_fail(p, verb, "the engine's own step");
        for (int w = 0; w < v; w++) {
            if (SDL_strcmp(p->verbs[w].word, verb->word) == 0) return verb_fail(p, verb, "listed twice");
        }
        char shape[128];   /* a copy: lineparse_word cuts words in place */
        SDL_strlcpy(shape, verb->args != NULL ? verb->args : "", sizeof shape);
        char *rest = shape;
        const char *word = NULL;
        int n = 0;
        while ((word = lineparse_word(&rest)) != NULL) {
            if (n >= SCRIPT_MAX_ARGS) return verb_fail(p, verb, "more arguments than SCRIPT_MAX_ARGS");
            ArgSpec *a = &p->spec[v][n++];
            char kind[SCRIPT_NAME_LEN];
            SDL_strlcpy(kind, word, sizeof kind);
            const size_t len = SDL_strlen(kind);
            a->optional = len > 0 && kind[len - 1] == '?';
            if (a->optional) kind[len - 1] = '\0';
            a->table = -1;
            if (SDL_strcmp(kind, "text") == 0) a->type = SCRIPT_ARG_TEXT;
            else if (SDL_strcmp(kind, "number") == 0) a->type = SCRIPT_ARG_NUMBER;
            else if (!is_name(kind)) return verb_fail(p, verb, "an argument's kind is not a name");
            else {
                a->type = SCRIPT_ARG_NAME;
                a->table = table_for(p->s, kind);
                if (a->table < 0) return verb_fail(p, verb, "more tables of names than SCRIPT_MAX_TABLES");
            }
        }
        p->spec_count[v] = n;
    }
    return true;
}

/* Is what is left of the line exactly the word 'wait'? */
static bool wait_is_last(const char *rest)
{
    while (*rest == ' ' || *rest == '\t' || *rest == '\r') rest++;
    if (SDL_strncmp(rest, "wait", 4) != 0) return false;
    return lineparse_peek(rest + 4) == '\0';
}

/* Does the next word fit an optional argument of type 'type'? */
static bool next_fits(const char *rest, ScriptArgType type)
{
    const char c = lineparse_peek(rest);
    if (c == '\0' || wait_is_last(rest)) return false;
    if (type == SCRIPT_ARG_TEXT) return c == '"';
    if (c == '"') return false;
    if (type == SCRIPT_ARG_NAME) return true;
    char word[16];   /* the next word, copied: it must not be cut unless it is taken */
    size_t n = 0;
    while (*rest == ' ' || *rest == '\t' || *rest == '\r') rest++;
    while (rest[n] != '\0' && rest[n] != ' ' && rest[n] != '\t' && rest[n] != '\r' && n + 1 < sizeof word) {
        word[n] = rest[n];
        n++;
    }
    word[n] = '\0';
    int unused = 0;
    return lineparse_whole(word, &unused);
}

/* Reads verb 'v's arguments into 'cmd', by its shape. */
static bool take_args(Parser *p, char **rest, int v, ScriptCmd *cmd)
{
    cmd->verb = v;
    cmd->line = p->lp.line;
    cmd->arg_count = p->spec_count[v];
    for (int i = 0; i < p->spec_count[v]; i++) {
        const ArgSpec *a = &p->spec[v][i];
        ScriptArg *arg = &cmd->args[i];
        arg->type = SCRIPT_ARG_NONE;
        arg->table = -1;
        arg->value = -1;
        if (a->optional && !next_fits(*rest, a->type)) continue;
        if (!a->optional && wait_is_last(*rest)) {
            return lineparse_fail(&p->lp, "'%s' needs more arguments ('%s')", p->verbs[v].word, p->verbs[v].args);
        }
        bool ok = false;
        if (a->type == SCRIPT_ARG_TEXT) ok = take_text(p, rest, &arg->value);
        else if (a->type == SCRIPT_ARG_NUMBER) ok = take_int(p, rest, &arg->value, "a number");
        else ok = take_name(p, rest, a->table, &arg->value, p->s->tables[a->table].kind);
        if (!ok) return false;
        arg->type = a->type;
        arg->table = a->table;
    }
    return true;
}

/* ---- Steps --------------------------------------------------------------- */

/* A new step at the end of the array, its fields cleared, or NULL (and a
 * mistake) when the array is full. */
static ScriptStep *emit(Parser *p, ScriptOp op)
{
    Script *s = p->s;
    if (s->step_count >= SCRIPT_MAX_STEPS) {
        (void)lineparse_fail(&p->lp, "more than %d steps", SCRIPT_MAX_STEPS);
        return NULL;
    }
    ScriptStep *st = &s->steps[s->step_count++];
    SDL_memset(st, 0, sizeof *st);   /* every byte, padding too: two parses give the same bytes */
    st->op = op;
    st->line = p->lp.line;
    st->who = -1;
    st->cmp = SCRIPT_CMP_NE;
    st->text = -1;
    st->jump = -1;
    st->cmd.verb = -1;
    return st;
}

/* Fills in every goto of the open scene from its labels. */
static bool resolve_gotos(Parser *p, const ScriptScene *sc)
{
    Script *s = p->s;
    for (int i = sc->first_step; i < s->step_count; i++) {
        ScriptStep *st = &s->steps[i];
        if (st->op != SCRIPT_OP_GOTO) continue;
        st->jump = p->label_step[st->value];
        if (st->jump < 0) {
            p->lp.line = st->line;
            return lineparse_fail(&p->lp, "no 'label %s' in scene '%s'", p->label[st->value], sc->id);
        }
    }
    for (int i = 0; i < p->label_count; i++) {
        if (p->label_step[i] >= s->step_count) {
            return lineparse_fail(&p->lp, "'label %s' comes after the scene's last 'end'", p->label[i]);
        }
    }
    return true;
}

/* Is the scene that is open properly closed? Called at 'scene' and at the
 * end of the file. */
static bool close_scene(Parser *p)
{
    if (!p->in_scene) return true;
    Script *s = p->s;
    ScriptScene *sc = &s->scenes[s->scene_count - 1];
    if (p->choose_step >= 0 && s->steps[p->choose_step].value == 0) {
        return lineparse_fail(&p->lp, "'choose' needs at least one 'opt' after it");
    }
    if (p->depth > 0) return lineparse_fail(&p->lp, "scene '%s' has an 'if' with no 'endif'", sc->id);
    if (s->step_count <= sc->first_step || s->steps[s->step_count - 1].op != SCRIPT_OP_END) {
        return lineparse_fail(&p->lp, "scene '%s' does not finish with 'end'", sc->id);
    }
    sc->step_count = s->step_count - sc->first_step;
    return resolve_gotos(p, sc);
}

static bool read_scene(Parser *p, char **rest)
{
    Script *s = p->s;
    if (!close_scene(p)) return false;
    if (s->scene_count >= SCRIPT_MAX_SCENES) return lineparse_fail(&p->lp, "more than %d scenes", SCRIPT_MAX_SCENES);
    ScriptScene *sc = &s->scenes[s->scene_count];
    const char *id = take_name_word(p, rest, "the scene's id");
    if (id == NULL) return false;
    SDL_strlcpy(sc->id, id, sizeof sc->id);
    sc->title[0] = '\0';
    if (lineparse_peek(*rest) != '\0') {
        const char *title = take_name_word(p, rest, "the scene's title");
        if (title == NULL) return false;
        SDL_strlcpy(sc->title, title, sizeof sc->title);
    }
    for (int i = 0; i < s->scene_count; i++) {
        if (SDL_strcmp(s->scenes[i].id, sc->id) == 0) return lineparse_fail(&p->lp, "scene '%s' is named twice", sc->id);
    }
    sc->first_step = s->step_count;
    s->scene_count++;
    p->in_scene = true;
    p->choose_step = -1;
    p->label_count = 0;
    return expect_end(p, rest);
}

/* say [actor] "text": the speaker may be left out (narration). */
static bool read_say(Parser *p, char **rest)
{
    ScriptStep *st = emit(p, SCRIPT_OP_SAY);
    if (st == NULL) return false;
    if (lineparse_peek(*rest) != '"' && !take_name(p, rest, SCRIPT_TABLE_ACTOR, &st->who, "a speaker")) return false;
    return take_text(p, rest, &st->text) && expect_end(p, rest);
}

/* choose [actor]: the options follow on 'opt' lines. */
static bool read_choose(Parser *p, char **rest)
{
    ScriptStep *st = emit(p, SCRIPT_OP_CHOOSE);
    if (st == NULL) return false;
    if (lineparse_peek(*rest) != '\0' && !take_name(p, rest, SCRIPT_TABLE_ACTOR, &st->who, "the one who chooses")) {
        return false;
    }
    p->choose_step = p->s->step_count - 1;
    return expect_end(p, rest);
}

/* set <flag> [value] or add <flag> [value]: the value is 1 if left out. */
static bool read_flag_value(Parser *p, char **rest, ScriptStep *st)
{
    if (!take_name(p, rest, SCRIPT_TABLE_FLAG, &st->who, "a flag")) return false;
    st->value = 1;
    if (lineparse_peek(*rest) != '\0' && !take_int(p, rest, &st->value, "a value")) return false;
    return expect_end(p, rest);
}

/* opt "text" [set <flag> [value]] */
static bool read_opt(Parser *p, char **rest)
{
    if (p->choose_step < 0) return lineparse_fail(&p->lp, "'opt' without a 'choose' before it");
    /* A pointer into the steps array stays valid while more steps are
     * added: the array is part of the Script and never moves. */
    ScriptStep *choose = &p->s->steps[p->choose_step];
    if (choose->value >= SCRIPT_MAX_OPTIONS) return lineparse_fail(&p->lp, "more than %d options", SCRIPT_MAX_OPTIONS);
    ScriptStep *st = emit(p, SCRIPT_OP_OPT);
    if (st == NULL || !take_text(p, rest, &st->text)) return false;
    choose->value++;
    if (lineparse_peek(*rest) == '\0') return true;
    const char *word = lineparse_word(rest);
    if (SDL_strcmp(word, "set") != 0) return lineparse_fail(&p->lp, "after an option's text only 'set <flag>' may come");
    return read_flag_value(p, rest, st);
}

static bool read_wait(Parser *p, char **rest)
{
    ScriptStep *st = emit(p, SCRIPT_OP_WAIT);
    if (st == NULL) return false;
    const char *word = lineparse_word(rest);
    if (word == NULL) return lineparse_fail(&p->lp, "the seconds are missing");
    float v = 0.0f;
    if (!lineparse_decimal(word, &v) || v < 0.0f || v > 3600.0f) {
        return lineparse_fail(&p->lp, "'%.20s' is not a number of seconds (0 to 3600)", word);
    }
    st->seconds = v;
    return expect_end(p, rest);
}

static bool read_set(Parser *p, char **rest)
{
    ScriptStep *st = emit(p, SCRIPT_OP_SET);
    return st != NULL && read_flag_value(p, rest, st);
}

static bool read_add(Parser *p, char **rest)
{
    ScriptStep *st = emit(p, SCRIPT_OP_ADD);
    return st != NULL && read_flag_value(p, rest, st);
}

/* if <flag> | if not <flag> | if <flag> <cmp> <number> */
static bool read_if(Parser *p, char **rest)
{
    static const char *const CMPS[] = { "=", "==", "!=", "<", "<=", ">", ">=" };
    static const ScriptCmp CMP_OF[] = { SCRIPT_CMP_EQ, SCRIPT_CMP_EQ, SCRIPT_CMP_NE, SCRIPT_CMP_LT,
                                        SCRIPT_CMP_LE, SCRIPT_CMP_GT, SCRIPT_CMP_GE };
    if (p->depth >= SCRIPT_MAX_DEPTH) return lineparse_fail(&p->lp, "'if' inside more than %d others", SCRIPT_MAX_DEPTH);
    ScriptStep *st = emit(p, SCRIPT_OP_IF);
    if (st == NULL) return false;
    const char *flag = take_name_word(p, rest, "a flag");
    if (flag == NULL) return false;
    st->cmp = SCRIPT_CMP_NE;   /* "if flag": flag != 0 */
    st->value = 0;
    if (SDL_strcmp(flag, "not") == 0) {
        st->cmp = SCRIPT_CMP_EQ;   /* "if not flag": flag == 0 */
        flag = take_name_word(p, rest, "a flag");
        if (flag == NULL) return false;
    } else if (lineparse_peek(*rest) != '\0') {
        const char *cmp = lineparse_word(rest);
        const int k = lineparse_key(cmp, CMPS, (int)(sizeof CMPS / sizeof CMPS[0]));
        if (k < 0) return lineparse_fail(&p->lp, "'%.20s' is not a comparison (= != < <= > >=)", cmp);
        st->cmp = CMP_OF[k];
        if (!take_int(p, rest, &st->value, "a number")) return false;
    }
    st->who = intern(p, SCRIPT_TABLE_FLAG, flag);
    if (st->who < 0) return false;
    p->if_step[p->depth] = p->s->step_count - 1;
    p->else_step[p->depth] = -1;
    p->depth++;
    return expect_end(p, rest);
}

static bool read_else(Parser *p, char **rest)
{
    if (p->depth == 0) return lineparse_fail(&p->lp, "'else' without an 'if'");
    if (p->else_step[p->depth - 1] >= 0) return lineparse_fail(&p->lp, "a second 'else' for one 'if'");
    if (emit(p, SCRIPT_OP_ELSE) == NULL) return false;
    Script *s = p->s;
    p->else_step[p->depth - 1] = s->step_count - 1;
    s->steps[p->if_step[p->depth - 1]].jump = s->step_count;   /* false: start after the else */
    return expect_end(p, rest);
}

/* endif makes no step: it only says where the open if (or its else) jumps to. */
static bool read_endif(Parser *p, char **rest)
{
    if (p->depth == 0) return lineparse_fail(&p->lp, "'endif' without an 'if'");
    p->depth--;
    Script *s = p->s;
    if (p->else_step[p->depth] >= 0) s->steps[p->else_step[p->depth]].jump = s->step_count;
    else s->steps[p->if_step[p->depth]].jump = s->step_count;
    return expect_end(p, rest);
}

/* The open scene's label called 'name', added (not yet placed) if new; -1 if full. */
static int find_label(Parser *p, const char *name)
{
    for (int i = 0; i < p->label_count; i++) {
        if (SDL_strcmp(p->label[i], name) == 0) return i;
    }
    if (p->label_count >= SCRIPT_MAX_LABELS) {
        (void)lineparse_fail(&p->lp, "more than %d labels in one scene", SCRIPT_MAX_LABELS);
        return -1;
    }
    SDL_strlcpy(p->label[p->label_count], name, SCRIPT_NAME_LEN);
    p->label_step[p->label_count] = -1;
    return p->label_count++;
}

/* label <name>: makes no step; it names the step that comes next. */
static bool read_label(Parser *p, char **rest)
{
    const char *name = take_name_word(p, rest, "the label's name");
    if (name == NULL) return false;
    const int k = find_label(p, name);
    if (k < 0) return false;
    if (p->label_step[k] >= 0) return lineparse_fail(&p->lp, "'label %s' twice in one scene", name);
    p->label_step[k] = p->s->step_count;
    return expect_end(p, rest);
}

/* goto <label>: its jump is filled in when the scene closes (resolve_gotos). */
static bool read_goto(Parser *p, char **rest)
{
    ScriptStep *st = emit(p, SCRIPT_OP_GOTO);
    if (st == NULL) return false;
    const char *name = take_name_word(p, rest, "the label's name");
    if (name == NULL) return false;
    st->value = find_label(p, name);
    return st->value >= 0 && expect_end(p, rest);
}

/* The verb called 'word', or -1. */
static int find_verb(const Parser *p, const char *word)
{
    for (int v = 0; v < p->verb_count; v++) {
        if (SDL_strcmp(p->verbs[v].word, word) == 0) return v;
    }
    return -1;
}

/* goal <verb> <its arguments>: one of the game's goal verbs; always waits. */
static bool read_goal(Parser *p, char **rest)
{
    ScriptStep *st = emit(p, SCRIPT_OP_GOAL);
    if (st == NULL) return false;
    const char *word = take_name_word(p, rest, "the goal");
    if (word == NULL) return false;
    const int v = find_verb(p, word);
    if (v < 0 || !p->verbs[v].goal) return lineparse_fail(&p->lp, "'%s' is not one of the game's goals", word);
    return take_args(p, rest, v, &st->cmd) && expect_end(p, rest);
}

/* <verb> <its arguments> [wait]: one of the game's actions. */
static bool read_action(Parser *p, int v, char **rest)
{
    if (p->verbs[v].goal) return lineparse_fail(&p->lp, "'%s' is a goal: write 'goal %s'", p->verbs[v].word, p->verbs[v].word);
    ScriptStep *st = emit(p, SCRIPT_OP_ACTION);
    if (st == NULL || !take_args(p, rest, v, &st->cmd)) return false;
    if (wait_is_last(*rest)) {
        (void)lineparse_word(rest);
        st->value = 1;
    }
    return expect_end(p, rest);
}

static bool read_checkpoint(Parser *p, char **rest)
{
    return emit(p, SCRIPT_OP_CHECKPOINT) != NULL && expect_end(p, rest);
}

static bool read_end(Parser *p, char **rest)
{
    return emit(p, SCRIPT_OP_END) != NULL && expect_end(p, rest);
}

/* ---- Lines --------------------------------------------------------------- */

/* Reads one line's step, its first word already in 'word'. */
static bool read_step(Parser *p, const char *word, char **rest)
{
    /* A table of the step words and their readers: a pointer to a function
     * is stored like any other value, and called as READERS[i].read(...). */
    static const struct { const char *word; bool (*read)(Parser *, char **); } READERS[] = {
        { "say", read_say },       { "choose", read_choose }, { "opt", read_opt },     { "wait", read_wait },
        { "set", read_set },       { "add", read_add },       { "if", read_if },       { "else", read_else },
        { "endif", read_endif },   { "label", read_label },   { "goto", read_goto },   { "goal", read_goal },
        { "checkpoint", read_checkpoint },                    { "end", read_end },
    };
    /* A 'choose' ends where the first line that is not an 'opt' starts. */
    if (SDL_strcmp(word, "opt") != 0 && p->choose_step >= 0) {
        if (p->s->steps[p->choose_step].value == 0) return lineparse_fail(&p->lp, "'choose' needs at least one 'opt' after it");
        p->choose_step = -1;
    }
    if (SDL_strcmp(word, "scene") == 0) return read_scene(p, rest);
    if (!p->in_scene) return lineparse_fail(&p->lp, "'%.20s' before the first 'scene'", word);
    for (size_t i = 0; i < sizeof READERS / sizeof READERS[0]; i++) {
        if (SDL_strcmp(word, READERS[i].word) == 0) return READERS[i].read(p, rest);
    }
    const int v = find_verb(p, word);
    if (v >= 0) return read_action(p, v, rest);
    return lineparse_fail(&p->lp, "'%.20s' is not a step or one of the game's verbs", word);
}

/* Reads every line of 'text'; false at the first mistake. */
static bool read_lines(Parser *p, const char *text)
{
    char line[SCRIPT_MAX_LINE];
    bool too_long = false;
    while (lineparse_next_line(&p->lp, &text, line, sizeof line, &too_long)) {
        if (too_long) return lineparse_fail(&p->lp, "the line is longer than %d bytes", SCRIPT_MAX_LINE - 1);
        char *rest = line;
        if (lineparse_peek(rest) == '\0') continue;   /* empty, or only a comment */
        const char *word = take_name_word(p, &rest, "a step's name");
        if (word == NULL || !read_step(p, word, &rest)) return false;
    }
    return true;
}

bool script_parse(Script *out, const char *text, const ScriptVerb *verbs, int verb_count, ScriptError *err)
{
    /* Clear the whole Script: no names, steps or scenes left from before. */
    SDL_memset(out, 0, sizeof *out);
    (void)table_for(out, "actor");   /* SCRIPT_TABLE_ACTOR */
    (void)table_for(out, "flag");    /* SCRIPT_TABLE_FLAG */
    /* The Parser is about 2 KB of arrays: static would make the function
     * unsafe to call from two threads, so it stays on the stack, zeroed. */
    Parser p;
    SDL_memset(&p, 0, sizeof p);
    p.s = out;
    p.choose_step = -1;
    p.verbs = verbs;
    p.verb_count = verb_count;
    char scratch[SCRIPT_ERROR_SIZE];   /* where the message goes when the caller wants none */
    lineparse_init(&p.lp, err != NULL ? err->message : scratch, err != NULL ? sizeof err->message : sizeof scratch);

    bool ok = read_verbs(&p);
    if (ok && text == NULL) ok = lineparse_fail(&p.lp, "no text");
    ok = ok && read_lines(&p, text);
    if (ok) {
        /* What is wrong at the end of the file (an open if, a missing 'end')
         * is reported on the last line. */
        if (p.lp.line == 0) p.lp.line = 1;
        if (!p.in_scene) ok = lineparse_fail(&p.lp, "the script has no scene");
        else ok = close_scene(&p);
    }
    if (err != NULL) err->line = ok ? 0 : p.lp.line;
    return ok;
}
