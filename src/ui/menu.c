/* =============================================================================
 * ui/menu.c: menu navigation and drawing (see menu.h)
 *
 * The update reads the menu actions and the pointer and moves the
 * selection; the draw puts each row's words where the menu's place fields
 * say, in its face: the vector font's (render/font.h) or the real font's
 * (render/sdffont.h), through the two small functions row_words and
 * row_words_width, so the rest of the drawing does not ask which.
 *
 * Two looks, by the theme's selector (ui/theme.h): the arcade one (pulsing
 * neon chevrons either side of the selected row) and the holographic one
 * (a faceted frame round the rows, dim numbers beside them, a small solid
 * triangle, a faint bar and a slow scan line on the selected row). The
 * arcade drawing is kept exactly as it was: the tests compare its vertices.
 * ============================================================================= */

#include "ui/menu.h"
#include "ui/theme.h"   /* the colours by role (engine 0.28) */

#include "core/config.h"
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"
#include "render/sdffont.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */


/* Directions as small numbers, so "the same as last tick" is one compare. */
enum { DIR_NONE, DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT };

#define COLOR_ITEM     (ui_theme()->item)
#define COLOR_SELECTED (ui_theme()->selected)
#define COLOR_VALUE    (ui_theme()->value)
#define COLOR_BAR_OFF  (ui_theme()->bar_off)

void menu_init(Menu *m, int count, int selected)
{
    m->count        = count;
    m->selected     = (selected >= 0 && selected < count) ? selected : 0;
    m->held         = DIR_NONE;
    m->repeat_timer = 0.0f;
    m->mouse_parked = true;    /* a pointer that happens to lie on a row must not pick it as the menu opens */
    m->park_known   = false;
}

/* A key was used: the pointer selects nothing until it moves well away from where it is now. */
static void park_mouse(Menu *m, const Input *in)
{
    m->mouse_parked = true;
    m->park_known = in->mouse_seen;
    m->park_x = in->mouse_x;
    m->park_y = in->mouse_y;
}

void menu_set_area(Menu *m, float top_y, float width)
{
    m->area_set   = true;
    m->area_top   = top_y;
    m->area_width = width;
}

/* The size of the rows' words: the menu's own, or the standard. */
static float text_size(const Menu *m)
{
    return m->text_size > 0.0f ? m->text_size : tune.menu_text_size;
}

/* The x the rows are lined up on: the menu's own, or the screen's middle. */
static float place_x(const Menu *m)
{
    return m->x > 0.0f ? m->x : (float)GAME_WIDTH * 0.5f;
}

/* The left and right ends of a row 'width' wide, by the menu's alignment.
 * (Centred: exactly the two sums menu_draw has always made.) */
static void row_ends(const Menu *m, float width, float *left, float *right)
{
    const float x = place_x(m);
    switch (m->align) {
    case MENU_ALIGN_LEFT:   *left = x;                 *right = x + width;        break;
    case MENU_ALIGN_RIGHT:  *left = x - width;         *right = x;                break;
    case MENU_ALIGN_CENTRE:
    default:                *left = x - width * 0.5f;  *right = x + width * 0.5f;  break;
    }
}

float menu_row_y(const Menu *m, float top_y, int i)
{
    const float row = (m->row_height > 0.0f) ? m->row_height : tune.menu_row_height;
    const float gap = (m->gap > 0.0f && i > m->gap_after) ? m->gap : 0.0f;
    return top_y + (float)i * row + gap;
}

int menu_row_at(const Menu *m, float x, float y)
{
    if (!m->area_set || m->count <= 0) return -1;
    const float row = (m->row_height > 0.0f) ? m->row_height : tune.menu_row_height;
    /* A row's text is drawn from its top; the band that counts as "on the
     * row" is one row high and centred on the text. Menus with no width
     * of their own (centred words) get a band 700 wide. */
    const float wide = (m->area_width > 0.0f) ? m->area_width : 700.0f;
    const float first = m->area_top + text_size(m) * 0.5f - row * 0.5f;
    if (m->align == MENU_ALIGN_CENTRE) {
        const float half = wide * 0.5f + 60.0f;
        if (x < place_x(m) - half || x > place_x(m) + half) return -1;
    } else {
        float left, right;   /* filled by row_ends: the band's two ends before its 60 of slack */
        row_ends(m, wide, &left, &right);
        if (x < left - 60.0f || x > right + 60.0f) return -1;
    }
    if (y < first) return -1;
    /* Each row's band, from where it is drawn (a gap between rows belongs to none). */
    for (int i = 0; i < m->count; i++) {
        const float band = menu_row_y(m, first, i);
        if (y >= band && y < band + row) return i;
    }
    return -1;
}

/* The mouse's part of menu_update: MENU_EVENT_NONE if it did nothing. */
static MenuEvent read_mouse(Menu *m, const Input *in)
{
    if (!m->area_set || !in->mouse_seen) return MENU_EVENT_NONE;
    if (in->mouse_pressed[INPUT_MOUSE_RIGHT]) return MENU_EVENT_BACK;
    const int row = menu_row_at(m, in->mouse_x, in->mouse_y);
    if (row < 0 && !m->mouse_parked) return MENU_EVENT_NONE;
    if (row >= 0 && in->mouse_pressed[INPUT_MOUSE_LEFT]) {
        m->selected = row;
        m->mouse_parked = false;
        return MENU_EVENT_CONFIRM;
    }
    if (m->mouse_parked) {
        if (!m->park_known) {              /* first sight of the pointer since the menu opened: this is where it lies */
            m->park_known = true;
            m->park_x = in->mouse_x;
            m->park_y = in->mouse_y;
        }
        const float dx = in->mouse_x - m->park_x, dy = in->mouse_y - m->park_y;
        if (dx * dx + dy * dy < MENU_MOUSE_WAKE * MENU_MOUSE_WAKE) return MENU_EVENT_NONE;
        m->mouse_parked = false;
    }
    /* Only a MOVING pointer selects: one left lying on a row must not
     * fight the keys. */
    if (row >= 0 && in->mouse_moved && row != m->selected) {
        m->selected = row;
        return MENU_EVENT_MOVED;
    }
    return MENU_EVENT_NONE;
}

/* Which direction is pushed this tick (vertical wins over horizontal). */
static int read_direction(const Input *in)
{
    if (in->menu_y < -tune.menu_stick_threshold) return DIR_UP;     /* fixed menu keys too */
    if (in->menu_y >  tune.menu_stick_threshold) return DIR_DOWN;
    if (in->menu_x < -tune.menu_stick_threshold) return DIR_LEFT;    /* fixed menu keys (M10): never rebound */
    if (in->menu_x >  tune.menu_stick_threshold) return DIR_RIGHT;
    return DIR_NONE;
}

MenuEvent menu_update(Menu *m, const Input *input, float dt)
{
    if (input_pressed(input, ACTION_BACK) || input_pressed(input, ACTION_MENU)) {
        return MENU_EVENT_BACK;
    }
    if (input_confirm_pressed(input)) {   /* Enter, pad A, and the game's actions that confirm (by default FIRE and JUMP: Ctrl and Space) */
        park_mouse(m, input);
        return MENU_EVENT_CONFIRM;
    }

    const MenuEvent by_mouse = read_mouse(m, input);
    if (by_mouse != MENU_EVENT_NONE) return by_mouse;

    /* A direction "fires" when first pushed, then again every
     * REPEAT_INTERVAL once it has been held for REPEAT_DELAY. */
    int dir = read_direction(input);
    bool fire = false;
    if (dir != m->held) {
        fire = (dir != DIR_NONE);
        m->repeat_timer = tune.menu_repeat_delay;
    } else if (dir != DIR_NONE) {
        m->repeat_timer -= dt;
        if (m->repeat_timer <= 0.0f) {
            fire = true;
            m->repeat_timer += tune.menu_repeat_interval;
        }
    }
    m->held = dir;
    if (!fire || m->count <= 0) {
        return MENU_EVENT_NONE;
    }
    park_mouse(m, input);

    switch (dir) {
    case DIR_UP:
        /* '+ count' before '%' keeps the result positive: in C, -1 % 5 is -1. */
        m->selected = (m->selected - 1 + m->count) % m->count;
        return MENU_EVENT_MOVED;
    case DIR_DOWN:
        m->selected = (m->selected + 1) % m->count;
        return MENU_EVENT_MOVED;
    case DIR_LEFT:
        return MENU_EVENT_LEFT;
    case DIR_RIGHT:
        return MENU_EVENT_RIGHT;
    default:
        return MENU_EVENT_NONE;
    }
}

/* The vector face a MenuFace names (the display one for a real face). */
static VecFontFace vector_face(MenuFace face)
{
    return face == MENU_FACE_READING ? VECFONT_READING : face == MENU_FACE_ROUND ? VECFONT_ROUND : VECFONT_DISPLAY;
}

static bool real_face(MenuFace face)
{
    return face == MENU_FACE_REAL || face == MENU_FACE_REAL_BOLD;
}

/* A row's words in the menu's face, placed as font_draw_text places them
 * (pos.y the capitals' top). */
static void row_words(const Menu *m, Renderer *r, const char *text, Vec2 pos, float size, FontAlign align, Color c)
{
    if (real_face(m->face)) {
        sdffont_draw(r, m->face == MENU_FACE_REAL_BOLD ? SDFFONT_SEMIBOLD : SDFFONT_REGULAR, text, pos, size, align, 0, c);
    } else {
        font_draw_face_text(r, vector_face(m->face), text, pos, size, align, c);
    }
}

/* How wide those words are: the chevrons stand either side of them. */
static float row_words_width(const Menu *m, const char *text, float size)
{
    if (real_face(m->face)) return sdffont_text_width(m->face == MENU_FACE_REAL_BOLD ? SDFFONT_SEMIBOLD : SDFFONT_REGULAR, text, size, 0);
    return vecfont_text_width(vector_face(m->face), text, size);
}

/* A row of 'max' small blocks with the first 'lit' bright: a volume bar. */
static void draw_bar(Renderer *r, float right_x, float y, float height, int lit, int max, Color on)
{
    const float block = tune.menu_bar_block, gap = tune.menu_bar_gap;
    float x = right_x - (float)max * (block + gap) + gap + block * 0.5f;
    for (int i = 0; i < max; i++) {
        Color c = (i < lit) ? color_scale(on, tune.menu_bar_on_brightness) : COLOR_BAR_OFF;
        renderer_rect(r, vec2(x, y), block, height, c);
        x += block + gap;
    }
}

/* The pulsing neon chevrons either side of the selected row (the arcade
 * look, UI_SELECT_CHEVRONS): 'mid' the row's middle, 'half' half its width,
 * 'ym' its words' middle. */
static void draw_chevrons(Renderer *r, float mid, float half, float ym, float time)
{
    float pulse = tune.menu_chevron_pulse_base + tune.menu_chevron_pulse_amp * SDL_sinf(time * tune.menu_chevron_pulse_speed);
    float lx = mid - half - tune.menu_chevron_gap - pulse, rx = mid + half + tune.menu_chevron_gap + pulse;
    neon_line(r, vec2(lx - tune.menu_chevron_size, ym - tune.menu_chevron_size), vec2(lx, ym), tune.menu_chevron_width, COLOR_SELECTED);
    neon_line(r, vec2(lx - tune.menu_chevron_size, ym + tune.menu_chevron_size), vec2(lx, ym), tune.menu_chevron_width, COLOR_SELECTED);
    neon_line(r, vec2(rx + tune.menu_chevron_size, ym - tune.menu_chevron_size), vec2(rx, ym), tune.menu_chevron_width, COLOR_SELECTED);
    neon_line(r, vec2(rx + tune.menu_chevron_size, ym + tune.menu_chevron_size), vec2(rx, ym), tune.menu_chevron_width, COLOR_SELECTED);
}

/* Where the holographic look puts a menu: its rows' left and right ends
 * (the frame's inside, before its padding) and the band one row takes. */
typedef struct HoloBox {
    float left, right;   /* the rows' ends across the screen */
    float row;           /* one row's height */
    bool  framed;        /* the rows are lined up inside a frame: words from the left, after the marker's room */
} HoloBox;

/* The rows' ends: the width the caller gave, or the widest row's words
 * (and the marker's room) lined up as the menu is. */
static HoloBox holo_box(const Menu *m, const MenuItemView *items, float width)
{
    HoloBox b;
    b.row = (m->row_height > 0.0f) ? m->row_height : tune.menu_row_height;
    b.framed = width > 0.0f;
    float wide = width;
    if (wide <= 0.0f) {
        for (int i = 0; i < m->count; i++) wide = SDL_max(wide, row_words_width(m, items[i].label, text_size(m)));
        wide += 2.0f * tune.holo_indent;   /* the marker's room, kept on both sides: the words stay centred */
    }
    row_ends(m, wide, &b.left, &b.right);
    return b;
}

/* The holographic look's marks round the rows (UI_SELECT_HOLO / _BAR, a
 * frame, row numbers): drawn before the words, so the words lie on top. */
static void draw_holo_marks(const Menu *m, Renderer *r, const HoloBox *b, float top_y, float time)
{
    const UiTheme *t = ui_theme();
    const float ts = text_size(m), pad = tune.holo_frame_pad;
    const float first = menu_row_y(m, top_y, 0) + ts * 0.5f - b->row * 0.5f;   /* the first band's top */
    const float last = menu_row_y(m, top_y, m->count - 1) + ts * 0.5f + b->row * 0.5f;
    if (t->frame == UI_FRAME_FACETED && m->count > 0) {
        ui_faceted_frame(r, vec2(b->left - pad, first - pad * 0.5f), vec2(b->right - b->left + 2.0f * pad, last - first + pad),
                         t->frame_chamfer, t->line_width, t->line);
    }
    if (t->row_numbers) {
        /* Beside the frame, on its left (the right is where a screen puts
         * what goes with the menu: the launch screen's craft); on its right
         * for a menu lined up on the screen's left. */
        const bool left_side = m->align != MENU_ALIGN_LEFT;
        const float x = left_side ? b->left - pad - tune.holo_number_gap : b->right + pad + tune.holo_number_gap;
        const float ns = tune.holo_number_size;
        for (int i = 0; i < m->count; i++) {
            char number[8];
            SDL_snprintf(number, sizeof number, "%02d", i + 1);   /* "%02d": at least two digits, a 0 in front */
            const float ym = menu_row_y(m, top_y, i) + ts * 0.5f;
            row_words(m, r, number, vec2(x, ym - ns * 0.5f), ns, left_side ? FONT_ALIGN_RIGHT : FONT_ALIGN_LEFT, t->line_dim);
        }
    }
    if (m->selected < 0 || m->selected >= m->count || t->selector == UI_SELECT_CHEVRONS) return;
    /* The selected row's band: a faint bar the frame's width, and (HOLO) a
     * thin bright line drifting slowly down it, again and again. */
    const float ym = menu_row_y(m, top_y, m->selected) + ts * 0.5f;
    const float band = b->row * 0.8f, x0 = b->left - pad * 0.5f, x1 = b->right + pad * 0.5f;
    renderer_rect(r, vec2((x0 + x1) * 0.5f, ym), x1 - x0, band, color_with_alpha(t->line, t->line.a * tune.holo_bar_alpha));
    if (t->selector != UI_SELECT_HOLO) return;
    const float k = SDL_fmodf(time / tune.holo_scan_seconds, 1.0f);   /* 0..1 down the band */
    const float y = ym - band * 0.5f + band * k;
    renderer_line(r, vec2(x0, y), vec2(x1, y), 1.0f, color_with_alpha(t->line, t->line.a * tune.holo_scan_alpha * SDL_sinf(k * SDL_PI_F)));
}

/* The small solid triangle before the selected row's words, pointing at them. */
static void draw_marker(Renderer *r, float tip_x, float ym)
{
    const float h = tune.holo_marker_size;
    renderer_triangle(r, vec2(tip_x - h * 1.2f, ym - h), vec2(tip_x - h * 1.2f, ym + h), vec2(tip_x, ym), COLOR_SELECTED);
}

/* One row's words (and its value or bar) in the arcade layout: centred,
 * or label left and value right over 'width'. */
static void draw_row(const Menu *m, Renderer *r, const MenuItemView *item, float y, float width, bool sel, FontAlign plain)
{
    const float ts = text_size(m);
    const Color c = sel ? COLOR_SELECTED : COLOR_ITEM;
    const bool has_value = (item->value != NULL || item->bar_max > 0);
    if (width > 0.0f && has_value) {
        float left, right;
        row_ends(m, width, &left, &right);
        row_words(m, r, item->label, vec2(left, y), ts, FONT_ALIGN_LEFT, c);
        if (item->bar_max > 0) {
            draw_bar(r, right, y + ts * 0.5f, ts, item->bar, item->bar_max, COLOR_VALUE);
        } else {
            row_words(m, r, item->value, vec2(right, y), ts, FONT_ALIGN_RIGHT, sel ? COLOR_VALUE : COLOR_ITEM);
        }
    } else {
        row_words(m, r, item->label, vec2(place_x(m), y), ts, plain, c);
    }
}

/* The holographic layout of one row: inside a frame (a width given) the
 * words start after the marker's room and a value ends at the right; with
 * no width they stay centred and the marker stands before them. */
static void draw_holo_row(const Menu *m, Renderer *r, const MenuItemView *item, float y, const HoloBox *b, bool sel)
{
    const float ts = text_size(m), ym = y + ts * 0.5f;
    const Color c = sel ? COLOR_SELECTED : COLOR_ITEM;
    if (!b->framed) {
        row_words(m, r, item->label, vec2((b->left + b->right) * 0.5f, y), ts, FONT_ALIGN_CENTER, c);
        const float half = row_words_width(m, item->label, ts) * 0.5f;
        if (sel && ui_theme()->selector == UI_SELECT_HOLO) draw_marker(r, (b->left + b->right) * 0.5f - half - tune.holo_marker_size, ym);
        return;
    }
    row_words(m, r, item->label, vec2(b->left + tune.holo_indent, y), ts, FONT_ALIGN_LEFT, c);
    if (item->bar_max > 0) {
        draw_bar(r, b->right, ym, ts, item->bar, item->bar_max, COLOR_VALUE);
    } else if (item->value != NULL) {
        row_words(m, r, item->value, vec2(b->right, y), ts, FONT_ALIGN_RIGHT, sel ? COLOR_VALUE : COLOR_ITEM);
    }
    if (sel && ui_theme()->selector == UI_SELECT_HOLO) draw_marker(r, b->left + tune.holo_indent - tune.holo_marker_size, ym);
}

void menu_draw(const Menu *m, Renderer *r, const MenuItemView *items, float top_y,
               float width, float time)
{
    const UiTheme *t = ui_theme();
    if (t->selector != UI_SELECT_CHEVRONS) {
        /* The holographic look: the frame, numbers and selection first, the words over them. */
        const HoloBox b = holo_box(m, items, width);
        draw_holo_marks(m, r, &b, top_y, time);
        for (int i = 0; i < m->count; i++) draw_holo_row(m, r, &items[i], menu_row_y(m, top_y, i), &b, i == m->selected);
        return;
    }
    const float cx = place_x(m);
    const float ts = text_size(m);
    /* A plain row's words hang from x the way the menu is aligned. */
    const FontAlign plain = m->align == MENU_ALIGN_LEFT ? FONT_ALIGN_LEFT
                          : m->align == MENU_ALIGN_RIGHT ? FONT_ALIGN_RIGHT : FONT_ALIGN_CENTER;
    for (int i = 0; i < m->count; i++) {
        const MenuItemView *item = &items[i];   /* pointer to element i of the caller's array */
        const bool sel = (i == m->selected);
        const float y = menu_row_y(m, top_y, i);
        draw_row(m, r, item, y, width, sel, plain);
        if (!sel) continue;
        /* The chevrons either side of the selected row. */
        const bool has_value = (item->value != NULL || item->bar_max > 0);
        const float half = (width > 0.0f && has_value) ? width * 0.5f : row_words_width(m, item->label, ts) * 0.5f;
        /* The row's middle: x itself when centred, half a row to its right or left otherwise. */
        const float mid = m->align == MENU_ALIGN_LEFT ? cx + half : m->align == MENU_ALIGN_RIGHT ? cx - half : cx;
        draw_chevrons(r, mid, half, y + ts * 0.5f, time);
    }
}
