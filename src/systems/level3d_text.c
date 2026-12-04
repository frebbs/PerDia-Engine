/* =============================================================================
 * systems/level3d_text.c: the level reader's passes (see level3d_text.h)
 *
 * The game's tables are checked first (a mistake there is the game's code,
 * not the file: line 0). Then the text is read twice by the same code
 * (run_pass): the first pass writes nothing and finds every mistake; the
 * second fills the arrays. With a check of the game's own
 * (Level3Words.check) the second pass fills arrays ALLOCATED here, the
 * check looks at them, and only a level it passes is copied into the
 * caller's: so the caller's level is untouched by any refusal.
 *
 * Three statements run OTHER statements and live here: 'repeat' (the rest
 * of its line, several times, a step apart), 'define' ... 'end' (lines
 * kept under a name: only where they start in the text is remembered) and
 * 'place' (those lines run at a place). All three work by moving the
 * origin, which every statement adds to the places it reads.
 *
 * The records are read in level3d_text_values.c, the solids in
 * level3d_text_solids.c, the rooms and walls in level3d_text_rooms.c.
 * ============================================================================= */
#include "systems/level3d_text.h"

#include <SDL3/SDL.h>
#include "systems/level3d_text_internal.h"

/* The reader's own statements. The enum is the table's order. */
enum { S_BOX, S_BLOCK, S_PRISM, S_RAMP, S_CUT, S_STEPS, S_ROOM, S_WALL, S_GAP, S_OPEN, S_DEFAULT, S_ORIGIN, S_LIGHT, S_SPOT, S_SPAWN,
       S_POINT, S_AREA, S_SET, S_REPEAT, S_DEFINE, S_END, S_PLACE, S_COUNT };
static const char *const STATEMENTS[S_COUNT] = { "box",    "block", "prism", "ramp",  "cut",   "steps", "room", "wall",
                                                 "gap",    "open",  "default", "origin", "light", "spot",  "spawn", "point",
                                                 "area",   "set",   "repeat", "define", "end",   "place" };

static bool statement(L3Parse *p, const char *word, char *rest);

/* ---- Small pieces -------------------------------------------------------- */

bool level3_internal_same(const char *a, const char *b)
{
    return SDL_strcmp(a, b) == 0;
}

bool level3_internal_name_ok(const char *word)
{
    size_t n = 0;
    for (; word[n] != '\0'; n++) {
        const char c = word[n];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return n > 0 && n < (size_t)LEVEL3_NAME_LEN;
}

/* Writes a mistake that has no line (the game's tables, the file) into
 * '*err' and returns false. */
static bool fail_plain(Level3Error *err, SDL_PRINTF_FORMAT_STRING const char *fmt, ...) SDL_PRINTF_VARARG_FUNC(2);
static bool fail_plain(Level3Error *err, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    err->line = 0;
    SDL_vsnprintf(err->message, sizeof err->message, fmt, args);   /* sizeof: the array inside the struct, all of it */
    va_end(args);
    return false;
}

bool level3_refuse(Level3Error *err, int line, const char *fmt, ...)
{
    if (err == NULL) return false;
    char reason[LEVEL3_ERROR_SIZE];
    va_list args;
    va_start(args, fmt);
    SDL_vsnprintf(reason, sizeof reason, fmt, args);
    va_end(args);
    err->line = SDL_max(line, 0);
    if (line > 0) SDL_snprintf(err->message, sizeof err->message, "line %d: %s", line, reason);   /* the form lineparse_fail writes */
    else SDL_strlcpy(err->message, reason, sizeof err->message);
    return false;
}

bool level3_internal_num(L3Parse *p, char **rest, const char *stmt, const char *what, float *out)
{
    const char *word = lineparse_word(rest);
    if (word == NULL) return lineparse_fail(&p->lp, "'%s': %s is missing", stmt, what);
    if (!lineparse_decimal(word, out)) return lineparse_fail(&p->lp, "'%s': %s must be a number, not '%s'", stmt, what, word);
    return true;
}

bool level3_internal_vec(L3Parse *p, char **rest, const char *stmt, const char *what, Vec3 *out)
{
    return level3_internal_num(p, rest, stmt, what, &out->x) && level3_internal_num(p, rest, stmt, what, &out->y) &&
           level3_internal_num(p, rest, stmt, what, &out->z);
}

bool level3_internal_material(L3Parse *p, char **rest, const char *after, L3Mat *out)
{
    const char *word = lineparse_word(rest);
    if (word == NULL) return lineparse_fail(&p->lp, "a material is missing after '%s'", after);
    for (int i = 0; i < p->words->material_count; i++) {
        if (level3_internal_same(word, p->words->materials[i].word)) {
            *out = (L3Mat){ true, p->words->materials[i].id };
            return true;
        }
    }
    return lineparse_fail(&p->lp, "unknown material '%s'", word);
}

bool level3_internal_unknown(L3Parse *p, const char *stmt, const char *word)
{
    return lineparse_fail(&p->lp, "'%s' does not take '%s'", stmt, word);
}

bool level3_internal_end(L3Parse *p, char **rest, const char *stmt)
{
    const char *more = lineparse_word(rest);
    return more == NULL ? true : level3_internal_unknown(p, stmt, more);
}

/* ---- The game's tables, checked before any text is read ------------------ */

/* The words of a table one after another: every table's record (a
 * Level3Word, a Level3Key, a Level3Kind, a Level3RecordKind) starts with
 * the word's pointer, 'stride' bytes apart. 'base' is a 'const char *' so
 * that adding to it counts bytes; the record's first field is then read as
 * a pointer to a string. */
static const char *word_at(const void *table, size_t stride, int i)
{
    const char *base = (const char *)table;
    const char *word = NULL;
    SDL_memcpy(&word, base + stride * (size_t)i, sizeof word);   /* sizeof word: one pointer */
    return word;
}

static bool check_table(const char *what, const void *table, size_t stride, int count, Level3Error *err)
{
    if (count < 0 || (count > 0 && table == NULL)) return fail_plain(err, "the game's table of %s is NULL or has a bad count", what);
    for (int i = 0; i < count; i++) {
        const char *word = word_at(table, stride, i);
        if (word == NULL || !level3_internal_name_ok(word)) return fail_plain(err, "the game's table of %s: word %d is not a name", what, i);
        for (int k = 0; k < i; k++) {
            if (level3_internal_same(word, word_at(table, stride, k))) return fail_plain(err, "the game's table of %s has '%s' twice", what, word);
        }
    }
    return true;
}

/* A table of keys: its words, and what each key says it takes. 'flags'
 * false: a LEVEL3_FLAG has no place in it (a record's fields). */
static bool check_keys(const char *what, const Level3Key *keys, int count, bool flags, Level3Error *err)
{
    if (!check_table(what, keys, sizeof *keys, count, err)) return false;
    for (int i = 0; i < count; i++) {
        const Level3Key *k = &keys[i];
        switch (k->kind) {
        case LEVEL3_NUMBERS:
            if (k->min < 1 || k->max < k->min || k->max > LEVEL3_MAX_NUMBERS) {
                return fail_plain(err, "the game's table of %s: '%s' must take 1 to %d numbers (its least not above its most)", what, k->word, LEVEL3_MAX_NUMBERS);
            }
            break;
        case LEVEL3_WORD:
            if (k->word_count < 1) return fail_plain(err, "the game's table of %s: '%s' has no list of words", what, k->word);
            if (!check_table(k->word, k->words, sizeof *k->words, k->word_count, err)) return false;
            break;
        case LEVEL3_NAME:
        case LEVEL3_TEXT: break;
        case LEVEL3_FLAG:
            if (flags) break;
            return fail_plain(err, "the game's table of %s: '%s' is a flag, which only a key can be", what, k->word);
        default: return fail_plain(err, "the game's table of %s: '%s' has an unknown kind", what, k->word);
        }
    }
    return true;
}

/* The kinds of thing and the keys of things and lights. */
static bool check_kinds(const Level3Words *w, Level3Error *err)
{
    if (!check_table("kinds", w->kinds, sizeof *w->kinds, w->kind_count, err) || !check_keys("keys", w->keys, w->key_count, true, err) ||
        !check_keys("light keys", w->light_keys, w->light_key_count, true, err)) {
        return false;
    }
    for (int i = 0; i < w->light_key_count; i++) {
        if (level3_internal_light_word(w->light_keys[i].word)) return fail_plain(err, "the game's light key '%s' is a word of the level format", w->light_keys[i].word);
    }
    for (int i = -1; i < w->kind_count; i++) {   /* -1: the shared keys; then each kind's own */
        const Level3Key *keys = i < 0 ? w->keys : w->kinds[i].keys;
        const int count = i < 0 ? w->key_count : w->kinds[i].key_count;
        if (i >= 0 && lineparse_key(w->kinds[i].word, STATEMENTS, S_COUNT) >= 0) {
            return fail_plain(err, "the game's kind '%s' is a statement of the level format", w->kinds[i].word);
        }
        if (i >= 0 && !check_keys(w->kinds[i].word, keys, count, true, err)) return false;
        for (int k = 0; k < count; k++) {
            if (level3_internal_same(keys[k].word, "yaw") || level3_internal_same(keys[k].word, "name")) {
                return fail_plain(err, "the game's key '%s' is a word of the level format", keys[k].word);
            }
        }
    }
    return true;
}

static bool check_words(const Level3Words *w, Level3Error *err)
{
    if (!check_table("materials", w->materials, sizeof *w->materials, w->material_count, err) || !check_kinds(w, err) ||
        !check_table("records", w->records, sizeof *w->records, w->record_count, err) ||
        !check_keys("settings", w->settings, w->setting_count, true, err)) {
        return false;
    }
    for (int i = 0; i < w->record_count; i++) {
        const Level3RecordKind *r = &w->records[i];
        if (lineparse_key(r->word, STATEMENTS, S_COUNT) >= 0) return fail_plain(err, "the game's record '%s' is a statement of the level format", r->word);
        for (int k = 0; k < w->kind_count; k++) {
            if (level3_internal_same(r->word, w->kinds[k].word)) return fail_plain(err, "the game's record '%s' is also a kind of thing", r->word);
        }
        if (!check_keys(r->word, r->fields, r->field_count, false, err) || !check_keys(r->word, r->keys, r->key_count, true, err)) return false;
        if (r->field_count > LEVEL3_MAX_VALUES) return fail_plain(err, "the game's record '%s' has more than %d fields", r->word, LEVEL3_MAX_VALUES);
    }
    if (w->setting_count > LEVEL3_MAX_SETTING_WORDS) return fail_plain(err, "the game lists more than %d settings", LEVEL3_MAX_SETTING_WORDS);
    return true;
}

/* The caller's arrays: each has a pointer where it has room. */
static bool check_level(const Level3 *l, Level3Error *err)
{
    const struct {
        const char *what;
        const void *array;
        int         max;
    } arrays[] = { { "brushes", l->brushes, l->brush_max },   { "things", l->things, l->thing_max },
                   { "lights", l->lights, l->light_max },     { "points", l->points, l->point_max },
                   { "areas", l->areas, l->area_max },        { "settings", l->settings, l->setting_max },
                   { "records", l->records, l->record_max } };
    for (size_t i = 0; i < SDL_arraysize(arrays); i++) {
        if (arrays[i].max < 0 || (arrays[i].max > 0 && arrays[i].array == NULL)) {
            return fail_plain(err, "the level's array of %s is NULL or has a bad size", arrays[i].what);
        }
    }
    return true;
}

/* ---- Statements that move the origin or run other statements ------------- */

/* 'origin x y z': added to every place on the lines after it (not on top
 * of the origin before: 'origin 0 0 0' is the world's own again). */
static bool stmt_origin(L3Parse *p, char *rest)
{
    Vec3 at;
    if (p->placing) return lineparse_fail(&p->lp, "'origin' inside a 'define': a group is put where its 'place' says");
    if (!level3_internal_vec(p, &rest, "origin", "the place (x y z)", &at) || !level3_internal_end(p, &rest, "origin")) return false;
    p->origin = at;
    return true;
}

/* 'repeat <count> step <dx dy dz> <statement>': the statement 'count'
 * times, each 'step' on from the one before. Only statements that make
 * something at a place and wait for no line after them. */
static bool stmt_repeat(L3Parse *p, char *rest)
{
    float count = 0.0f;
    Vec3  step;
    if (!level3_internal_num(p, &rest, "repeat", "the count", &count)) return false;
    if (count != SDL_floorf(count) || count < 1.0f || count > (float)LEVEL3_MAX_REPEAT) {
        return lineparse_fail(&p->lp, "'repeat': the count is a whole number, 1 to %d", LEVEL3_MAX_REPEAT);
    }
    const char *word = lineparse_word(&rest);
    if (word == NULL || !level3_internal_same(word, "step")) return lineparse_fail(&p->lp, "'repeat' needs 'step <dx dy dz>' after its count");
    if (!level3_internal_vec(p, &rest, "repeat", "the step (dx dy dz)", &step)) return false;
    word = lineparse_word(&rest);
    if (word == NULL) return lineparse_fail(&p->lp, "'repeat': the statement to repeat is missing");
    const int s = lineparse_key(word, STATEMENTS, S_COUNT);
    bool ok = s == S_BOX || s == S_BLOCK || s == S_PRISM || s == S_RAMP || s == S_STEPS || s == S_LIGHT || s == S_SPOT || s == S_POINT ||
              s == S_AREA || s == S_PLACE;
    for (int i = 0; s < 0 && i < p->words->kind_count; i++) ok = ok || level3_internal_same(word, p->words->kinds[i].word);
    if (!ok) return lineparse_fail(&p->lp, "'repeat' cannot repeat '%s' (it repeats a solid, 'steps', a light, a point, an area, a thing or a 'place')", word);
    const Vec3 base = p->origin;
    char copy[LEVEL3_MAX_LINE];   /* a statement cuts its line into words in place: each turn reads a fresh copy */
    for (int i = 0; i < (int)count; i++) {
        SDL_strlcpy(copy, rest != NULL ? rest : "", sizeof copy);
        p->origin = vec3_add(base, vec3_scale(step, (float)i));
        if (!statement(p, word, copy)) return false;
    }
    level3_internal_flush_solid(p);   /* a 'cut' on the next line would slant only the last one */
    p->origin = base;
    return true;
}

/* The group named 'name', or NULL. */
static const L3Define *find_define(const L3Parse *p, const char *name)
{
    for (int i = 0; i < p->define_count; i++) {
        if (level3_internal_same(p->defines[i].name, name)) return &p->defines[i];
    }
    return NULL;
}

/* Runs the lines of group 'd' at the origin as it is. The line counted in
 * a mistake is the line inside the group. */
static bool run_group(L3Parse *p, const L3Define *d)
{
    const char *text = d->text;
    char        line[LEVEL3_MAX_LINE];
    bool        too_long = false;   /* cannot be: the pass has read every one of these lines already */
    p->lp.line = d->line;
    for (int i = 0; i < d->lines && lineparse_next_line(&p->lp, &text, line, sizeof line, &too_long); i++) {
        char *rest = line;
        const char *word = lineparse_word(&rest);
        if (word != NULL && !statement(p, word, rest)) return false;
    }
    level3_internal_flush_solid(p);
    level3_internal_flush_walls(p);
    return true;
}

/* 'define <name>': the lines up to 'end' are kept, not run. 'after' is
 * the text after this line: where the group's lines start. */
static bool stmt_define(L3Parse *p, char *rest, const char *after)
{
    level3_internal_flush_solid(p);
    level3_internal_flush_walls(p);
    p->statements++;
    if (p->define_count >= LEVEL3_MAX_DEFINES) return lineparse_fail(&p->lp, "more than %d 'define' groups in one file", LEVEL3_MAX_DEFINES);
    L3Define d;
    SDL_zero(d);
    if (!level3_internal_name(p, &rest, "define", d.name) || !level3_internal_end(p, &rest, "define")) return false;
    if (find_define(p, d.name) != NULL) return lineparse_fail(&p->lp, "'define': the group '%s' is defined twice", d.name);
    d.text = after;
    d.line = p->lp.line;
    p->defines[p->define_count++] = d;
    p->defining = true;
    return true;
}

/* At a group's 'end': its lines are TRIED once, writing and counting
 * nothing, so that a mistake in a group is found on its own line even if
 * nothing places it. The whole L3Parse is copied and put back (a struct is
 * copied by '='): whatever the try changed is forgotten. */
static bool try_group(L3Parse *p, const L3Define *d)
{
    const L3Parse saved = *p;
    p->write = false;
    p->placing = true;
    p->origin = vec3(0.0f, 0.0f, 0.0f);
    if (!run_group(p, d)) return false;
    *p = saved;
    return true;
}

/* 'place <name> x y z': the group's lines, run with (x y z) as their origin. */
static bool stmt_place(L3Parse *p, char *rest)
{
    char name[LEVEL3_NAME_LEN];
    Vec3 at;
    if (p->placing) return lineparse_fail(&p->lp, "'place' inside a 'define': a group places no group");
    if (!level3_internal_name(p, &rest, "place", name) || !level3_internal_vec(p, &rest, "place", "the place (x y z)", &at) ||
        !level3_internal_end(p, &rest, "place")) {
        return false;
    }
    const L3Define *d = find_define(p, name);
    if (d == NULL) return lineparse_fail(&p->lp, "'place': no group '%s' is defined above this line", name);
    const int    line = p->lp.line;
    const Vec3   origin = p->origin;
    const L3Opts defaults = p->defaults;   /* a 'default' inside the group ends with it */
    p->origin = vec3_add(origin, at);
    p->placing = true;
    if (!run_group(p, d)) {
        /* The message already names the line inside the group; say where it was placed from. */
        char from[48];
        SDL_snprintf(from, sizeof from, " (placed on line %d)", line);
        if (p->lp.error != NULL) SDL_strlcat(p->lp.error, from, p->lp.error_size);
        return false;
    }
    p->placing = false;
    p->origin = origin;
    p->defaults = defaults;
    p->lp.line = line;
    return true;
}

/* ---- The passes ---------------------------------------------------------- */

/* One statement: 'word' says what it is, 'rest' is the line after it. */
static bool statement(L3Parse *p, const char *word, char *rest)
{
    p->statements++;
    const int s = lineparse_key(word, STATEMENTS, S_COUNT);
    /* What waited for this line is written now, unless the line goes on with it. */
    if (s != S_CUT) level3_internal_flush_solid(p);
    if (s != S_GAP && s != S_OPEN) level3_internal_flush_walls(p);
    switch (s) {
    case S_BOX:     return level3_internal_box(p, rest, false);
    case S_BLOCK:   return level3_internal_box(p, rest, true);
    case S_PRISM:   return level3_internal_prism(p, rest);
    case S_RAMP:    return level3_internal_ramp(p, rest);
    case S_CUT:     return level3_internal_cut(p, rest);
    case S_STEPS:   return level3_internal_steps(p, rest);
    case S_ROOM:    return level3_internal_room(p, rest);
    case S_WALL:    return level3_internal_wall(p, rest);
    case S_GAP:     return level3_internal_gap(p, rest);
    case S_OPEN:    return level3_internal_open(p, rest);
    case S_DEFAULT: return level3_internal_default(p, rest);
    case S_ORIGIN:  return stmt_origin(p, rest);
    case S_LIGHT:   return level3_internal_light(p, rest, false);
    case S_SPOT:    return level3_internal_light(p, rest, true);
    case S_SPAWN:   return level3_internal_spawn(p, rest);
    case S_POINT:   return level3_internal_point(p, rest);
    case S_AREA:    return level3_internal_area(p, rest);
    case S_SET:     return level3_internal_set(p, rest);
    case S_REPEAT:  return stmt_repeat(p, rest);
    case S_PLACE:   return stmt_place(p, rest);
    case S_DEFINE:  return lineparse_fail(&p->lp, "'define' starts a line of its own, outside any other group");
    case S_END:     return lineparse_fail(&p->lp, "'end' without a 'define' before it");
    default:        break;
    }
    for (int i = 0; i < p->words->kind_count; i++) {
        if (level3_internal_same(word, p->words->kinds[i].word)) return level3_internal_thing(p, &p->words->kinds[i], rest);
    }
    for (int i = 0; i < p->words->record_count; i++) {
        if (level3_internal_same(word, p->words->records[i].word)) return level3_internal_record(p, &p->words->records[i], rest);
    }
    return lineparse_fail(&p->lp, "unknown statement or kind of thing '%s'", word);
}

/* One line of the file. Between 'define' and 'end' a line is only counted
 * (it runs when the group is tried and placed). 'after' is the text after
 * this line. */
static bool file_line(L3Parse *p, char *line, const char *after)
{
    char *rest = line;
    const char *word = lineparse_word(&rest);
    if (p->defining) {
        L3Define *d = &p->defines[p->define_count - 1];
        if (word != NULL && level3_internal_same(word, "define")) return lineparse_fail(&p->lp, "a 'define' inside the group '%s' ('end' is missing?)", d->name);
        if (word == NULL || !level3_internal_same(word, "end")) {
            d->lines++;
            return true;
        }
        if (!level3_internal_end(p, &rest, "end")) return false;
        p->defining = false;
        return try_group(p, d);
    }
    if (word == NULL) return true;   /* an empty line, or only a comment */
    if (level3_internal_same(word, "define")) return stmt_define(p, rest, after);
    return statement(p, word, rest);
}

/* Reads the whole text once. 'write' false: nothing of '*out' is touched. */
static bool run_pass(L3Parse *p, Level3 *out, const char *text, const Level3Words *words, bool write, Level3Error *err)
{
    SDL_zerop(p);   /* the whole L3Parse (SDL_zerop takes a pointer and zeroes what it points at) */
    lineparse_init(&p->lp, err->message, sizeof err->message);
    p->words = words;
    p->out = out;
    p->write = write;
    char line[LEVEL3_MAX_LINE];   /* each line is copied here and cut into words in place */
    bool too_long = false;
    while (lineparse_next_line(&p->lp, &text, line, sizeof line, &too_long)) {
        if (too_long) return lineparse_fail(&p->lp, "the line is longer than %d bytes", LEVEL3_MAX_LINE - 1);
        if (!file_line(p, line, text)) return false;
    }
    if (p->defining) {
        const L3Define *d = &p->defines[p->define_count - 1];
        p->lp.line = d->line;
        return lineparse_fail(&p->lp, "'define %s' has no 'end'", d->name);
    }
    level3_internal_flush_solid(p);
    level3_internal_flush_walls(p);
    return true;
}

/* 'seen' records met, 'max' of them room for: how many were written and
 * how many were not. */
static void tally(int seen, int max, int *count, int *dropped)
{
    *count = SDL_min(seen, max);
    *dropped = seen - *count;
}

/* The counts and the spawn of a pass that wrote into '*l'. */
static void finish(Level3 *l, const L3Parse *p)
{
    tally(p->seen.brushes, l->brush_max, &l->brush_count, &l->brush_dropped);
    tally(p->seen.things, l->thing_max, &l->thing_count, &l->thing_dropped);
    tally(p->seen.lights, l->light_max, &l->light_count, &l->light_dropped);
    tally(p->seen.points, l->point_max, &l->point_count, &l->point_dropped);
    tally(p->seen.areas, l->area_max, &l->area_count, &l->area_dropped);
    tally(p->seen.settings, l->setting_max, &l->setting_count, &l->setting_dropped);
    tally(p->seen.records, l->record_max, &l->record_count, &l->record_dropped);
    l->has_spawn = p->has_spawn;
    l->spawn = p->spawn;
    l->spawn_yaw = p->spawn_yaw;
}

/* ---- The level to be, for the game's check ------------------------------- */

/* 'count' zeroed records of 'size' bytes each, or NULL for none. The
 * caller owns the block (SDL_free; SDL_free(NULL) does nothing). */
static void *scratch(int count, size_t size)
{
    return count > 0 ? SDL_calloc((size_t)count, size) : NULL;
}

static void scratch_free(Level3 *t)
{
    SDL_free(t->brushes);
    SDL_free(t->surfaces);
    SDL_free(t->things);
    SDL_free(t->lights);
    SDL_free(t->points);
    SDL_free(t->areas);
    SDL_free(t->settings);
    SDL_free(t->records);
}

/* Makes '*t' a level with arrays of its own, each as large as what the
 * first pass counted ('seen') but no larger than the caller's ('*out'): so
 * what fits and what is dropped come out the same. False: no memory (what
 * was allocated is freed). 'sizeof *t->brushes' is the size of ONE record,
 * whatever the pointer's type is changed to later. */
static bool scratch_level(Level3 *t, const Level3 *out, const L3Seen *seen)
{
    SDL_zerop(t);
    t->brush_max = SDL_min(seen->brushes, out->brush_max);
    t->thing_max = SDL_min(seen->things, out->thing_max);
    t->light_max = SDL_min(seen->lights, out->light_max);
    t->point_max = SDL_min(seen->points, out->point_max);
    t->area_max = SDL_min(seen->areas, out->area_max);
    t->setting_max = SDL_min(seen->settings, out->setting_max);
    t->record_max = SDL_min(seen->records, out->record_max);
    t->brushes = scratch(t->brush_max, sizeof *t->brushes);
    t->surfaces = out->surfaces != NULL ? scratch(t->brush_max, sizeof *t->surfaces) : NULL;
    t->things = scratch(t->thing_max, sizeof *t->things);
    t->lights = scratch(t->light_max, sizeof *t->lights);
    t->points = scratch(t->point_max, sizeof *t->points);
    t->areas = scratch(t->area_max, sizeof *t->areas);
    t->settings = scratch(t->setting_max, sizeof *t->settings);
    t->records = scratch(t->record_max, sizeof *t->records);
    const bool ok = (t->brush_max == 0 || (t->brushes != NULL && (out->surfaces == NULL || t->surfaces != NULL))) &&
                    (t->thing_max == 0 || t->things != NULL) && (t->light_max == 0 || t->lights != NULL) &&
                    (t->point_max == 0 || t->points != NULL) && (t->area_max == 0 || t->areas != NULL) &&
                    (t->setting_max == 0 || t->settings != NULL) && (t->record_max == 0 || t->records != NULL);
    if (!ok) scratch_free(t);
    return ok;
}

/* Copies 'count' records of 'size' bytes, when there are any (memcpy must
 * not be handed a NULL pointer, even for no bytes). */
static void copy_records(void *to, const void *from, int count, size_t size)
{
    if (count > 0) SDL_memcpy(to, from, (size_t)count * size);
}

/* The checked level '*t' into the caller's arrays; the caller's pointers
 * and '_max' fields stay its own. */
static void scratch_keep(Level3 *out, const Level3 *t, const L3Parse *p)
{
    copy_records(out->brushes, t->brushes, t->brush_count, sizeof *t->brushes);
    if (out->surfaces != NULL) copy_records(out->surfaces, t->surfaces, t->brush_count, sizeof *t->surfaces);
    copy_records(out->things, t->things, t->thing_count, sizeof *t->things);
    copy_records(out->lights, t->lights, t->light_count, sizeof *t->lights);
    copy_records(out->points, t->points, t->point_count, sizeof *t->points);
    copy_records(out->areas, t->areas, t->area_count, sizeof *t->areas);
    copy_records(out->settings, t->settings, t->setting_count, sizeof *t->settings);
    copy_records(out->records, t->records, t->record_count, sizeof *t->records);
    finish(out, p);
}

/* The second pass with a check of the game's: into a level of the
 * reader's own, which the check sees before the caller's is replaced. */
static bool checked_pass(L3Parse *p, Level3 *out, const char *text, const Level3Words *words, Level3Error *err)
{
    Level3 t;
    const L3Seen seen = p->seen;   /* the first pass's counts: 'p' is about to be used again */
    if (!scratch_level(&t, out, &seen)) return fail_plain(err, "no memory for the level to be checked");
    bool ok = run_pass(p, &t, text, words, true, err);
    if (!ok) {
        err->line = p->lp.line;   /* cannot be: the first pass read the same text */
    } else {
        finish(&t, p);
        err->line = 0;
        err->message[0] = '\0';
        ok = words->check(&t, err, words->check_user);
        if (!ok && err->message[0] == '\0') (void)fail_plain(err, "the game's check refused the level and gave no reason");
        if (ok) scratch_keep(out, &t, p);
    }
    scratch_free(&t);
    return ok;
}

bool level3_parse(Level3 *out, const char *text, const Level3Words *words, Level3Error *err)
{
    Level3Error local;   /* so the code below always has somewhere to write */
    if (err == NULL) err = &local;
    err->line = 0;
    err->message[0] = '\0';
    if (out == NULL || text == NULL || words == NULL) return fail_plain(err, "level3_parse: a NULL argument");
    if (!check_level(out, err) || !check_words(words, err)) return false;
    L3Parse p;
    if (!run_pass(&p, out, text, words, false, err)) {
        err->line = p.lp.line;
        return false;
    }
    if (p.statements == 0) return fail_plain(err, "the level is empty: no statement in it");
    if (words->check != NULL) return checked_pass(&p, out, text, words, err);
    if (!run_pass(&p, out, text, words, true, err)) {
        err->line = p.lp.line;   /* cannot be: the first pass read the same text */
        return false;
    }
    finish(out, &p);
    return true;
}

bool level3_load(Level3 *out, const char *path, const Level3Words *words, Level3Error *err)
{
    Level3Error local;
    if (err == NULL) err = &local;
    if (path == NULL) return fail_plain(err, "level3_load: no path");
    /* The file's name without its folders, for the message. */
    const char *name = path;
    for (const char *c = path; *c != '\0'; c++) {
        if ((*c == '/' || *c == '\\') && c[1] != '\0') name = c + 1;
    }
    /* SDL_LoadFile allocates the whole file with a '\0' after it and hands
     * the block over: it is ours until SDL_free. */
    size_t size = 0;
    char *text = (char *)SDL_LoadFile(path, &size);
    if (text == NULL) return fail_plain(err, "%s: cannot read the file", name);
    bool ok = false;
    if (size > (size_t)LEVEL3_MAX_FILE) {
        (void)fail_plain(err, "%s: the file is larger than %d bytes", name, LEVEL3_MAX_FILE);
    } else if (SDL_strlen(text) != size) {
        (void)fail_plain(err, "%s: a zero byte in the file: not a text", name);
    } else {
        Level3Error inner;
        ok = level3_parse(out, text, words, &inner);
        if (!ok) {
            err->line = inner.line;
            SDL_snprintf(err->message, sizeof err->message, "%s: %s", name, inner.message);
        } else {
            err->line = 0;
            err->message[0] = '\0';
        }
    }
    SDL_free(text);
    return ok;
}

void level3_clear(Level3 *l)
{
    l->brush_count = l->brush_dropped = 0;
    l->thing_count = l->thing_dropped = 0;
    l->light_count = l->light_dropped = 0;
    l->point_count = l->point_dropped = 0;
    l->area_count = l->area_dropped = 0;
    l->setting_count = l->setting_dropped = 0;
    l->record_count = l->record_dropped = 0;
    l->has_spawn = false;
    l->spawn = vec3(0.0f, 0.0f, 0.0f);
    l->spawn_yaw = 0.0f;
}

int level3_dropped(const Level3 *l)
{
    return l->brush_dropped + l->thing_dropped + l->light_dropped + l->point_dropped + l->area_dropped + l->setting_dropped + l->record_dropped;
}
