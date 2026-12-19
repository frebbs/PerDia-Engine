/* =============================================================================
 * systems/recipes_read.c: a recipe file read into a Recipes table (see
 * recipes.h for the file's words)
 *
 * One function a kind of line; each reads its words with systems/lineparse.h
 * and refuses the first thing wrong with lineparse_fail, which writes
 * "line N: ..." once. The table is checked as it grows (a station named
 * before it is used, a recipe compared with every one before it for a
 * duplicate), and its index is built when the whole file has been read.
 *
 * The words are cut IN PLACE in a copy of the line (the lineparse way): a
 * word like "milk>bucket*3" is taken apart by writing '\0' over its '>'
 * and '*', so nothing is allocated and the text handed in is never changed.
 * ============================================================================= */
#include "systems/recipes.h"

#include <SDL3/SDL.h>
#include "systems/lineparse.h"

/* What a reader of one line needs: the table, the kinds and the parse. */
typedef struct Reader {
    Recipes         *r;
    const ItemKinds *kinds;
    LineParse       *lp;
} Reader;

/* A whole number of 'text' in lo .. hi, or a mistake naming 'what'. */
static bool read_number(Reader *rd, const char *text, int lo, int hi, const char *what, int *out)
{
    int n = 0;
    if (text == NULL || !lineparse_whole(text, &n) || n < lo || n > hi) {
        return lineparse_fail(rd->lp, "%s '%s' is not a whole number from %d to %d", what, text != NULL ? text : "", lo, hi);
    }
    *out = n;
    return true;
}

/* A name for a station or a group: there, and short enough to keep. */
static bool read_word_name(Reader *rd, const char *word, const char *what)
{
    if (word == NULL) return lineparse_fail(rd->lp, "%s has no name", what);
    if (SDL_strlen(word) >= RECIPE_WORD) return lineparse_fail(rd->lp, "%s name '%s' is longer than %d letters", what, word, RECIPE_WORD - 1);
    return true;
}

static int find_group(const Recipes *r, const char *name)
{
    for (int g = 0; g < r->groups; g++) {
        if (SDL_strcmp(r->group[g].name, name) == 0) return g;
    }
    return -1;
}

int recipes_station(const Recipes *r, const char *name)
{
    if (r == NULL || name == NULL) return -1;
    for (int s = 0; s < r->stations; s++) {
        if (SDL_strcmp(r->station[s].name, name) == 0) return s;
    }
    return -1;
}

/* A kind by its name, or a mistake. */
static bool read_kind(Reader *rd, const char *name, int *out)
{
    const int k = item_kind_find(rd->kinds, name);
    if (k <= 0) return lineparse_fail(rd->lp, "unknown kind '%s'", name);
    *out = k;
    return true;
}

/* What an input asks for: "@group" (a negative number: -1 - group) or a kind. */
static bool read_what(Reader *rd, const char *name, int *out)
{
    if (name[0] != '@') return read_kind(rd, name, out);
    const int g = find_group(rd->r, name + 1);
    if (g < 0) return lineparse_fail(rd->lp, "unknown group '%s'", name);
    *out = -1 - g;
    return true;
}

/* Cuts "word*N" at its '*': the count in '*count' (1 with none), 1 .. hi. */
static bool cut_count(Reader *rd, char *word, int hi, int *count)
{
    *count = 1;
    char *star = SDL_strchr(word, '*');
    if (star == NULL) return true;
    *star = '\0';
    return read_number(rd, star + 1, 1, hi, "the count", count);
}

/* An input: "name", "@group", "name>leave", with "*N" after it when
 * 'counted' (else a '*' is a mistake). */
static bool read_input(Reader *rd, char *word, bool counted, int *what, int *leave, int *count)
{
    *leave = 0;
    *count = 1;
    if (!counted && SDL_strchr(word, '*') != NULL) return lineparse_fail(rd->lp, "'%s': only a shapeless recipe's input has a count", word);
    if (counted && !cut_count(rd, word, RECIPE_CELLS, count)) return false;
    char *arrow = SDL_strchr(word, '>');
    if (arrow != NULL) {
        *arrow = '\0';
        if (!read_kind(rd, arrow + 1, leave)) return false;
    }
    if (word[0] == '\0') return lineparse_fail(rd->lp, "an input with no name");
    return read_what(rd, word, what);
}

/* The result: "name" or "name*N", N up to the kind's largest stack. */
static bool read_result(Reader *rd, char *word, ItemStack *out)
{
    if (word == NULL) return lineparse_fail(rd->lp, "the recipe has no result");
    int count = 1, kind = 0;
    if (!cut_count(rd, word, ITEM_STACK_LIMIT, &count) || !read_kind(rd, word, &kind)) return false;
    if (count > item_stack_limit(rd->kinds, kind)) {
        return lineparse_fail(rd->lp, "%d of '%s' is more than its largest stack (%d)", count, word, item_stack_limit(rd->kinds, kind));
    }
    *out = item_stack(kind, count);
    return true;
}

/* "station <name> <side> [<station it also serves> ...]" or "station <name> timed". */
static bool read_station(Reader *rd, char *rest)
{
    Recipes *r = rd->r;
    const char *name = lineparse_word(&rest);
    const char *size = lineparse_word(&rest);
    if (!read_word_name(rd, name, "the station")) return false;
    if (recipes_station(r, name) >= 0) return lineparse_fail(rd->lp, "the station '%s' is named twice", name);
    if (r->stations >= RECIPE_STATIONS) return lineparse_fail(rd->lp, "more than %d stations", RECIPE_STATIONS);
    RecipeStation st = { 0 };
    SDL_strlcpy(st.name, name, sizeof st.name);
    st.serves = 1u << r->stations;
    if (size != NULL && SDL_strcmp(size, "timed") == 0) {
        st.timed = true;
    } else if (!read_number(rd, size, 1, RECIPE_SIDE, "the station's side", &st.side)) {
        return false;
    }
    for (const char *also = lineparse_word(&rest); also != NULL; also = lineparse_word(&rest)) {
        const int other = recipes_station(r, also);
        if (other < 0) return lineparse_fail(rd->lp, "unknown station '%s'", also);
        if (st.timed || r->station[other].timed) return lineparse_fail(rd->lp, "a timed station makes only its own recipes");
        if (r->station[other].side > st.side) return lineparse_fail(rd->lp, "'%s' is bigger than '%s'", also, name);
        st.serves |= r->station[other].serves;
    }
    r->station[r->stations++] = st;
    return true;
}

/* "group <name> <kind> <kind> ...". */
static bool read_group(Reader *rd, char *rest)
{
    Recipes *r = rd->r;
    const char *name = lineparse_word(&rest);
    if (!read_word_name(rd, name, "the group")) return false;
    if (find_group(r, name) >= 0) return lineparse_fail(rd->lp, "the group '%s' is named twice", name);
    if (r->groups >= RECIPE_GROUPS) return lineparse_fail(rd->lp, "more than %d groups", RECIPE_GROUPS);
    RecipeGroup *g = &r->group[r->groups];
    SDL_zerop(g);
    SDL_strlcpy(g->name, name, sizeof g->name);
    for (const char *word = lineparse_word(&rest); word != NULL; word = lineparse_word(&rest)) {
        if (g->count >= RECIPE_GROUP_KINDS) return lineparse_fail(rd->lp, "more than %d kinds in a group", RECIPE_GROUP_KINDS);
        if (!read_kind(rd, word, &g->kind[g->count])) return false;
        g->count++;
    }
    if (g->count == 0) return lineparse_fail(rd->lp, "the group '%s' has no kinds", name);
    r->groups++;
    return true;
}

/* The station a recipe names: known, and a grid ('timed' false) or a timed one. */
static bool read_recipe_station(Reader *rd, const char *word, bool timed, int *out)
{
    const int s = recipes_station(rd->r, word);
    if (word == NULL || s < 0) return lineparse_fail(rd->lp, "unknown station '%s'", word != NULL ? word : "");
    if (rd->r->station[s].timed != timed) {
        return lineparse_fail(rd->lp, timed ? "'%s' is a grid, not a timed station" : "'%s' is a timed station, not a grid", word);
    }
    *out = s;
    return true;
}

/* ---- Shaped recipes ---------------------------------------------------------------- */

/* The pattern "PPP/.S./.S." into 'cells' (side x side, row by row, ' ' for
 * nothing laid out), its rows and columns in '*rows', '*cols'. */
static bool read_pattern(Reader *rd, const char *pattern, int side, char cells[RECIPE_CELLS], int *rows, int *cols)
{
    SDL_memset(cells, '.', RECIPE_CELLS);
    *rows = 0;
    *cols = -1;
    int col = 0;
    for (const char *p = pattern;; p++) {
        if (*p == '/' || *p == '\0') {
            if (*cols >= 0 && col != *cols) {
                return lineparse_fail(rd->lp, "a ragged pattern: row %d has %d cells, row 1 has %d", *rows + 1, col, *cols);
            }
            if (col == 0) return lineparse_fail(rd->lp, "the pattern's row %d is empty", *rows + 1);
            *cols = col;
            (*rows)++;
            col = 0;
            if (*p == '\0') break;
            continue;
        }
        if (*rows >= side || col >= side) {
            return lineparse_fail(rd->lp, "the pattern '%s' is bigger than the station's %d x %d", pattern, side, side);
        }
        if (*p != '.' && !SDL_isalnum((unsigned char)*p)) return lineparse_fail(rd->lp, "'%c' in the pattern: a cell is a letter, a digit or '.'", *p);
        cells[*rows * RECIPE_SIDE + col] = *p;
        col++;
    }
    return true;
}

/* True when 'letter' is one of the pattern's cells. */
static bool in_pattern(const char cells[RECIPE_CELLS], char letter)
{
    for (int i = 0; i < RECIPE_CELLS; i++) {
        if (cells[i] == letter) return true;
    }
    return false;
}

/* The pattern's keys ("P=@plank") into 'what' and 'leave' by the letter. */
static bool read_keys(Reader *rd, char **rest, const char cells[RECIPE_CELLS], int what[128], int leave[128], bool *mirror)
{
    bool used[128] = { false };
    for (char *word = lineparse_word(rest); word != NULL; word = lineparse_word(rest)) {
        if (SDL_strcmp(word, "mirror") == 0) {
            *mirror = true;
            continue;
        }
        const unsigned char letter = (unsigned char)word[0];
        if (!SDL_isalnum(letter) || word[1] != '=') return lineparse_fail(rd->lp, "'%s' is not a key: a letter, '=' and an input", word);
        if (used[letter]) return lineparse_fail(rd->lp, "the key '%c' is given twice", letter);
        if (!in_pattern(cells, (char)letter)) return lineparse_fail(rd->lp, "the key '%c' is not in the pattern", letter);
        int count = 0;
        if (!read_input(rd, word + 2, false, &what[letter], &leave[letter], &count)) return false;
        used[letter] = true;
    }
    for (int i = 0; i < RECIPE_CELLS; i++) {
        const unsigned char c = (unsigned char)cells[i];
        if (c != '.' && !used[c]) return lineparse_fail(rd->lp, "'%c' in the pattern has no key", c);
    }
    return true;
}

/* The cells cut to the box round the filled ones, into the recipe. */
static bool trim_pattern(Reader *rd, const char cells[RECIPE_CELLS], const int what[128], const int leave[128], Recipe *out)
{
    int x0 = RECIPE_SIDE, y0 = RECIPE_SIDE, x1 = -1, y1 = -1;
    for (int y = 0; y < RECIPE_SIDE; y++) {
        for (int x = 0; x < RECIPE_SIDE; x++) {
            if (cells[y * RECIPE_SIDE + x] == '.') continue;
            x0 = SDL_min(x0, x); y0 = SDL_min(y0, y);
            x1 = SDL_max(x1, x); y1 = SDL_max(y1, y);
        }
    }
    if (x1 < 0) return lineparse_fail(rd->lp, "the pattern is empty");
    out->w = x1 - x0 + 1;
    out->h = y1 - y0 + 1;
    for (int y = 0; y < out->h; y++) {
        for (int x = 0; x < out->w; x++) {
            const unsigned char c = (unsigned char)cells[(y0 + y) * RECIPE_SIDE + x0 + x];
            out->in[y * out->w + x] = c == '.' ? 0 : what[c];
            out->leave[y * out->w + x] = c == '.' ? 0 : leave[c];
        }
    }
    return true;
}

/* "shaped <station> <result> [mirror] <pattern> <key> ... [mirror]". */
static bool read_shaped(Reader *rd, char *rest, Recipe *out)
{
    out->type = RECIPE_SHAPED;
    if (!read_recipe_station(rd, lineparse_word(&rest), false, &out->station)) return false;
    if (!read_result(rd, lineparse_word(&rest), &out->result)) return false;
    const char *pattern = lineparse_word(&rest);
    if (pattern != NULL && SDL_strcmp(pattern, "mirror") == 0) {
        out->mirror = true;
        pattern = lineparse_word(&rest);
    }
    if (pattern == NULL) return lineparse_fail(rd->lp, "the recipe has no pattern");
    char cells[RECIPE_CELLS];
    int rows = 0, cols = 0;
    int what[128] = { 0 }, leave[128] = { 0 };
    if (!read_pattern(rd, pattern, rd->r->station[out->station].side, cells, &rows, &cols)) return false;
    if (!read_keys(rd, &rest, cells, what, leave, &out->mirror)) return false;
    return trim_pattern(rd, cells, what, leave, out);
}

/* ---- Shapeless and timed recipes, and fuels ------------------------------------------- */

/* "shapeless <station> <result> <input>[*N] ...". */
static bool read_shapeless(Reader *rd, char *rest, Recipe *out)
{
    out->type = RECIPE_SHAPELESS;
    out->h = 1;
    if (!read_recipe_station(rd, lineparse_word(&rest), false, &out->station)) return false;
    if (!read_result(rd, lineparse_word(&rest), &out->result)) return false;
    const int side = rd->r->station[out->station].side;
    for (char *word = lineparse_word(&rest); word != NULL; word = lineparse_word(&rest)) {
        int what = 0, leave = 0, count = 0;
        if (!read_input(rd, word, true, &what, &leave, &count)) return false;
        if (out->w + count > side * side) return lineparse_fail(rd->lp, "more inputs than the station's %d cells", side * side);
        for (int i = 0; i < count; i++) {
            out->in[out->w] = what;
            out->leave[out->w] = leave;
            out->w++;
        }
    }
    if (out->w == 0) return lineparse_fail(rd->lp, "the recipe has no inputs");
    return true;
}

/* "timed <station> <result> <input> <ticks>". */
static bool read_timed(Reader *rd, char *rest, Recipe *out)
{
    out->type = RECIPE_TIMED;
    out->w = out->h = 1;
    if (!read_recipe_station(rd, lineparse_word(&rest), true, &out->station)) return false;
    if (!read_result(rd, lineparse_word(&rest), &out->result)) return false;
    char *input = lineparse_word(&rest);
    if (input == NULL) return lineparse_fail(rd->lp, "the recipe has no input");
    int count = 0;
    if (!read_input(rd, input, false, &out->in[0], &out->leave[0], &count)) return false;
    if (out->leave[0] != 0) return lineparse_fail(rd->lp, "a timed recipe's input leaves nothing behind");
    return read_number(rd, lineparse_word(&rest), 1, 100000, "the ticks", &out->ticks);
}

/* "fuel <input> <ticks>". */
static bool read_fuel(Reader *rd, char *rest)
{
    Recipes *r = rd->r;
    if (r->fuels >= RECIPE_FUELS) return lineparse_fail(rd->lp, "more than %d fuels", RECIPE_FUELS);
    RecipeFuel f = { 0 };
    char *input = lineparse_word(&rest);
    int count = 0;
    if (input == NULL) return lineparse_fail(rd->lp, "the fuel has no name");
    if (!read_input(rd, input, false, &f.what, &f.leave, &count)) return false;
    if (!read_number(rd, lineparse_word(&rest), 1, 100000, "the ticks", &f.ticks)) return false;
    r->fuel[r->fuels++] = f;
    return true;
}

/* ---- Duplicates, the index, the whole file ---------------------------------------------- */

/* Recipe 'a''s cells as its mirror image (a SHAPED recipe's), into 'out'. */
static void mirrored_cells(const Recipe *a, int out[RECIPE_CELLS])
{
    for (int y = 0; y < a->h; y++) {
        for (int x = 0; x < a->w; x++) out[y * a->w + x] = a->in[y * a->w + (a->w - 1 - x)];
    }
}

/* True when 'a' and 'b' take the same inputs at the same station. */
static bool same_inputs(const Recipe *a, const Recipe *b)
{
    if (a->type != b->type || a->station != b->station || a->w != b->w || a->h != b->h) return false;
    const int n = a->w * a->h;
    if (a->type == RECIPE_SHAPELESS) {   /* the same counts of each: sort both */
        int sa[RECIPE_CELLS], sb[RECIPE_CELLS];
        SDL_memcpy(sa, a->in, sizeof sa);
        SDL_memcpy(sb, b->in, sizeof sb);
        for (int i = 1; i < n; i++) {
            for (int j = i; j > 0 && sa[j] < sa[j - 1]; j--) { const int t = sa[j]; sa[j] = sa[j - 1]; sa[j - 1] = t; }
            for (int j = i; j > 0 && sb[j] < sb[j - 1]; j--) { const int t = sb[j]; sb[j] = sb[j - 1]; sb[j - 1] = t; }
        }
        return SDL_memcmp(sa, sb, sizeof(int) * (size_t)n) == 0;
    }
    if (SDL_memcmp(a->in, b->in, sizeof(int) * (size_t)n) == 0) return true;
    if (a->type != RECIPE_SHAPED || (!a->mirror && !b->mirror)) return false;
    int m[RECIPE_CELLS];
    mirrored_cells(a, m);
    return SDL_memcmp(m, b->in, sizeof(int) * (size_t)n) == 0;
}

static int compare_keys(const void *pa, const void *pb)
{
    const RecipeKey *a = pa, *b = pb;
    if (a->key != b->key) return a->key < b->key ? -1 : 1;
    if (a->recipe != b->recipe) return a->recipe < b->recipe ? -1 : 1;
    return a->mirrored - b->mirrored;
}

/* Files every recipe (a mirrored one twice) and sorts the index. */
static void build_index(Recipes *r)
{
    r->keys = 0;
    for (int i = 0; i < r->recipes; i++) {
        const Recipe *rc = &r->recipe[i];
        if (rc->type == RECIPE_TIMED) continue;
        const Uint32 key = rc->type == RECIPE_SHAPED ? recipes_key_shaped(rc->w, rc->h, rc->in) : recipes_key_shapeless(rc->w);
        r->key[r->keys++] = (RecipeKey){ key, i, 0 };
        if (rc->type == RECIPE_SHAPED && rc->mirror) {
            int m[RECIPE_CELLS];
            mirrored_cells(rc, m);
            r->key[r->keys++] = (RecipeKey){ recipes_key_shaped(rc->w, rc->h, m), i, 1 };
        }
    }
    SDL_qsort(r->key, (size_t)r->keys, sizeof r->key[0], compare_keys);   /* the order is total: the same on every run */
}

/* One recipe line ('kind' 0 shaped, 1 shapeless, 2 timed): read, checked
 * against those before it, kept. */
static bool read_recipe(Reader *rd, int kind, char *rest)
{
    Recipes *r = rd->r;
    if (r->recipes >= RECIPES_MAX) return lineparse_fail(rd->lp, "more than %d recipes", RECIPES_MAX);
    Recipe rc = { 0 };
    rc.line = rd->lp->line;
    const bool ok = kind == 0 ? read_shaped(rd, rest, &rc) : kind == 1 ? read_shapeless(rd, rest, &rc) : read_timed(rd, rest, &rc);
    if (!ok) return false;
    for (int i = 0; i < r->recipes; i++) {
        if (same_inputs(&r->recipe[i], &rc)) return lineparse_fail(rd->lp, "the same recipe as line %d", r->recipe[i].line);
    }
    r->recipe[r->recipes++] = rc;
    return true;
}

/* One line of the file. */
static bool read_line(Reader *rd, char *line)
{
    static const char *const WORDS[] = { "shaped", "shapeless", "timed", "station", "group", "fuel" };
    char *rest = line;
    const char *word = lineparse_word(&rest);
    if (word == NULL) return true;   /* an empty line, or only a comment */
    const int key = lineparse_key(word, WORDS, (int)SDL_arraysize(WORDS));
    switch (key) {
    case 0: case 1: case 2: return read_recipe(rd, key, rest);
    case 3: return read_station(rd, rest);
    case 4: return read_group(rd, rest);
    case 5: return read_fuel(rd, rest);
    default: return lineparse_fail(rd->lp, "unknown word '%s' (shaped, shapeless, timed, station, group or fuel)", word);
    }
}

bool recipes_read(Recipes *out, const ItemKinds *kinds, const char *text, char *error, size_t error_size)
{
    SDL_zerop(out);
    LineParse lp;
    lineparse_init(&lp, error, error_size);
    Reader rd = { out, kinds, &lp };
    const char *at = text != NULL ? text : "";
    char line[512];
    bool too_long = false;
    while (lineparse_next_line(&lp, &at, line, sizeof line, &too_long)) {
        if (too_long) {
            (void)lineparse_fail(&lp, "the line is longer than %d characters", (int)sizeof line - 1);
            break;
        }
        if (!read_line(&rd, line)) break;
    }
    if (lp.failed) {
        SDL_zerop(out);
        return false;
    }
    build_index(out);
    return true;
}
