/* =============================================================================
 * ui/ui_act.c: the interface's ACTING pieces (see ui.h)
 *
 * An acting piece is a reading piece with one more step: after it has its
 * box it asks ui_internal_touch what the person did to it this tick (the
 * pointer on it, the button down on it, a click, a key with the focus on
 * it), changes the value it was handed, and draws itself as that says.
 *
 * In a frame's pass the touch only reports how the piece looks (hot,
 * focus, active as the last tick left them), 'acting' is false and no
 * value is changed: each piece returns false. THE RULE FOR A POINTER
 * (ui.h, "STATE THE DRAW MUST NOT WRITE"): a piece reads '*v' freely and
 * assigns to it in one place only, inside 'if (ui->acting)', and only a
 * value that differs. tests/test_ui_live.c holds every piece to it.
 *
 * A READOUT. When the Ui is not live (ui_set_enabled), the touch reports
 * nothing at all and ui_internal_back draws nothing, so each piece draws
 * what is left: its label, dimmed as a readout's is, and its value. It
 * takes the same row as when live, so a HUD does not jump as it comes
 * alive. (The list is the exception: it shows its chosen row alone.)
 *
 * The pieces draw no words of their own: a label and a number, a filled
 * or empty box, an arrow. What a switch or a choice is called is the
 * caller's text.
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/hash.h"

/* The most segments one ui_choice lays out (their widths are a small array
 * on the stack); more are left out. */
enum { CHOICE_MAX = 16 };

bool ui_button(Ui *ui, const char *label)
{
    ui_internal_count(ui);
    const float size = ui->style.text_body * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, ui_internal_row(ui));
    if (at.w <= 0.0f) return false;
    const UiTouch t = ui_internal_touch(ui, ui_id(ui, label), at);
    ui_internal_back(ui, at, &t);
    /* Not live, a button is only its words, dimmed: nothing to press. */
    ui_internal_text(ui, label, vec2(at.x + at.w * 0.5f, ui_internal_text_y(at, size)), size,
                     FONT_ALIGN_CENTER, ui->disabled ? ui->style.dim : ui->style.text, at.w - size);
    return t.clicked;
}

/* The label of a piece that has a control on its right: on the left, in
 * the row's first 'share' of its width. Dimmed when the Ui is not live,
 * as a readout's label is (ui_value). */
static void draw_label(Ui *ui, UiRect at, const char *label, float share)
{
    const float size = ui->style.text_body * ui_internal_scale(ui);
    ui_internal_text(ui, label, vec2(at.x + size * 0.5f, ui_internal_text_y(at, size)), size, FONT_ALIGN_LEFT,
                     ui->disabled ? ui->style.dim : ui->style.text, at.w * share - size * 0.5f);
}

/* A readout's value: 'text' at the right end of the row, in the value's
 * colour, at most 'share' of the row wide. */
static void draw_readout(Ui *ui, UiRect at, const char *text, float share)
{
    const float size = ui->style.text_body * ui_internal_scale(ui);
    ui_internal_text(ui, text, vec2(at.x + at.w - size * 0.5f, ui_internal_text_y(at, size)), size, FONT_ALIGN_RIGHT,
                     ui->style.value, at.w * share);
}

bool ui_toggle(Ui *ui, const char *label, bool *on)
{
    ui_internal_count(ui);
    const float size = ui->style.text_body * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, ui_internal_row(ui));
    if (at.w <= 0.0f) return false;
    const UiTouch t = ui_internal_touch(ui, ui_id(ui, label), at);
    const bool before = *on;
    if (ui->acting) {
        bool now = before;
        if (t.clicked) now = !now;
        if (t.adjust != 0) now = t.adjust > 0;   /* left: off; right: on */
        if (now != before) *on = now;            /* the one place it is written */
    }
    ui_internal_back(ui, at, &t);
    draw_label(ui, at, label, 0.75f);
    /* The mark: a square at the right, framed; filled when on. Not live,
     * it is a QUIET mark: smaller, a filled square in the value's colour
     * for on, an empty dim one for off. */
    const float side = size * (ui->disabled ? 0.8f : 1.2f), line = SDL_max(ui->style.edge_width, 1.0f) * ui_internal_scale(ui);
    const UiRect box = { at.x + at.w - side - size * 0.5f, at.y + (at.h - side) * 0.5f, side, side };
    if (ui->disabled) {
        if (*on) ui_internal_box(ui, box, ui->style.value);
        else ui_internal_frame(ui, box, line, ui->style.dim);
    } else {
        ui_internal_frame(ui, box, line, *on ? ui->style.accent : ui->style.dim);
        if (*on) {
            const float in = line * 2.5f;
            ui_internal_box(ui, (UiRect){ box.x + in, box.y + in, box.w - 2.0f * in, box.h - 2.0f * in }, ui->style.accent);
        }
    }
    return *on != before;
}

/* A slider's number as words: as many decimals as its step needs. */
static void format_number(char *out, size_t size, float v, float step)
{
    const int decimals = (step >= 1.0f) ? 0 : (step >= 0.1f || step <= 0.0f) ? 1 : 2;
    snprintf(out, size, "%.*f", decimals, (double)v);   /* snprintf never writes past 'size' bytes */
}

/* The slider's own ways to move (its number part did not take the tick):
 * the track dragged, the keys (held: faster the longer), the wheel. */
static float slider_moves(Ui *ui, Uint32 id, const UiTouch *t, UiRect track, float before, float min, float max, float step)
{
    const UiInput *in = &ui->in;
    const float size = ui->style.text_body * ui_internal_scale(ui);
    float now = before;
    /* Only a press ON the track drags: one on the label takes the focus
     * and leaves the number alone (one on the number is its number part's). */
    if (t->pressed) ui->drag = in->pointer_x >= track.x - size && in->pointer_x <= track.x + track.w + size;
    if (t->active && ui->drag) now = min + (max - min) * SDL_clamp((in->pointer_x - track.x) / track.w, 0.0f, 1.0f);
    const double range = (double)max - (double)min, key = step > 0.0f ? (double)step : range / 20.0;
    if (t->adjust != 0) {   /* to the next multiple of the key's step (or of ten or a hundred of them, held) */
        now = (float)ui_number_hop(now, t->adjust, key * ui_hold_multiplier(ui->number.key_time, range, step), min);
    }
    if (step > 0.0f) {
        now += (float)(ui_internal_wheel(ui, id, t->hot) * key);   /* whole notches: a touchpad's parts add up */
    } else if (t->hot && in->wheel != 0.0f) {
        now += in->wheel * (float)key;   /* any value: the wheel's parts count as they come */
        ui->wheel_taken = 1;             /* the slider takes the wheel: its panel does not scroll with it */
    }
    return now;
}

bool ui_slider(Ui *ui, const char *label, float *v, float min, float max, float step)
{
    ui_internal_count(ui);
    const float size = ui->style.text_body * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, ui_internal_row(ui));
    if (at.w <= 0.0f || max <= min) return false;
    const Uint32 id = ui_id(ui, label);
    const UiTouch t = ui_internal_touch(ui, id, at);
    /* The track: the row's middle part, between the label and the number;
     * the number: right of it (scrubbed, typed); its text field, when open,
     * covers the track too, for room. */
    const UiRect track = { at.x + at.w * 0.45f, at.y + at.h * 0.5f - size * 0.15f, at.w * 0.35f, size * 0.3f };
    const float number_x = track.x + track.w + size;
    const UiRect box = { number_x, at.y, at.x + at.w - number_x, at.h };
    const UiRect field = { track.x, at.y + at.h * 0.1f, at.x + at.w - track.x, at.h * 0.8f };
    const float before = *v;
    char number[24];
    format_number(number, sizeof number, before, step);
    if (ui->acting) {
        const UiNumberPart part = { .min = min, .max = max, .step = step, .origin = min, .value = before,
                                    .shown = number, .box = box, .field = field };
        double typed = before;
        const float now = ui_internal_number(ui, id, &t, &part, &typed) ? (float)typed
                                                                        : slider_moves(ui, id, &t, track, before, min, max, step);
        const float fitted = now != before ? (float)ui_number_fit(now, min, max, step) : before;
        if (fitted != before) *v = fitted;   /* the one place it is written */
    }
    ui_internal_back(ui, at, &t);
    draw_label(ui, at, label, ui->disabled ? 0.7f : 0.42f);
    format_number(number, sizeof number, *v, step);
    if (ui->disabled) {   /* a readout: the number alone */
        draw_readout(ui, at, number, 0.28f);
        return false;
    }
    if (ui_internal_number_field(ui, id, field)) return *v != before;   /* typing: the field instead of track and number */
    const float share = SDL_clamp((*v - min) / (max - min), 0.0f, 1.0f);
    ui_internal_box(ui, track, ui->style.bar_back);
    ui_internal_box(ui, (UiRect){ track.x, track.y, track.w * share, track.h }, ui->style.bar_fill);
    const float knob = size * 0.45f;   /* half the knob's width */
    ui_internal_box(ui, (UiRect){ track.x + track.w * share - knob * 0.5f, at.y + at.h * 0.5f - knob, knob, knob * 2.0f },
                    ui->style.accent);
    ui_internal_text(ui, number, vec2(at.x + at.w - size * 0.5f, ui_internal_text_y(at, size)), size, FONT_ALIGN_RIGHT,
                     ui->style.value, at.w * 0.17f);
    return *v != before;
}

/* An arrow head in 'box', pointing left (dir -1) or right (+1). */
static void draw_arrow(Ui *ui, UiRect box, int dir, Color color)
{
    if (ui->r == NULL) return;
    const float cx = box.x + box.w * 0.5f, cy = box.y + box.h * 0.5f, half = box.h * 0.22f;
    const float tip = cx + (float)dir * half, base = cx - (float)dir * half;
    renderer_triangle(ui->r, vec2(tip, cy), vec2(base, cy - half), vec2(base, cy + half), color);
}

/* The stepper's own ways to move (its number part did not take the tick):
 * the arrows (held: repeating, faster the longer), the keys (the same),
 * confirm, the wheel. 'less' and 'more' are the arrows' boxes. */
static double stepper_moves(Ui *ui, Uint32 id, const UiTouch *t, UiRect less, UiRect more, int before, int min, int max)
{
    const UiInput *in = &ui->in;
    const double range = (double)max - (double)min;
    double now = before;
    const bool on = ui->pointer_live;
    const int under = on && ui_internal_inside(less, in->pointer_x, in->pointer_y) ? -1
                    : on && ui_internal_inside(more, in->pointer_x, in->pointer_y) ? 1 : 0;
    float held = 0.0f;
    const int arrow = ui_internal_arrows(ui, id, t, under, &held);
    if (arrow != 0) now = ui_number_hop(now, arrow, ui_hold_multiplier(held, range, 1.0), 0.0);
    if (t->adjust != 0) now = ui_number_hop(now, t->adjust, ui_hold_multiplier(ui->number.key_time, range, 1.0), 0.0);
    if (t->clicked && !t->by_pointer) now += 1.0;   /* confirm: one more */
    now += ui_internal_wheel(ui, id, t->hot);
    return now;
}

bool ui_stepper(Ui *ui, const char *label, int *v, int min, int max)
{
    ui_internal_count(ui);
    const float size = ui->style.text_body * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, ui_internal_row(ui));
    if (at.w <= 0.0f || max < min) return false;
    const Uint32 id = ui_id(ui, label);
    const UiTouch t = ui_internal_touch(ui, id, at);
    /* The right 45% of the row: an arrow, the number, an arrow. Each arrow's box is a square. */
    const UiRect less = { at.x + at.w * 0.55f, at.y, at.h, at.h };
    const UiRect more = { at.x + at.w - at.h, at.y, at.h, at.h };
    const UiRect box = { less.x + less.w, at.y, more.x - less.x - less.w, at.h };   /* the number: scrubbed, typed */
    const UiRect field = { box.x, at.y + at.h * 0.1f, box.w, at.h * 0.8f };
    const int before = *v;
    char number[16];
    snprintf(number, sizeof number, "%d", before);
    if (ui->acting) {
        const UiNumberPart part = { .min = min, .max = max, .step = 1.0, .origin = 0.0, .value = before,
                                    .shown = number, .box = box, .field = field };
        double typed = before;
        const double now = ui_internal_number(ui, id, &t, &part, &typed) ? typed
                                                                         : stepper_moves(ui, id, &t, less, more, before, min, max);
        /* Only when the person moved it: a number out of its range that
         * nobody touched is the caller's to mend, not a piece's to write. */
        const int fitted = now != (double)before ? (int)ui_number_fit(now, min, max, 1.0) : before;
        if (fitted != before) *v = fitted;   /* the one place it is written */
    }
    ui_internal_back(ui, at, &t);
    draw_label(ui, at, label, ui->disabled ? 0.7f : 0.52f);
    snprintf(number, sizeof number, "%d", *v);
    if (ui->disabled) {   /* a readout: the number alone, no arrows */
        draw_readout(ui, at, number, 0.28f);
        return false;
    }
    draw_arrow(ui, less, -1, *v > min ? ui->style.accent : ui->style.dim);
    draw_arrow(ui, more, 1, *v < max ? ui->style.accent : ui->style.dim);
    if (!ui_internal_number_field(ui, id, field)) {
        ui_internal_text(ui, number, vec2(box.x + box.w * 0.5f, ui_internal_text_y(at, size)), size, FONT_ALIGN_CENTER,
                         ui->style.value, box.w);
    }
    return *v != before;
}

bool ui_list(Ui *ui, const char *const *items, int count, int *selected)
{
    const float s = ui_internal_scale(ui), size = ui->style.text_body * s;
    const Uint32 salt = ui->salt;   /* put back at the end: each row gets a salt of its own meanwhile */
    const int before = *selected;
    if (ui->disabled) {   /* a readout: the chosen row alone, as words */
        ui_internal_count(ui);
        if (before < 0 || before >= count) return false;
        const UiRect at = ui_internal_place(ui, ui_internal_line(ui, ui->style.text_body));
        if (at.w > 0.0f) {
            ui_internal_text(ui, items[before], vec2(at.x + size * 0.8f, ui_internal_text_y(at, size)), size, FONT_ALIGN_LEFT,
                             ui->style.value, at.w - size * 0.8f);
        }
        return false;
    }
    for (int i = 0; i < count; i++) {
        ui_internal_count(ui);
        const UiRect at = ui_internal_place(ui, ui_internal_line(ui, ui->style.text_body));
        if (at.w <= 0.0f) break;
        /* The row's number is mixed into its id, so two rows with the same
         * words, or a row with the words of a button, are still apart. */
        ui->salt = hash_mix_u32(salt ^ ((Uint32)i + 1u) * 0x9E3779B1u);
        const UiTouch t = ui_internal_touch(ui, ui_id(ui, items[i]), at);
        if (ui->acting && t.clicked && *selected != i) *selected = i;
        const bool chosen = *selected == i;
        if (t.hot || t.focus || t.active) ui_internal_back(ui, at, &t);
        if (chosen) ui_internal_box(ui, (UiRect){ at.x, at.y, 4.0f * s, at.h }, ui->style.accent);
        ui_internal_text(ui, items[i], vec2(at.x + size * 0.8f, ui_internal_text_y(at, size)), size, FONT_ALIGN_LEFT,
                         chosen ? ui->style.value : ui->style.text, at.w - size * 0.8f);
    }
    ui->salt = salt;
    return *selected != before;
}

/* ---- One of a few, on one row -------------------------------------------------- */

/* A choice's row, laid out: where the segments are. */
typedef struct Choice {
    UiRect area;                 /* the part of the row the segments share */
    float  start[CHOICE_MAX];    /* each segment's left edge */
    float  width[CHOICE_MAX];    /* and its width */
    float  words;                /* the capitals' height every item is drawn at */
    int    count;
} Choice;

/* Lays the segments out in 'at', right of the label: each as wide as its
 * words ask for, all stretched or squeezed by ONE share so they fill the
 * row exactly; squeezed, the words shrink by that same share, so every
 * item stays the same size as its neighbours. */
static void choice_layout(const Ui *ui, UiRect at, const char *label, const char *const *items, int count, Choice *c)
{
    const float size = ui->style.text_body * ui_internal_scale(ui);
    const bool named = label != NULL && label[0] != '\0';
    /* The label takes what its words need, at most two fifths of the row. */
    const float label_width = named ? SDL_min(ui_internal_text_width(ui, label, size) + size * 1.5f, at.w * 0.4f) : 0.0f;
    c->area = (UiRect){ at.x + label_width, at.y, at.w - label_width, at.h };
    c->count = SDL_min(count, CHOICE_MAX);
    float total = 0.0f;
    for (int i = 0; i < c->count; i++) {
        c->width[i] = ui_internal_text_width(ui, items[i] != NULL ? items[i] : "", size) + size * 1.2f;
        total += c->width[i];
    }
    const float share = c->area.w / SDL_max(total, 1.0f);
    float x = c->area.x;
    for (int i = 0; i < c->count; i++) {
        c->width[i] *= share;
        c->start[i] = x;
        x += c->width[i];
    }
    c->words = size * SDL_min(share, 1.0f);
}

/* The segment the picture's 'x' is in, or -1. */
static int choice_under(const Choice *c, float x)
{
    for (int i = 0; i < c->count; i++) {
        if (x >= c->start[i] && x < c->start[i] + c->width[i]) return i;
    }
    return -1;
}

bool ui_choice(Ui *ui, const char *label, const char *const *items, int count, int *selected)
{
    ui_internal_count(ui);
    const UiRect at = ui_internal_place(ui, ui_internal_row(ui));
    if (at.w <= 0.0f || items == NULL || count <= 0) return false;
    const UiTouch t = ui_internal_touch(ui, ui_id(ui, label), at);
    Choice c;
    choice_layout(ui, at, label, items, count, &c);
    /* Where the pointer is: this tick's in a tick's pass, the last tick's
     * in a frame's (the Ui remembers it for exactly this). */
    const int under = choice_under(&c, ui->acting ? ui->in.pointer_x : ui->last_x);
    const int before = *selected;
    if (ui->acting) {
        int now = before;
        if (t.adjust != 0) now = SDL_clamp(before + t.adjust, 0, c.count - 1);   /* left / right: stops at the ends */
        if (t.clicked && t.by_pointer) now = under >= 0 ? under : before;        /* a click: the segment under it */
        else if (t.clicked) now = (SDL_clamp(before, -1, c.count - 1) + 1) % c.count;   /* confirm: the next, round again */
        if (now != before) *selected = now;   /* the one place it is written */
    }
    const int chosen = *selected;
    const float scale = ui_internal_scale(ui);
    if (ui->disabled) {   /* a readout: the label and the chosen item's words alone */
        draw_label(ui, at, label, 0.4f);
        if (chosen >= 0 && chosen < c.count) draw_readout(ui, at, items[chosen], c.area.w / at.w - 0.05f);
        return false;
    }
    /* The row's own background and focus frame, as every acting piece
     * has; then each segment: the chosen one bright over a bar of the accent. */
    const UiTouch row = { .focus = t.focus };
    ui_internal_back(ui, at, &row);
    draw_label(ui, at, label, 0.4f);
    for (int i = 0; i < c.count; i++) {
        const UiRect seg = { c.start[i], at.y, c.width[i], at.h };
        if (i == chosen) {
            ui_internal_box(ui, seg, color_scale(ui->style.bar_back, t.active ? 2.2f : 1.6f));
            ui_internal_box(ui, (UiRect){ seg.x, seg.y + seg.h - 3.0f * scale, seg.w, 3.0f * scale }, ui->style.accent);
        } else if (t.hot && i == under) {
            ui_internal_box(ui, seg, ui->style.bar_back);
        }
        ui_internal_text(ui, items[i], vec2(seg.x + seg.w * 0.5f, ui_internal_text_y(seg, c.words)), c.words,
                         FONT_ALIGN_CENTER, i == chosen ? ui->style.value : ui->style.dim, 0.0f);
    }
    return *selected != before;
}
