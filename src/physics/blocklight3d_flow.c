/* =============================================================================
 * physics/blocklight3d_flow.c: the block light's two queues: light added and
 * light taken away across the whole grid, the joins of a new column's
 * borders, the mends of edits, a column going, and the tick
 *
 * The two queues are rings of Uint32 entries in the light's block (see
 * blocklight3d_internal.h for an entry's bits): the ADD queue ("raise")
 * holds cells whose light should spread; the REMOVE queue ("drop") holds
 * cells set to 0 with the light they had, whose dimmer neighbours may have
 * had it from them. The remove queue always runs first (the header,
 * physics/blocklight3d.h, explains the two-queue mend with a picture).
 *
 * A JOIN puts a new column's borders into the add queue: for each pair of
 * cells facing each other across a border, the side whose light would raise
 * the other's. It is done one SLAB at a time (one section's 16 x 16 cells of
 * one face) and only when both queues are empty, so the queues never hold
 * more than one slab's spreading and a few edits'.
 *
 * Everything here runs on the main thread, in a fixed order (the queues
 * first in first out, the joins and the columns in slot order), under a
 * budget counted in cell steps: so the same calls give the same light at
 * every tick on every machine.
 *
 * Ownership: works in the caller's blocks (the light, the grid); nothing
 * allocates.
 * ============================================================================= */

#include "physics/blocklight3d_internal.h"

#include <SDL3/SDL.h>

enum { JOIN_STEPS = 256, COLLAPSE_SECTIONS = 8 };   /* a slab looked at counts as 256 steps; sections checked an idle tick */

static BlockLight3Column *col_at(BlockLight3 *L, Uint32 slot) { return &bl3_columns(L)[slot]; }

/* ---- The two rings ------------------------------------------------------------------- */

static void push_raise(BlockLight3 *L, Uint32 slot, Uint32 ch, Uint32 idx)
{
    if (L->raise_count >= L->cfg.queue) {
        L->overflowing = 1;   /* never a wrong result: every column is lit again at the end of the run */
        return;
    }
    Uint32 at = L->raise_head + L->raise_count;
    if (at >= L->cfg.queue) at -= L->cfg.queue;
    bl3_raise(L)[at] = bl3_entry(slot, ch, idx);
    L->raise_count++;
    L->raise_peak = SDL_max(L->raise_peak, L->raise_count);
    col_at(L, slot)->pending++;
}

static void push_drop(BlockLight3 *L, Uint32 slot, Uint32 ch, Uint32 idx, Uint32 value)
{
    if (L->drop_count >= L->cfg.queue) {
        L->overflowing = 1;
        return;
    }
    Uint32 at = L->drop_head + L->drop_count;
    if (at >= L->cfg.queue) at -= L->cfg.queue;
    bl3_drop(L)[at] = bl3_entry(slot, ch, idx);
    bl3_drop_value(L)[at] = (Uint8)value;
    L->drop_count++;
    L->drop_peak = SDL_max(L->drop_peak, L->drop_count);
    col_at(L, slot)->pending++;
}

/* Takes the first entry of a ring (its value too, for the remove queue). */
static Uint32 pop(BlockLight3 *L, bool drop, Uint32 *value)
{
    Uint32 *head = drop ? &L->drop_head : &L->raise_head, *count = drop ? &L->drop_count : &L->raise_count;
    const Uint32 e = drop ? bl3_drop(L)[*head] : bl3_raise(L)[*head];
    if (drop) *value = bl3_drop_value(L)[*head];
    if (++*head == L->cfg.queue) *head = 0;
    (*count)--;
    col_at(L, bl3_entry_slot(e))->pending--;
    return e;
}

static void clear_rings(BlockLight3 *L)
{
    L->raise_head = L->raise_count = L->drop_head = L->drop_count = 0;
    for (Uint32 s = 0; s < L->cfg.columns; s++) col_at(L, s)->pending = 0;
}

/* ---- Cells and their neighbours ----------------------------------------------------- */

/* The cell beside (slot, idx) across face d (0..5: -x +x -z +z -y +y): false
 * outside the height or in a column not lit. */
static bool step(const BlockLight3 *L, Uint32 slot, Uint32 idx, int d, Uint32 *ns, Uint32 *ni)
{
    const Uint32 x = idx & 15u, z = (idx >> 4) & 15u, Y = idx >> 8;
    int across = -1;   /* the near[] entry of the column across, if the step leaves this one */
    Uint32 n;
    switch (d) {
    case 0: if (x > 0) n = idx - 1u; else { across = 3; n = idx + 15u; } break;
    case 1: if (x < 15) n = idx + 1u; else { across = 5; n = idx - 15u; } break;
    case 2: if (z > 0) n = idx - 16u; else { across = 1; n = idx + 240u; } break;
    case 3: if (z < 15) n = idx + 16u; else { across = 7; n = idx - 240u; } break;
    case 4: if (Y == 0) return false; n = idx - 256u; break;
    default: if (Y + 1u >= bl3_height(L)) return false; n = idx + 256u; break;
    }
    Uint32 s = slot;
    if (across >= 0) {
        const Sint32 o = bl3_ccolumns(L)[slot].near[across];
        if (o < 0 || bl3_ccolumns(L)[o].state != BLOCKLIGHT3_LIT) return false;
        s = (Uint32)o;
    }
    *ns = s;
    *ni = n;
    return true;
}

/* What cell (slot, idx) gives off itself in channel 'ch' (its source). */
static Uint32 source(const BlockLight3 *L, Uint32 slot, Uint32 idx, Uint32 ch, Uint32 info)
{
    if (ch == BL3_BLOCK) return bl3_emit(info);
    const Uint32 Y = idx >> 8;
    if (Y >= bl3_ccolumns(L)[slot].top[idx & 255u]) return 15;
    if (Y + 1u == bl3_height(L) && !bl3_blocked(info)) return 15u - bl3_cost(info);   /* the sky above the world */
    return 0;
}

/* ---- One step of each queue ------------------------------------------------------- */

/* Spreads cell e's light to each neighbour it raises. */
static void raise_one(BlockLight3 *L, const Block3Grid *g, Uint32 e)
{
    const Uint32 slot = bl3_entry_slot(e), ch = bl3_entry_ch(e), idx = bl3_entry_idx(e);
    if (bl3_ccolumns(L)[slot].state != BLOCKLIGHT3_LIT) return;
    const Uint32 v = bl3_chan(bl3_get(L, slot, idx), ch);
    if (v <= 1) return;
    for (int d = 0; d < 6; d++) {
        Uint32 ns, ni;
        if (!step(L, slot, idx, d, &ns, &ni)) continue;
        const Uint32 info = bl3_info_of(L, bl3_cell(g, ns, ni)), cost = bl3_cost(info);
        if (bl3_blocked(info) || cost >= v) continue;
        const Uint8 nb = bl3_get(L, ns, ni);
        if (bl3_chan(nb, ch) >= v - cost) continue;
        if (!bl3_write(L, g, ns, ni, bl3_with(nb, ch, v - cost))) continue;
        L->last_raised++;
        push_raise(L, ns, ch, ni);
    }
}

/* Takes cell e's old light 'v' away from the neighbours that may have had it. */
static void drop_one(BlockLight3 *L, const Block3Grid *g, Uint32 e, Uint32 v)
{
    const Uint32 slot = bl3_entry_slot(e), ch = bl3_entry_ch(e), idx = bl3_entry_idx(e);
    if (bl3_ccolumns(L)[slot].state != BLOCKLIGHT3_LIT) return;
    for (int d = 0; d < 6; d++) {
        Uint32 ns, ni;
        if (!step(L, slot, idx, d, &ns, &ni)) continue;
        const Uint8 nb = bl3_get(L, ns, ni);
        const Uint32 ln = bl3_chan(nb, ch);
        if (ln == 0) continue;
        if (ln >= v) {   /* a survivor: its light did not come from here; it shines back */
            push_raise(L, ns, ch, ni);
            continue;
        }
        const Uint32 src = source(L, ns, ni, ch, bl3_info_of(L, bl3_cell(g, ns, ni)));
        (void)bl3_write(L, g, ns, ni, bl3_with(nb, ch, src));
        L->last_dropped++;
        push_drop(L, ns, ch, ni, ln);
        if (src > 0) push_raise(L, ns, ch, ni);
    }
}

/* Runs the queues, the remove queue first, until empty or 'budget' steps
 * (none when 0) are used; the steps used. */
static Uint32 run_rings(BlockLight3 *L, const Block3Grid *g, Uint32 budget)
{
    Uint32 steps = 0;
    while ((budget == 0 || steps < budget) && !L->overflowing) {
        Uint32 v = 0;
        if (L->drop_count > 0) {
            const Uint32 e = pop(L, true, &v);
            drop_one(L, g, e, v);
        } else if (L->raise_count > 0) {
            raise_one(L, g, pop(L, false, &v));
        } else {
            break;
        }
        steps++;
    }
    return steps;
}

/* ---- Joins ------------------------------------------------------------------------- */

/* The cell index of the pair (row ly, along u) on face f (0 -x, 1 +x, 2 -z,
 * 3 +z) of section sy: in this column ('mine') or in the one across. */
static Uint32 face_cell(Uint32 f, Uint32 sy, Uint32 ly, Uint32 u, bool mine)
{
    const Uint32 edge = ((f & 1u) == 0) == mine ? 0u : 15u;   /* -x: mine at 0, theirs at 15 */
    const Uint32 x = f < 2 ? edge : u, z = f < 2 ? u : edge;
    return ((sy * 16u + ly) << 8) | (z << 4) | x;
}

static const int ACROSS[4] = { 3, 5, 1, 7 };   /* the near[] entry across faces -x, +x, -z, +z */

/* Whether either side of the pair (a, b) has light that would raise the
 * other's; with 'push', each such side goes into the add queue. */
static bool join_pair(BlockLight3 *L, const Block3Grid *g, Uint32 sa, Uint32 a, Uint32 sb, Uint32 b, bool push)
{
    const Uint8 la = bl3_get(L, sa, a), lb = bl3_get(L, sb, b);
    if (la == lb && la == BLOCKLIGHT3_BYTE(15, 0)) return false;   /* open sky beside open sky: the common case */
    const Uint32 ia = bl3_info_of(L, bl3_cell(g, sa, a)), ib = bl3_info_of(L, bl3_cell(g, sb, b));
    bool flows = false;
    for (Uint32 ch = 0; ch < 2; ch++) {
        const Uint32 va = bl3_chan(la, ch), vb = bl3_chan(lb, ch);
        if (!bl3_blocked(ib) && va > bl3_cost(ib) && va - bl3_cost(ib) > vb) {
            flows = true;
            if (push) push_raise(L, sa, ch, a);
        }
        if (!bl3_blocked(ia) && vb > bl3_cost(ia) && vb - bl3_cost(ia) > va) {
            flows = true;
            if (push) push_raise(L, sb, ch, b);
        }
    }
    return flows;
}

/* Joins the next slab of lit column 'slot'; the steps used. */
static Uint32 join_slab(BlockLight3 *L, const Block3Grid *g, Uint32 slot)
{
    BlockLight3Column *col = col_at(L, slot);
    const Uint32 j = col->join, f = j / L->cfg.sections, sy = j % L->cfg.sections;
    if (++col->join >= 4u * L->cfg.sections) {
        col->join = BLOCKLIGHT3_JOINED;
        L->joins_waiting--;
    }
    const Sint32 o = col->near[ACROSS[f]];
    if (o < 0 || bl3_ccolumns(L)[o].state != BLOCKLIGHT3_LIT) return 1;
    const BlockLight3Section *ma = bl3_csection(L, slot, sy), *mb = bl3_csection(L, (Uint32)o, sy);
    if (ma->page == BLOCKLIGHT3_UNIFORM && mb->page == BLOCKLIGHT3_UNIFORM && b3_csection_at(g, slot, sy)->bits == 0 &&
        b3_csection_at(g, (Uint32)o, sy)->bits == 0 &&   /* both sides one value: one pair tells for all */
        !join_pair(L, g, slot, face_cell(f, sy, 0, 0, true), (Uint32)o, face_cell(f, sy, 0, 0, false), false)) {
        return 1;
    }
    for (Uint32 ly = 0; ly < 16; ly++) {
        for (Uint32 u = 0; u < 16; u++) (void)join_pair(L, g, slot, face_cell(f, sy, ly, u, true), (Uint32)o, face_cell(f, sy, ly, u, false), true);
    }
    return JOIN_STEPS;
}

/* The lowest lit slot with a join waiting. */
static Sint32 next_join(BlockLight3 *L)
{
    for (Uint32 s = L->join_from; s < L->cfg.columns; s++) {
        const BlockLight3Column *c = col_at(L, s);
        if (c->state == BLOCKLIGHT3_LIT && c->join != BLOCKLIGHT3_JOINED) {
            L->join_from = s;
            return (Sint32)s;
        }
    }
    L->join_from = L->cfg.columns;
    return -1;
}

/* ---- A queue that filled: everything lit again ----------------------------------------- */

/* Every lit column goes back to waiting, due next tick, as at load: the
 * light is made again from the cells, which is always right. Counted. */
static void relight_all(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g)
{
    L->overflows++;
    L->overflowing = 0;
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "blocklight3: a queue of %u entries filled; every column is lit again",
                (unsigned)L->cfg.queue);
    clear_rings(L);
    for (Uint32 slot = 0; slot < L->cfg.columns; slot++) {
        BlockLight3Column *c = col_at(L, slot);
        if (c->state != BLOCKLIGHT3_LIT) continue;
        bl3_stamp_column(L, g, slot);
        bl3_column_clear(L, slot);
        c->state = BLOCKLIGHT3_WAITING;
        c->due = L->tick + 1u;
        c->edit_seen = block3_column(g, slot)->edit_version;
        c->join = BLOCKLIGHT3_JOINED;
        L->columns_lit--;
        L->columns_waiting++;
        bl3_dispatch(L, w, g, slot);
    }
    L->joins_waiting = 0;
    L->join_from = 0;
}

static void relight_starved(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g);

void bl3_run(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Uint32 budget)
{
    Uint32 steps = 0;
    while (!L->overflowing && (budget == 0 || steps < budget)) {
        steps += run_rings(L, g, budget == 0 ? 0 : budget - steps);
        if (L->overflowing || L->drop_count > 0 || L->raise_count > 0) break;   /* the budget is spent */
        if (L->starving) {   /* the queues are empty: columns that lost a write are lit again */
            relight_starved(L, w, g);
            continue;
        }
        if (L->joins_waiting > 0) {   /* the queues are empty: join one more slab */
            const Sint32 slot = next_join(L);
            if (slot >= 0) {
                steps += join_slab(L, g, (Uint32)slot);
                continue;
            }
        }
        if (budget != 0) steps += bl3_collapse_some(L, SDL_min((Uint32)COLLAPSE_SECTIONS, (budget - steps) / 65u + 1u));
        break;
    }
    L->steps += steps;
    L->last_steps += steps;
    if (L->overflowing) relight_all(L, w, g);
}

/* ---- Edits ---------------------------------------------------------------------------- */

/* Cell (slot, idx)'s source in 'ch' may have changed (its kind did, or it
 * became open or stopped being so): its old light is taken away, its new
 * source put in; for a cell whose kind changed ('edited'), its lit
 * neighbours shine into it again. */
static void reseed(BlockLight3 *L, const Block3Grid *g, Uint32 slot, Uint32 idx, Uint32 ch, bool edited)
{
    const Uint8 b = bl3_get(L, slot, idx);
    const Uint32 old = bl3_chan(b, ch), src = source(L, slot, idx, ch, bl3_info_of(L, bl3_cell(g, slot, idx)));
    if (old == src && !edited) return;
    if (old > 0) push_drop(L, slot, ch, idx, old);
    (void)bl3_write(L, g, slot, idx, bl3_with(b, ch, src));
    if (src > 0) push_raise(L, slot, ch, idx);
    if (!edited) return;
    for (int d = 0; d < 6; d++) {
        Uint32 ns, ni;
        if (step(L, slot, idx, d, &ns, &ni) && bl3_chan(bl3_get(L, ns, ni), ch) > 1) push_raise(L, ns, ch, ni);
    }
}

/* The column height at (x, z) of lit column 'slot' after cells Y0 .. Y1
 * there changed; the cells that became open or stopped being so outside
 * Y0 .. Y1 are reseeded (those inside are, as edited cells). */
static void mend_top(BlockLight3 *L, const Block3Grid *g, Uint32 slot, Uint32 c, Uint32 Y0, Uint32 Y1)
{
    BlockLight3Column *col = col_at(L, slot);
    const Uint32 old = col->top[c];
    Uint32 now = old;
    if (old <= Y1 + 1u) {   /* the cell under the open air is in the box or below it: look again from the box's top */
        now = SDL_min(Y1 + 1u, bl3_height(L));
        while (now > 0 && (bl3_info_of(L, bl3_cell(g, slot, ((now - 1u) << 8) | c)) & BL3_BEAM) != 0) now--;
    }
    col->top[c] = (Uint16)now;
    for (Uint32 Y = SDL_min(old, now); Y < SDL_max(old, now); Y++) {
        if (Y < Y0 || Y > Y1) reseed(L, g, slot, (Y << 8) | c, BL3_SKY, false);
    }
}

/* Mends the part of the box (local x0..x1, Y0..Y1, z0..z1) in lit column 'slot'. */
static void mend_part(BlockLight3 *L, const Block3Grid *g, Uint32 slot, const Uint32 lo[3], const Uint32 hi[3])
{
    for (Uint32 z = lo[2]; z <= hi[2]; z++) {
        for (Uint32 x = lo[0]; x <= hi[0]; x++) mend_top(L, g, slot, z * 16u + x, lo[1], hi[1]);
    }
    for (Uint32 Y = lo[1]; Y <= hi[1]; Y++) {
        for (Uint32 z = lo[2]; z <= hi[2]; z++) {
            for (Uint32 x = lo[0]; x <= hi[0]; x++) {
                const Uint32 idx = (Y << 8) | (z << 4) | x;
                reseed(L, g, slot, idx, BL3_SKY, true);
                reseed(L, g, slot, idx, BL3_BLOCK, true);
                L->edits++;
            }
        }
    }
}

void blocklight3_changed(BlockLight3 *L, const Block3Grid *g, Block3Pos lo, Block3Pos hi)
{
    const Sint64 H = bl3_height(L);
    const Sint64 x0 = SDL_min(lo.x, hi.x), x1 = SDL_max(lo.x, hi.x), z0 = SDL_min(lo.z, hi.z), z1 = SDL_max(lo.z, hi.z);
    const Sint64 Y0 = SDL_max((Sint64)SDL_min(lo.y, hi.y) - L->cfg.y_min, 0), Y1 = SDL_min((Sint64)SDL_max(lo.y, hi.y) - L->cfg.y_min, H - 1);
    if (Y0 > Y1) return;
    for (Sint32 cz = block3_floor16((Sint32)z0); cz <= block3_floor16((Sint32)z1); cz++) {
        for (Sint32 cx = block3_floor16((Sint32)x0); cx <= block3_floor16((Sint32)x1); cx++) {
            const Sint32 slot = block3_find(g, cx, cz);
            if (slot < 0 || (Uint32)slot >= L->cfg.columns) continue;
            const BlockLight3Column *c = col_at(L, (Uint32)slot);
            if (c->state != BLOCKLIGHT3_LIT || c->cx != cx || c->cz != cz) continue;   /* waiting: worked out from its cells when due */
            const Sint64 bx = (Sint64)cx * 16, bz = (Sint64)cz * 16;
            const Uint32 l[3] = { (Uint32)(SDL_max(x0, bx) - bx), (Uint32)Y0, (Uint32)(SDL_max(z0, bz) - bz) };
            const Uint32 h[3] = { (Uint32)(SDL_min(x1, bx + 15) - bx), (Uint32)Y1, (Uint32)(SDL_min(z1, bz + 15) - bz) };
            mend_part(L, g, (Uint32)slot, l, h);
        }
    }
}

bool blocklight3_set(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Sint32 x, Sint32 y, Sint32 z, Block3Cell cell)
{
    const Block3Cell before = block3_get(g, x, y, z);
    blocklight3_work_hold(w, g, block3_floor16(x), block3_floor16(z));
    if (!block3_set(g, x, y, z, cell)) return false;
    if (before != cell) blocklight3_changed(L, g, (Block3Pos){ x, y, z }, (Block3Pos){ x, y, z });
    return true;
}

/* ---- A column going --------------------------------------------------------------------- */

/* The light lit column 'slot' gave its neighbours is put in the remove
 * queue: each neighbour's border cell dimmer than the cell it faces (the
 * queues have just been run to the end, so the light holds the rule). */
static void drop_borders(BlockLight3 *L, const Block3Grid *g, Uint32 slot)
{
    for (Uint32 f = 0; f < 4; f++) {
        const Sint32 o = col_at(L, slot)->near[ACROSS[f]];
        if (o < 0 || bl3_ccolumns(L)[o].state != BLOCKLIGHT3_LIT) continue;
        for (Uint32 sy = 0; sy < L->cfg.sections; sy++) {
            const BlockLight3Section *ma = bl3_csection(L, slot, sy), *mb = bl3_csection(L, (Uint32)o, sy);
            for (Uint32 k = 0; k < 256; k++) {
                const Uint32 a = face_cell(f, sy, k >> 4, k & 15u, true), b = face_cell(f, sy, k >> 4, k & 15u, false);
                const Uint8 la = bl3_get(L, slot, a), lb = bl3_get(L, (Uint32)o, b);
                for (Uint32 ch = 0; ch < 2; ch++) {
                    const Uint32 va = bl3_chan(la, ch), vb = bl3_chan(bl3_get(L, (Uint32)o, b), ch);
                    if (vb == 0 || vb >= va) continue;
                    const Uint32 src = source(L, (Uint32)o, b, ch, bl3_info_of(L, bl3_cell(g, (Uint32)o, b)));
                    (void)bl3_write(L, g, (Uint32)o, b, bl3_with(bl3_get(L, (Uint32)o, b), ch, src));
                    push_drop(L, (Uint32)o, ch, b, vb);
                    if (src > 0) push_raise(L, (Uint32)o, ch, b);
                }
                if (k == 0 && ma->page == BLOCKLIGHT3_UNIFORM && mb->page == BLOCKLIGHT3_UNIFORM && la == lb) break;   /* all alike, and level */
            }
        }
    }
}

/* Columns that lost a light write for want of a page (BLOCKLIGHT3_STARVED)
 * may hold light that is too bright: each is taken out as an unload takes a
 * column out (the light it gave its neighbours into the remove queue: a
 * cell too bright only takes more away, which the add queue gives back) and
 * lit again from its cells, as at load. Run when the queues are empty. */
static void relight_starved(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g)
{
    L->starving = 0;
    for (Uint32 slot = 0; slot < L->cfg.columns; slot++) {
        BlockLight3Column *c = col_at(L, slot);
        if (c->state != BLOCKLIGHT3_LIT || (c->flags & BLOCKLIGHT3_STARVED) == 0) continue;
        drop_borders(L, g, slot);
        bl3_stamp_column(L, g, slot);
        bl3_column_clear(L, slot);
        if (c->join != BLOCKLIGHT3_JOINED) L->joins_waiting--;
        c->flags &= ~(Uint32)BLOCKLIGHT3_STARVED;
        c->state = BLOCKLIGHT3_WAITING;
        c->due = L->tick + 1u;
        c->edit_seen = block3_column(g, slot)->edit_version;
        c->join = BLOCKLIGHT3_JOINED;
        L->columns_lit--;
        L->columns_waiting++;
        bl3_dispatch(L, w, g, slot);
    }
}

/* Runs the queues to the end, with no budget, and whatever a full queue or a
 * lost write then asks for, until the light holds the rule again. */
static void drain(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g)
{
    for (;;) {
        L->steps += run_rings(L, g, 0);
        if (L->overflowing) relight_all(L, w, g);
        else if (L->starving) relight_starved(L, w, g);
        else return;
    }
}

void blocklight3_column_unloading(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 found = block3_find(g, cx, cz);
    if (found < 0 || (Uint32)found >= L->cfg.columns) return;
    const Uint32 slot = (Uint32)found;
    BlockLight3Column *col = col_at(L, slot);
    if (col->state == BLOCKLIGHT3_ABSENT || col->cx != cx || col->cz != cz) return;
    bl3_drop_job(w, g, slot);
    if (col->state == BLOCKLIGHT3_LIT) drain(L, w, g);   /* the light holds the rule before its borders are read (it may be waiting after) */
    bl3_drop_job(w, g, slot);   /* a relight may have started one */
    if (col->state == BLOCKLIGHT3_LIT) {
        drop_borders(L, g, slot);
        L->columns_lit--;
        if (col->join != BLOCKLIGHT3_JOINED) L->joins_waiting--;
    } else {
        L->columns_waiting--;
    }
    bl3_stamp_column(L, g, slot);
    bl3_column_clear(L, slot);
    col->state = BLOCKLIGHT3_ABSENT;   /* before the unlink: no step enters it now */
    bl3_link(L, g, slot, true);
    col->pending = 0;
    col->join = BLOCKLIGHT3_JOINED;
    col->flags = 0;
}

/* ---- Ticks -------------------------------------------------------------------------------- */

void blocklight3_tick(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g)
{
    L->tick++;
    L->last_steps = L->last_dropped = L->last_raised = 0;
    if (L->overflowing) relight_all(L, w, g);   /* a load that found the light out of step with the grid */
    bl3_apply_due(L, w, g);
    bl3_run(L, w, g, L->cfg.budget);
}

bool blocklight3_idle(const BlockLight3 *L)
{
    return L->drop_count == 0 && L->raise_count == 0 && L->joins_waiting == 0 && L->columns_waiting == 0 && !L->overflowing &&
           !L->starving;
}

/* Whether every waiting column is one put off for want of pages. */
static bool only_put_off(const BlockLight3 *L)
{
    for (Uint32 s = 0; s < L->cfg.columns; s++) {
        const BlockLight3Column *c = &bl3_ccolumns(L)[s];
        if (c->state == BLOCKLIGHT3_WAITING && (c->flags & BLOCKLIGHT3_PUT_OFF) == 0) return false;
    }
    return true;
}

Uint32 blocklight3_settle(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Uint32 max_ticks)
{
    Uint32 n = 0;
    while (n < max_ticks && !blocklight3_idle(L)) {
        if (L->drop_count == 0 && L->raise_count == 0 && L->joins_waiting == 0 && !L->overflowing && !L->starving && only_put_off(L)) break;
        blocklight3_tick(L, w, g);
        n++;
    }
    return n;
}
