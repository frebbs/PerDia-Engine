/* =============================================================================
 * ui/pack.c: the pack of slots and its cursor (see pack.h)
 *
 * All of it works on a Pack the caller owns, by pointer; nothing is
 * allocated and nothing is kept between calls (the rules and the screen's
 * memory are passed in). A slot's items are only counted: what they ARE is
 * the game's.
 * ============================================================================= */
#include "ui/pack.h"

#include <SDL3/SDL.h>

PackRules pack_rules(int slots, int columns, int stack_limit)
{
    return (PackRules){ SDL_clamp(slots, 1, PACK_SLOTS_MAX), SDL_clamp(columns, 1, PACK_SLOTS_MAX), SDL_max(stack_limit, 1) };
}

void pack_clear(Pack *pack)
{
    *pack = (Pack){ 0 };   /* a compound literal with one 0: every field zero */
}

const PackSlot *pack_get(const Pack *pack, const PackRules *rules, int index)
{
    if (index < 0 || index >= rules->slots || pack->slots[index].kind <= 0) return NULL;
    return &pack->slots[index];
}

int pack_used(const Pack *pack, const PackRules *rules)
{
    int used = 0;
    for (int i = 0; i < rules->slots; i++) used += pack->slots[i].kind > 0 ? 1 : 0;
    return used;
}

int pack_find(const Pack *pack, const PackRules *rules, int kind, int param)
{
    for (int i = 0; i < rules->slots; i++) {
        if (pack->slots[i].kind == kind && pack->slots[i].param == param && kind > 0) return i;
    }
    return -1;
}

/* The first empty slot, or -1. */
static int first_empty(const Pack *pack, const PackRules *rules)
{
    for (int i = 0; i < rules->slots; i++) {
        if (pack->slots[i].kind <= 0) return i;
    }
    return -1;
}

bool pack_add(Pack *pack, const PackRules *rules, int kind, int param)
{
    if (kind <= 0 || kind >= PACK_KIND_LIMIT) return false;
    for (int i = 0; i < rules->slots; i++) {   /* onto a stack of the same thing that has room */
        PackSlot *s = &pack->slots[i];
        if (s->kind == kind && s->param == param && s->count < rules->stack_limit) {
            s->count++;
            return true;
        }
    }
    return pack_add_alone(pack, rules, kind, param);
}

bool pack_add_alone(Pack *pack, const PackRules *rules, int kind, int param)
{
    if (kind <= 0 || kind >= PACK_KIND_LIMIT) return false;
    const int at = first_empty(pack, rules);
    if (at < 0) return false;
    pack->slots[at] = (PackSlot){ kind, param, 1 };
    return true;
}

void pack_remove(Pack *pack, int index)
{
    if (index < 0 || index >= PACK_SLOTS_MAX) return;
    PackSlot *s = &pack->slots[index];
    if (s->kind <= 0) return;
    s->count--;
    if (s->count <= 0) *s = (PackSlot){ 0 };
}

/* ---- An item as one number ---------------------------------------------------------- */

int pack_code(int kind, int param)
{
    return kind + SDL_max(param, 0) * PACK_KIND_LIMIT;
}

int pack_code_kind(int code)
{
    return code >= 0 ? code % PACK_KIND_LIMIT : 0;
}

int pack_code_param(int code)
{
    return code >= 0 ? code / PACK_KIND_LIMIT : 0;
}

/* ---- The screen's cursor ------------------------------------------------------------- */

int pack_way(float axis, bool minus, bool plus)
{
    if (axis < -0.5f || minus) return -1;
    if (axis > 0.5f || plus) return 1;
    return 0;
}

void pack_screen_open(Pack *pack, const PackRules *rules, PackNav *nav)
{
    *nav = (PackNav){ 0 };
    pack->cursor = SDL_clamp(pack->cursor, 0, rules->slots - 1);
}

void pack_cursor_move(Pack *pack, const PackRules *rules, PackNav *nav, int way_x, int way_y)
{
    int col = pack->cursor % rules->columns, row = pack->cursor / rules->columns;
    if (way_x != 0 && way_x != nav->x) col = SDL_clamp(col + way_x, 0, rules->columns - 1);
    if (way_y != 0 && way_y != nav->y) row = SDL_clamp(row + way_y, 0, (rules->slots - 1) / rules->columns);
    nav->x = way_x;
    nav->y = way_y;
    pack->cursor = SDL_clamp(row * rules->columns + col, 0, rules->slots - 1);
}

PackResult pack_screen_step(Pack *pack, const PackRules *rules, PackNav *nav, const PackPress *press)
{
    if (press->close) return PACK_CLOSE;
    pack_cursor_move(pack, rules, nav, press->way_x, press->way_y);
    if (press->use) return PACK_USE;
    if (press->drop) return PACK_DROP;
    return PACK_NONE;
}
