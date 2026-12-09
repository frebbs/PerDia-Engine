/* =============================================================================
 * ui/ui_teach.c: the pieces that teach (see ui_teach.h)
 *
 * Tips, sections behind "more", the spotlight, the coach card and card
 * buttons, on the same seams as every other piece (ui_internal.h): a box
 * from the layout, a touch for an acting piece, words through the one text
 * call. Two of them draw AFTER everything else, from ui_end
 * (ui_internal_teach_end): the spotlight's frame, the coach card's arrow
 * and the tip's card, so they lie over every panel whatever order the
 * panels were called in.
 *
 * WHERE A BOX IS. A panel hanging from the bottom or the middle is moved
 * as it closes, once its height is known (ui_layout.c); a box found inside
 * it (the lit-up piece, the piece with the tip) is moved with it
 * (ui_internal_teach_shift), so the frame lands on the piece.
 * ============================================================================= */

#include "ui/ui_teach.h"
#include "ui/ui_internal.h"
#include "ui/ui_scroll.h"   /* the card's foot */

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH, GAME_HEIGHT: the picture's logical size */

/* The card's numbers, logical units at size 1. */
static const float TIP_WIDTH = 440.0f;     /* the widest a tip's card grows */
static const float TIP_GAP = 12.0f;        /* from the piece to its tip */
static const float TIP_FADE = 0.15f;       /* seconds a tip takes to appear */
static const float COACH_WIDTH = 470.0f;
static const float COACH_GAP = 26.0f;      /* from the lit-up piece to the card */
static const float COACH_ARROW_GAP = 88.0f; /* ...when an arrow goes between them: room for one */
static const float COACH_REACH = 560.0f;   /* a free target further than this from a card that stood still: the card follows */
static const float ARROW_TAIL = 4.0f;      /* from the card's edge to the arrow's tail */
static const float ARROW_CLEAR = 16.0f;    /* from a lit box to the arrow's tip: outside the light's three frames */
static const float ARROW_CLEAR_ROUND = 12.0f;   /* the same from a point's ring */
static const float ARROW_MIN = 44.0f;      /* a shorter arrow than this is not drawn: a head and no shaft */
static const float ARROW_HEAD = 30.0f;     /* the head's length; it is as wide as it is long */
static const float ARROW_NOD = 8.0f;       /* how far the tip draws back and comes forward again */
static const float POINT_RADIUS = 14.0f;   /* ui_point_at's ring when the caller names none */
static const float COACH_FADE = 0.3f;      /* seconds a new step takes to fade and slide in */
static const float EDGE = 12.0f;           /* kept clear of the picture's edges */
static const Uint32 COACH_SALT = 0xC0AC4u; /* the card's buttons are told apart from the caller's */

/* 'c' with its alpha times 'a'. */
static Color faded(Color c, float a)
{
    c.a *= a;
    return c;
}

/* ---- Tips ---------------------------------------------------------------------- */

void ui_tip(Ui *ui, const char *text)
{
    if (text == NULL || text[0] == '\0' || ui->disabled) return;
    const UiRect at = ui->last_box;
    if (at.w <= 0.0f) return;
    const Uint32 id = ui_id(ui, text);
    if (ui->acting) {
        if (ui->active != 0u) return;   /* something is held (a slider dragged): no tip meanwhile */
        const bool over = ui->pointer_live && ui_internal_inside(at, ui->in.pointer_x, ui->in.pointer_y) &&
                          ui_internal_visible(ui, ui->in.pointer_y);
        const bool keys = ui->parked && ui->last_touch != 0u && ui->focus == ui->last_touch;
        if (over || keys) ui->tip_next = id;
        return;
    }
    if (ui->r == NULL || id != ui->tip_id || ui->tip_time < UI_TIP_DELAY) return;
    SDL_strlcpy(ui->tip_text, text, sizeof ui->tip_text);   /* copied: drawn at ui_end, after the caller's text may be gone */
    ui->tip_box = at;
    ui->tip_shift = ui->panel.open;
}

/* Whether 'r' lies on a box taken this pass (a panel, the coach card), not
 * counting the one that holds the piece 'piece' (its own panel). */
static bool on_taken(const Ui *ui, UiRect r, UiRect piece)
{
    for (int i = 0; i < ui->taken_count; i++) {
        const UiRect t = ui->taken[i];
        const bool holds = piece.x >= t.x && piece.y >= t.y && piece.x + piece.w <= t.x + t.w && piece.y + piece.h <= t.y + t.h;
        if (holds) continue;
        if (r.x < t.x + t.w && t.x < r.x + r.w && r.y < t.y + t.h && t.y < r.y + r.h) return true;
    }
    return false;
}

/* Where a w x h card beside the piece 'b' goes: right, left, below, above,
 * the first inside the picture and clear of the other panels; failing
 * that, the first inside the picture; kept inside it either way. */
static Vec2 tip_corner(const Ui *ui, UiRect b, float w, float h, float gap)
{
    const float right = (float)GAME_WIDTH - EDGE, bottom = (float)GAME_HEIGHT - EDGE;
    const Vec2 tries[4] = { vec2(b.x + b.w + gap, b.y), vec2(b.x - gap - w, b.y), vec2(b.x, b.y + b.h + gap),
                            vec2(b.x, b.y - gap - h) };
    int fits = -1;
    for (int i = 0; i < 4; i++) {
        const Vec2 p = tries[i];
        if (p.x < EDGE || p.y < EDGE || p.x + w > right || p.y + h > bottom) continue;
        if (fits < 0) fits = i;
        if (!on_taken(ui, (UiRect){ p.x, p.y, w, h }, b)) {
            fits = i;
            break;
        }
    }
    Vec2 at = tries[fits >= 0 ? fits : 2];
    at.x = SDL_clamp(at.x, EDGE, SDL_max(EDGE, right - w));
    at.y = SDL_clamp(at.y, EDGE, SDL_max(EDGE, bottom - h));
    return at;
}

/* The tip's card, beside its piece (tip_corner). */
static void draw_tip(Ui *ui)
{
    const float s = ui_internal_scale(ui), size = ui->style.text_small * s * 1.08f, pad = 10.0f * s;
    const float step = size * 1.6f;
    enum { TIP_LINES = 20 };
    SdfSpan lines[TIP_LINES];
    const int count = ui_internal_wrap(ui, ui->tip_text, size, TIP_WIDTH * s - 2.0f * pad, lines, TIP_LINES);
    if (count <= 0) return;
    float widest = 0.0f;
    for (int i = 0; i < count; i++) {
        char line[UI_TIP_CHARS];
        SDL_strlcpy(line, ui->tip_text + lines[i].start, SDL_min((size_t)lines[i].length + 1u, sizeof line));
        widest = SDL_max(widest, ui_internal_text_width(ui, line, size));
    }
    const float w = widest + 2.0f * pad + 4.0f * s, h = step * (float)count + 2.0f * pad;
    const Vec2 corner = tip_corner(ui, ui->tip_box, w, h, TIP_GAP * s);
    const float x = corner.x, y = corner.y;
    const float a = SDL_clamp((ui->tip_time - UI_TIP_DELAY) / TIP_FADE, 0.0f, 1.0f);
    Color back = ui->style.panel;
    back.a = 0.96f;
    ui_internal_round_box(ui, (UiRect){ x, y, w, h }, 8.0f * s, faded(back, a));
    ui_internal_box(ui, (UiRect){ x, y + 6.0f * s, 3.0f * s, h - 12.0f * s }, faded(ui->style.accent, a));
    for (int i = 0; i < count; i++) {
        const Vec2 pos = vec2(x + pad + 4.0f * s, y + pad + step * (float)i + (step - size) * 0.5f);
        ui_internal_span(ui, ui->tip_text + lines[i].start, lines[i].length, pos, size, FONT_ALIGN_LEFT,
                         faded(ui->style.text, a));
    }
}

/* ---- The spotlight ----------------------------------------------------------------- */

void ui_spotlight(Ui *ui, const char *label)
{
    ui->spot_id = (label != NULL && label[0] != '\0') ? ui_id(ui, label) : 0u;
    SDL_zero(ui->spot_box);
    ui->spot_shift = ui->spot_free = ui->spot_round = false;
}

void ui_spotlight_at(Ui *ui, UiRect at)
{
    ui_spotlight(ui, NULL);   /* no piece is looked for: the box is the caller's */
    if (!(at.w > 0.0f) || !(at.h > 0.0f)) return;   /* written this way round, a NaN is refused too */
    ui->spot_box = at;
    ui->spot_free = true;
}

void ui_point_at(Ui *ui, float x, float y, float radius)
{
    if (!(radius > 0.0f)) radius = POINT_RADIUS * ui_internal_scale(ui);
    ui_spotlight_at(ui, (UiRect){ x - radius, y - radius, 2.0f * radius, 2.0f * radius });
    ui->spot_round = ui->spot_free;
}

bool ui_spotlight_box(const Ui *ui, UiRect *out)
{
    if (out != NULL) *out = ui->spot_box;
    return ui->spot_box.w > 0.0f;
}

UiRect ui_last_box(const Ui *ui)
{
    return ui->last_box;
}

/* The light's breath, 0..1 (held still with REDUCE FLASHING): the frames
 * grow with it and the arrow's tip draws back, so the two move as one. */
static float teach_pulse(const Ui *ui)
{
    return ui->reduce_flashing ? 0.6f : 0.5f + 0.5f * SDL_sinf(ui->time * 4.0f);
}

/* The colour to put round 'c' so it shows on any picture: near black round
 * a light colour, near white round a dark one (the lightness the eye sees:
 * green counts most, blue least). */
static Color teach_rim(Color c)
{
    const float light = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
    return light > 0.45f ? (Color){ 0.02f, 0.03f, 0.05f, c.a } : (Color){ 0.97f, 0.98f, 1.0f, c.a };
}

/* A circle's line: short straight pieces, more of them the bigger it is. */
static void draw_ring(Ui *ui, Vec2 mid, float radius, float width, Color color)
{
    if (ui->r == NULL || radius <= 0.0f || color.a <= 0.0f) return;
    const int pieces = SDL_clamp((int)(radius * 0.5f), 16, 64);
    Vec2 from = vec2(mid.x + radius, mid.y);
    for (int i = 1; i <= pieces; i++) {
        const float angle = 6.2831853f * (float)i / (float)pieces;
        const Vec2 to = vec2(mid.x + radius * SDL_cosf(angle), mid.y + radius * SDL_sinf(angle));
        renderer_line(ui->r, from, to, width, color);
        from = to;
    }
}

/* Three frames round the lit-up piece (rings round a point), each fainter
 * and further out, breathing in and out (held still with REDUCE FLASHING). */
static void draw_spot(Ui *ui)
{
    const float s = ui_internal_scale(ui);
    const float pulse = teach_pulse(ui);
    const UiRect b = ui->spot_box;
    for (int k = 0; k < 3; k++) {
        const float grow = (3.0f + 3.0f * pulse + 4.0f * (float)k) * s;
        if (ui->spot_round) {   /* a point: rings, each with a thin rim of the other lightness behind it */
            const Vec2 mid = vec2(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
            const float radius = b.w * 0.5f + grow - 3.0f * s, width = SDL_max(1.0f, (k == 0 ? 2.5f : 1.5f) * s);
            const float a = (0.95f - 0.3f * (float)k) * (0.55f + 0.45f * pulse);
            if (k == 0) draw_ring(ui, mid, radius, width + 2.0f * SDL_max(1.0f, s), faded(teach_rim(ui->style.accent), 0.7f));
            draw_ring(ui, mid, radius, width, faded(ui->style.accent, a));
            continue;
        }
        const UiRect at = { b.x - grow, b.y - grow, b.w + 2.0f * grow, b.h + 2.0f * grow };
        const float a = (0.95f - 0.3f * (float)k) * (0.55f + 0.45f * pulse);
        ui_internal_frame(ui, at, (k == 0 ? 2.5f : 1.5f) * s, faded(ui->style.accent, a));
    }
}

/* ---- The arrow ----------------------------------------------------------------------- */

/* The ray from 'from' along the unit 'dir' against the box 'b': how far
 * along it the box is entered ('*in', below 0 when 'from' is inside) and
 * left ('*out'). False: the ray misses the box. The SLAB method: a box is
 * where two slabs cross (x between its sides, y between its top and
 * bottom), and the ray is in the box while it is in both. */
static bool ray_box(Vec2 from, Vec2 dir, UiRect b, float *in, float *out)
{
    const float lo[2] = { b.x, b.y }, hi[2] = { b.x + b.w, b.y + b.h };
    const float p[2] = { from.x, from.y }, d[2] = { dir.x, dir.y };
    float enter = -1.0e30f, leave = 1.0e30f;
    for (int k = 0; k < 2; k++) {
        if (SDL_fabsf(d[k]) < 1.0e-6f) {   /* along this slab: in it all the way, or never */
            if (p[k] < lo[k] || p[k] > hi[k]) return false;
            continue;
        }
        const float a = (lo[k] - p[k]) / d[k], c = (hi[k] - p[k]) / d[k];
        enter = SDL_max(enter, SDL_min(a, c));
        leave = SDL_min(leave, SDL_max(a, c));
    }
    if (enter > leave || leave < 0.0f) return false;
    *in = enter;
    *out = leave;
    return true;
}

/* 'b' grown by 'by' on every side. */
static UiRect grown(UiRect b, float by)
{
    return (UiRect){ b.x - by, b.y - by, b.w + 2.0f * by, b.h + 2.0f * by };
}

UiArrow ui_arrow_plan(UiRect card, UiRect target, bool round, float scale)
{
    UiArrow arrow;
    SDL_zero(arrow);
    if (!(card.w > 0.0f) || !(card.h > 0.0f) || !(target.w > 0.0f) || !(target.h > 0.0f) || !(scale > 0.0f)) return arrow;
    /* The part of the target that is in the picture: that is what is pointed at. */
    const float x0 = SDL_max(target.x, 0.0f), x1 = SDL_min(target.x + target.w, (float)GAME_WIDTH);
    const float y0 = SDL_max(target.y, 0.0f), y1 = SDL_min(target.y + target.h, (float)GAME_HEIGHT);
    const bool beyond = x1 <= x0 || y1 <= y0, whole = x1 - x0 >= target.w && y1 - y0 >= target.h;
    const UiRect seen = beyond ? target : (UiRect){ x0, y0, x1 - x0, y1 - y0 };
    const Vec2 from = vec2(card.x + card.w * 0.5f, card.y + card.h * 0.5f);
    const Vec2 aim = vec2(seen.x + seen.w * 0.5f, seen.y + seen.h * 0.5f);
    const float length = vec2_length(vec2_sub(aim, from));
    if (length < 0.001f) return arrow;
    const Vec2 dir = vec2_scale(vec2_sub(aim, from), 1.0f / length);
    float in = 0.0f, tail = 0.0f, head = 0.0f;
    if (!ray_box(from, dir, grown(card, ARROW_TAIL * scale), &in, &tail)) return arrow;
    if (beyond) {   /* to the picture's edge, on the way to it */
        const UiRect picture = { EDGE, EDGE, (float)GAME_WIDTH - 2.0f * EDGE, (float)GAME_HEIGHT - 2.0f * EDGE };
        if (!ray_box(from, dir, picture, &in, &head)) return arrow;
    } else if (round && whole) {   /* a circle: its rim is the same distance from its middle whichever way */
        head = length - target.w * 0.5f - ARROW_CLEAR_ROUND * scale;
    } else if (!ray_box(from, dir, grown(seen, ARROW_CLEAR * scale), &head, &in)) {
        return arrow;
    }
    if (head - tail < ARROW_MIN * scale) return arrow;   /* also: the target under the card (its tip would be behind its tail) */
    arrow.tail = vec2_add(from, vec2_scale(dir, tail));
    arrow.head = vec2_add(from, vec2_scale(dir, head));
    arrow.shown = true;
    arrow.beyond = beyond;
    return arrow;
}

bool ui_coach_arrow(const Ui *ui, UiArrow *out)
{
    const UiArrow arrow = ui_arrow_plan(ui->coach_box, ui->spot_box, ui->spot_round, ui_internal_scale(ui));
    if (out != NULL) *out = arrow;
    return arrow.shown;
}

/* One arrow as three triangles: a shaft that widens from 'thin' at the
 * tail to 'thick' where the head begins (both half a width), and the head,
 * 'head' long and twice 'head_half' wide. */
static void arrow_shape(Ui *ui, Vec2 tail, Vec2 tip, float thin, float thick, float head, float head_half, Color color)
{
    const Vec2 dir = vec2_normalise(vec2_sub(tip, tail), vec2(1.0f, 0.0f));
    const Vec2 side = vec2(-dir.y, dir.x);   /* a quarter turn from the arrow's line */
    const Vec2 neck = vec2_sub(tip, vec2_scale(dir, head));
    const Vec2 a = vec2_add(tail, vec2_scale(side, thin)), b = vec2_sub(tail, vec2_scale(side, thin));
    const Vec2 c = vec2_add(neck, vec2_scale(side, thick)), d = vec2_sub(neck, vec2_scale(side, thick));
    renderer_triangle(ui->r, a, b, c, color);
    renderer_triangle(ui->r, b, d, c, color);
    renderer_triangle(ui->r, tip, vec2_add(neck, vec2_scale(side, head_half)), vec2_sub(neck, vec2_scale(side, head_half)), color);
}

/* The coach card's arrow: a rim of the other lightness first, a little
 * bigger all round, then the arrow in the accent on it. Its tip draws back
 * from the target and comes forward again with the light's breath. */
static void draw_arrow(Ui *ui)
{
    UiArrow arrow;
    if (ui->r == NULL || ui->coach_alpha <= 0.0f || !ui_coach_arrow(ui, &arrow)) return;
    const float s = ui_internal_scale(ui), rim = SDL_max(1.0f, 1.5f * s), head = ARROW_HEAD * s;
    const Vec2 dir = vec2_normalise(vec2_sub(arrow.head, arrow.tail), vec2(1.0f, 0.0f));
    const float nod = ui->reduce_flashing ? 0.0f : ARROW_NOD * s * teach_pulse(ui);
    const Vec2 tip = vec2_sub(arrow.head, vec2_scale(dir, nod));
    const float thin = SDL_max(1.0f, 2.5f * s), thick = SDL_max(1.5f, 5.5f * s);   /* half the shaft's width at its two ends */
    /* The rim's tip is further out than its sides are: a point needs more to keep an even edge. */
    arrow_shape(ui, vec2_sub(arrow.tail, vec2_scale(dir, rim)), vec2_add(tip, vec2_scale(dir, rim * 2.2f)), thin + rim,
                thick + rim, head + rim * 3.2f, head * 0.5f + rim * 1.6f, faded(teach_rim(ui->style.accent), 0.85f * ui->coach_alpha));
    arrow_shape(ui, arrow.tail, tip, thin, thick, head, head * 0.5f, faded(ui->style.accent, ui->coach_alpha));
}

void ui_internal_teach_shift(Ui *ui, Vec2 move)
{
    if (ui->spot_shift) {
        ui->spot_box.x += move.x;
        ui->spot_box.y += move.y;
        ui->spot_shift = false;
    }
    if (ui->tip_shift) {
        ui->tip_box.x += move.x;
        ui->tip_box.y += move.y;
        ui->tip_shift = false;
    }
}

void ui_internal_teach_end(Ui *ui)
{
    if (ui->acting) {   /* the tip's clock: the same tip as last tick stays, any other starts again */
        if (ui->disabled || ui->tip_next == 0u || ui->tip_next != ui->tip_id) {
            ui->tip_id = ui->disabled ? 0u : ui->tip_next;
            ui->tip_time = 0.0f;
        } else {
            ui->tip_time += ui->dt;
        }
    }
    if (ui->r == NULL) return;
    if (ui->spot_box.w > 0.0f) draw_spot(ui);
    draw_arrow(ui);
    if (ui->tip_box.w > 0.0f) draw_tip(ui);
}

/* ---- Sections ---------------------------------------------------------------------- */

/* The slot of the open section 'id', or -1. */
static int more_slot(const Ui *ui, Uint32 id)
{
    for (int i = 0; i < UI_MAX_MORE; i++) {
        if (ui->more_open[i] == id) return i;
    }
    return -1;
}

static void more_put(Ui *ui, Uint32 id, bool open)
{
    const int at = more_slot(ui, id);
    if (!open) {
        if (at >= 0) ui->more_open[at] = 0u;
        return;
    }
    if (at >= 0) return;
    const int free = more_slot(ui, 0u);
    if (free >= 0) {
        ui->more_open[free] = id;
        return;
    }
    /* All taken: the oldest goes (the table moves up one; the new one at the end). */
    SDL_memmove(&ui->more_open[0], &ui->more_open[1], sizeof ui->more_open - sizeof ui->more_open[0]);
    ui->more_open[UI_MAX_MORE - 1] = id;
}

void ui_more_set(Ui *ui, const char *label, bool open)
{
    more_put(ui, ui_id(ui, label), open);
}

bool ui_more_is_open(const Ui *ui, const char *label)
{
    return more_slot(ui, ui_id(ui, label)) >= 0;
}

bool ui_more(Ui *ui, const char *label)
{
    ui_internal_count(ui);
    const float s = ui_internal_scale(ui), size = ui->style.text_body * s;
    const UiRect at = ui_internal_place(ui, ui_internal_row(ui));
    const Uint32 id = ui_id(ui, label);
    bool open = more_slot(ui, id) >= 0;
    if (at.w <= 0.0f) return open;
    const UiTouch t = ui_internal_touch(ui, id, at);
    if (ui->acting) {
        bool now = open;
        if (t.clicked) now = !now;
        if (t.adjust != 0) now = t.adjust > 0;   /* right opens, left closes */
        if (now != open) {
            more_put(ui, id, now);
            open = now;
        }
    }
    if (t.hot || t.focus || t.active) ui_internal_back(ui, at, &t);
    if (ui->r == NULL) return open;
    /* The arrow: pointing right when shut, down when open. */
    const float cx = at.x + size * 0.7f, cy = at.y + at.h * 0.5f, half = size * 0.3f;
    const Color ink = ui->disabled ? ui->style.dim : ui->style.accent;
    if (open) renderer_triangle(ui->r, vec2(cx - half, cy - half * 0.6f), vec2(cx + half, cy - half * 0.6f), vec2(cx, cy + half * 0.8f), ink);
    else renderer_triangle(ui->r, vec2(cx - half * 0.6f, cy - half), vec2(cx - half * 0.6f, cy + half), vec2(cx + half * 0.8f, cy), ink);
    const float words = at.x + size * 1.5f;
    ui_internal_text(ui, label, vec2(words, ui_internal_text_y(at, size)), size, FONT_ALIGN_LEFT, ink, at.w - size * 2.0f);
    /* A faint rule from the words to the row's end: a section's edge. */
    const float end = words + ui_internal_text_width(ui, label, size) + size * 0.6f;
    if (end < at.x + at.w) ui_internal_box(ui, (UiRect){ end, cy, at.x + at.w - end, SDL_max(1.0f, s) }, faded(ui->style.panel_edge, 0.6f));
    return open;
}

/* ---- Card buttons ---------------------------------------------------------------------- */

/* The most lines of a card's words; more end the last with "..." at a word. */
enum { CARD_LINES = 4 };

/* The last line of a card's words that go on beyond it: its words up to the
 * last space that leaves room for "...", then "...". */
static void card_last_line(Ui *ui, const char *text, int length, Vec2 pos, float size, float width)
{
    char line[160];
    int keep = SDL_min(length, (int)sizeof line - 4);
    for (;;) {
        SDL_memcpy(line, text, (size_t)keep);
        SDL_memcpy(line + keep, "...", 4);   /* with its '\0' */
        if (ui_internal_text_width(ui, line, size) <= width || keep <= 1) break;
        int space = keep - 1;
        while (space > 0 && text[space] != ' ') space--;
        keep = space > 0 ? space : keep - 1;   /* back to the word before; a single long word loses letters */
    }
    ui_internal_text(ui, line, pos, size, FONT_ALIGN_LEFT, ui->style.dim, 0.0f);
}

bool ui_card_button(Ui *ui, const char *title, const char *sub, const char *badge, bool selected)
{
    ui_internal_count(ui);
    const float s = ui_internal_scale(ui), size = ui->style.text_body * s, small = ui->style.text_small * s;
    const float pad = 9.0f * s, stripe = 4.0f * s, step = small * 1.6f;
    const float inner = ui_internal_width(ui) - 2.0f * pad - stripe;
    SdfSpan lines[CARD_LINES];
    const bool has_sub = sub != NULL && sub[0] != '\0' && inner > 0.0f;
    const int count = has_sub ? ui_internal_wrap(ui, sub, small, inner, lines, CARD_LINES) : 0;
    const bool cut = has_sub && ui_internal_wrap_count(ui, sub, small, inner) > CARD_LINES;
    const UiRect at = ui_internal_place(ui, 2.0f * pad + size * 1.3f + step * (float)count);
    if (at.w <= 0.0f) return false;
    const UiTouch t = ui_internal_touch(ui, ui_id(ui, title), at);
    if (cut) ui_tip(ui, sub);   /* the words that did not fit, whole, when the pointer rests on the card */
    ui_internal_back(ui, at, &t);
    if (ui->r == NULL) return t.clicked;
    const bool lit = selected || t.hot || t.focus;
    ui_internal_box(ui, (UiRect){ at.x, at.y, stripe, at.h }, lit ? ui->style.accent : faded(ui->style.panel_edge, 0.7f));
    if (selected) ui_internal_frame(ui, at, SDL_max(1.0f, 1.5f * s), faded(ui->style.accent, 0.8f));
    const float x = at.x + stripe + pad;
    float right = at.x + at.w - pad;
    if (badge != NULL && badge[0] != '\0') {
        ui_internal_text(ui, badge, vec2(right, at.y + pad + (size - small) * 0.5f), small, FONT_ALIGN_RIGHT, ui->style.accent, at.w * 0.3f);
        right -= ui_internal_text_width(ui, badge, small) + pad;
    }
    ui_internal_text(ui, title, vec2(x, at.y + pad), size, FONT_ALIGN_LEFT, selected ? ui->style.value : ui->style.text, right - x);
    for (int i = 0; i < count; i++) {
        const Vec2 pos = vec2(x, at.y + pad + size * 1.3f + step * (float)i + (step - small) * 0.5f);
        if (cut && i == count - 1) card_last_line(ui, sub + lines[i].start, lines[i].length, pos, small, inner);
        else ui_internal_span(ui, sub + lines[i].start, lines[i].length, pos, small, FONT_ALIGN_LEFT, ui->style.dim);
    }
    return t.clicked;
}

/* ---- The coach card ---------------------------------------------------------------------- */

UiCoachWords ui_coach_words_default(void)
{
    return (UiCoachWords){ .step = "STEP %d OF %d", .back = "BACK", .next = "NEXT", .skip = "SKIP THIS STEP",
                           .finish = "FINISH", .close = "END TOUR", .task = "YOUR TURN:", .done = "DONE:" };
}

/* Where the card's top-left corner goes: beside the lit-up piece if there
 * is one (right, left, below, above: the first that fits), else at the
 * bottom middle; inside the picture. */
static Vec2 coach_corner(const Ui *ui, float w, float h, float gap)
{
    const float s = ui_internal_scale(ui);
    const float right = (float)GAME_WIDTH - EDGE, bottom = (float)GAME_HEIGHT - EDGE;
    Vec2 at = vec2(((float)GAME_WIDTH - w) * 0.5f, bottom - h - 70.0f * s);
    const UiRect b = ui->spot_box;
    if (b.w > 0.0f) {
        const float mid_y = b.y + b.h * 0.5f - h * 0.5f, mid_x = b.x + b.w * 0.5f - w * 0.5f;
        if (b.x + b.w + gap + w <= right) at = vec2(b.x + b.w + gap, mid_y);
        else if (b.x - gap - w >= EDGE) at = vec2(b.x - gap - w, mid_y);
        else if (b.y + b.h + gap + h <= bottom) at = vec2(mid_x, b.y + b.h + gap);
        else at = vec2(mid_x, b.y - gap - h);
    }
    at.x = SDL_clamp(at.x, EDGE, SDL_max(EDGE, right - w));
    at.y = SDL_clamp(at.y, EDGE, SDL_max(EDGE, bottom - h));
    return at;
}

/* How far apart two boxes are (0: they touch or overlap). */
static float box_gap(UiRect a, UiRect b)
{
    const float dx = SDL_max(0.0f, SDL_max(a.x - (b.x + b.w), b.x - (a.x + a.w)));
    const float dy = SDL_max(0.0f, SDL_max(a.y - (b.y + b.h), b.y - (a.y + a.h)));
    return SDL_sqrtf(dx * dx + dy * dy);
}

/* The card's corner for the step 'key'. Beside a piece: coach_corner, anew
 * each pass. Beside a FREE target (ui_spotlight_at), which may move every
 * frame: where the card stood last tick, as long as the target is still
 * clear of it (nearly the whole gap) and within reach; else placed anew.
 * So a target that comes at the card pushes it along, and one that
 * wanders off is let go a long way before the card follows. Only a tick's
 * pass remembers the place; a frame's pass reads it. */
static Vec2 coach_place(Ui *ui, Uint32 key, float w, float h, float gap)
{
    Vec2 at = coach_corner(ui, w, h, gap);
    const bool free_target = ui->spot_free && ui->spot_box.w > 0.0f;
    if (free_target && ui->coach_held == key) {
        const float away = box_gap((UiRect){ ui->coach_x, ui->coach_y, w, h }, ui->spot_box);
        if (away >= gap * 0.95f && away <= SDL_max(COACH_REACH, gap * 2.0f)) at = vec2(ui->coach_x, ui->coach_y);
    }
    if (ui->acting) {
        ui->coach_held = free_target ? key : 0u;
        ui->coach_x = at.x;
        ui->coach_y = at.y;
    }
    return at;
}

/* The style faded by 'a' (every colour's alpha), the panel nearly opaque. */
static UiStyle coach_style(const UiStyle *st, float a)
{
    UiStyle f = *st;
    Color *const colors[] = { &f.text, &f.dim, &f.heading, &f.value, &f.accent, &f.warn, &f.panel, &f.panel_edge,
                              &f.focus, &f.bar_fill, &f.bar_back };
    for (size_t i = 0; i < sizeof colors / sizeof colors[0]; i++) colors[i]->a *= a;
    f.panel_opacity = SDL_max(st->panel_opacity, 0.95f);
    return f;
}

/* The step counter and a bar of segments, one a step, lit up to this one. */
static void coach_progress(Ui *ui, const UiCoach *c, const UiCoachWords *w)
{
    char text[64];
    snprintf(text, sizeof text, w->step != NULL ? w->step : "%d / %d", c->step, c->steps);
    ui_note(ui, text, UI_ROLE_ACCENT);
    const float s = ui_internal_scale(ui);
    const UiRect bar = ui_internal_place(ui, 4.0f * s);
    if (bar.w <= 0.0f || c->steps <= 0) return;
    const float gap = 4.0f * s, seg = (bar.w - gap * (float)(c->steps - 1)) / (float)c->steps;
    for (int i = 0; i < c->steps; i++) {
        const UiRect at = { bar.x + (seg + gap) * (float)i, bar.y, seg, bar.h };
        ui_internal_box(ui, at, i < c->step ? ui->style.accent : ui->style.bar_back);
    }
}

/* The task: a mark (an empty box; filled when done) and its words, wrapped. */
static void coach_task(Ui *ui, const UiCoach *c, const UiCoachWords *w)
{
    char text[UI_TIP_CHARS];
    snprintf(text, sizeof text, "%s %s", c->done ? w->done : w->task, c->task);
    const float s = ui_internal_scale(ui), size = ui->style.text_body * s, mark = size * 1.1f, step = size * 1.6f;
    enum { TASK_LINES = 8 };
    SdfSpan lines[TASK_LINES];
    const int count = ui_internal_wrap(ui, text, size, ui_internal_width(ui) - mark * 2.0f, lines, TASK_LINES);
    const UiRect at = ui_internal_place(ui, step * (float)SDL_max(count, 1) + 8.0f * s);
    if (at.w <= 0.0f || ui->r == NULL) return;
    ui_internal_round_box(ui, at, 6.0f * s, faded(ui->style.accent, c->done ? 0.22f : 0.1f));
    const UiRect box = { at.x + mark * 0.4f, at.y + (step - mark) * 0.5f + 4.0f * s, mark, mark };
    ui_internal_frame(ui, box, SDL_max(1.0f, 1.5f * s), ui->style.accent);
    if (c->done) ui_internal_box(ui, (UiRect){ box.x + 3.0f * s, box.y + 3.0f * s, mark - 6.0f * s, mark - 6.0f * s }, ui->style.accent);
    for (int i = 0; i < count; i++) {
        const Vec2 pos = vec2(at.x + mark * 1.9f, at.y + 4.0f * s + step * (float)i + (step - size) * 0.5f);
        ui_internal_span(ui, text + lines[i].start, lines[i].length, pos, size, FONT_ALIGN_LEFT,
                         c->done ? ui->style.accent : ui->style.text);
    }
}

/* The card's panel id, the same wherever it stands (under COACH_SALT). */
static Uint32 coach_id(Ui *ui)
{
    const Uint32 kept = ui->salt;
    ui->salt = COACH_SALT;
    const Uint32 id = ui_id(ui, "ui_coach card");
    ui->salt = kept;
    return id;
}

/* BACK and NEXT (NEXT lit when there is nothing left to do), END, the extra. */
static UiCoachAct coach_buttons(Ui *ui, const UiCoach *c, const UiCoachWords *w)
{
    UiCoachAct act = UI_COACH_NONE;
    const bool last = c->step >= c->steps, waiting = c->task != NULL && !c->done;
    const char *next = last ? w->finish : waiting ? w->skip : w->next;
    ui_gap(ui, 4.0f);
    ui_row(ui, c->step > 1 ? 2 : 1);
    if (c->step > 1 && ui_button(ui, w->back)) act = UI_COACH_BACK;
    if (ui_button(ui, next)) act = UI_COACH_NEXT;
    if (!waiting && ui->r != NULL) {   /* NEXT lit: a bar of the accent under it */
        const UiRect b = ui->last_box;
        const float s = ui_internal_scale(ui);
        ui_internal_box(ui, (UiRect){ b.x, b.y + b.h - 3.0f * s, b.w, 3.0f * s }, ui->style.accent);
    }
    ui_row(ui, c->extra != NULL ? 2 : 1);
    if (c->extra != NULL && ui_button(ui, c->extra)) act = UI_COACH_EXTRA;
    if (ui_button(ui, w->close)) act = UI_COACH_CLOSE;
    return act;
}

UiCoachAct ui_coach(Ui *ui, const UiCoach *c)
{
    if (ui->panel.open) ui_panel_end(ui);
    const UiCoachWords fallback = ui_coach_words_default();
    const UiCoachWords *w = c->words != NULL ? c->words : &fallback;
    const float s = ui_internal_scale(ui), width = c->width > 0.0f ? c->width : COACH_WIDTH;
    /* A new step (other words, another number) starts its fade again. */
    const Uint32 key = ui_id(ui, c->title) ^ (ui_id(ui, c->text) * 31u) ^ (Uint32)c->step;
    if (ui->acting) {
        if (key != ui->coach_key) {
            ui->coach_key = key;
            ui->coach_time = 0.0f;
            ui_internal_scroll_reset(ui, coach_id(ui));   /* a new step's words are read from their top */
        } else {
            ui->coach_time += ui->dt;
        }
    }
    float a = SDL_clamp(ui->coach_time / COACH_FADE, 0.0f, 1.0f);
    a = 1.0f - (1.0f - a) * (1.0f - a) * (1.0f - a);   /* eased: quick, then settling */
    if (ui->disabled) a = 1.0f;
    const float h = ui->coach_height > 0.0f ? ui->coach_height : 280.0f * s;
    Vec2 at = coach_place(ui, key, width * s, h, (c->no_arrow ? COACH_GAP : COACH_ARROW_GAP) * s);
    at.y += (1.0f - a) * 18.0f * s;
    if (!c->no_arrow) {   /* for the arrow ui_end draws (and ui_coach_arrow): where the card is, how far faded in */
        ui->coach_box = (UiRect){ at.x, at.y, width * s, h };
        ui->coach_alpha = a;
    }
    const UiStyle kept = ui->style;
    const Uint32 salt = ui->salt;
    ui->style = coach_style(&kept, a);
    ui_set_salt(ui, COACH_SALT);
    /* One id for the card wherever it stands (an untitled panel is known by
     * its point, and a sliding card would take a new slot every tick,
     * pushing other panels' heights out of the table, and its scroll). */
    const Uint32 id = coach_id(ui);
    ui->next_panel_id = id;
    ui_panel_begin_at(ui, at, width, NULL);
    coach_progress(ui, c, w);
    if (c->title != NULL) ui_heading(ui, c->title);
    if (c->text != NULL) ui_paragraph(ui, c->text);
    if (c->task != NULL) coach_task(ui, c, w);
    ui_panel_footer(ui);   /* the buttons stay at the card's foot while long words scroll above them */
    const UiCoachAct act = coach_buttons(ui, c, w);
    ui_panel_end(ui);
    const UiPanelSlot *slot = ui_internal_slot(ui, id);
    if (slot != NULL) ui->coach_height = slot->height;   /* as tall as it was drawn: its room, if its words scroll */
    ui->style = kept;
    ui_set_salt(ui, salt);
    return ui->acting ? act : UI_COACH_NONE;
}
