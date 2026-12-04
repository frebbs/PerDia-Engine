/* =============================================================================
 * systems/level3d_text_values.c: the level reader's records (see
 *                                level3d_text.h and level3d_text_internal.h)
 *
 * Everything that carries the GAME'S values: a thing, a light, a record
 * without a place, a setting; and the reader's own places (the spawn, a
 * point, an area). One function reads the value after any key
 * (read_value: numbers, a word of the key's list, a name, a text, or
 * nothing for a flag), so a 'size 2.5 3 0.2' means the same on a thing's
 * line, a light's and a record's.
 *
 * A statement builds its record in a local variable (zeroed first, padding
 * too, so two reads of one file give the same bytes) and copies it into
 * the caller's array at the end: a record is never left half written.
 *
 * The lookups a game uses on a level that was read are at the end.
 * ============================================================================= */
#include "systems/level3d_text_internal.h"

#include <SDL3/SDL.h>

static const float DEGREES = SDL_PI_F / 180.0f;      /* radians in one degree */
static const float SPOT_INNER = 20.0f, SPOT_OUTER = 35.0f;   /* a spot's cone when not given, degrees */

/* The reader's own option words of a light line. */
static const char *const LIGHT_WORDS[] = { "radius", "color", "strength", "dir", "aim", "cone", "name" };

/* ---- Small pieces -------------------------------------------------------- */

bool level3_internal_name(L3Parse *p, char **rest, const char *stmt, char *out)
{
    const char *word = lineparse_word(rest);
    if (word == NULL) return lineparse_fail(&p->lp, "'%s': a name is missing", stmt);
    if (!level3_internal_name_ok(word)) {
        return lineparse_fail(&p->lp, "'%s': '%s' is not a name (at most %d letters, digits and _ . -)", stmt, word, LEVEL3_NAME_LEN - 1);
    }
    SDL_strlcpy(out, word, LEVEL3_NAME_LEN);
    return true;
}

bool level3_internal_light_word(const char *word)
{
    return lineparse_key(word, LIGHT_WORDS, (int)SDL_arraysize(LIGHT_WORDS)) >= 0;
}

/* 'yaw <degrees>' read as radians. */
static bool read_yaw(L3Parse *p, char **rest, const char *stmt, float *out)
{
    float degrees = 0.0f;
    if (!level3_internal_num(p, rest, stmt, "the yaw in degrees", &degrees)) return false;
    *out = degrees * DEGREES;
    return true;
}

/* True if the next word of 'rest' is a number. Nothing is moved or cut:
 * the word is copied into a small buffer of its own to be tried. */
static bool next_is_number(const char *rest)
{
    char  word[32];
    float unused = 0.0f;
    size_t n = 0;
    if (rest == NULL) return false;
    while (*rest == ' ' || *rest == '\t' || *rest == '\r') rest++;
    while (rest[n] != '\0' && rest[n] != ' ' && rest[n] != '\t' && rest[n] != '\r' && n < sizeof word - 1) {
        word[n] = rest[n];
        n++;
    }
    word[n] = '\0';
    return n > 0 && lineparse_decimal(word, &unused);
}

/* ---- A value after its key ----------------------------------------------- */

/* LEVEL3_NUMBERS: the least the key takes, then as many more as are numbers, up to its most. */
static bool read_numbers(L3Parse *p, char **rest, const Level3Key *key, Level3Value *v)
{
    for (int i = 0; i < key->max; i++) {
        if (i >= key->min && !next_is_number(*rest)) break;
        const char *word = lineparse_word(rest);
        if (word == NULL || !lineparse_decimal(word, &v->v[i])) {
            char takes[48];   /* "3 numbers" or "1 to 3 numbers" */
            if (key->min == key->max) SDL_snprintf(takes, sizeof takes, "%d number%s", key->min, key->min == 1 ? "" : "s");
            else SDL_snprintf(takes, sizeof takes, "%d to %d numbers", key->min, key->max);
            if (word == NULL) return lineparse_fail(&p->lp, "'%s' takes %s: one is missing", key->word, takes);
            return lineparse_fail(&p->lp, "'%s' takes %s: '%s' is not a number", key->word, takes, word);
        }
        v->count = i + 1;
    }
    return true;
}

/* LEVEL3_WORD: one word of the key's own list. The mistake lists them. */
static bool read_listed(L3Parse *p, char **rest, const Level3Key *key, Level3Value *v)
{
    const char *word = lineparse_word(rest);
    for (int i = 0; word != NULL && i < key->word_count; i++) {
        if (level3_internal_same(word, key->words[i].word)) {
            v->count = 1;
            v->v[0] = (float)key->words[i].id;
            SDL_strlcpy(v->text, word, sizeof v->text);
            return true;
        }
    }
    char list[128] = "";   /* "red, blue, ...": cut short when the list is long */
    for (int i = 0; i < key->word_count; i++) {
        if (SDL_strlen(list) + SDL_strlen(key->words[i].word) + 8 > sizeof list) {
            SDL_strlcat(list, ", ...", sizeof list);
            break;
        }
        if (i > 0) SDL_strlcat(list, ", ", sizeof list);
        SDL_strlcat(list, key->words[i].word, sizeof list);
    }
    if (word == NULL) return lineparse_fail(&p->lp, "'%s': a word is missing (one of: %s)", key->word, list);
    return lineparse_fail(&p->lp, "'%s': '%s' is not one of: %s", key->word, word, list);
}

/* The value of 'key' from the line into '*v' (zeroed by the caller). */
static bool read_value(L3Parse *p, char **rest, const Level3Key *key, Level3Value *v)
{
    v->key = key->id;
    v->kind = key->kind;
    switch (key->kind) {
    case LEVEL3_NUMBERS: return read_numbers(p, rest, key, v);
    case LEVEL3_WORD:    return read_listed(p, rest, key, v);
    case LEVEL3_NAME:    return level3_internal_name(p, rest, key->word, v->text);   /* a name fits: LEVEL3_NAME_LEN <= LEVEL3_TEXT_LEN */
    case LEVEL3_TEXT: {
        if (lineparse_peek(*rest) != '"') return lineparse_fail(&p->lp, "'%s' takes a text in \"double quotes\"", key->word);
        const char *text = lineparse_quoted(&p->lp, rest);
        if (text == NULL) return false;
        if (SDL_strlen(text) >= (size_t)LEVEL3_TEXT_LEN) return lineparse_fail(&p->lp, "'%s': the text is longer than %d bytes", key->word, LEVEL3_TEXT_LEN - 1);
        SDL_strlcpy(v->text, text, sizeof v->text);
        return true;
    }
    default: return true;   /* LEVEL3_FLAG: the word alone */
    }
}

/* The key named 'word' in a table of 'count', or NULL. 'word' NULL: the
 * table's first LEVEL3_TEXT key (a text standing without a key is its). */
static const Level3Key *find_key(const Level3Key *keys, int count, const char *word)
{
    for (int i = 0; i < count; i++) {
        if (word == NULL ? keys[i].kind == LEVEL3_TEXT : level3_internal_same(word, keys[i].word)) return &keys[i];
    }
    return NULL;
}

/* One '<key> <value>' of a line into values[*count]. 'word' is the key's
 * word, already read, or NULL when a "quoted text" stands there with no
 * key before it: it is then the value of the first text key. The key is
 * looked for in 'own' (a kind's own keys) and then in 'shared'. '*found'
 * (out) is false when no table has the word: the caller says which words
 * its statement takes. */
static bool read_keyed(L3Parse *p, char **rest, const char *stmt, const char *word, const Level3Key *own, int own_count, const Level3Key *shared,
                       int shared_count, Level3Value *values, int *count, bool *found)
{
    const Level3Key *key = find_key(own, own_count, word);
    if (key == NULL) key = find_key(shared, shared_count, word);
    *found = key != NULL;
    if (key == NULL) return word == NULL ? lineparse_fail(&p->lp, "'%s' takes no text", stmt) : false;
    if (level3_value(values, *count, key->id) != NULL) return lineparse_fail(&p->lp, "'%s': '%s' is given twice", stmt, key->word);
    if (*count >= LEVEL3_MAX_VALUES) return lineparse_fail(&p->lp, "'%s': more than %d named values", stmt, LEVEL3_MAX_VALUES);
    Level3Value v;
    SDL_zero(v);
    if (!read_value(p, rest, key, &v)) return false;
    values[(*count)++] = v;
    return true;
}

/* The next key's word, or NULL with '*text' true when a quoted text stands
 * there, or NULL with '*text' false at the end of the line. */
static const char *next_key(char **rest, bool *text)
{
    *text = lineparse_peek(*rest) == '"';
    return *text ? NULL : lineparse_word(rest);
}

/* ---- Things and records -------------------------------------------------- */

/* A thing: '<kind> x y z [yaw <degrees>] [name <word>] [<key> <value>]...' */
bool level3_internal_thing(L3Parse *p, const Level3Kind *kind, char *rest)
{
    Level3Thing t;
    SDL_zero(t);   /* every byte, padding too: two reads of one file give the same bytes */
    t.kind = kind->id;
    t.line = p->lp.line;
    if (!level3_internal_vec(p, &rest, kind->word, "its place (x y z)", &t.pos)) return false;
    t.pos = vec3_add(t.pos, p->origin);
    for (;;) {
        bool text = false, found = false;
        const char *word = next_key(&rest, &text);
        if (word == NULL && !text) break;
        if (word != NULL && level3_internal_same(word, "yaw")) {
            if (!read_yaw(p, &rest, kind->word, &t.yaw)) return false;
        } else if (word != NULL && level3_internal_same(word, "name")) {
            if (!level3_internal_name(p, &rest, kind->word, t.name)) return false;
        } else if (!read_keyed(p, &rest, kind->word, word, kind->keys, kind->key_count, p->words->keys, p->words->key_count, t.values, &t.value_count, &found)) {
            if (found || word == NULL) return false;
            return lineparse_fail(&p->lp, "'%s' does not take '%s' (not 'yaw', 'name' or a key of the game's for it)", kind->word, word);
        }
    }
    const int slot = p->seen.things++;
    if (p->write && slot < p->out->thing_max) p->out->things[slot] = t;
    return true;
}

/* A record: '<kind> <field>... [<key> <value>]...' */
bool level3_internal_record(L3Parse *p, const Level3RecordKind *kind, char *rest)
{
    Level3Record r;
    SDL_zero(r);
    r.kind = kind->id;
    r.line = p->lp.line;
    for (int i = 0; i < kind->field_count; i++) {
        const Level3Key *field = &kind->fields[i];
        if (lineparse_peek(rest) == '\0') return lineparse_fail(&p->lp, "'%s': %s (value %d of %d) is missing", kind->word, field->word, i + 1, kind->field_count);
        Level3Value v;
        SDL_zero(v);
        if (!read_value(p, &rest, field, &v)) return false;
        r.values[r.value_count++] = v;
    }
    for (;;) {
        bool text = false, found = false;
        const char *word = next_key(&rest, &text);
        if (word == NULL && !text) break;
        if (!read_keyed(p, &rest, kind->word, word, kind->keys, kind->key_count, NULL, 0, r.values, &r.value_count, &found)) {
            if (found || word == NULL) return false;
            return level3_internal_unknown(p, kind->word, word);
        }
    }
    const int slot = p->seen.records++;
    if (p->write && slot < p->out->record_max) p->out->records[slot] = r;
    return true;
}

/* ---- Lights -------------------------------------------------------------- */

/* The option words light and spot share. True: 'word' was one of them
 * ('*ok' says whether it read well). */
static bool light_option(L3Parse *p, char **rest, const char *stmt, const char *word, Level3Light *l, bool *ok)
{
    if (level3_internal_same(word, "radius")) {
        *ok = level3_internal_num(p, rest, stmt, "the radius", &l->radius);
        if (*ok && l->radius <= 0.0f) *ok = lineparse_fail(&p->lp, "'%s': the radius must be above 0", stmt);
    } else if (level3_internal_same(word, "color")) {
        Vec3 c;
        *ok = level3_internal_vec(p, rest, stmt, "the colour (r g b)", &c);
        if (*ok && (c.x < 0.0f || c.y < 0.0f || c.z < 0.0f)) *ok = lineparse_fail(&p->lp, "'%s': a colour has no negative part", stmt);
        if (*ok) {
            l->r = c.x;
            l->g = c.y;
            l->b = c.z;
        }
    } else if (level3_internal_same(word, "strength")) {
        *ok = level3_internal_num(p, rest, stmt, "the strength", &l->strength);
        if (*ok && l->strength < 0.0f) *ok = lineparse_fail(&p->lp, "'%s': the strength must not be negative", stmt);
    } else if (level3_internal_same(word, "name")) {
        *ok = level3_internal_name(p, rest, stmt, l->name);
    } else {
        return false;
    }
    return true;
}

/* A spot's own option words: 'dir dx dy dz', 'aim x y z', 'cone inner
 * outer'. True: 'word' was one of them ('*ok' says whether it read well). */
static bool spot_option(L3Parse *p, char **rest, const char *word, Level3Light *l, bool *ok)
{
    if (level3_internal_same(word, "dir") || level3_internal_same(word, "aim")) {
        Vec3 v;
        *ok = level3_internal_vec(p, rest, "spot", word[0] == 'd' ? "the direction (dx dy dz)" : "the place aimed at (x y z)", &v);
        if (!*ok) return true;
        if (word[0] == 'a') v = vec3_sub(vec3_add(v, p->origin), l->pos);   /* 'aim': from the light to that place */
        if (vec3_length(v) <= 1e-6f) *ok = lineparse_fail(&p->lp, "'spot': '%s' gives no direction", word);
        else l->dir = vec3_normalise(v, vec3(0.0f, -1.0f, 0.0f));
        return true;
    }
    if (level3_internal_same(word, "cone")) {
        float inner = 0.0f, outer = 0.0f;
        *ok = level3_internal_num(p, rest, "spot", "the cone's inner angle", &inner) && level3_internal_num(p, rest, "spot", "the cone's outer angle", &outer);
        if (*ok && (inner <= 0.0f || outer < inner || outer >= 180.0f)) {
            *ok = lineparse_fail(&p->lp, "'spot': the cone is 'inner outer' in degrees, 0 < inner <= outer < 180");
        }
        l->cone_inner = inner * DEGREES;
        l->cone_outer = outer * DEGREES;
        return true;
    }
    return false;
}

/* 'light x y z radius <m> [color r g b] [strength s] [name <word>]
 * [<key> <value>]...', and 'spot' with 'dir', 'aim' and 'cone' besides. */
bool level3_internal_light(L3Parse *p, char *rest, bool spot)
{
    const char *stmt = spot ? "spot" : "light";
    Level3Light l;
    SDL_zero(l);
    l.r = l.g = l.b = 1.0f;
    l.strength = 1.0f;
    l.spot = spot;
    l.line = p->lp.line;
    if (spot) {
        l.dir = vec3(0.0f, -1.0f, 0.0f);
        l.cone_inner = SPOT_INNER * DEGREES;
        l.cone_outer = SPOT_OUTER * DEGREES;
    }
    if (!level3_internal_vec(p, &rest, stmt, "its place (x y z)", &l.pos)) return false;
    l.pos = vec3_add(l.pos, p->origin);
    for (;;) {
        bool text = false, found = false, ok = true;
        const char *word = next_key(&rest, &text);
        if (word == NULL && !text) break;
        if (word != NULL && (light_option(p, &rest, stmt, word, &l, &ok) || (spot && spot_option(p, &rest, word, &l, &ok)))) {
            if (!ok) return false;
        } else if (!read_keyed(p, &rest, stmt, word, NULL, 0, p->words->light_keys, p->words->light_key_count, l.values, &l.value_count, &found)) {
            if (found || word == NULL) return false;
            return level3_internal_unknown(p, stmt, word);
        }
    }
    if (l.radius <= 0.0f) return lineparse_fail(&p->lp, "'%s' needs 'radius <metres>'", stmt);
    const int slot = p->seen.lights++;
    if (p->write && slot < p->out->light_max) p->out->lights[slot] = l;
    return true;
}

/* ---- Places and settings ------------------------------------------------- */

/* After a place: nothing, or 'yaw <degrees>'. */
static bool optional_yaw(L3Parse *p, char **rest, const char *stmt, float *yaw)
{
    const char *word = lineparse_word(rest);
    if (word == NULL) return true;
    if (!level3_internal_same(word, "yaw")) return level3_internal_unknown(p, stmt, word);
    return read_yaw(p, rest, stmt, yaw) && level3_internal_end(p, rest, stmt);
}

/* 'spawn x y z [yaw <degrees>]': once in a file. */
bool level3_internal_spawn(L3Parse *p, char *rest)
{
    if (p->has_spawn) return lineparse_fail(&p->lp, "a second 'spawn': a level has one");
    Vec3 at;
    float yaw = 0.0f;
    if (!level3_internal_vec(p, &rest, "spawn", "the place (x y z)", &at) || !optional_yaw(p, &rest, "spawn", &yaw)) return false;
    p->has_spawn = true;
    p->spawn = vec3_add(at, p->origin);
    p->spawn_yaw = yaw;
    return true;
}

/* 'point <name> x y z [yaw <degrees>]' */
bool level3_internal_point(L3Parse *p, char *rest)
{
    Level3Point pt;
    SDL_zero(pt);
    pt.line = p->lp.line;
    if (!level3_internal_name(p, &rest, "point", pt.name) || !level3_internal_vec(p, &rest, "point", "the place (x y z)", &pt.pos) ||
        !optional_yaw(p, &rest, "point", &pt.yaw)) {
        return false;
    }
    pt.pos = vec3_add(pt.pos, p->origin);
    const int slot = p->seen.points++;
    if (p->write && slot < p->out->point_max) p->out->points[slot] = pt;
    return true;
}

/* 'area <name> x0 y0 z0 x1 y1 z1': the two corners in any order. */
bool level3_internal_area(L3Parse *p, char *rest)
{
    Level3Area a;
    SDL_zero(a);
    a.line = p->lp.line;
    Vec3 c0, c1;
    if (!level3_internal_name(p, &rest, "area", a.name) || !level3_internal_vec(p, &rest, "area", "the first corner (x y z)", &c0) ||
        !level3_internal_vec(p, &rest, "area", "the second corner (x y z)", &c1) || !level3_internal_end(p, &rest, "area")) {
        return false;
    }
    level3_internal_corners(p, c0, c1, &a.lo, &a.hi);
    const int slot = p->seen.areas++;
    if (p->write && slot < p->out->area_max) p->out->areas[slot] = a;
    return true;
}

/* 'set <name> <value>': one of the game's settings, once in a file. */
bool level3_internal_set(L3Parse *p, char *rest)
{
    const char *word = lineparse_word(&rest);
    if (word == NULL) return lineparse_fail(&p->lp, "'set': a setting's name is missing");
    const Level3Key *key = find_key(p->words->settings, p->words->setting_count, word);
    if (key == NULL) return lineparse_fail(&p->lp, "unknown setting '%s'", word);
    const Uint64 bit = (Uint64)1 << (key - p->words->settings);   /* the key's place in the table: pointer minus pointer */
    if ((p->settings_set & bit) != 0) return lineparse_fail(&p->lp, "'%s' is set twice", key->word);
    p->settings_set |= bit;
    Level3Value v;
    SDL_zero(v);
    if (!read_value(p, &rest, key, &v)) return false;
    const char *more = lineparse_word(&rest);
    if (more != NULL) return lineparse_fail(&p->lp, "'%s': '%s' is one value too many", key->word, more);
    Level3Setting s;
    SDL_zero(s);
    s.id = key->id;
    s.kind = v.kind;
    s.count = v.count;
    SDL_memcpy(s.v, v.v, sizeof s.v);            /* sizeof s.v: the whole array of 4 floats */
    SDL_strlcpy(s.text, v.text, sizeof s.text);
    s.line = p->lp.line;
    const int slot = p->seen.settings++;
    if (p->write && slot < p->out->setting_max) p->out->settings[slot] = s;
    return true;
}

/* ---- Looking things up --------------------------------------------------- */

int level3_find_point(const Level3 *l, const char *name, int from)
{
    for (int i = SDL_max(from, 0); i < l->point_count; i++) {
        if (level3_internal_same(l->points[i].name, name)) return i;
    }
    return -1;
}

int level3_find_area(const Level3 *l, const char *name, int from)
{
    for (int i = SDL_max(from, 0); i < l->area_count; i++) {
        if (level3_internal_same(l->areas[i].name, name)) return i;
    }
    return -1;
}

int level3_find_thing(const Level3 *l, const char *name, int from)
{
    if (name[0] == '\0') return -1;   /* "" is "no name", not a name to find */
    for (int i = SDL_max(from, 0); i < l->thing_count; i++) {
        if (level3_internal_same(l->things[i].name, name)) return i;
    }
    return -1;
}

int level3_find_light(const Level3 *l, const char *name, int from)
{
    if (name[0] == '\0') return -1;
    for (int i = SDL_max(from, 0); i < l->light_count; i++) {
        if (level3_internal_same(l->lights[i].name, name)) return i;
    }
    return -1;
}

int level3_find_record(const Level3 *l, int kind, int from)
{
    for (int i = SDL_max(from, 0); i < l->record_count; i++) {
        if (l->records[i].kind == kind) return i;
    }
    return -1;
}

bool level3_area_contains(const Level3Area *a, Vec3 p)
{
    return p.x >= a->lo.x && p.x <= a->hi.x && p.y >= a->lo.y && p.y <= a->hi.y && p.z >= a->lo.z && p.z <= a->hi.z;
}

const Level3Setting *level3_setting(const Level3 *l, int id)
{
    for (int i = 0; i < l->setting_count; i++) {
        if (l->settings[i].id == id) return &l->settings[i];
    }
    return NULL;
}

float level3_setting_number(const Level3 *l, int id, int index, float fallback)
{
    const Level3Setting *s = level3_setting(l, id);
    return (s != NULL && index >= 0 && index < s->count) ? s->v[index] : fallback;
}

const Level3Value *level3_value(const Level3Value *values, int count, int key)
{
    for (int i = 0; i < count; i++) {
        if (values[i].key == key) return &values[i];
    }
    return NULL;
}

float level3_value_number(const Level3Value *values, int count, int key, int index, float fallback)
{
    const Level3Value *v = level3_value(values, count, key);
    return (v != NULL && index >= 0 && index < v->count) ? v->v[index] : fallback;
}

const char *level3_value_text(const Level3Value *values, int count, int key)
{
    const Level3Value *v = level3_value(values, count, key);
    return v != NULL ? v->text : "";
}

const Level3Value *level3_thing_value(const Level3Thing *t, int key)
{
    return level3_value(t->values, t->value_count, key);
}

float level3_thing_number(const Level3Thing *t, int key, int index, float fallback)
{
    return level3_value_number(t->values, t->value_count, key, index, fallback);
}

const char *level3_thing_text(const Level3Thing *t, int key)
{
    return level3_value_text(t->values, t->value_count, key);
}

int level3_surface_material(const Level3 *l, int brush, Vec3 normal)
{
    if (brush < 0 || brush >= l->brush_count) return 0;
    if (l->surfaces == NULL) return l->brushes[brush].material;
    const Level3Surface *s = &l->surfaces[brush];
    return normal.y > 0.7f ? s->top : (normal.y < -0.7f ? s->bottom : s->side);
}
