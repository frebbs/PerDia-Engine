/* =============================================================================
 * ui/journal_draw.c: a journal's panel and the reader's place in it (see
 * journal_draw.h)
 *
 * The view's calls (journal_view_*) are pure arithmetic on a JournalView.
 * The drawing reads the Journal through journal_list (the open tab's
 * entries, newest first, into a small local array of indexes: on the stack,
 * gone when the function returns) and borrows every string for the call.
 *
 * Text is measured, not counted: the list's titles and the entry's title
 * are cut where their measured width (render/vecfont.h, vecfont_span_width)
 * passes the room, and the entry's words are wrapped by vecfont_wrap into
 * spans of the style's text face (the reading face by default: its letters
 * differ in width), each span drawn with font_draw_face_span.
 * ============================================================================= */

#include "ui/journal_draw.h"

#include <SDL3/SDL.h>
#include "render/font.h"
#include "render/neon.h"
#include "render/vecfont.h"

/* Shapes, as shares of a size (geometry, not tuning). */
static const float UNDERLINE_GAP = 0.4f;    /* the open tab's underline below its letters, x the tab size */
static const float BADGE_SHARE   = 0.8f;    /* a tab's unread count, x the tab size */
static const float TAB_RULE      = 1.9f;    /* the rule under the tabs, x the tab size below their top */
static const float MARK_SPACE    = 1.1f;    /* room for the ">" left of a row, x the text size */
static const float DOT_SPACE     = 0.9f;    /* room for the unread dot after it */
static const float STAMP_SHARE   = 0.8f;    /* the time's letters, x the text size */
static const float LINE_SHARE    = 1.5f;    /* a line of the words, x the text size */

/* Most lines of words drawn (the text holds 255 characters). */
enum { MAX_LINES = 24 };

JournalPanelStyle journal_panel_style_default(void)
{
    JournalPanelStyle s;
    SDL_memset(&s, 0, sizeof s);
    s.tab_size = 30.0f;
    s.title_size = 30.0f;
    s.text_size = 22.0f;
    s.title_face = VECFONT_DISPLAY;
    s.text_face = VECFONT_READING;
    s.padding = 24.0f;
    s.row_gap = 1.7f;
    s.list_share = 0.4f;
    s.line_width = 2.0f;
    s.fill_alpha = 0.95f;
    s.frame = (Color){ 0.3f, 0.7f, 1.0f, 1.0f };
    s.tab_open = (Color){ 0.3f, 0.9f, 1.0f, 1.0f };
    s.tab_shut = (Color){ 0.35f, 0.45f, 0.6f, 1.0f };
    s.badge = (Color){ 1.0f, 0.85f, 0.3f, 1.0f };
    s.row = (Color){ 0.6f, 0.7f, 0.85f, 1.0f };
    s.row_unread = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    s.row_done = (Color){ 0.35f, 0.4f, 0.5f, 1.0f };
    s.marker = (Color){ 0.3f, 0.9f, 1.0f, 1.0f };
    s.heading = (Color){ 1.0f, 0.85f, 0.3f, 1.0f };
    s.text = (Color){ 0.8f, 0.85f, 0.95f, 1.0f };
    s.stamp = (Color){ 0.5f, 0.6f, 0.75f, 1.0f };
    s.empty = "NOTHING YET";
    s.time_words = NULL;
    return s;
}

/* ---- Where the parts sit ----------------------------------------------------- */

/* The panel's parts this frame, in screen units. */
typedef struct PanelLayout {
    float left, top, width, height;   /* the panel */
    float x, inner_w;                 /* inside the padding */
    float tabs_y, rule_y;             /* the tabs' top; the rule under them */
    float body_top, body_bottom;      /* the list and the words go between */
    float list_w;                     /* the list's width from x */
    float words_x, words_w;           /* the words' column */
    float row_h;                      /* a row of the list */
    int   rows;                       /* rows that fit */
} PanelLayout;

static PanelLayout layout(const JournalPanelStyle *st, Vec2 center, Vec2 size)
{
    PanelLayout L;
    const float pad = st->padding;
    L.width = size.x;
    L.height = size.y;
    L.left = center.x - size.x * 0.5f;
    L.top = center.y - size.y * 0.5f;
    L.x = L.left + pad;
    L.inner_w = size.x - 2.0f * pad;
    L.tabs_y = L.top + pad;
    L.rule_y = L.tabs_y + st->tab_size * TAB_RULE;
    L.body_top = L.rule_y + pad;
    L.body_bottom = L.top + size.y - pad;
    L.list_w = L.inner_w * SDL_clamp(st->list_share, 0.1f, 0.9f);
    L.words_x = L.x + L.list_w + pad;
    L.words_w = L.inner_w - L.list_w - pad;
    L.row_h = st->text_size * SDL_max(st->row_gap, 1.0f);
    const int rows = (int)((L.body_bottom - L.body_top) / L.row_h);
    L.rows = SDL_max(rows, 1);
    return L;
}

int journal_panel_rows(const JournalPanelStyle *style, Vec2 size)
{
    return layout(style, vec2(0.0f, 0.0f), size).rows;
}

/* How many characters of 'text' (from its start, at most its length) fit
 * in 'width' at 'size' in 'face': measured, glyph by glyph. */
static int chars_fitting(VecFontFace face, const char *text, float width, float size)
{
    const int len = (int)SDL_strlen(text);
    int n = 0;
    while (n < len && vecfont_span_width(face, text, n + 1, size) <= width) n++;
    return n;
}

/* Draws 'length' characters of 'text' in 'face' with the top left at 'pos'
 * (the text is borrowed for the call; no copy is needed). */
static void draw_span(Renderer *r, VecFontFace face, const char *text, int length, Vec2 pos, float size, Color color)
{
    if (length <= 0) return;
    font_draw_face_span(r, face, text, length, pos, size, FONT_ALIGN_LEFT, color);
}

/* ---- The reader's place --------------------------------------------------------- */

void journal_view_move(JournalView *v, const Journal *j, const JournalTab *tabs, int tab_count, int across, int down,
                       int rows)
{
    tab_count = SDL_min(tab_count, (int)JOURNAL_PANEL_MAX_TABS);
    if (tabs == NULL || tab_count <= 0) {
        v->tab = v->selected = v->scroll = 0;
        return;
    }
    int t = (v->tab >= 0 && v->tab < tab_count) ? v->tab : 0;
    if (across != 0) {
        /* '+ tab_count' before the last %: in C, -1 % 3 is -1, not 2. */
        t = ((t + across) % tab_count + tab_count) % tab_count;
        v->selected = 0;
        v->scroll = 0;
    }
    v->tab = t;
    const int n = journal_count(j, tabs[t].category);
    rows = SDL_max(rows, 1);
    v->selected = SDL_clamp(v->selected + down, 0, SDL_max(n - 1, 0));
    if (v->selected < v->scroll) v->scroll = v->selected;
    if (v->selected >= v->scroll + rows) v->scroll = v->selected - rows + 1;
    v->scroll = SDL_clamp(v->scroll, 0, SDL_max(n - rows, 0));
}

int journal_view_selected(const JournalView *v, const Journal *j, const JournalTab *tabs, int tab_count)
{
    if (tabs == NULL || v->tab < 0 || v->tab >= SDL_min(tab_count, (int)JOURNAL_PANEL_MAX_TABS)) return -1;
    int list[JOURNAL_MAX_ENTRIES];
    const int n = SDL_min(journal_list(j, tabs[v->tab].category, list, JOURNAL_MAX_ENTRIES), JOURNAL_MAX_ENTRIES);
    return (v->selected >= 0 && v->selected < n) ? list[v->selected] : -1;
}

/* ---- The tabs ------------------------------------------------------------------------ */

/* The tabs across the top, spread evenly, each with its unread count after
 * it; the open one bright and underlined; a rule under them all. */
static void draw_tabs(Renderer *r, const Journal *j, const JournalTab *tabs, int tab_count, int open,
                      const PanelLayout *L, const JournalPanelStyle *st)
{
    const float size = st->tab_size, badge_size = size * BADGE_SHARE, share = L->inner_w / (float)tab_count;
    for (int t = 0; t < tab_count; t++) {
        const char *name = tabs[t].name != NULL ? tabs[t].name : "";
        const int unread = journal_unread(j, tabs[t].category);
        char badge[16];   /* "12": snprintf never writes past 'sizeof badge' */
        SDL_snprintf(badge, sizeof badge, "%d", unread);
        const float name_w = font_text_width(name, size), gap = size * 0.7f;
        const float badge_w = unread > 0 ? gap + font_text_width(badge, badge_size) : 0.0f;
        const float x = L->x + share * ((float)t + 0.5f) - (name_w + badge_w) * 0.5f;
        const bool on = (t == open);
        font_draw_text(r, name, vec2(x, L->tabs_y), size, FONT_ALIGN_LEFT, on ? st->tab_open : st->tab_shut);
        if (unread > 0) {
            font_draw_text(r, badge, vec2(x + name_w + gap, L->tabs_y + size - badge_size), badge_size,
                           FONT_ALIGN_LEFT, st->badge);
        }
        if (on) {
            const float y = L->tabs_y + size * (1.0f + UNDERLINE_GAP);
            neon_line(r, vec2(x, y), vec2(x + name_w, y), st->line_width, st->tab_open);
        }
    }
    neon_line(r, vec2(L->x, L->rule_y), vec2(L->x + L->inner_w, L->rule_y), st->line_width * 0.5f,
              color_scale(st->frame, 0.5f));
}

/* ---- The list ------------------------------------------------------------------------- */

/* A ">" whose letters' top is at 'y', 'size' tall, its back at 'x'. */
static void draw_chevron(Renderer *r, float x, float y, float size, float width, Color color)
{
    const float h = size * 0.6f, mid = y + size * 0.5f;
    const Vec2 tip = vec2(x + h * 0.5f, mid);
    neon_line(r, vec2(x, mid - h * 0.5f), tip, width, color);
    neon_line(r, tip, vec2(x, mid + h * 0.5f), width, color);
}

/* A small "^" (up) or "v" at 'x' (its middle), its top at 'y': more this way. */
static void draw_more(Renderer *r, float x, float y, float size, bool up, float width, Color color)
{
    const float h = size * 0.5f, tip = up ? y : y + h, base = up ? y + h : y;
    neon_line(r, vec2(x - h * 0.6f, base), vec2(x, tip), width, color);
    neon_line(r, vec2(x, tip), vec2(x + h * 0.6f, base), width, color);
}

/* One row of the list: the entry's title at 'y', cut to the list's width. */
static void draw_row(Renderer *r, const JournalEntry *e, bool chosen, float y, const PanelLayout *L,
                     const JournalPanelStyle *st)
{
    const float size = st->text_size;
    const float title_x = L->x + size * (MARK_SPACE + DOT_SPACE);
    if (chosen) {
        const Vec2 mid = vec2(L->x + L->list_w * 0.5f, y + size * 0.5f);
        renderer_rect(r, mid, L->list_w, L->row_h * 0.9f, color_with_alpha(st->marker, 0.12f));
        draw_chevron(r, L->x, y, size, st->line_width, st->marker);
    }
    if (!e->read) {
        neon_ring(r, vec2(L->x + size * (MARK_SPACE + DOT_SPACE * 0.3f), y + size * 0.5f), size * 0.2f, 10,
                  st->line_width, st->badge);
    }
    const Color c = e->done ? st->row_done : (e->read ? st->row : st->row_unread);
    const int n = chars_fitting(st->title_face, e->title, L->x + L->list_w - size - title_x, size);
    draw_span(r, st->title_face, e->title, n, vec2(title_x, y), size, c);
    if (e->done && n > 0) {
        const float w = vecfont_span_width(st->title_face, e->title, n, size), mid = y + size * 0.5f;
        neon_line(r, vec2(title_x, mid), vec2(title_x + w, mid), st->line_width * 0.75f, c);
    }
}

/* The open tab's list from the view's scroll, as many rows as fit, with
 * "^" and "v" when there are more above or below. */
static void draw_list(Renderer *r, const int *list, int n, const Journal *j, const JournalView *v,
                      const PanelLayout *L, const JournalPanelStyle *st)
{
    const float size = st->text_size;
    if (n == 0) {
        font_draw_text(r, st->empty != NULL ? st->empty : "", vec2(L->x + size * MARK_SPACE, L->body_top), size,
                       FONT_ALIGN_LEFT, st->row_done);
        return;
    }
    const int last = SDL_min(n, v->scroll + L->rows);
    for (int k = SDL_max(v->scroll, 0); k < last; k++) {
        const float y = L->body_top + (float)(k - v->scroll) * L->row_h;
        draw_row(r, journal_entry(j, list[k]), k == v->selected, y, L, st);
    }
    const float mx = L->x + L->list_w - size * 0.5f;
    if (v->scroll > 0) draw_more(r, mx, L->body_top, size, true, st->line_width, st->marker);
    if (last < n) draw_more(r, mx, L->body_top + (float)(L->rows - 1) * L->row_h + size * 0.5f, size, false,
                            st->line_width, st->marker);
}

/* ---- The chosen entry -------------------------------------------------------------- */

/* The chosen entry in the right column: its title, its time (and DONE),
 * and its words wrapped to the column, as many lines as fit. */
static void draw_entry(Renderer *r, const JournalEntry *e, const PanelLayout *L, const JournalPanelStyle *st)
{
    float y = L->body_top;
    const float tsize = st->title_size, size = st->text_size, ssize = size * STAMP_SHARE;
    const int title_n = chars_fitting(st->title_face, e->title, L->words_w, tsize);
    draw_span(r, st->title_face, e->title, title_n, vec2(L->words_x, y), tsize, e->done ? st->row_done : st->heading);
    y += tsize * 1.6f;
    char stamp[64] = "";
    if (st->time_words != NULL) st->time_words(e->time, stamp, sizeof stamp);
    if (e->done) SDL_strlcat(stamp, stamp[0] != '\0' ? "  DONE" : "DONE", sizeof stamp);
    if (stamp[0] != '\0') {
        font_draw_text(r, stamp, vec2(L->words_x, y), ssize, FONT_ALIGN_LEFT, st->stamp);
        y += ssize * 1.8f;
    }
    VecFontSpan spans[MAX_LINES];
    const int n = SDL_min(vecfont_wrap(st->text_face, e->text, size, L->words_w, spans, MAX_LINES), (int)MAX_LINES);
    for (int i = 0; i < n; i++) {
        const float line_y = y + (float)i * size * LINE_SHARE;
        if (line_y + size > L->body_bottom) break;   /* the rest does not fit */
        draw_span(r, st->text_face, e->text + spans[i].start, spans[i].length, vec2(L->words_x, line_y), size,
                  st->text);
    }
}

void journal_panel_draw(Renderer *r, const Journal *j, const JournalView *v, const JournalTab *tabs, int tab_count,
                        Vec2 center, Vec2 size, const JournalPanelStyle *style)
{
    tab_count = SDL_min(tab_count, (int)JOURNAL_PANEL_MAX_TABS);
    const PanelLayout L = layout(style, center, size);
    neon_panel(r, center, size, style->frame, style->fill_alpha);
    if (tabs == NULL || tab_count <= 0) return;
    const int open = (v->tab >= 0 && v->tab < tab_count) ? v->tab : 0;
    draw_tabs(r, j, tabs, tab_count, open, &L, style);
    int list[JOURNAL_MAX_ENTRIES];
    const int n = SDL_min(journal_list(j, tabs[open].category, list, JOURNAL_MAX_ENTRIES), JOURNAL_MAX_ENTRIES);
    draw_list(r, list, n, j, v, &L, style);
    const float split = L.x + L.list_w + style->padding * 0.5f;
    neon_line(r, vec2(split, L.body_top), vec2(split, L.body_bottom), style->line_width * 0.5f,
              color_scale(style->frame, 0.5f));
    if (v->selected >= 0 && v->selected < n) draw_entry(r, journal_entry(j, list[v->selected]), &L, style);
}
