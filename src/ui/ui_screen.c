/* =============================================================================
 * ui/ui_screen.c: a screen over the world, made of the pieces (see ui_screen.h)
 *
 * The screen is ONE PANEL of ui/ui.h, filled in a fixed order: the title,
 * the row of tabs, the page's own pieces (the caller's function), a rule
 * and the footer's prompts. Three things here are more than calling pieces:
 *   THE TABS are one acting piece, not one a tab: the focus stops on the
 *     row once, left / right turn the pages, a click picks the tab under
 *     the pointer. Made on the same seams as a button (ui_internal.h).
 *   THE FADE. The screen comes and goes over a fraction of a second. No
 *     piece knows about fading: while the screen's pieces are called, the
 *     Ui's style is swapped for a copy whose colours are that much more
 *     transparent, and put back after.
 *   CLOSING. A screen on its way out is still drawn (fading), but its
 *     pieces are not called in a tick's pass: nothing of it can be acted on.
 * ============================================================================= */

#include "ui/ui_screen.h"

#include <SDL3/SDL.h>
#include "ui/ui_internal.h"

/* What a description that leaves a number at 0 gets. */
static const float DEFAULT_WIDTH = 860.0f;
static const float DEFAULT_TOP   = 130.0f;
static const float BODY_GAP      = 8.0f;    /* between the tabs, the page and the footer */

/* The tab row's label: its id is made from it, as any acting piece's is.
 * It starts with a byte no caller's label does, so it clashes with none. */
static const char TABS_LABEL[] = "\x01tabs";

void ui_screen_open(UiScreen *s, int page)
{
    if (!s->open) s->fresh = true;
    s->open = true;
    if (page >= 0) s->page = page;
}

void ui_screen_close(UiScreen *s)
{
    s->open = false;
    s->fresh = false;
}

bool ui_screen_is_open(const UiScreen *s)
{
    return s->open;
}

/* How many pages the description really has, within what a screen takes. */
static int page_count(const UiScreenDesc *d)
{
    return (d->pages != NULL) ? SDL_clamp(d->page_count, 0, UI_SCREEN_MAX_PAGES) : 0;
}

/* 'page' moved by 'by' pages, round the ends. */
static int turn(int page, int by, int count)
{
    if (count <= 0) return 0;
    return ((page + by) % count + count) % count;   /* % of a negative number is negative in C: add a whole turn first */
}

/* Every colour of '*style' made 'shown' (0..1) as opaque as it was. */
static void fade_style(UiStyle *style, float shown)
{
    /* An array of POINTERS to the eleven colours: the loop then changes
     * the style's own fields through them, not copies. */
    Color *const colors[] = { &style->text, &style->dim, &style->heading, &style->value, &style->accent, &style->warn,
                              &style->panel, &style->panel_edge, &style->focus, &style->bar_fill, &style->bar_back };
    for (size_t i = 0; i < sizeof colors / sizeof colors[0]; i++) colors[i]->a *= shown;
}

/* The row of tabs: one acting piece (see the top of this file). */
static void tabs(UiScreen *s, Ui *ui, const UiScreenDesc *d)
{
    const int count = page_count(d);
    if (count <= 0) return;
    ui_internal_count(ui);
    const float scale = ui_internal_scale(ui), size = ui->style.text_body * scale;
    const UiRect at = ui_internal_place(ui, ui_internal_row(ui));
    if (at.w <= 0.0f) return;
    const Uint32 id = ui_id(ui, TABS_LABEL);
    if (ui->acting) {
        if (s->fresh) ui->focus = id;   /* a screen opens with the keys on its tabs */
        if (ui->fire_tab != 0) {        /* the shoulders turn the page from anywhere, and bring the focus back up */
            s->page = turn(s->page, ui->fire_tab, count);
            ui->focus = id;
        }
    }
    const UiTouch t = ui_internal_touch(ui, id, at);
    const float tab_width = at.w / (float)count;
    /* Where the pointer is: this tick's in a tick's pass, the last tick's
     * in a frame's (the Ui remembers it for exactly this). */
    const float pointer_x = ui->acting ? ui->in.pointer_x : ui->last_x;
    const int under = SDL_clamp((int)((pointer_x - at.x) / tab_width), 0, count - 1);
    if (ui->acting) {
        if (t.adjust != 0) s->page = turn(s->page, t.adjust, count);
        if (t.clicked && t.by_pointer) s->page = under;
    }
    s->page = SDL_clamp(s->page, 0, count - 1);

    /* The row's own background and focus frame, as every acting piece
     * has; then each tab: the chosen one bright over a bar of the accent. */
    const UiTouch row = { .focus = t.focus };
    ui_internal_back(ui, at, &row);
    for (int i = 0; i < count; i++) {
        const UiRect tab = { at.x + tab_width * (float)i, at.y, tab_width, at.h };
        const bool chosen = i == s->page;
        if (t.hot && i == under && !chosen) ui_internal_box(ui, tab, ui->style.bar_back);
        if (chosen) {
            ui_internal_box(ui, tab, color_scale(ui->style.bar_back, 1.6f));
            ui_internal_box(ui, (UiRect){ tab.x, tab.y + tab.h - 3.0f * scale, tab.w, 3.0f * scale }, ui->style.accent);
        }
        ui_internal_text(ui, d->pages[i].title, vec2(tab.x + tab.w * 0.5f, ui_internal_text_y(tab, size)), size,
                         FONT_ALIGN_CENTER, chosen ? ui->style.heading : ui->style.dim, tab.w - size);
    }
}

/* What lies behind the screen. A DIM veil follows the screen's own fade
 * and goes to the layer the pieces are drawn in; a picture runs on the
 * screen's clock. */
static void draw_behind(const UiScreen *s, Ui *ui, const UiScreenDesc *d)
{
    if (ui->r == NULL || d->backdrop == NULL) return;
    UiBackdrop b = *d->backdrop;   /* a copy: the caller's description is const */
    float time = s->clock;
    if (b.kind == UI_BACKDROP_DIM) {
        b.in_scene = ui->style.in_scene;
        b.strength *= s->shown;
        b.fade = 0.0f;           /* the screen's fade is the veil's */
        time = 0.0f;
    }
    ui_backdrop_draw(ui->r, &b, time);
}

/* The panel and everything in it. */
static void pieces(UiScreen *s, Ui *ui, const UiScreenDesc *d, void *ctx)
{
    const float width = d->width > 0.0f ? d->width : DEFAULT_WIDTH;
    const float top = d->top > 0.0f ? d->top : DEFAULT_TOP;
    ui_panel_begin(ui, HUD_TOP_CENTRE, 0.0f, top, width, d->title);
    tabs(s, ui, d);
    ui_gap(ui, BODY_GAP);
    const float body_top = ui_internal_depth(ui);

    /* The page: the caller's pieces, under a salt of the page's own, so
     * the same label on two pages is two pieces. */
    const int count = page_count(d);
    if (count > 0 && d->pages[s->page].pieces != NULL) {
        const Uint32 salt = ui->salt;
        ui_set_salt(ui, salt + (Uint32)s->page + 1u);
        d->pages[s->page].pieces(ui, ctx);
        ui_set_salt(ui, salt);
    }
    ui_gap(ui, 0.0f);   /* ends a row of columns the page left unfilled */
    /* A short page is padded to the least height, so the footer does not
     * jump up and down as the pages are turned. */
    const float body = ui_internal_depth(ui) - body_top, least = d->min_height * ui_internal_scale(ui);
    if (body < least) ui_gap(ui, (least - body) / ui_internal_scale(ui));

    if (d->prompts != NULL && d->prompt_count > 0) {
        ui_gap(ui, BODY_GAP);
        ui_internal_box(ui, ui_internal_place(ui, SDL_max(ui->style.edge_width, 1.0f) * ui_internal_scale(ui)), ui->style.panel_edge);
        const int prompts = SDL_min(d->prompt_count, UI_MAX_COLUMNS);
        ui_row(ui, prompts);
        for (int i = 0; i < prompts; i++) ui_prompt(ui, d->prompts[i].key, d->prompts[i].what);
    }
    ui_panel_end(ui);
}

bool ui_screen(UiScreen *s, Ui *ui, const UiScreenDesc *d, void *ctx)
{
    if (ui->acting) {
        /* The tick's pass moves the clock and the fade (a frame's pass
         * moves nothing: ui.h, "THE TICK AND THE FRAME"). */
        const float fade = d->fade > 0.0f ? d->fade : UI_SCREEN_FADE;
        s->clock += ui->dt;
        s->shown = approachf(s->shown, s->open ? 1.0f : 0.0f, ui->dt / fade);
        if (!s->open) return s->shown > 0.0f;   /* on its way out, or shut: nothing to act on */
        ui->modal = true;                       /* the pointer and the keys are the screen's (ui_wants_pointer, ui_wants_keys) */
    } else if (s->shown <= 0.0f) {
        return false;
    }

    draw_behind(s, ui, d);
    const UiStyle style = ui->style;   /* kept, and put back below */
    fade_style(&ui->style, smoothstepf(s->shown));
    pieces(s, ui, d, ctx);
    ui->style = style;

    if (ui->acting) {
        /* Back shuts the screen, unless the page took it for a level of
         * its own (ui_take_back), or it is the very press that opened it. */
        if (!s->fresh && ui_take_back(ui)) ui_screen_close(s);
        s->fresh = false;
    }
    return true;
}

void ui_help(Ui *ui, const UiKeyHelp *keys, int count, int columns, const char *text)
{
    columns = SDL_clamp(columns, 1, UI_MAX_COLUMNS);
    for (int i = 0; keys != NULL && i < count; i++) {
        if (i % columns == 0) ui_row(ui, columns);   /* every 'columns' prompts: a new row */
        ui_prompt(ui, keys[i].key, keys[i].what);
    }
    if (text != NULL && text[0] != '\0') {
        ui_gap(ui, BODY_GAP);
        ui_paragraph(ui, text);
    }
}
