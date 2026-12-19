/* =============================================================================
 * ui/screen_layout_draw.c: placing and drawing a screen's parts
 * (see screen_layout.h)
 *
 * Each kind of part has one small function that works out where it is and
 * one that draws it there; screen_part_draw picks by kind, and
 * screen_layout_draw is the loop over the table. The sums are written so
 * that the title's default table draws exactly what states/title.c drew
 * before there was a table (tests/test_title.c compares the vertices), so
 * do not "tidy" an expression here without running that test.
 *
 * Nothing is kept between calls: the layout and the content are only read,
 * and the renderer's layer is put back as it was after every part. The one
 * exception, on purpose: while a part is drawn, the screen it belongs to is
 * named in two file-static pointers (drawing_l, drawing_c), so a GAME
 * part's drawing can ask for the menu's rows (screen_menu_rows); they are
 * put back as they were when the part is done.
 * ============================================================================= */

#include "ui/screen_layout.h"

#include <SDL3/SDL.h>
#include "core/config.h"       /* GAME_WIDTH, GAME_HEIGHT */
#include "render/neon.h"
#include "render/renderer_patch.h"   /* renderer_mark, renderer_shift: a drawing moved after it is made */
#include "render/sdffont.h"
#include "ui/theme.h"

/* The band the pointer has for a menu whose rows have no width of their own (ui/menu.c). */
static const float MENU_PLAIN_WIDTH = 700.0f;

/* A heading's slanted strokes (the theme's heading_strokes), in its own
 * size, so they grow and shrink with it: each as tall as the words times
 * STROKE_HEIGHT, leaning STROKE_SLANT across per unit of height, STROKE_GAP
 * from the words. Proportions, not places: this file reads no tuning. */
static const float STROKE_HEIGHT = 0.9f, STROKE_SLANT = 0.4f, STROKE_GAP = 0.22f;

/* ---- Words ------------------------------------------------------------------ */

Color screen_words_color(const ScreenWords *words, float light)
{
    const UiTheme *t = ui_theme();
    Color c;
    switch (words->role) {
    default:                   /* a role this file does not know: a heading's colour */
    case SCREEN_ROLE_HEADING:  c = t->heading; break;
    case SCREEN_ROLE_SUBTITLE: c = t->subtitle; break;
    case SCREEN_ROLE_HINT:     c = t->hint; break;
    case SCREEN_ROLE_ITEM:     c = t->item; break;
    case SCREEN_ROLE_SELECTED: c = t->selected; break;
    case SCREEN_ROLE_VALUE:    c = t->value; break;
    case SCREEN_ROLE_TEXT:     c = t->text; break;
    case SCREEN_ROLE_WARNING:  c = t->warning; break;
    case SCREEN_ROLE_BEST:     c = t->best; break;
    case SCREEN_ROLE_LETTER:   c = t->letter; break;
    case SCREEN_ROLE_OWN:      c = words->color; break;
    }
    if (words->alpha > 0.0f) c = color_with_alpha(c, words->alpha);
    if (!words->lit) return c;
    return color_scale(c, words->dim > 0.0f ? light / words->dim : light);
}

static bool real_face(ScreenFace face)
{
    return face == SCREEN_FACE_REAL || face == SCREEN_FACE_REAL_BOLD;
}

/* The vector face a ScreenFace names (the display one for a real face). */
static VecFontFace vector_face(ScreenFace face)
{
    return face == SCREEN_FACE_READING ? VECFONT_READING : face == SCREEN_FACE_ROUND ? VECFONT_ROUND : VECFONT_DISPLAY;
}

/* The same face as a menu knows it (ui/menu.h). */
static MenuFace menu_face(ScreenFace face)
{
    switch (face) {
    case SCREEN_FACE_READING:   return MENU_FACE_READING;
    case SCREEN_FACE_ROUND:     return MENU_FACE_ROUND;
    case SCREEN_FACE_REAL:      return MENU_FACE_REAL;
    case SCREEN_FACE_REAL_BOLD: return MENU_FACE_REAL_BOLD;
    case SCREEN_FACE_DISPLAY:
    default:                    return MENU_FACE_DISPLAY;
    }
}

ScreenWords screen_words_theme(Color color)
{
    ScreenWords w;
    SDL_memset(&w, 0, sizeof w);   /* every field zero: no style, not lit */
    w.face = screen_face_of(ui_theme()->face);
    w.layer = ui_theme()->layer;
    w.role = SCREEN_ROLE_OWN;
    w.color = color;
    return w;
}

void screen_text(Renderer *r, const char *text, Vec2 pos, float size, FontAlign align, Color color)
{
    const ScreenWords w = screen_words_theme(color);
    screen_words_draw(r, &w, text, pos, size, align, 1.0f);
}

float screen_text_width(const char *text, float size)
{
    const ScreenWords w = screen_words_theme((Color){ 1.0f, 1.0f, 1.0f, 1.0f });
    return screen_words_width(&w, text, size);
}

float screen_words_width(const ScreenWords *words, const char *text, float size)
{
    if (text == NULL) return 0.0f;
    if (real_face(words->face)) {
        return sdffont_text_width(words->face == SCREEN_FACE_REAL_BOLD ? SDFFONT_SEMIBOLD : SDFFONT_REGULAR, text, size, 0);
    }
    if (words->style.spacing == 0.0f) return vecfont_text_width(vector_face(words->face), text, size);
    FontStyle st = words->style;   /* a copy: the caller's words are const */
    st.face = vector_face(words->face);
    return font_styled_width(text, size, &st);
}

/* Makes 'layer' the one in force if it is not, and returns the one that
 * was, for layer_end. (No call at all when it already is: a default screen
 * then touches the renderer exactly as it did before.) */
static RenderLayer layer_begin(Renderer *r, RenderLayer layer)
{
    const RenderLayer before = renderer_layer(r);
    if (layer != before) renderer_set_layer(r, layer);
    return before;
}

static void layer_end(Renderer *r, RenderLayer before)
{
    if (renderer_layer(r) != before) renderer_set_layer(r, before);
}

void screen_words_draw(Renderer *r, const ScreenWords *words, const char *text, Vec2 pos, float size, FontAlign align,
                       float light)
{
    if (text == NULL) return;
    const Color color = screen_words_color(words, light);
    const RenderLayer before = layer_begin(r, words->layer);
    if (real_face(words->face)) {
        sdffont_draw(r, words->face == SCREEN_FACE_REAL_BOLD ? SDFFONT_SEMIBOLD : SDFFONT_REGULAR, text, pos, size, align, 0, color);
    } else {
        FontStyle st = words->style;
        st.face = vector_face(words->face);
        st.color = color;
        font_draw_styled(r, text, pos, size, align, &st);
    }
    layer_end(r, before);
}

/* ---- Where each kind is ------------------------------------------------------- */

/* The words a HEADING, TEXT or HINT part shows, or NULL. */
static const char *part_text(const ScreenPart *p, const ScreenContent *c)
{
    if (p->kind == SCREEN_PART_TEXT && p->text[0] != '\0') return p->text;
    if (c == NULL) return NULL;
    switch (p->kind) {
    case SCREEN_PART_HEADING: return c->heading;
    case SCREEN_PART_HINT:    return c->hint;
    case SCREEN_PART_TEXT:    return (p->id >= 0 && p->id < SCREEN_WORDS_MAX) ? c->words[p->id] : NULL;
    default:                  return NULL;
    }
}

/* A line of words as it will be drawn: the size after fitting, the point
 * font_draw_text is given, and its width. */
typedef struct WordsPlace {
    Vec2  pos;
    float size, width;
} WordsPlace;

static WordsPlace words_place(const ScreenPart *p, const char *text)
{
    WordsPlace w;
    const Vec2 at = screen_part_place(p);
    /* The size: the part's, unless the words would then be wider than its
     * width; then just small enough to fit (the width grows in step with
     * the size, so one division finds it: render/font.h's font_fit_size). */
    const float full = screen_words_width(&p->words, text, p->size);
    w.size = (p->width <= 0.0f || full <= p->width) ? p->size : p->size * (p->width / full);
    /* Shrunk, it keeps its middle where it was. */
    w.pos = vec2(at.x, at.y + (p->size - w.size) * 0.5f);
    w.width = screen_words_width(&p->words, text, w.size);
    return w;
}

/* The heading's middle and half its width across the screen, for the rule
 * and the sweep that follow it. False if the layout or the content has none. */
static bool heading_span(const ScreenLayout *l, const ScreenContent *c, float *mid, float *half)
{
    const int i = screen_layout_find(l, SCREEN_PART_HEADING, -1);
    if (i < 0 || c == NULL || c->heading == NULL) return false;
    const ScreenPart *p = &l->parts[i];
    const WordsPlace w = words_place(p, c->heading);
    *half = w.width * 0.5f;
    *mid = p->align == FONT_ALIGN_LEFT ? w.pos.x + *half : p->align == FONT_ALIGN_RIGHT ? w.pos.x - *half : w.pos.x;
    return true;
}

/* The rule's two ends across the screen: the heading's, or its own width
 * lined up on its place. */
static void rule_span(const ScreenLayout *l, const ScreenPart *p, const ScreenContent *c, float *mid, float *half)
{
    if (heading_span(l, c, mid, half)) return;
    const float x = screen_part_place(p).x;
    *half = p->width * 0.5f;
    *mid = p->align == FONT_ALIGN_LEFT ? x + *half : p->align == FONT_ALIGN_RIGHT ? x - *half : x;
}

/* The top of the menu's block of rows: the part's place is its top, its
 * middle or its bottom, by the row of its anchor (a menu at the bottom
 * grows upwards as a game adds rows). */
static float menu_top(const ScreenPart *p, const Menu *m)
{
    const float y = screen_part_place(p).y;
    const float block = menu_row_y(m, 0.0f, m->count);   /* where a row after the last would start: the block's height */
    switch (hud_row(p->anchor)) {
    case 1:  return y - block * 0.5f;
    case 2:  return y - block;
    default: return y;
    }
}

bool screen_layout_place_menu(const ScreenLayout *l, Menu *m)
{
    const int i = screen_layout_find(l, SCREEN_PART_MENU, -1);
    if (i < 0) return false;
    const ScreenPart *p = &l->parts[i];
    m->x = screen_part_place(p).x;
    m->align = p->align == FONT_ALIGN_LEFT ? MENU_ALIGN_LEFT : p->align == FONT_ALIGN_RIGHT ? MENU_ALIGN_RIGHT : MENU_ALIGN_CENTRE;
    m->face = menu_face(p->words.face);
    m->row_height = p->height;
    m->text_size = p->size;
    m->look = p->look;
    menu_set_area(m, menu_top(p, m), p->width);   /* after the row height: the block's height depends on it */
    return true;
}

/* A box from its left edge, top, width and height. */
static ScreenBox box_of(float x, float y, float w, float h)
{
    const ScreenBox b = { x, y, w, h };
    return b;
}

/* The box of something 'width' wide lined up on x. */
static ScreenBox aligned_box(FontAlign align, float x, float y, float width, float height)
{
    const float left = align == FONT_ALIGN_LEFT ? x : align == FONT_ALIGN_RIGHT ? x - width : x - width * 0.5f;
    return box_of(left, y, width, height);
}

ScreenBox screen_layout_box(const ScreenLayout *l, int index, const ScreenContent *c)
{
    if (index < 0 || index >= l->count) return box_of(0.0f, 0.0f, 0.0f, 0.0f);
    const ScreenPart *p = &l->parts[index];
    const Vec2 at = screen_part_place(p);
    float mid = 0.0f, half = 0.0f;   /* filled by the span functions below */
    switch (p->kind) {
    case SCREEN_PART_BACKDROP:
        return box_of(0.0f, 0.0f, (float)GAME_WIDTH, (float)GAME_HEIGHT);
    case SCREEN_PART_HEADING:
    case SCREEN_PART_TEXT:
    case SCREEN_PART_HINT: {
        const char *text = part_text(p, c);
        if (text == NULL) break;
        const WordsPlace w = words_place(p, text);
        return aligned_box(p->align, w.pos.x, w.pos.y, w.width, w.size);
    }
    case SCREEN_PART_RULE:
        rule_span(l, p, c, &mid, &half);
        return box_of(mid - half, at.y - p->height * 0.5f, 2.0f * half, p->height);
    case SCREEN_PART_SWEEP:
        if (!heading_span(l, c, &mid, &half)) break;
        return box_of(mid - half - p->pad, at.y - p->height * 0.5f, 2.0f * half + 2.0f * p->pad, p->height);
    case SCREEN_PART_MENU: {
        if (c == NULL || c->menu == NULL) break;
        const float wide = p->width > 0.0f ? p->width : MENU_PLAIN_WIDTH;
        return aligned_box(p->align, at.x, menu_top(p, c->menu), wide, menu_row_y(c->menu, 0.0f, c->menu->count));
    }
    case SCREEN_PART_GAME:
    case SCREEN_PART_VEIL:
    case SCREEN_PART_PANEL:
    case SCREEN_PART_OWN:
    default:   /* a screen's own kinds too: a box round the place */
        return screen_part_box(p);
    }
    return box_of(0.0f, 0.0f, 0.0f, 0.0f);
}

/* ---- Drawing ------------------------------------------------------------------ */

static void draw_backdrop(Renderer *r, const ScreenPart *p, const ScreenContent *c)
{
    switch (p->backdrop) {
    case SCREEN_BACKDROP_GAME:
        if (c->draw_backdrop != NULL) c->draw_backdrop(r, c->user);
        break;
    case SCREEN_BACKDROP_NONE:
        break;
    case SCREEN_BACKDROP_CODE:
        /* The part's own picture (ui/ui_backdrop.h), at the screen's clock.
         * It picks its layer itself (the scene; a DIM veil the interface's,
         * unless it says in_scene) and puts back the one in force. */
        ui_backdrop_draw(r, &p->code, c->time);
        break;
    }
}

/* A flat rectangle: the whole screen, or the part's box. */
static void draw_veil(Renderer *r, const ScreenPart *p, const ScreenContent *c)
{
    const ScreenBox b = screen_part_box(p);
    const RenderLayer before = layer_begin(r, p->words.layer);
    /* (The whole screen: its middle and size written as the screens always wrote them.) */
    if (p->width <= 0.0f || p->height <= 0.0f) {
        renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), (float)GAME_WIDTH, (float)GAME_HEIGHT,
                      screen_words_color(&p->words, c->light));
    } else {
        renderer_rect(r, vec2(b.x + b.w * 0.5f, b.y + b.h * 0.5f), b.w, b.h, screen_words_color(&p->words, c->light));
    }
    layer_end(r, before);
}

/* A glass panel with a neon frame (a faceted one in the holographic look), centred on the part's place. */
static void draw_panel(Renderer *r, const ScreenPart *p, const ScreenContent *c)
{
    const RenderLayer before = layer_begin(r, p->words.layer);
    const UiTheme *t = ui_theme();
    const Vec2 at = screen_part_place(p);
    if (t->frame == UI_FRAME_FACETED) {
        /* The holographic look: the theme's dark glass and a thin faceted frame in the quiet line colour. */
        renderer_rect(r, at, p->width, p->height, color_with_alpha(t->panel, p->pad));
        ui_faceted_frame(r, vec2(at.x - p->width * 0.5f, at.y - p->height * 0.5f), vec2(p->width, p->height),
                         t->frame_chamfer * 1.5f, t->line_width, t->line_dim);
    } else {
        neon_panel(r, at, vec2(p->width, p->height), screen_words_color(&p->words, c->light), p->pad);
    }
    layer_end(r, before);
}

/* The holographic look's slanted strokes either side of a heading's words
 * ("/HEADING\\"): thin lines in the theme's line colour, leaning out at the
 * bottom. 'w' is where the words are drawn. */
static void draw_strokes(Renderer *r, const ScreenPart *p, const WordsPlace *w)
{
    const UiTheme *t = ui_theme();
    const float left = p->align == FONT_ALIGN_LEFT ? w->pos.x : p->align == FONT_ALIGN_RIGHT ? w->pos.x - w->width : w->pos.x - w->width * 0.5f;
    const float right = left + w->width, ym = w->pos.y + w->size * 0.5f;
    const float half = w->size * STROKE_HEIGHT * 0.5f, lean = half * 2.0f * STROKE_SLANT, gap = w->size * STROKE_GAP;
    const RenderLayer before = layer_begin(r, p->words.layer);
    renderer_line(r, vec2(left - gap - lean, ym + half), vec2(left - gap, ym - half), t->line_width, t->line);
    renderer_line(r, vec2(right + gap, ym - half), vec2(right + gap + lean, ym + half), t->line_width, t->line);
    layer_end(r, before);
}

static void draw_words(Renderer *r, const ScreenPart *p, const ScreenContent *c)
{
    const char *text = part_text(p, c);
    if (text == NULL) return;
    const WordsPlace w = words_place(p, text);
    screen_words_draw(r, &p->words, text, w.pos, w.size, p->align, c->light);
    if (p->kind == SCREEN_PART_HEADING && ui_theme()->heading_strokes) draw_strokes(r, p, &w);
}

static void draw_rule(Renderer *r, const ScreenLayout *l, const ScreenPart *p, const ScreenContent *c)
{
    float mid, half;
    rule_span(l, p, c, &mid, &half);
    const float y = screen_part_place(p).y;
    const RenderLayer before = layer_begin(r, p->words.layer);
    const UiTheme *t = ui_theme();
    if (t->heading_strokes) {
        /* The holographic look: a thin line in the quiet line colour, no glow. */
        renderer_line(r, vec2(mid - half, y), vec2(mid + half, y), t->line_width, t->line_dim);
    } else {
        neon_line(r, vec2(mid - half, y), vec2(mid + half, y), p->height, screen_words_color(&p->words, c->light));
    }
    layer_end(r, before);
}

/* The light crossing the heading: a soft picture, brightest half-way. */
static void draw_sweep(Renderer *r, const ScreenLayout *l, const ScreenPart *p, const ScreenContent *c)
{
    float mid, half;
    if (c->dot == NULL || c->sweep < 0.0f || c->sweep >= 1.0f || !heading_span(l, c, &mid, &half)) return;
    const float x = mid - half - p->pad + (2.0f * half + 2.0f * p->pad) * c->sweep;
    const RenderLayer before = layer_begin(r, p->words.layer);
    renderer_sprite(r, c->dot, vec2(x, screen_part_place(p).y), p->width, p->height, p->angle,
                    (Color){ 1.0f, 0.9f, 1.0f, 0.22f * SDL_sinf(c->sweep * SDL_PI_F) });
    layer_end(r, before);
}

static void draw_menu(Renderer *r, const ScreenPart *p, const ScreenContent *c)
{
    if (c->menu == NULL || c->items == NULL) return;
    const RenderLayer before = layer_begin(r, p->words.layer);
    menu_draw_with(c->menu, r, c->items, menu_top(p, c->menu), p->width, c->time, c->draw_row, c->user);
    layer_end(r, before);
}

/* The screen whose part is being drawn now (screen_menu_rows), or NULL:
 * BORROWED from screen_part_draw's caller for the length of that call. */
static const ScreenLayout *drawing_l;
static const ScreenContent *drawing_c;

int screen_layout_rows(const ScreenLayout *l, const ScreenContent *c, MenuRow *out, int max)
{
    if (l == NULL || c == NULL || c->menu == NULL || c->items == NULL || out == NULL) return 0;
    const int i = screen_layout_find(l, SCREEN_PART_MENU, -1);
    if (i < 0) return 0;
    const ScreenPart *p = &l->parts[i];
    return menu_rows(c->menu, c->items, menu_top(p, c->menu), p->width, out, max);
}

int screen_menu_rows(MenuRow *out, int max)
{
    return screen_layout_rows(drawing_l, drawing_c, out, max);
}

static void draw_part(Renderer *r, const ScreenLayout *l, int index, const ScreenContent *c);

void screen_part_draw(Renderer *r, const ScreenLayout *l, int index, const ScreenContent *c)
{
    if (index < 0 || index >= l->count || c == NULL) return;
    const ScreenLayout *outer_l = drawing_l;   /* a screen drawn inside another's part: the outer one comes back after */
    const ScreenContent *outer_c = drawing_c;
    drawing_l = l;
    drawing_c = c;
    draw_part(r, l, index, c);
    drawing_l = outer_l;
    drawing_c = outer_c;
}

/* screen_part_draw's work, by kind. */
static void draw_part(Renderer *r, const ScreenLayout *l, int index, const ScreenContent *c)
{
    const ScreenPart *p = &l->parts[index];
    switch (p->kind) {
    case SCREEN_PART_BACKDROP: draw_backdrop(r, p, c); break;
    case SCREEN_PART_HEADING:
    case SCREEN_PART_TEXT:
    case SCREEN_PART_HINT:     draw_words(r, p, c); break;
    case SCREEN_PART_RULE:     draw_rule(r, l, p, c); break;
    case SCREEN_PART_SWEEP:    draw_sweep(r, l, p, c); break;
    case SCREEN_PART_MENU:     draw_menu(r, p, c); break;
    case SCREEN_PART_VEIL:     draw_veil(r, p, c); break;
    case SCREEN_PART_PANEL:    draw_panel(r, p, c); break;
    case SCREEN_PART_GAME:
    case SCREEN_PART_OWN:
    default: {
        /* The game's part, or one of the screen's own kinds: its owner draws it in its box. */
        const ScreenBox box = screen_layout_box(l, index, c);
        const RenderLayer before = layer_begin(r, p->words.layer);
        if (p->kind == SCREEN_PART_GAME) {
            if (c->draw_game != NULL) c->draw_game(r, p->id, box, c->time, c->user);
        } else if (c->draw_own != NULL) {
            c->draw_own(r, p, box, c->user);
        }
        layer_end(r, before);
        break;
    }
    }
}

void screen_layout_draw(Renderer *r, const ScreenLayout *l, const ScreenContent *c)
{
    for (int i = 0; i < l->count; i++) screen_part_draw(r, l, i, c);
}

/* ---- A drawing made for one box, shown in another ------------------------------ */

ScreenFit screen_fit_begin(Renderer *r, ScreenBox made, ScreenBox box)
{
    ScreenFit fit;
    SDL_memset(&fit, 0, sizeof fit);
    /* The same box (the default table): not one call on the renderer, so
     * the drawing's vertices are exactly its own. */
    if (made.x == box.x && made.y == box.y && made.w == box.w && made.h == box.h) return fit;
    fit.on = true;
    /* The scale that fits: the smaller ratio, so nothing sticks out and the
     * shape is kept (words are not squeezed). A box with no size on a side
     * has no ratio there. */
    float scale = 1.0f;
    if (made.w > 0.0f && made.h > 0.0f) scale = SDL_min(box.w / made.w, box.h / made.h);
    else if (made.w > 0.0f) scale = box.w / made.w;
    else if (made.h > 0.0f) scale = box.h / made.h;
    if (scale <= 0.0f) scale = 1.0f;
    /* Scaled about the middle of the box it was made for (that point stays
     * put), then moved, when it is all in the batch, to the new middle. */
    const Vec2 from = vec2(made.x + made.w * 0.5f, made.y + made.h * 0.5f);
    fit.by = vec2(box.x + box.w * 0.5f - from.x, box.y + box.h * 0.5f - from.y);
    fit.mark = renderer_mark(r);
    fit.before = renderer_push_scale(r, from, scale);
    return fit;
}

void screen_fit_end(Renderer *r, const ScreenFit *fit)
{
    if (!fit->on) return;
    renderer_pop_scale(r, fit->before);
    renderer_shift(r, fit->mark, fit->by);   /* in the units of the scale in force again: a framed screen's too */
}
