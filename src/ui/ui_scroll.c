/* =============================================================================
 * ui/ui_scroll.c: panels whose rows scroll (see ui_scroll.h)
 *
 * The layout (ui_layout.c) calls in at three moments of a panel:
 *   OPEN   (ui_internal_scroll_open, after the title): the rows start where
 *          the slot says the panel is scrolled to, moved up by that much,
 *          and, in a panel that did not fit in the pass before, the
 *          renderer is told to CUT what follows to a box (a clip,
 *          render/layer.h) that is not known yet: a placeholder that cuts
 *          nothing;
 *   FIT    (ui_internal_scroll_fit): the rows' full height against the
 *          room: the panel is the smaller of the two;
 *   FINISH (ui_internal_scroll_finish, once the panel's place is settled):
 *          the clip is written over with the box the rows show in (or left
 *          cutting nothing when they fit), the scroll bar is an acting
 *          piece and is drawn, and a tick's pass moves the scroll: the bar
 *          dragged, the keys on the bar, then the EASE.
 * The wheel is the last panel's under the pointer, settled at ui_end
 * (ui_internal_scroll_wheel), so the panel drawn on top takes it.
 *
 * WHAT A FRAME MAY WRITE. The slot's 'over' and 'footer' are written in
 * both passes (the layout is the same in both, so the values are too);
 * 'scroll', 'shown' and 'revealed' only in a tick's pass.
 *
 * THE EASE. The scroll shown closes on the one asked for by a share of the
 * gap each tick: shown += (asked - shown) * (1 - e^(-k dt)). That is the
 * exact step of d(shown)/dt = k (asked - shown), so it settles alike at any
 * tick rate: within 5 % of the way after 3 / k seconds (k = 14: about a
 * fifth of a second). Tuned for the look, not a claim of anything.
 * ============================================================================= */

#include "ui/ui_scroll.h"
#include "ui/ui_internal.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "render/layer.h"            /* the clip */
#include "render/renderer_patch.h"   /* renderer_rewrite_clip */

static const float LINE = 1.75f;         /* a line of ordinary words, in capitals' heights (ui_text.c's step) */
static const float WHEEL_LINES = 3.0f;   /* one notch of the wheel, or one push of a key on the bar: three lines */
static const float EASE = 14.0f;         /* per second (THE EASE above) */
static const float SETTLED = 0.25f;      /* units: closer than this, the scroll is where it was asked */
static const float FADE = 26.0f;         /* how deep the soft edge is where rows go on beyond, units at size 1 */
static const float BAR_W = 4.0f;         /* the scroll bar's width, units at size 1 */
static const float BAR_W_HOT = 7.0f;     /* ...while pointed at, held or in focus */
static const float THUMB_MIN = 28.0f;    /* the shortest its thumb is */
static const float REVEAL_MARGIN = 10.0f;   /* a piece scrolled into view stands this far inside the edge */

/* One notch of the wheel, units. */
static float wheel_step(const Ui *ui)
{
    return ui->style.text_body * LINE * WHEEL_LINES * ui_internal_scale(ui);
}

/* The scroll bar's id: the panel's own scrambled (never 0, "no piece"). */
static Uint32 bar_id(Uint32 panel)
{
    const Uint32 h = hash_mix_u32(panel ^ 0x5C2011BAu);
    return h != 0u ? h : 1u;
}

/* Is the open panel's scrolled part in force (rows that are cut)? Not in its
 * foot, which never scrolls. */
static bool cutting(const Ui *ui)
{
    const UiPanel *p = &ui->panel;
    return p->open && p->scrolls && !p->footer;
}

void ui_internal_scroll_open(Ui *ui, const UiPanelSlot *slot)
{
    UiPanel *p = &ui->panel;
    const float s = ui_internal_scale(ui), pad = ui->style.padding * s, gap = ui->style.row_gap * s;
    p->body_top = p->cursor;
    p->bar = bar_id(p->id);
    p->scrolls = slot != NULL && slot->over > 0.0f && !p->folded;
    p->scroll = p->scrolls ? SDL_clamp(slot->shown, 0.0f, slot->over) : 0.0f;
    p->view_top = -1.0e30f;
    p->view_bottom = 1.0e30f;
    if (p->scrolls) {   /* the part that shows, as the pass before left the panel */
        p->view_top = p->body_top - gap * 0.5f;
        p->footer_top = p->y + slot->height - pad - slot->footer;
        p->view_bottom = slot->footer > 0.0f ? p->footer_top - gap * 0.5f : p->y + slot->height - pad * 0.5f;
    }
    if (ui->acting && slot != NULL) {   /* what was revealed is remembered only while it is asked for again */
        UiPanelSlot *own = ui_internal_slot(ui, p->id);
        p->revealed = own->revealed;
        own->revealed = 0u;
    }
    p->cursor -= p->scroll;
    /* Only a panel that did not fit in the pass before is cut: one that fits
     * draws exactly as before (no clip, and no draw call more). A panel
     * that grows too tall shows uncut for that one pass. */
    if (ui->r != NULL && p->scrolls) {
        p->clip_before = renderer_clip(ui->r);
        (void)renderer_set_clip(ui->r, (RenderClip){ 0 });   /* cuts nothing until FINISH writes its box */
        p->clip = renderer_clip(ui->r);
    }
}

void ui_panel_footer(Ui *ui)
{
    UiPanel *p = &ui->panel;
    if (!p->open || p->footer) return;
    ui_gap(ui, 0.0f);   /* ends a row of columns left unfilled */
    p->content_end = p->cursor + p->scroll;
    if (ui->r != NULL && p->clip != 0) renderer_put_clip(ui->r, p->clip_before);   /* the foot is not cut */
    if (p->scrolls) p->cursor = p->footer_top;   /* at the panel's foot, where the pass before left it */
    p->footer_top = p->cursor;
    p->footer = true;
}

float ui_internal_scroll_full(Ui *ui)
{
    UiPanel *p = &ui->panel;
    const float s = ui_internal_scale(ui), pad = ui->style.padding * s, gap = ui->style.row_gap * s;
    p->footer_h = p->footer ? SDL_max(p->cursor - gap - p->footer_top, 0.0f) : 0.0f;
    if (p->footer_h > 0.0f) return (p->content_end - p->y) + p->footer_h + pad;
    /* The cursor stands one gap below the last row; an empty panel is two paddings tall. */
    const float end = p->footer ? p->content_end : p->cursor + p->scroll;
    return SDL_max(end - gap, p->y + pad) + pad - p->y;
}

float ui_internal_scroll_fit(const Ui *ui, float full)
{
    const UiPanel *p = &ui->panel;
    if (p->folded) return full;
    const float s = ui_internal_scale(ui);
    const float least = (p->body_top - p->y) + p->footer_h + 3.0f * ui_internal_row(ui) + ui->style.padding * s;
    return SDL_min(full, SDL_max(p->room, least));
}

void ui_panel_max_height(Ui *ui, float height)
{
    if (ui->panel.open && height > 0.0f) ui->panel.room = height * ui_internal_scale(ui);
}

/* The keys on the bar in focus: up and down scroll while there is room that
 * way (and are used up), else they move the focus on as usual. */
static void bar_keys(Ui *ui, UiPanelSlot *slot, float over)
{
    if (!ui->acting || ui->disabled || ui->focus != ui->panel.bar || ui->fire_y == 0 || ui->nav_used || ui->focus_moved) return;
    const bool room = ui->fire_y < 0 ? slot->scroll > 0.5f : slot->scroll < over - 0.5f;
    if (!room) return;
    slot->scroll = SDL_clamp(slot->scroll + (float)ui->fire_y * wheel_step(ui), 0.0f, over);
    ui->nav_used = true;   /* ui_internal_touch then leaves the focus where it is */
}

/* The scroll bar: an acting piece on the panel's right padding beside the
 * rows' box 'view'. Dragged (or pressed on its track: the thumb jumps
 * there), it sets the scroll at once, with no ease. Drawn in a frame. */
static void scroll_bar(Ui *ui, UiPanelSlot *slot, UiRect box, UiRect view, float over)
{
    const float s = ui_internal_scale(ui), pad = ui->style.padding * s;
    const UiRect hit = { box.x + box.w - pad, view.y, pad, view.h };
    bar_keys(ui, slot, over);
    const UiTouch t = ui_internal_touch(ui, ui->panel.bar, hit);
    const float thumb_h = SDL_min(view.h, SDL_max(view.h * view.h / (view.h + over), THUMB_MIN * s));
    const float travel = SDL_max(view.h - thumb_h, 1.0f);
    if (ui->acting && t.pressed) {   /* taken by the thumb: kept where it was taken; by the track: by its middle */
        const float thumb_y = view.y + travel * (slot->shown / over);
        const float y = ui->in.pointer_y - thumb_y;
        ui->grab_y = (y >= 0.0f && y <= thumb_h) ? y : thumb_h * 0.5f;
    }
    if (ui->acting && t.active && ui->in.pointer_valid) {
        const float at = SDL_clamp((ui->in.pointer_y - ui->grab_y - view.y) / travel, 0.0f, 1.0f);
        slot->scroll = slot->shown = at * over;
    }
    if (ui->r == NULL) return;
    const bool lit = t.hot || t.active || t.focus;
    const float w = (lit ? BAR_W_HOT : BAR_W) * s, x = box.x + box.w - pad * 0.5f - w * 0.5f;
    Color track = ui->style.panel_edge, thumb = t.focus ? ui->style.focus : lit ? ui->style.text : ui->style.dim;
    track.a *= 0.45f;
    thumb.a *= lit ? 0.9f : 0.7f;
    ui_internal_round_box(ui, (UiRect){ x, view.y, w, view.h }, w * 0.5f, track);
    const float y = view.y + travel * SDL_clamp(slot->shown / over, 0.0f, 1.0f);
    ui_internal_round_box(ui, (UiRect){ x, y, w, thumb_h }, w * 0.5f, thumb);
}

/* A tick's pass: the scroll asked for kept inside its range, and the scroll
 * shown eased towards it (THE EASE above). */
static void ease(const Ui *ui, UiPanelSlot *slot, float over)
{
    if (!ui->acting) return;
    slot->scroll = SDL_clamp(slot->scroll, 0.0f, over);
    const float k = 1.0f - SDL_expf(-EASE * ui->dt);
    slot->shown += (slot->scroll - slot->shown) * k;
    if (SDL_fabsf(slot->scroll - slot->shown) < SETTLED) slot->shown = slot->scroll;
    slot->shown = SDL_clamp(slot->shown, 0.0f, over);
}

void ui_internal_scroll_finish(Ui *ui, UiRect box, float full)
{
    UiPanel *p = &ui->panel;
    const float s = ui_internal_scale(ui), pad = ui->style.padding * s, gap = ui->style.row_gap * s;
    const float dy = box.y - p->y;   /* how far the panel moved as it closed */
    float over = full - box.h;
    if (over < 0.5f || p->folded) over = 0.0f;
    UiPanelSlot *slot = ui_internal_slot(ui, p->id);
    const float top = p->body_top + dy - gap * 0.5f;
    const float bottom = p->footer_h > 0.0f ? p->footer_top + dy - gap * 0.5f : box.y + box.h - pad * 0.5f;
    const UiRect view = { box.x, top, box.w, SDL_max(bottom - top, 1.0f) };
    p->scrolls = false;   /* from here on nothing is culled: the bar and the rest are drawn whole */
    if (slot != NULL) {
        slot->over = over;
        slot->footer = p->footer_h;
        if (over <= 0.0f && ui->acting) slot->scroll = slot->shown = 0.0f;
        if (over > 0.0f) {
            if (ui->r != NULL && p->clip != 0) {   /* the rows' box, with a fade where there is more beyond */
                const float fade = SDL_min(FADE * s, view.h * 0.25f);
                renderer_rewrite_clip(ui->r, p->clip, (RenderClip){ .x = box.x, .y = view.y, .w = box.w, .h = view.h,
                                                                    .fade_top = p->scroll > 0.5f ? fade : 0.0f,
                                                                    .fade_bottom = p->scroll < over - 0.5f ? fade : 0.0f,
                                                                    .on = true });
            }
            scroll_bar(ui, slot, box, view, over);
            ease(ui, slot, over);
        }
    }
    if (ui->r != NULL && !p->footer && p->clip != 0) renderer_put_clip(ui->r, p->clip_before);
    if (ui->acting && ui->in.pointer_valid && ui_internal_inside(box, ui->in.pointer_x, ui->in.pointer_y)) ui->wheel_panel = p->id;
    ui->last_panel = (UiScrollView){ .box = box, .view = view, .scroll = p->scroll, .range = over,
                                     .content = view.h + over, .bar = over > 0.0f ? p->bar : 0u };
}

void ui_internal_scroll_wheel(Ui *ui)
{
    if (!ui->acting || ui->disabled || ui->wheel_taken || ui->in.wheel == 0.0f || ui->wheel_panel == 0u) return;
    UiPanelSlot *slot = ui_internal_slot(ui, ui->wheel_panel);
    if (slot == NULL || slot->over <= 0.0f) return;   /* the panel on top fits: the wheel scrolls nothing under it */
    slot->scroll = SDL_clamp(slot->scroll - ui->in.wheel * wheel_step(ui), 0.0f, slot->over);   /* away from the person: up */
}

void ui_internal_scroll_reset(Ui *ui, Uint32 id)
{
    UiPanelSlot *slot = ui->acting ? ui_internal_slot(ui, id) : NULL;
    if (slot != NULL) slot->scroll = slot->shown = 0.0f;
}

/* ---- What shows, and scrolling to a piece --------------------------------------- */

bool ui_internal_visible(const Ui *ui, float y)
{
    return !cutting(ui) || (y >= ui->panel.view_top && y < ui->panel.view_bottom);
}

bool ui_internal_culled(const Ui *ui, float y0, float y1)
{
    return cutting(ui) && (y1 < ui->panel.view_top || y0 > ui->panel.view_bottom);
}

UiRect ui_internal_seen(const Ui *ui, UiRect at)
{
    if (!cutting(ui)) return at;
    const float y0 = SDL_clamp(at.y, ui->panel.view_top, ui->panel.view_bottom);
    const float y1 = SDL_clamp(at.y + at.h, ui->panel.view_top, ui->panel.view_bottom);
    if (y1 - y0 >= 1.0f) return (UiRect){ at.x, y0, at.w, y1 - y0 };
    /* Wholly out of sight: a thin box at the edge it lies beyond ("it is down there"). */
    const float edge = at.y >= ui->panel.view_bottom ? ui->panel.view_bottom - 2.0f : ui->panel.view_top;
    return (UiRect){ at.x, edge, at.w, 2.0f };
}

void ui_internal_reveal(Ui *ui, Uint32 key, UiRect at)
{
    UiPanel *p = &ui->panel;
    if (!ui->acting || !cutting(ui) || !(at.h > 0.0f)) return;
    UiPanelSlot *slot = ui_internal_slot(ui, p->id);
    if (slot == NULL || slot->over <= 0.0f) return;
    if (key != 0u) {   /* once a light comes: asked again in the next pass, it is not scrolled to again */
        slot->revealed = key;
        if (p->revealed == key) return;
    }
    const float m = REVEAL_MARGIN * ui_internal_scale(ui);
    const float top = at.y + p->scroll - p->view_top;   /* the piece's top below the view's top, unscrolled */
    const float view = p->view_bottom - p->view_top;
    float want = slot->scroll;
    if (at.h + 2.0f * m >= view || top - m < want) want = top - m;   /* above, or too tall: its top at the view's top */
    else if (top + at.h + m > want + view) want = top + at.h + m - view;   /* below: its foot at the view's foot */
    slot->scroll = SDL_clamp(want, 0.0f, slot->over);
}

void ui_scroll_to(Ui *ui, const char *label)
{
    ui->scroll_to_id = (label != NULL && label[0] != '\0') ? ui_id(ui, label) : 0u;
}

void ui_scroll_to_last(Ui *ui)
{
    if (ui->panel.open) ui_internal_reveal(ui, 0u, ui->last_box);
}

UiScrollView ui_last_panel(const Ui *ui)
{
    return ui->last_panel;
}
