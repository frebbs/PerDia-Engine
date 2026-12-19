/* =============================================================================
 * ui/item_screen.c: the item screen's layout and rules (see item_screen.h;
 * the input is made in item_screen_input.c, the drawing is item_draw.c)
 *
 * Every action is one of a few moves at ONE slot (primary_at, secondary_at,
 * transfer_at, a drop), whether a click, a drag or a key asked for it; each
 * move is a call of systems/items.h, which hands back what did not fit, and
 * that rest stays in the hand. Making a recipe is the only place items are
 * made and used, and it is written to the result's ledger. "Make all" works
 * on COPIES of the grid and the pack and keeps them only when the result
 * and everything left behind fitted, so it stops cleanly at a full pack.
 * ============================================================================= */
#include "ui/item_screen.h"

#include <SDL3/SDL.h>

/* ---- The layout ---------------------------------------------------------------------- */

static bool area_ok(const ItemScreenSetup *set, int a)
{
    return set != NULL && a >= 0 && a < set->areas && a < ITEM_SCREEN_AREAS;
}

/* A GRID area's side: its station's (0 for none). */
static int grid_side(const ItemScreenSetup *set, const ItemArea *g)
{
    const Recipes *r = set->recipes;
    if (r == NULL || g->station < 0 || g->station >= r->stations || r->station[g->station].timed) return 0;
    return r->station[g->station].side;
}

int item_area_count(const ItemScreenSetup *set, int a)
{
    if (!area_ok(set, a)) return 0;
    const ItemArea *A = &set->area[a];
    if (A->role == ITEM_AREA_RESULT) {
        return area_ok(set, A->grid) && set->area[A->grid].role == ITEM_AREA_GRID && item_area_count(set, A->grid) > 0 ? 1 : 0;
    }
    if (A->box == NULL || A->first < 0 || A->first >= A->box->size) return 0;
    if (A->role == ITEM_AREA_GRID) {
        const int side = grid_side(set, A);
        return A->first == 0 && A->box->size >= side * side ? side * side : 0;
    }
    return SDL_clamp(A->count, 0, A->box->size - A->first);
}

Vec2 item_area_slot(const ItemScreenSetup *set, int a, int i)
{
    if (!area_ok(set, a)) return vec2(0.0f, 0.0f);
    const ItemArea *A = &set->area[a];
    int cols = SDL_max(A->columns, 1);
    if (A->role == ITEM_AREA_GRID) cols = SDL_max(grid_side(set, A), 1);
    const float step = set->slot + set->gap;
    return vec2(A->at.x + (float)(i % cols) * step, A->at.y + (float)(i / cols) * step);
}

bool item_screen_slot_at(const ItemScreenSetup *set, float x, float y, int *area, int *slot)
{
    for (int a = 0; set != NULL && a < set->areas && a < ITEM_SCREEN_AREAS; a++) {
        const int n = item_area_count(set, a);
        for (int i = 0; i < n; i++) {
            const Vec2 c = item_area_slot(set, a, i);
            if (x >= c.x && x < c.x + set->slot && y >= c.y && y < c.y + set->slot) {
                *area = a;
                *slot = i;
                return true;
            }
        }
    }
    return false;
}

void item_area_box(const ItemScreenSetup *set, int a, float out[4])
{
    const int n = item_area_count(set, a);
    SDL_memset(out, 0, sizeof(float) * 4);
    if (n <= 0) return;
    const Vec2 first = item_area_slot(set, a, 0);
    float x1 = first.x, y1 = first.y;
    for (int i = 0; i < n; i++) {
        const Vec2 c = item_area_slot(set, a, i);
        x1 = SDL_max(x1, c.x);
        y1 = SDL_max(y1, c.y);
    }
    const float half = set->gap * 0.5f;
    out[0] = first.x - half;
    out[1] = first.y - half;
    out[2] = x1 + set->slot - first.x + set->gap;
    out[3] = y1 + set->slot - first.y + set->gap;
}

/* The GRID area a RESULT area shows, or NULL. */
static const ItemArea *result_grid(const ItemScreenSetup *set, int a)
{
    if (item_area_count(set, a) == 0 || set->area[a].role != ITEM_AREA_RESULT) return NULL;
    return &set->area[set->area[a].grid];
}

ItemStack item_area_stack(const ItemScreenSetup *set, int a, int i)
{
    if (i < 0 || i >= item_area_count(set, a)) return (ItemStack){ 0 };
    const ItemArea *A = &set->area[a];
    if (A->role != ITEM_AREA_RESULT) return A->box->slot[A->first + i];
    const ItemArea *g = result_grid(set, a);
    const RecipeMatch m = recipes_match(set->recipes, set->kinds, g->station, g->box);
    return m.recipe >= 0 ? set->recipes->recipe[m.recipe].result : (ItemStack){ 0 };
}

/* ---- Small rules ------------------------------------------------------------------------ */

/* May 'st' be put into area 'a'? Only a STORE or a GRID, and only a kind
 * with one of its flags when it names some. */
static bool accepts(const ItemScreenSetup *set, int a, ItemStack st)
{
    const ItemArea *A = &set->area[a];
    if (A->role != ITEM_AREA_STORE && A->role != ITEM_AREA_GRID) return false;
    if (A->accepts == 0 || item_stack_empty(st)) return true;
    const ItemKind *k = item_kind(set->kinds, st.kind);
    return k != NULL && (k->flags & A->accepts) != 0;
}

/* The most stacks one step can drop: closing with a stack in hand and every
 * area a full GRID of RECIPE_CELLS (making once leaves at most RECIPE_CELLS;
 * a drop key or a click outside, one). The list holds that many. */
_Static_assert(ITEM_SCREEN_DROPS >= ITEM_SCREEN_AREAS * RECIPE_CELLS + 1, "ITEM_SCREEN_DROPS: room for the worst step");

/* Adds 'st' to the drops: onto a stack of the same item first (up to its
 * largest), else a new one. The list cannot fill (the assertion above); the
 * branch for a full list is only a guard, and adds to the last stack. */
static void push_drop(ItemScreenResult *res, const ItemKinds *kinds, ItemStack st)
{
    const int limit = SDL_max(item_stack_limit(kinds, st.kind), 1);
    for (int i = 0; i < res->drops && !item_stack_empty(st); i++) {
        if (!item_stack_same(res->drop[i], st)) continue;
        const int n = SDL_min(limit - res->drop[i].count, st.count);
        if (n > 0) { res->drop[i].count += n; st.count -= n; }
    }
    while (!item_stack_empty(st)) {
        if (res->drops == ITEM_SCREEN_DROPS) { res->drop[ITEM_SCREEN_DROPS - 1].count += st.count; return; }
        const int n = SDL_min(limit, st.count);
        res->drop[res->drops++] = item_stack_with(st, n);
        st.count -= n;
    }
}

/* Into the pack, and what does not fit into the drops. */
static void stow(const ItemScreenSetup *set, ItemScreenResult *res, ItemStack st)
{
    if (set->pack != NULL) st = container_add(set->pack, set->kinds, st);
    if (!item_stack_empty(st)) push_drop(res, set->kinds, st);
}

/* The hand is empty again: it remembers no place. */
static void hand_check(ItemScreen *s)
{
    if (!item_stack_empty(s->held)) return;
    s->held = (ItemStack){ 0 };
    s->held_area = s->held_slot = -1;
}

/* ---- Making a recipe ------------------------------------------------------------------- */

/* Makes the recipe of RESULT area 'a' once, into the hand: only when the
 * hand is empty or holds the same item with room for the whole result. */
static void make_one(ItemScreen *s, const ItemScreenSetup *set, int a, ItemScreenResult *res)
{
    const ItemArea *g = result_grid(set, a);
    const ItemStack result = item_area_stack(set, a, 0);
    if (g == NULL || item_stack_empty(result)) return;
    if (!item_stack_empty(s->held) &&
        (!item_stack_same(s->held, result) || s->held.count + result.count > item_stack_limit(set->kinds, result.kind))) return;
    RecipeTake t;
    if (!recipes_take(set->recipes, set->kinds, g->station, g->box, &t, &res->ledger)) return;
    if (item_stack_empty(s->held)) s->held = t.result;
    else s->held.count += t.result.count;
    s->held_area = s->held_slot = -1;   /* made: it came from no slot */
    for (int i = 0; i < t.lefts; i++) stow(set, res, t.left[i]);
    res->made++;
}

/* Makes it as many times as the inputs last, into the pack, while the result
 * and what is left behind all fit there. */
static void make_all(const ItemScreenSetup *set, int a, ItemScreenResult *res)
{
    const ItemArea *g = result_grid(set, a);
    if (g == NULL || set->pack == NULL || g->box == set->pack) return;
    for (int n = 0; n < ITEM_SCREEN_MAKE_MAX; n++) {
        Container grid = *g->box, pack = *set->pack;   /* copies: kept only if it all fits */
        ItemLedger ledger = { 0 };
        RecipeTake t;
        if (!recipes_take(set->recipes, set->kinds, g->station, &grid, &t, &ledger)) return;
        bool fits = item_stack_empty(container_add(&pack, set->kinds, t.result));
        for (int i = 0; i < t.lefts && fits; i++) fits = item_stack_empty(container_add(&pack, set->kinds, t.left[i]));
        if (!fits) return;
        *g->box = grid;
        *set->pack = pack;
        item_ledger_merge(&res->ledger, &ledger);
        res->made++;
    }
}

/* ---- The moves at one slot ---------------------------------------------------------------- */

/* An OUTPUT slot's stack into a hand that holds the same item: as much as it has room for. */
static void take_into_hand(ItemScreen *s, const ItemScreenSetup *set, Container *c, int at)
{
    if (!item_stack_same(s->held, c->slot[at])) return;
    const int room = item_stack_limit(set->kinds, s->held.kind) - s->held.count;
    s->held.count += container_take(c, at, room).count;
}

/* PRIMARY: pick up, put down, swap; take a result. */
static void primary_at(ItemScreen *s, const ItemScreenSetup *set, int a, int i, ItemScreenResult *res)
{
    const ItemArea *A = &set->area[a];
    if (A->role == ITEM_AREA_RESULT) { make_one(s, set, a, res); return; }
    Container *c = A->box;
    const int at = A->first + i;
    if (item_stack_empty(s->held)) {
        s->held = container_take(c, at, ITEM_STACK_LIMIT);
        s->held_area = a;
        s->held_slot = i;
    } else if (A->role == ITEM_AREA_OUTPUT) {
        take_into_hand(s, set, c, at);
    } else if (accepts(set, a, s->held)) {
        const ItemStack there = c->slot[at];
        if (item_stack_empty(there) || item_stack_same(there, s->held)) {
            s->held = container_put(c, set->kinds, at, s->held);
        } else {
            const ItemStack before = s->held;
            s->held = container_swap(c, set->kinds, at, s->held);
            if (!item_stack_same(before, s->held)) { s->held_area = a; s->held_slot = i; }   /* the swap was made */
        }
    }
    hand_check(s);
}

/* SECONDARY: pick up the bigger half, or put one down; take a result. */
static void secondary_at(ItemScreen *s, const ItemScreenSetup *set, int a, int i, ItemScreenResult *res)
{
    const ItemArea *A = &set->area[a];
    if (A->role == ITEM_AREA_RESULT) { make_one(s, set, a, res); return; }
    const int at = A->first + i;
    if (item_stack_empty(s->held)) {
        s->held = container_split(A->box, at);
        s->held_area = a;
        s->held_slot = i;
    } else if (accepts(set, a, s->held)) {
        s->held = container_put_one(A->box, set->kinds, at, s->held);
    }
    hand_check(s);
}

/* SHIFT + PRIMARY: the stack to the areas of the send list; make all from a result. */
static void transfer_at(const ItemScreenSetup *set, int a, int i, ItemScreenResult *res)
{
    const ItemArea *A = &set->area[a];
    if (A->role == ITEM_AREA_RESULT) { make_all(set, a, res); return; }
    const int at = A->first + i;
    for (int k = 0; k < A->sends && k < ITEM_SCREEN_SENDS; k++) {
        const int t = A->send[k];
        const ItemStack st = A->box->slot[at];
        if (item_stack_empty(st)) return;
        if (t == a || item_area_count(set, t) == 0 || !accepts(set, t, st)) continue;
        const ItemArea *T = &set->area[t];
        (void)container_transfer(A->box, at, T->box, set->kinds, T->first, item_area_count(set, t));
    }
}

/* DROP: the held stack, else one item of the slot. */
static void drop_at(ItemScreen *s, const ItemScreenSetup *set, int a, int i, ItemScreenResult *res)
{
    if (!item_stack_empty(s->held)) {
        push_drop(res, set->kinds, s->held);
        s->held = (ItemStack){ 0 };
        hand_check(s);
        return;
    }
    const ItemArea *A = &set->area[a];
    if (A->role == ITEM_AREA_RESULT || i < 0 || i >= item_area_count(set, a)) return;
    const ItemStack one = container_take(A->box, A->first + i, 1);
    if (!item_stack_empty(one)) push_drop(res, set->kinds, one);
}

/* ---- Drags ---------------------------------------------------------------------------- */

static bool dragged(const ItemScreen *s, int a, int i)
{
    return (s->dragged[a] >> i & 1u) != 0;
}

/* May a spread put some of the held stack into this slot? */
static bool spread_room(const ItemScreen *s, const ItemScreenSetup *set, int a, int i)
{
    if (!accepts(set, a, s->held)) return false;
    const ItemArea *A = &set->area[a];
    return container_room(A->box, set->kinds, s->held, A->first + i, 1) > 0;
}

/* The primary let go after a drag: one slot crossed is a click on it; more
 * share the held stack evenly (the rest stays in the hand), in the order of
 * the areas and their slots. */
static void spread(ItemScreen *s, const ItemScreenSetup *set, ItemScreenResult *res)
{
    int crossed = 0, last_a = -1, last_i = -1, targets = 0;
    for (int a = 0; a < set->areas; a++) {
        for (int i = 0; i < item_area_count(set, a); i++) {
            if (!dragged(s, a, i)) continue;
            crossed++;
            last_a = a;
            last_i = i;
            targets += spread_room(s, set, a, i) ? 1 : 0;
        }
    }
    if (crossed <= 1) {
        if (last_a >= 0) primary_at(s, set, last_a, last_i, res);
        return;
    }
    if (targets == 0) return;
    const int per = SDL_max(s->held.count / targets, 1);
    for (int a = 0; a < set->areas; a++) {
        for (int i = 0; i < item_area_count(set, a) && !item_stack_empty(s->held); i++) {
            if (!dragged(s, a, i) || !spread_room(s, set, a, i)) continue;
            const ItemArea *A = &set->area[a];
            const ItemStack want = item_stack_with(s->held, SDL_min(per, s->held.count));
            const ItemStack left = container_put(A->box, set->kinds, A->first + i, want);
            s->held.count -= want.count - left.count;
        }
    }
    hand_check(s);
}

static void end_drag(ItemScreen *s)
{
    s->drag = 0;
    SDL_zeroa(s->dragged);
}

/* The pointer has come onto slot (a, i) during a drag. */
static void cross(ItemScreen *s, const ItemScreenSetup *set, int a, int i)
{
    if (s->drag == 1) {
        if (!item_stack_empty(s->held) && spread_room(s, set, a, i)) s->dragged[a] |= (Uint64)1 << i;
        return;
    }
    if (!item_stack_empty(s->held) && accepts(set, a, s->held)) {
        const ItemArea *A = &set->area[a];
        s->held = container_put_one(A->box, set->kinds, A->first + i, s->held);
        hand_check(s);
    }
    s->dragged[a] |= (Uint64)1 << i;
}

/* Inside an area's box, or near enough (its title, the gaps round it). */
static bool inside_any(const ItemScreenSetup *set, float x, float y)
{
    const float m = set->slot * 0.6f;
    for (int a = 0; a < set->areas; a++) {
        float b[4];
        item_area_box(set, a, b);
        if (b[2] > 0.0f && x >= b[0] - m && x < b[0] + b[2] + m && y >= b[1] - m && y < b[1] + b[3] + m) return true;
    }
    return false;
}

/* The primary went down: on nothing (a held stack dropped outside every
 * area), with shift (send), on a result or an output (at once), on a slot
 * with a stack in hand (a drag begins: a click if it ends where it began). */
static void press_primary(ItemScreen *s, const ItemScreenSetup *set, const ItemPress *p, bool hit, int a, int i, ItemScreenResult *res)
{
    if (!hit) {
        if (!item_stack_empty(s->held) && !inside_any(set, p->x, p->y)) drop_at(s, set, -1, -1, res);
        return;
    }
    const int role = set->area[a].role;
    if (p->shift && (item_stack_empty(s->held) || role == ITEM_AREA_RESULT)) {   /* a result is made into the pack, whatever the hand holds */
        transfer_at(set, a, i, res);
    } else if (item_stack_empty(s->held) || role == ITEM_AREA_RESULT || role == ITEM_AREA_OUTPUT) {
        primary_at(s, set, a, i, res);
    } else {
        end_drag(s);
        s->drag = 1;
        s->dragged[a] |= (Uint64)1 << i;
    }
}

/* The secondary went down on a slot: half, or one put down (and a drag of "one each" begins). */
static void press_secondary(ItemScreen *s, const ItemScreenSetup *set, int a, int i, ItemScreenResult *res)
{
    const bool had = !item_stack_empty(s->held);
    const int role = set->area[a].role;
    secondary_at(s, set, a, i, res);
    if (had && (role == ITEM_AREA_STORE || role == ITEM_AREA_GRID)) {
        end_drag(s);
        s->drag = 2;
        s->dragged[a] |= (Uint64)1 << i;
    }
}

static void pointer_step(ItemScreen *s, const ItemScreenSetup *set, const ItemPress *p, ItemScreenResult *res)
{
    if (!p->pointer) return;
    s->pointer_x = p->x;
    s->pointer_y = p->y;
    int a = -1, i = -1;
    const bool hit = item_screen_slot_at(set, p->x, p->y, &a, &i);
    if (p->moved || p->primary_pressed || p->secondary_pressed) {
        s->pointer_on = true;
        if (hit) { s->area = a; s->slot = i; }
    }
    if (s->drag == 0 && p->primary_pressed) press_primary(s, set, p, hit, a, i, res);
    else if (s->drag == 0 && p->secondary_pressed && hit) press_secondary(s, set, a, i, res);
    else if (s->drag != 0 && hit && !dragged(s, a, i)) cross(s, set, a, i);
    if (s->drag == 1 && !p->primary_held) {
        spread(s, set, res);
        end_drag(s);
    } else if (s->drag == 2 && !p->secondary_held) {
        end_drag(s);
    }
}

/* ---- The keys' cursor ------------------------------------------------------------------- */

/* The cursor onto a slot that is there (the first area's first, if its own is gone). */
static void clamp_cursor(ItemScreen *s, const ItemScreenSetup *set)
{
    if (s->slot >= 0 && s->slot < item_area_count(set, s->area)) return;
    for (int a = 0; a < set->areas; a++) {
        if (item_area_count(set, a) == 0) continue;
        s->area = a;
        s->slot = 0;
        return;
    }
    s->area = s->slot = 0;
}

/* The cursor to the nearest slot in the direction (dx, dy): the one ahead
 * (by at least half a slot) with the least distance along plus twice the
 * distance across; none ahead: it stays. */
static void move_cursor(ItemScreen *s, const ItemScreenSetup *set, int dx, int dy)
{
    const Vec2 from = item_area_slot(set, s->area, s->slot);
    float best = 1e30f;
    for (int a = 0; a < set->areas; a++) {
        for (int i = 0; i < item_area_count(set, a); i++) {
            const Vec2 c = item_area_slot(set, a, i);
            const float ex = c.x - from.x, ey = c.y - from.y;
            const float along = ex * (float)dx + ey * (float)dy;
            const float across = SDL_fabsf(ex * (float)dy) + SDL_fabsf(ey * (float)dx);
            if (along < set->slot * 0.5f || along + 2.0f * across >= best) continue;
            best = along + 2.0f * across;
            s->area = a;
            s->slot = i;
        }
    }
}

static void keys_step(ItemScreen *s, const ItemScreenSetup *set, const ItemPress *p, ItemScreenResult *res)
{
    const int nx = p->nav_x != s->nav_x ? p->nav_x : 0, ny = p->nav_y != s->nav_y ? p->nav_y : 0;
    s->nav_x = p->nav_x;
    s->nav_y = p->nav_y;
    if (nx != 0) move_cursor(s, set, nx, 0);
    if (ny != 0) move_cursor(s, set, 0, ny);
    const bool act = p->confirm || p->half || p->transfer || p->drop;
    if (nx != 0 || ny != 0 || act) s->pointer_on = false;
    if (item_area_count(set, s->area) == 0) return;
    if (p->confirm) primary_at(s, set, s->area, s->slot, res);
    if (p->half) secondary_at(s, set, s->area, s->slot, res);
    if (p->transfer && (item_stack_empty(s->held) || set->area[s->area].role == ITEM_AREA_RESULT)) transfer_at(set, s->area, s->slot, res);
    if (p->drop) drop_at(s, set, s->area, s->slot, res);
}

/* ---- Opening, closing, stepping -------------------------------------------------------- */

void item_screen_open(ItemScreen *s, const ItemScreenSetup *set)
{
    if (s == NULL || set == NULL) return;
    s->open = true;
    end_drag(s);
    if (item_stack_empty(s->held)) hand_check(s);
    clamp_cursor(s, set);
}

void item_screen_close(ItemScreen *s, const ItemScreenSetup *set, ItemScreenResult *res)
{
    if (s == NULL || set == NULL || res == NULL) return;
    if (!item_stack_empty(s->held)) {
        const int a = s->held_area, i = s->held_slot;
        if (i >= 0 && i < item_area_count(set, a) && accepts(set, a, s->held)) {
            s->held = container_put(set->area[a].box, set->kinds, set->area[a].first + i, s->held);
        }
        stow(set, res, s->held);
    }
    s->held = (ItemStack){ 0 };
    hand_check(s);
    for (int a = 0; s->open && a < set->areas; a++) {
        const ItemArea *A = &set->area[a];
        if (A->role != ITEM_AREA_GRID || A->keeps) continue;
        for (int i = 0; i < item_area_count(set, a); i++) stow(set, res, container_take(A->box, i, ITEM_STACK_LIMIT));
    }
    res->closed = s->open;
    s->open = false;
    end_drag(s);
}

ItemScreenResult item_screen_step(ItemScreen *s, const ItemScreenSetup *set, const ItemPress *p)
{
    ItemScreenResult res;
    SDL_zero(res);
    if (s == NULL || set == NULL || p == NULL || !s->open) return res;
    clamp_cursor(s, set);
    if (p->close) {
        item_screen_close(s, set, &res);
        return res;
    }
    pointer_step(s, set, p, &res);
    if (s->drag == 0) keys_step(s, set, p, &res);
    s->nav_x = p->nav_x;
    s->nav_y = p->nav_y;
    return res;
}

/* ---- Descriptions ---------------------------------------------------------------------- */

static const DescField ITEM_SCREEN_FIELDS[] = {
    DESC_FIELD(ItemScreen, open),
    DESC_FIELD(ItemScreen, area),
    DESC_FIELD(ItemScreen, slot),
    DESC_STRUCT(ItemScreen, held, ItemStack, &desc_item_stack),
    DESC_FIELD(ItemScreen, held_area),
    DESC_FIELD(ItemScreen, held_slot),
    DESC_FIELD(ItemScreen, drag),
    DESC_ARRAY(ItemScreen, dragged),
    DESC_FIELD(ItemScreen, nav_x),
    DESC_FIELD(ItemScreen, nav_y),
    DESC_FIELD(ItemScreen, pointer_x),
    DESC_FIELD(ItemScreen, pointer_y),
    DESC_FIELD(ItemScreen, pointer_on),
};
const DescType desc_item_screen = DESC_TYPE(ItemScreen, ITEM_SCREEN_FIELDS);
