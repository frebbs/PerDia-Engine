/* =============================================================================
 * systems/recipes.c: a grid matched against the recipes, a result taken, and
 * a timed station's tick (see recipes.h; the file is read by recipes_read.c)
 *
 * THE MATCH. The grid is cut to the box round its filled cells (a Trimmed):
 * its width, height and which of its cells are filled make the same key a
 * SHAPED recipe was filed under, and the number of filled cells the key of a
 * SHAPELESS one. The index is sorted by key and, under one key, by the
 * recipe's place in the file, so the first recipe that passes the cell by
 * cell comparison is the one earliest in the file. A shapeless recipe is
 * compared by giving each of its inputs a cell of its own (backtracking:
 * at most 9 inputs, and a group may overlap a kind, so the first cell that
 * fits is not always the right one).
 * ============================================================================= */
#include "systems/recipes.h"

#include <SDL3/SDL.h>

/* The grid cut to the box round its filled cells. */
typedef struct Trimmed {
    int w, h;                    /* the box's size */
    int filled;                  /* how many cells in it are filled */
    int kind[RECIPE_CELLS];      /* the box's cells' kinds, row by row (0: empty) */
    int cell[RECIPE_CELLS];      /* each box cell's index in the grid */
} Trimmed;

Uint32 recipes_key_shaped(int w, int h, const int *in)
{
    Uint32 mask = 0;
    for (int i = 0; i < w * h && i < RECIPE_CELLS; i++) mask |= in[i] != 0 ? 1u << i : 0u;
    return 0x80000000u | (Uint32)w << 16 | (Uint32)h << 12 | mask;
}

Uint32 recipes_key_shapeless(int inputs)
{
    return 0x40000000u | (Uint32)inputs;
}

bool recipes_accepts(const Recipes *r, int in, int kind)
{
    if (r == NULL || in == 0 || kind <= 0) return false;
    if (in > 0) return in == kind;
    const int g = -1 - in;
    if (g >= r->groups) return false;
    for (int i = 0; i < r->group[g].count; i++) {
        if (r->group[g].kind[i] == kind) return true;
    }
    return false;
}

/* A cell's want against what lies there: an empty want takes only an empty cell. */
static bool cell_fits(const Recipes *r, int want, int kind)
{
    return want == 0 ? kind == 0 : recipes_accepts(r, want, kind);
}

/* The station's grid side, or 0 when 'station' is no grid of this table. */
static int grid_side(const Recipes *r, int station)
{
    if (r == NULL || station < 0 || station >= r->stations || r->station[station].timed) return 0;
    return r->station[station].side;
}

/* Cuts the grid's side x side cells to the box round the filled ones. */
static void trim_grid(const Container *grid, int side, Trimmed *t)
{
    int x0 = side, y0 = side, x1 = -1, y1 = -1;
    SDL_zerop(t);
    for (int y = 0; y < side; y++) {
        for (int x = 0; x < side; x++) {
            if (item_stack_empty(grid->slot[y * side + x])) continue;
            x0 = SDL_min(x0, x); y0 = SDL_min(y0, y);
            x1 = SDL_max(x1, x); y1 = SDL_max(y1, y);
        }
    }
    if (x1 < 0) return;
    t->w = x1 - x0 + 1;
    t->h = y1 - y0 + 1;
    for (int y = 0; y < t->h; y++) {
        for (int x = 0; x < t->w; x++) {
            const int at = (y0 + y) * side + x0 + x, i = y * t->w + x;
            const ItemStack s = grid->slot[at];
            t->kind[i] = item_stack_empty(s) ? 0 : s.kind;
            t->cell[i] = at;
            t->filled += item_stack_empty(s) ? 0 : 1;
        }
    }
}

/* The first index line with 'key' (or where it would be). */
static int first_key(const Recipes *r, Uint32 key)
{
    int lo = 0, hi = r->keys;
    while (lo < hi) {
        const int mid = lo + (hi - lo) / 2;
        if (r->key[mid].key < key) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* The pattern cell under box cell i (the mirror image's when 'mirrored'). */
static int pattern_at(const Recipe *rc, int i, bool mirrored)
{
    const int x = i % rc->w, y = i / rc->w;
    return y * rc->w + (mirrored ? rc->w - 1 - x : x);
}

static bool shaped_fits(const Recipes *r, const Recipe *rc, bool mirrored, const Trimmed *t)
{
    if (rc->w != t->w || rc->h != t->h) return false;
    for (int i = 0; i < t->w * t->h; i++) {
        if (!cell_fits(r, rc->in[pattern_at(rc, i, mirrored)], t->kind[i])) return false;
    }
    return true;
}

/* Gives inputs 'next' .. of 'rc' each a filled box cell of its own not yet
 * 'taken' (bits); the cell each got in 'got'. */
static bool assign(const Recipes *r, const Recipe *rc, const Trimmed *t, int next, Uint32 taken, int got[RECIPE_CELLS])
{
    if (next == rc->w) return true;
    for (int i = 0; i < t->w * t->h; i++) {
        if ((taken & (1u << i)) != 0 || t->kind[i] == 0 || !recipes_accepts(r, rc->in[next], t->kind[i])) continue;
        got[next] = i;
        if (assign(r, rc, t, next + 1, taken | 1u << i, got)) return true;
    }
    return false;
}

/* The first recipe under 'key' (and earlier than 'best') that the box fits
 * at this station; its leftovers into 'm'. Returns the new best. */
static int search_key(const Recipes *r, int station, Uint32 key, const Trimmed *t, int best, RecipeMatch *m)
{
    const Uint32 serves = r->station[station].serves;
    for (int k = first_key(r, key); k < r->keys && r->key[k].key == key && r->key[k].recipe < best; k++) {
        const Recipe *rc = &r->recipe[r->key[k].recipe];
        if ((serves & (1u << rc->station)) == 0) continue;
        int got[RECIPE_CELLS];
        const bool mirrored = r->key[k].mirrored != 0;
        if (rc->type == RECIPE_SHAPED ? !shaped_fits(r, rc, mirrored, t) : !assign(r, rc, t, 0, 0u, got)) continue;
        SDL_zeroa(m->leave);
        m->mirrored = mirrored;
        for (int i = 0; i < rc->w * rc->h; i++) {
            if (rc->type == RECIPE_SHAPED) m->leave[t->cell[i]] = rc->leave[pattern_at(rc, i, mirrored)];
            else m->leave[t->cell[got[i]]] = rc->leave[i];
        }
        return r->key[k].recipe;
    }
    return best;
}

RecipeMatch recipes_match(const Recipes *r, const ItemKinds *kinds, int station, const Container *grid)
{
    (void)kinds;   /* the kinds are matched by number; kept for a future rule that reads them (a tag that must match) */
    RecipeMatch m = { -1, false, { 0 } };
    const int side = grid_side(r, station);
    if (side == 0 || grid == NULL || grid->size < side * side) return m;
    Trimmed t;
    trim_grid(grid, side, &t);
    if (t.filled == 0) return m;
    int best = RECIPES_MAX;
    best = search_key(r, station, recipes_key_shaped(t.w, t.h, t.kind), &t, best, &m);
    RecipeMatch shapeless = m;
    const int other = search_key(r, station, recipes_key_shapeless(t.filled), &t, best, &shapeless);
    if (other < best) {
        best = other;
        m = shapeless;
    }
    m.recipe = best < RECIPES_MAX ? best : -1;
    if (m.recipe < 0) SDL_zeroa(m.leave);
    return m;
}

bool recipes_take(const Recipes *r, const ItemKinds *kinds, int station, Container *grid, RecipeTake *out, ItemLedger *ledger)
{
    SDL_zerop(out);
    const RecipeMatch m = recipes_match(r, kinds, station, grid);
    if (m.recipe < 0) return false;
    const int side = grid_side(r, station);
    for (int i = 0; i < side * side; i++) {
        const ItemStack used = container_take(grid, i, 1);
        if (item_stack_empty(used)) continue;
        item_ledger_add(ledger, used.kind, -1);
        if (m.leave[i] == 0) continue;
        const ItemStack left = item_stack(m.leave[i], 1);
        item_ledger_add(ledger, left.kind, 1);
        if (item_stack_empty(container_put(grid, kinds, i, left))) continue;   /* into its own cell, now empty */
        out->left[out->lefts++] = left;
    }
    out->result = r->recipe[m.recipe].result;
    item_ledger_add(ledger, out->result.kind, out->result.count);
    return true;
}

/* ---- A timed station ------------------------------------------------------------------ */

int recipes_timed_for(const Recipes *r, int station, int kind)
{
    if (r == NULL || station < 0 || station >= r->stations || !r->station[station].timed) return -1;
    for (int i = 0; i < r->recipes; i++) {
        const Recipe *rc = &r->recipe[i];
        if (rc->type == RECIPE_TIMED && (r->station[station].serves & (1u << rc->station)) != 0 && recipes_accepts(r, rc->in[0], kind)) return i;
    }
    return -1;
}

static const RecipeFuel *fuel_for(const Recipes *r, int kind)
{
    for (int i = 0; r != NULL && i < r->fuels; i++) {
        if (recipes_accepts(r, r->fuel[i].what, kind)) return &r->fuel[i];
    }
    return NULL;
}

int recipes_fuel_ticks(const Recipes *r, int kind)
{
    const RecipeFuel *f = fuel_for(r, kind);
    return f != NULL ? f->ticks : 0;
}

/* Lights the next fuel, if there is one that may burn. */
static void light(const Recipes *r, const ItemKinds *kinds, Container *slots, RecipeBurner *b, ItemLedger *ledger)
{
    const ItemStack fuel = slots->slot[RECIPE_BURNER_FUEL];
    const RecipeFuel *f = item_stack_empty(fuel) ? NULL : fuel_for(r, fuel.kind);
    if (f == NULL || (f->leave != 0 && fuel.count > 1)) return;   /* what it leaves needs the slot to itself */
    (void)container_take(slots, RECIPE_BURNER_FUEL, 1);
    item_ledger_add(ledger, fuel.kind, -1);
    if (f->leave != 0) {
        (void)container_put(slots, kinds, RECIPE_BURNER_FUEL, item_stack(f->leave, 1));
        item_ledger_add(ledger, f->leave, 1);
    }
    b->burn = b->burn_full = f->ticks;
}

void recipes_burner_tick(const Recipes *r, const ItemKinds *kinds, int station, Container *slots, RecipeBurner *b, ItemLedger *ledger)
{
    if (r == NULL || slots == NULL || b == NULL || slots->size < RECIPE_BURNER_SLOTS) return;
    if (station < 0 || station >= r->stations || !r->station[station].timed) return;
    const ItemStack in = slots->slot[RECIPE_BURNER_IN];
    const int rec = item_stack_empty(in) ? -1 : recipes_timed_for(r, station, in.kind);
    if (rec != b->recipe) {
        b->recipe = rec;
        b->progress = 0;
    }
    const ItemStack result = rec >= 0 ? r->recipe[rec].result : (ItemStack){ 0 };
    const bool can = rec >= 0 && container_room(slots, kinds, result, RECIPE_BURNER_OUT, 1) >= result.count;
    if (b->burn <= 0 && can) light(r, kinds, slots, b, ledger);
    if (b->burn <= 0) {
        b->progress = 0;
        return;
    }
    b->burn--;
    if (!can) {
        b->progress = 0;
        return;
    }
    if (++b->progress < r->recipe[rec].ticks) return;
    b->progress = 0;
    (void)container_take(slots, RECIPE_BURNER_IN, 1);
    item_ledger_add(ledger, in.kind, -1);
    (void)container_add_range(slots, kinds, result, RECIPE_BURNER_OUT, 1);   /* it fits: 'can' said so */
    item_ledger_add(ledger, result.kind, result.count);
}

/* ---- Descriptions ---------------------------------------------------------------------- */

static const DescField RECIPE_BURNER_FIELDS[] = {
    DESC_FIELD(RecipeBurner, recipe),
    DESC_FIELD(RecipeBurner, progress),
    DESC_FIELD(RecipeBurner, burn),
    DESC_FIELD(RecipeBurner, burn_full),
};
const DescType desc_recipe_burner = DESC_TYPE(RecipeBurner, RECIPE_BURNER_FIELDS);
