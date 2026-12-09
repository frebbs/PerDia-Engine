/* =============================================================================
 * ui/ui_layout.c: where the interface's pieces go: panels and rows (see ui.h)
 *
 * A panel is a column of rows. Its width is given; its HEIGHT is whatever
 * was put in it, which is only known when it closes. Two things depend on
 * the height and are settled at ui_panel_end, in the same pass:
 *   - the BACKGROUND and the line round it lie under the rows, so they
 *     must be in the batch before them. ui_panel_begin draws five empty
 *     rectangles as placeholders and remembers where
 *     (render/renderer_patch.h: renderer_mark); ui_panel_end writes the real
 *     ones over them (renderer_rewrite_rect);
 *   - a panel hanging from the MIDDLE or the BOTTOM starts higher the
 *     taller it is. It is laid out with the height it had in the pass
 *     before (Ui.panel_slot: almost always the same), and if that was
 *     wrong, everything drawn since the panel began is moved by the
 *     difference (renderer_shift). So the picture never lags a frame; only
 *     the pointer's boxes do, for the one tick a panel changes height.
 *
 * WHOSE HEIGHT IS WHOSE. The heights are kept in a small fixed table by
 * the panel's ID: a number made from its title and the salt in force
 * (ui_id, as an acting piece's), or, for a panel with no title, from its
 * anchor and margins or its point. Not by the panel's order in the pass:
 * a panel that is only sometimes shown would then hand every later panel
 * its neighbour's height for a tick. Two panels with the same title in one
 * pass share a slot, and need a salt as two pieces would. When all the
 * slots are taken, the one used longest ago is given away.
 *
 * A PANEL THE PERSON ARRANGES (ui_panel_begin_movable) hangs from its
 * anchor like any other, moved by the caller's UiPanelPlace. Its title row
 * is a handle: pressed, the Ui holds it (Ui.active, as a slider is held)
 * and remembers where on the panel it was taken (grab_x, grab_y); while it
 * is held, each tick's pass puts the panel under the pointer again BEFORE
 * laying it out, so the panel never trails the pointer by a tick. Its
 * fold mark is an ordinary acting piece. ui_panel_end hands the place back,
 * kept inside the picture, in a tick's pass only.
 *
 * Everything is in the picture's logical units (core/config.h: 1920 x
 * 1080), times ui_internal_scale (the Ui's own size and the large HUD's).
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/hash.h"
#include "render/layer.h"            /* a round panel's rectangle */
#include "render/renderer_patch.h"

/* The placeholders of one panel: its background and the four lines round
 * it, and before them the soft shadow's layers (a round rectangle each). */
enum { PANEL_RECTS = 5, SHADOW_LAYERS = 4 };

float ui_internal_line(const Ui *ui, float size)
{
    return size * 1.6f * ui_internal_scale(ui);   /* the words and room above and below (descenders reach a third below) */
}

float ui_internal_row(const Ui *ui)
{
    return ui->style.text_body * 2.0f * ui_internal_scale(ui);
}

float ui_internal_width(const Ui *ui)
{
    if (!ui->panel.open) return 0.0f;
    return SDL_max(ui->panel.w - 2.0f * ui->style.padding * ui_internal_scale(ui), 1.0f);
}

float ui_internal_depth(const Ui *ui)
{
    return ui->panel.open ? ui->panel.cursor - ui->panel.y : 0.0f;
}

/* The panel's top-left corner for a height of 'h' before it is kept inside
 * the picture: hung from its anchor, or at its own point, and moved by as
 * much as the person moved it. */
static Vec2 panel_corner_free(const UiPanel *p, float h)
{
    Vec2 c = vec2(p->at_x, p->at_y);
    if (p->anchor >= 0) {
        const HudAnchor anchor = (HudAnchor)p->anchor;
        const Vec2 at = hud_place(anchor, p->margin_x, p->margin_y);
        /* Column 0 hangs from its left edge, 1 from its middle, 2 from its
         * right edge; the rows likewise from top, middle and bottom. */
        c.x = at.x - p->w * 0.5f * (float)hud_column(anchor);
        c.y = at.y - h * 0.5f * (float)hud_row(anchor);
    }
    return vec2(c.x + p->dx, c.y + p->dy);
}

/* ...and kept inside the picture: the corner it is drawn at. */
static Vec2 panel_corner(const UiPanel *p, float h)
{
    Vec2 c = panel_corner_free(p, h);
    c.x = SDL_clamp(c.x, 0.0f, SDL_max((float)GAME_WIDTH - p->w, 0.0f));
    c.y = SDL_clamp(c.y, 0.0f, SDL_max((float)GAME_HEIGHT - h, 0.0f));
    return c;
}

/* How tall a panel may be before its rows scroll (ui/ui_scroll.h, THE
 * ROOM): the picture's height less its margin at the edge it hangs from
 * and EDGE at the other; a panel at a point or hanging from the middle,
 * less EDGE at both. */
static float panel_room(const UiPanel *p)
{
    static const float EDGE = 12.0f;
    if (p->anchor < 0 || hud_row((HudAnchor)p->anchor) == 1) return (float)GAME_HEIGHT - 2.0f * EDGE;
    return (float)GAME_HEIGHT - SDL_max(p->margin_y, EDGE) - EDGE;
}

/* The ids of a movable panel's handle and of its fold mark: the panel's
 * own id scrambled two ways (never 0, which means "no piece"). */
static Uint32 handle_id(Uint32 panel)
{
    const Uint32 h = hash_mix_u32(panel ^ 0x51ED270Bu);
    return h != 0u ? h : 1u;
}

static Uint32 fold_id(Uint32 panel)
{
    const Uint32 h = hash_mix_u32(panel ^ 0xF01DF01Du);
    return h != 0u ? h : 1u;
}

/* The number a panel is known by. With a title: the title's id. Without:
 * its anchor and margins (or its point) scrambled together with the salt.
 * The floats' BITS are mixed in (SDL_memcpy into an integer: the one way
 * to read a float's bytes as a number that C allows). Never 0. */
static Uint32 panel_id(const Ui *ui, const UiPanel *p, const char *title)
{
    if (title != NULL && title[0] != '\0') return ui_id(ui, title);
    const float place[2] = { p->anchor >= 0 ? p->margin_x : p->at_x, p->anchor >= 0 ? p->margin_y : p->at_y };
    Uint32 bits[2];
    SDL_memcpy(bits, place, sizeof bits);   /* sizeof bits: the eight bytes of the two floats */
    Uint32 h = hash_mix_u32((Uint32)(p->anchor + 2) ^ hash_mix_u32(ui->salt + 0x9E3779B1u));
    h = hash_mix_u32(h ^ bits[0]);
    h = hash_mix_u32(h ^ bits[1]);
    return h != 0u ? h : 1u;
}

UiPanelSlot *ui_internal_slot(Ui *ui, Uint32 id)
{
    for (int i = 0; i < UI_MAX_PANELS; i++) {
        if (ui->panel_slot[i].id == id) return &ui->panel_slot[i];
    }
    return NULL;
}

/* Remembers that panel 'id' was 'height' tall: in its own slot, else in an
 * empty one, else in the one used longest ago (of several as old, the
 * first). */
static void keep_height(Ui *ui, Uint32 id, float height)
{
    UiPanelSlot *slot = ui_internal_slot(ui, id);
    if (slot == NULL) {
        slot = &ui->panel_slot[0];
        for (int i = 0; i < UI_MAX_PANELS; i++) {
            UiPanelSlot *s = &ui->panel_slot[i];
            if (s->id == 0u) {   /* empty: take it */
                slot = s;
                break;
            }
            /* The clock wraps round after four thousand million panels;
             * 'clock - used' is still how long ago, in unsigned arithmetic. */
            if (ui->panel_clock - s->used > ui->panel_clock - slot->used) slot = s;
        }
    }
    if (slot->id != id) SDL_zerop(slot);   /* given to another panel: nothing of the last one's (its scroll) is kept */
    slot->id = id;
    slot->height = height;
    /* Only a tick's pass moves the clock: frames drawn between two ticks
     * then leave every lasting byte of the Ui as the tick left it (the
     * same height in the same slot), however many are drawn. */
    if (ui->acting) ui->panel_clock++;
    slot->used = ui->panel_clock;
}

/* A movable panel's title row: the words, the fold mark at the right end
 * (an acting piece), and the rest of the panel's top as the handle. */
static void title_bar(Ui *ui, const char *title)
{
    UiPanel *p = &ui->panel;
    const float s = ui_internal_scale(ui);
    const float size = ui->style.text_heading * s;
    ui_internal_count(ui);
    const UiRect bar = ui_internal_place(ui, ui_internal_line(ui, ui->style.text_heading));
    if (bar.w <= 0.0f) return;
    const float side = bar.h;
    const UiRect mark = { bar.x + bar.w - side, bar.y, side, bar.h };
    /* The handle: from the panel's top edge to the title's foot, all but the mark. */
    const UiRect handle = { p->x, p->y, mark.x - p->x, bar.y + bar.h - p->y };

    const UiTouch t = ui_internal_touch(ui, fold_id(p->id), mark);
    if (ui->acting && t.clicked) p->folded = !p->folded;
    const Uint32 grip = handle_id(p->id);
    if (ui->acting && ui->pointer_live && ui_internal_inside(handle, ui->in.pointer_x, ui->in.pointer_y)) {
        ui->next_hot = grip;
        if (ui->in.pressed && ui->active == 0u) {   /* taken here: the panel keeps this point under the pointer */
            ui->active = grip;
            ui->grab_x = ui->in.pointer_x - p->dx;
            ui->grab_y = ui->in.pointer_y - p->dy;
        }
    }

    /* Drawn: a faint band while the handle is pointed at or held, the
     * words, and the mark (a minus; a plus when folded). */
    if (!ui->disabled && (ui->hot == grip || ui->active == grip)) {
        Color band = ui->style.bar_back;
        band.a *= ui->active == grip ? 1.0f : 0.6f;
        ui_internal_box(ui, (UiRect){ bar.x, bar.y, mark.x - bar.x, bar.h }, band);
    }
    ui_internal_text(ui, title, vec2(bar.x, ui_internal_text_y(bar, size)), size, FONT_ALIGN_LEFT, ui->style.heading,
                     mark.x - bar.x - size * 0.3f);
    ui_internal_back(ui, mark, &t);
    const Color ink = ui->disabled ? ui->style.dim : ui->style.text;
    const float arm = side * 0.22f, line = SDL_max(ui->style.edge_width, 1.0f) * s * 1.5f;
    const float cx = mark.x + side * 0.5f, cy = mark.y + side * 0.5f;
    ui_internal_box(ui, (UiRect){ cx - arm, cy - line * 0.5f, arm * 2.0f, line }, ink);
    if (p->folded) ui_internal_box(ui, (UiRect){ cx - line * 0.5f, cy - arm, line, arm * 2.0f }, ink);
}

/* The shared part of the two ways to open a panel: 'p' has its anchor or
 * point; this gives it its place, its placeholders and its title. */
static void open_panel(Ui *ui, float width, const char *title)
{
    UiPanel *p = &ui->panel;
    const float s = ui_internal_scale(ui);
    ui->panels++;
    p->id = ui->next_panel_id != 0u ? ui->next_panel_id : panel_id(ui, p, title);
    ui->next_panel_id = 0u;
    p->w = width * s;
    p->room = panel_room(p);
    /* The height it had in the pass before: 0 the first time (it then
     * hangs as if empty, and ui_panel_end moves it). */
    const UiPanelSlot *slot = ui_internal_slot(ui, p->id);
    const float before = slot != NULL ? slot->height : 0.0f;
    const Vec2 corner = panel_corner(p, before);
    p->x = corner.x;
    p->y = corner.y;
    p->cursor = p->y + ui->style.padding * s;
    p->open = true;

    if (ui->r != NULL) {
        const Color clear = { 0.0f, 0.0f, 0.0f, 0.0f };
        const Uint32 mark = renderer_mark(ui->r);
        /* A round panel: a round rectangle's 42 vertices first (any size
         * with a radius: ui_panel_end writes the real one over it). */
        const float radius = ui->style.panel_radius * s;
        const Uint32 round = radius > 0.0f ? (Uint32)RENDERER_ROUND_RECT_VERTICES : 0u;
        /* The soft shadow's layers first (under everything), then the background. */
        const Uint32 shade = ui->style.shadow > 0.0f ? (Uint32)SHADOW_LAYERS * (Uint32)RENDERER_ROUND_RECT_VERTICES : 0u;
        for (Uint32 i = 0; i < shade; i += (Uint32)RENDERER_ROUND_RECT_VERTICES) {
            renderer_round_rect(ui->r, vec2(0.0f, 0.0f), 2.0f, 2.0f, 1.0f, clear);
        }
        if (round > 0u) renderer_round_rect(ui->r, vec2(0.0f, 0.0f), radius * 2.0f, radius * 2.0f, radius, clear);
        for (int i = 0; i < PANEL_RECTS; i++) renderer_rect(ui->r, vec2(0.0f, 0.0f), 0.0f, 0.0f, clear);
        p->mark = mark;
        p->shade = shade;
        p->marked = renderer_mark(ui->r) == mark + shade + round + (Uint32)PANEL_RECTS * 6u;   /* false: the batch was full */
    }
    if (title != NULL && title[0] != '\0') {
        /* The title at the top of the type scale, in the bold face when the
         * style asks: never smaller than a heading (a style that raised
         * only its heading's size keeps its titles as big). */
        const UiStyle kept = ui->style;
        ui->style.text_heading = SDL_max(kept.text_title, kept.text_heading);
        if (kept.title_bold && kept.face == UI_FACE_REAL) ui->style.face = UI_FACE_REAL_BOLD;
        if (p->movable) title_bar(ui, title);
        else ui_heading(ui, title);
        ui->style = kept;
        if (!p->folded) {
            const UiRect title_box = ui->last_box;   /* ui_last_box after a titled panel opens: its title row */
            const UiRect rule = ui_internal_place(ui, SDL_max(ui->style.edge_width, 1.0f) * s);
            ui_internal_box(ui, rule, ui->style.panel_edge);
            ui->last_box = title_box;
        }
    }
    ui_internal_scroll_open(ui, slot);   /* the rows from here on may scroll (ui_scroll.c) */
}

void ui_panel_begin(Ui *ui, HudAnchor anchor, float margin_x, float margin_y, float width, const char *title)
{
    if (ui->panel.open) ui_panel_end(ui);   /* panels do not nest: the one before is closed */
    UiPanel *p = &ui->panel;
    SDL_zerop(p);
    p->anchor = (anchor >= 0 && anchor < HUD_ANCHOR_COUNT) ? (int)anchor : (int)HUD_TOP_LEFT;
    p->margin_x = margin_x;
    p->margin_y = margin_y;
    open_panel(ui, width, title);
}

bool ui_panel_begin_movable(Ui *ui, UiPanelPlace *place, HudAnchor anchor, float margin_x, float margin_y, float width,
                            const char *title)
{
    if (ui->panel.open) ui_panel_end(ui);
    UiPanel *p = &ui->panel;
    SDL_zerop(p);
    p->anchor = (anchor >= 0 && anchor < HUD_ANCHOR_COUNT) ? (int)anchor : (int)HUD_TOP_LEFT;
    p->margin_x = margin_x;
    p->margin_y = margin_y;
    p->place = place;
    p->dx = place->dx;
    p->dy = place->dy;
    p->movable = title != NULL && title[0] != '\0';
    p->folded = p->movable && place->folded;
    /* Held by its title: under the pointer again, before it is laid out. */
    if (p->movable && ui->acting && !ui->disabled && ui->in.held && ui->in.pointer_valid &&
        ui->active == handle_id(panel_id(ui, p, title))) {
        p->dx = ui->in.pointer_x - ui->grab_x;
        p->dy = ui->in.pointer_y - ui->grab_y;
    }
    open_panel(ui, width, title);
    return !p->folded;
}

void ui_panel_begin_at(Ui *ui, Vec2 top_left, float width, const char *title)
{
    if (ui->panel.open) ui_panel_end(ui);
    UiPanel *p = &ui->panel;
    SDL_zerop(p);
    p->anchor = -1;
    p->at_x = top_left.x;
    p->at_y = top_left.y;
    open_panel(ui, width, title);
}

/* A panel's SOFT SHADOW: SHADOW_LAYERS round rectangles under it, each a
 * little larger, rounder and lower than the one before and fainter, so
 * together they darken the world round the panel's lower edge and fade out
 * (a blur drawn as a few steps; each step is faint enough not to be seen as
 * one). Written over the placeholders at 'first' ('count' vertices). The
 * numbers are tuned for the look. */
static void shadow(Ui *ui, Uint32 first, Uint32 count, UiRect box)
{
    if (count == 0u) return;
    const float s = ui_internal_scale(ui), strength = SDL_clamp(ui->style.shadow, 0.0f, 1.0f) * ui->style.panel_opacity;
    for (int i = 0; i < SHADOW_LAYERS; i++) {
        const float k = (float)(SHADOW_LAYERS - i);   /* the widest first: the faintest under the rest */
        const float grow = 3.0f * k * s, drop = (2.0f + 1.5f * k) * s;
        const Color c = { 0.0f, 0.0f, 0.0f, strength * 0.11f };
        renderer_rewrite_round_rect(ui->r, first + (Uint32)i * (Uint32)RENDERER_ROUND_RECT_VERTICES,
                                    vec2(box.x + box.w * 0.5f, box.y + box.h * 0.5f + drop), box.w + 2.0f * grow,
                                    box.h + 2.0f * grow, ui->style.panel_radius * s + grow, c);
    }
}

/* Ends a row of columns that was not filled: the next piece starts below it. */
static void finish_row(Ui *ui)
{
    UiPanel *p = &ui->panel;
    if (p->columns > 0 && p->column > 0) p->cursor += p->row_height + ui->style.row_gap * ui_internal_scale(ui);
    p->columns = p->column = 0;
    p->row_height = 0.0f;
}

void ui_panel_end(Ui *ui)
{
    UiPanel *p = &ui->panel;
    if (!p->open) return;
    finish_row(ui);
    const UiStyle *st = &ui->style;
    const float s = ui_internal_scale(ui);
    /* As tall as its rows, or as its room when they are taller: they scroll then. */
    const float full = ui_internal_scroll_full(ui);
    const float h = ui_internal_scroll_fit(ui, full);
    const Vec2 corner = panel_corner(p, h);
    const Vec2 move = vec2(corner.x - p->x, corner.y - p->y);
    keep_height(ui, p->id, h);
    ui_internal_teach_shift(ui, move);   /* a light or a tip found in it goes where it went */

    if (ui->r != NULL && p->marked) {
        renderer_shift(ui->r, p->mark, move);   /* the rows, to where the real height puts the panel */
        const float e = st->edge_width > 0.0f ? SDL_max(st->edge_width * s, 1.0f) : 0.0f;   /* never under a unit (ui_internal_frame) */
        const float cx = corner.x + p->w * 0.5f, cy = corner.y + h * 0.5f;
        Color back = st->panel;
        back.a *= st->panel_opacity;
        const Color clear = { 0.0f, 0.0f, 0.0f, 0.0f };
        const float radius = st->panel_radius * s;
        const bool round = radius > 0.0f;   /* round corners: the round rectangle is the background, and no line */
        const Uint32 first = p->mark + p->shade;   /* the background, after the shadow's layers */
        const Uint32 rects = first + (round ? (Uint32)RENDERER_ROUND_RECT_VERTICES : 0u);
        const Color edge = (e > 0.0f && !round) ? st->panel_edge : clear;
        shadow(ui, p->mark, p->shade, (UiRect){ corner.x, corner.y, p->w, h });
        if (round) renderer_rewrite_round_rect(ui->r, first, vec2(cx, cy), p->w, h, radius, back);
        renderer_rewrite_rect(ui->r, rects, vec2(cx, cy), p->w, h, round ? clear : back);
        renderer_rewrite_rect(ui->r, rects + 6u, vec2(cx, corner.y + e * 0.5f), p->w, e, edge);             /* top */
        renderer_rewrite_rect(ui->r, rects + 12u, vec2(cx, corner.y + h - e * 0.5f), p->w, e, edge);        /* bottom */
        renderer_rewrite_rect(ui->r, rects + 18u, vec2(corner.x + e * 0.5f, cy), e, h - 2.0f * e, edge);    /* left */
        renderer_rewrite_rect(ui->r, rects + 24u, vec2(corner.x + p->w - e * 0.5f, cy), e, h - 2.0f * e, edge);   /* right */
    }
    const UiRect box = { corner.x, corner.y, p->w, h };
    ui_internal_scroll_finish(ui, box, full);   /* its rows' clip, its scroll bar, its scroll moved */
    /* A panel the person arranges: its place handed back, kept inside the
     * picture (a tick's pass only, and only what changed). */
    if (p->place != NULL) {
        if (ui->acting) {
            const Vec2 free = panel_corner_free(p, h);
            const float dx = p->dx + (corner.x - free.x), dy = p->dy + (corner.y - free.y);
            if (dx != p->place->dx) p->place->dx = dx;
            if (dy != p->place->dy) p->place->dy = dy;
            if (p->movable && p->folded != p->place->folded) p->place->folded = p->folded;
        }
        p->place = NULL;   /* borrowed until here: no pointer is kept between passes */
    }
    /* Parked or not, a pointer over the panel is over the interface. */
    ui_internal_take(ui, box);   /* a pin called after this keeps its label off the panel */
    ui_internal_spot(ui, p->id, box);   /* a panel lit up by its title: the whole panel */
    if (ui->in.pointer_valid && ui_internal_inside(box, ui->in.pointer_x, ui->in.pointer_y)) ui->over_panel = true;
    p->open = false;
}

void ui_row(Ui *ui, int columns)
{
    if (!ui->panel.open) return;
    finish_row(ui);
    ui->panel.columns = SDL_clamp(columns, 1, UI_MAX_COLUMNS);
}

void ui_gap(Ui *ui, float height)
{
    if (!ui->panel.open) return;
    finish_row(ui);
    ui->panel.cursor += height * ui_internal_scale(ui);
}

UiRect ui_internal_place(Ui *ui, float height)
{
    UiPanel *p = &ui->panel;
    if (!p->open) return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    const float s = ui_internal_scale(ui);
    const float pad = ui->style.padding * s, gap = ui->style.row_gap * s;
    const float inner = SDL_max(p->w - 2.0f * pad, 1.0f);
    if (p->columns <= 0) {   /* a row of its own */
        const UiRect at = { p->x + pad, p->cursor, inner, height };
        p->cursor += height + gap;
        ui->last_box = at;      /* for a tip or a decoration that follows (ui/ui_teach.h) */
        ui->last_touch = 0u;    /* an acting piece sets it when it asks for its touch */
        return at;
    }
    /* One column of a ui_row: 'columns' equal widths with a gap between. */
    const float width = (inner - gap * (float)(p->columns - 1)) / (float)p->columns;
    const UiRect at = { p->x + pad + (float)p->column * (width + gap), p->cursor, width, height };
    p->row_height = SDL_max(p->row_height, height);
    p->column++;
    if (p->column >= p->columns) {   /* the row is full: the next piece starts a new one */
        p->cursor += p->row_height + gap;
        p->columns = p->column = 0;
        p->row_height = 0.0f;
    }
    ui->last_box = at;
    ui->last_touch = 0u;
    return at;
}
