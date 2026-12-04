/* =============================================================================
 * tests/test_pack.c: the pack of slots (ui/pack.h) and its grid (ui/pack_draw.h), headless
 *
 * The slots' rules (a kind stacks up to the limit and then takes a new slot,
 * a lone item never stacks, a full pack refuses, a slot emptied stays put),
 * an item as one number, the cursor on the screen (a new push moves one slot,
 * a held one does not repeat, the edges stop it, the slots past the last row
 * are never chosen), the results the game is told (close, use, drop), and the
 * grid's geometry and drawing into a collecting renderer (no window).
 * Names carry a pk_ prefix.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "ui/pack.h"
#include "ui/pack_draw.h"

enum { PK_MEDKIT = 1, PK_CHARGE = 2, PK_KEY = 3 };

static void test_rules(void)
{
    const PackRules r = pack_rules(99, 0, -4);
    CHECK(r.slots == PACK_SLOTS_MAX && r.columns == 1 && r.stack_limit == 1);
    const PackRules s = pack_rules(0, 4, 3);
    CHECK(s.slots == 1 && s.columns == 4 && s.stack_limit == 3);
}

static void test_add_and_stack(void)
{
    Pack p;
    pack_clear(&p);
    const PackRules rules = pack_rules(4, 2, 3);
    for (int i = 0; i < 3; i++) CHECK(pack_add(&p, &rules, PK_MEDKIT, 0));
    CHECK(pack_used(&p, &rules) == 1 && p.slots[0].count == 3);
    CHECK(pack_add(&p, &rules, PK_MEDKIT, 0) && p.slots[1].kind == PK_MEDKIT && p.slots[1].count == 1);   /* the stack was full: a new slot */
    CHECK(pack_add(&p, &rules, PK_CHARGE, 5) && pack_add(&p, &rules, PK_CHARGE, 6) && pack_add(&p, &rules, PK_CHARGE, 5));   /* a param tells two apart; the same one stacks */
    CHECK(pack_used(&p, &rules) == 4 && p.slots[2].param == 5 && p.slots[2].count == 2 && p.slots[3].param == 6);
    CHECK(!pack_add(&p, &rules, PK_CHARGE, 7) && !pack_add_alone(&p, &rules, PK_KEY, 0));   /* no room */
    CHECK(pack_find(&p, &rules, PK_CHARGE, 6) == 3 && pack_find(&p, &rules, PK_CHARGE, 7) == -1 && pack_find(&p, &rules, 0, 0) == -1);
    CHECK(!pack_add(&p, &rules, 0, 0) && !pack_add(&p, &rules, -1, 0) && !pack_add(&p, &rules, PACK_KIND_LIMIT, 0));
    CHECK(pack_add(&p, &rules, PK_MEDKIT, 0) && p.slots[1].count == 2);   /* a stack with room still takes one when the pack is full */
    CHECK(pack_get(&p, &rules, 0) == &p.slots[0] && pack_get(&p, &rules, 4) == NULL && pack_get(&p, &rules, -1) == NULL);
}

static void test_alone_and_remove(void)
{
    Pack p;
    pack_clear(&p);
    const PackRules rules = pack_rules(3, 3, 5);
    CHECK(pack_add_alone(&p, &rules, PK_KEY, 2) && pack_add_alone(&p, &rules, PK_KEY, 2));
    CHECK(pack_used(&p, &rules) == 2 && p.slots[0].count == 1 && p.slots[1].count == 1);
    CHECK(pack_add(&p, &rules, PK_MEDKIT, 0) && pack_add(&p, &rules, PK_MEDKIT, 0) && p.slots[2].count == 2);
    pack_remove(&p, 2);
    CHECK(p.slots[2].count == 1);
    pack_remove(&p, 2);
    CHECK(p.slots[2].kind == 0 && p.slots[2].count == 0 && pack_get(&p, &rules, 2) == NULL);
    pack_remove(&p, 2);    /* empty: nothing */
    pack_remove(&p, -1);
    pack_remove(&p, 99);
    pack_remove(&p, 0);
    CHECK(p.slots[0].kind == 0 && p.slots[1].kind == PK_KEY);   /* nothing moved: slot 0 stays empty */
    CHECK(pack_add(&p, &rules, PK_MEDKIT, 0) && p.slots[0].kind == PK_MEDKIT);   /* and is the first to be filled */
}

static void test_codes(void)
{
    const int code = pack_code(PK_CHARGE, 7);
    CHECK(pack_code_kind(code) == PK_CHARGE && pack_code_param(code) == 7);
    CHECK(pack_code(PK_KEY, -3) == PK_KEY && pack_code_param(pack_code(PK_KEY, -3)) == 0);
    CHECK(pack_code_kind(-3) == 0 && pack_code_param(-3) == 0 && pack_code_kind(0) == 0);
    CHECK(pack_code(1, 0) == 1 && pack_code(1, 1) == 1 + PACK_KIND_LIMIT);
}

static void test_way(void)
{
    CHECK(pack_way(-0.6f, false, false) == -1 && pack_way(0.6f, false, false) == 1 && pack_way(0.4f, false, false) == 0);
    CHECK(pack_way(0.0f, true, true) == -1 && pack_way(0.0f, false, true) == 1);
}

static void test_cursor(void)
{
    Pack p;
    PackNav nav;
    pack_clear(&p);
    const PackRules rules = pack_rules(6, 4, 3);   /* rows: 4 and 2 */
    pack_screen_open(&p, &rules, &nav);
    pack_cursor_move(&p, &rules, &nav, 1, 0);
    CHECK(p.cursor == 1);
    pack_cursor_move(&p, &rules, &nav, 1, 0);   /* still held: no repeat */
    CHECK(p.cursor == 1);
    pack_cursor_move(&p, &rules, &nav, 0, 0);
    pack_cursor_move(&p, &rules, &nav, 1, 0);
    CHECK(p.cursor == 2);
    pack_cursor_move(&p, &rules, &nav, 0, 0);
    pack_cursor_move(&p, &rules, &nav, 0, 1);
    CHECK(p.cursor == 5);   /* row 1, column 2 is slot 6, which does not exist: kept inside */
    pack_cursor_move(&p, &rules, &nav, 0, 0);
    pack_cursor_move(&p, &rules, &nav, 0, 1);       /* the last row: stays */
    CHECK(p.cursor == 5);
    for (int k = 0; k < 6; k++) {   /* a left push after each release: to the edge */
        pack_cursor_move(&p, &rules, &nav, 0, 0);
        pack_cursor_move(&p, &rules, &nav, -1, 0);
    }
    CHECK(p.cursor == 4);   /* row 1, column 0 */
    p.cursor = 99;
    pack_screen_open(&p, &rules, &nav);
    CHECK(p.cursor == 5 && nav.x == 0 && nav.y == 0);
}

static void test_step(void)
{
    Pack p;
    PackNav nav;
    pack_clear(&p);
    const PackRules rules = pack_rules(8, 4, 3);
    pack_screen_open(&p, &rules, &nav);
    PackPress press = { 1, 0, true, true, true };
    CHECK(pack_screen_step(&p, &rules, &nav, &press) == PACK_CLOSE && p.cursor == 0);   /* close: the cursor does not move that tick */
    press.close = false;
    CHECK(pack_screen_step(&p, &rules, &nav, &press) == PACK_USE && p.cursor == 1);
    press = (PackPress){ 0, 0, false, true, false };
    CHECK(pack_screen_step(&p, &rules, &nav, &press) == PACK_DROP);
    press = (PackPress){ 0 };
    CHECK(pack_screen_step(&p, &rules, &nav, &press) == PACK_NONE);
}

static void test_geometry(void)
{
    const PackRules rules = pack_rules(6, 4, 3);
    PackStyle st = pack_style_default();
    st.slot = 100.0f;
    st.row_gap = 10.0f;
    CHECK(pack_grid_height(&rules, &st) == 210.0f);   /* two rows and the gap between */
    const Vec2 origin = vec2(50.0f, 20.0f);
    const float width = 460.0f;   /* four slots of 100 and three gaps of 20 */
    const Vec2 c0 = pack_slot_center(&rules, &st, origin, width, 0), c3 = pack_slot_center(&rules, &st, origin, width, 3);
    const Vec2 c4 = pack_slot_center(&rules, &st, origin, width, 4);
    CHECK(c0.x == 100.0f && c0.y == 70.0f && c3.x == 460.0f && c4.x == 100.0f && c4.y == 180.0f);
    CHECK(pack_slot_at(&rules, &st, origin, width, c3) == 3 && pack_slot_at(&rules, &st, origin, width, c4) == 4);
    CHECK(pack_slot_at(&rules, &st, origin, width, vec2(160.0f, 70.0f)) == -1);   /* in the gap */
    CHECK(pack_slot_at(&rules, &st, origin, width, pack_slot_center(&rules, &st, origin, width, 6)) == -1);   /* a slot there is not */
    const PackRules one = pack_rules(3, 1, 3);   /* one column: no division by zero in the gap */
    CHECK(pack_slot_center(&one, &st, origin, 100.0f, 2).y == 20.0f + 2.0f * 110.0f + 50.0f);
}

/* Counts the items the grid's callback was asked to draw. */
static void pk_icon(Renderer *r, const PackSlot *slot, Vec2 centre, float side, void *user)
{
    (void)r; (void)slot; (void)centre; (void)side;
    (*(int *)user)++;
}

static void test_draw(void)
{
    static Renderer r;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    Pack p;
    pack_clear(&p);
    const PackRules rules = pack_rules(8, 4, 3);
    (void)pack_add(&p, &rules, PK_MEDKIT, 0);
    (void)pack_add(&p, &rules, PK_MEDKIT, 0);
    (void)pack_add(&p, &rules, PK_KEY, 1);
    int icons = 0;
    PackStyle st = pack_style_default();
    st.draw_item = pk_icon;
    st.user = &icons;
    renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
    pack_draw(&r, &p, &rules, &st, vec2(100.0f, 100.0f), 700.0f);
    Uint32 with_cursor = 0;
    renderer_collected(&r, &with_cursor);
    CHECK(icons == 2 && renderer_stats(&r).dropped == 0 && with_cursor > 0);
    Vec2 lo, hi;
    renderer_vertex_bounds(&r, 0, with_cursor, &lo, &hi);
    CHECK(lo.x >= 100.0f - st.cursor_out - st.cursor_line && hi.x <= 800.0f + st.line + 1.0f);   /* inside the grid's width, with the marks' margin */
    st.show_cursor = false;
    st.draw_item = NULL;
    renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
    pack_draw(&r, &p, &rules, &st, vec2(100.0f, 100.0f), 700.0f);
    Uint32 without = 0;
    renderer_collected(&r, &without);
    CHECK(without > 0 && renderer_stats(&r).dropped == 0);
}

int main(void)
{
    printf("test_pack\n");
    test_rules();
    test_add_and_stack();
    test_alone_and_remove();
    test_codes();
    test_way();
    test_cursor();
    test_step();
    test_geometry();
    test_draw();
    return test_finish();
}
