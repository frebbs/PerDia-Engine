/* =============================================================================
 * ui/ui_number.c: a number SCRUBBED, TYPED and HELD (see ui_number.h)
 *
 * Two halves. The PURE one (the scrub's mapping, a value fitted to its
 * range and step, a text read as a number, a held key's hop, the keys typed
 * turned into text) takes no Ui and is what the tests hold to known
 * answers. The other is the number part of a slider and a stepper
 * (ui_internal_number, ui_internal_arrows, ui_internal_wheel), called from
 * ui/ui_act.c with the piece's touch, and the pass's start and end
 * (ui_internal_number_begin / _end, from ui/ui.c).
 *
 * THE STATE lives in Ui.number (UiNumberState): one number at a time is
 * pressed, scrubbed or typed into, known by its id. Like every acting
 * piece's state it is written in a tick's pass only; a frame's pass reads
 * it to draw the open field.
 *
 * THE SCRUB'S CARRY. The value is put on its step every tick, so a slow
 * pointer's change, smaller than a step, would be lost each tick and the
 * value would never move. What is left over (the change the step threw
 * away) is kept in 'extra' and added next tick: ten ticks of a tenth of a
 * step make one step. At an end of the range the carry is dropped, so a
 * pointer that turns back moves the value at once.
 *
 * THE POINTER'S SHAPE is the one global thing: SDL's cursor belongs to the
 * process. Each Ui asks for a shape in its tick's pass, and changes the
 * system's only when its own wish changes (ui_number.h, ui_cursor).
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <SDL3/SDL.h>

/* The state is part of a Ui, which a world may compare or hash byte for
 * byte: its fields are all four bytes wide (or chars and bools by fours),
 * so the compiler puts no padding between them. */
_Static_assert(sizeof(UiNumberState) == 21 * 4 + UI_EDIT_CHARS + 8, "UiNumberState has no stray bytes");

/* ---- The pure half ------------------------------------------------------------ */

/* True for a number that is neither infinite nor NaN: x - x is 0 for
 * those alone (inf - inf and NaN - NaN are NaN, which equals nothing). */
static bool finite(double x)
{
    return x - x == 0.0;
}

double ui_scrub_delta(float dx, float dt, double range, bool fine, bool coarse)
{
    if (dx == 0.0f || !(range > 0.0) || !finite(range) || !finite((double)dx)) return 0.0;
    const double per_unit = range / (double)UI_SCRUB_FULL;   /* value units for one unit of the picture */
    double gain = 1.0;
    if (fine) {
        gain = UI_SCRUB_FINE;   /* fine is never accelerated: it is for the last few steps */
    } else {
        if (dt > 0.0f) {
            const double speed = SDL_fabs((double)dx) / (double)dt;   /* units a second */
            const double share = SDL_clamp((speed - UI_SCRUB_SLOW) / (UI_SCRUB_FAST - UI_SCRUB_SLOW), 0.0, 1.0);
            gain = 1.0 + ((double)UI_SCRUB_GAIN - 1.0) * share;
        }
        if (coarse) gain *= UI_SCRUB_COARSE;
    }
    return (double)dx * per_unit * gain;
}

double ui_number_fit(double v, double min, double max, double step)
{
    if (!finite(v)) return min;
    if (!(max >= min)) return min;
    if (step > 0.0 && finite(step)) {
        /* The multiple of the step nearest to v, counted from min, and never
         * past the last multiple inside the range. The small allowance in
         * 'last' keeps a max that IS a multiple (1.0 with a step of 0.05,
         * which is 0.0500000007 as a float) from losing its last step to
         * rounding. */
        const double last = SDL_floor((max - min) / step + 1e-4);
        const double k = SDL_clamp(SDL_round((v - min) / step), 0.0, last);
        v = min + k * step;
    }
    return SDL_clamp(v, min, max);
}

bool ui_number_parse(const char *text, double *out)
{
    if (text == NULL) return false;
    bool digit = false;
    for (const char *c = text; *c != '\0'; c++) {
        if (*c >= '0' && *c <= '9') digit = true;
        else if (SDL_strchr(".-+eE", *c) == NULL) return false;   /* (SDL_strchr finds '\0' too: it never gets one here) */
    }
    if (!digit) return false;
    char *end = NULL;   /* where the reading stopped: the whole text, or it is not one number */
    const double v = SDL_strtod(text, &end);
    if (end == text || end == NULL || *end != '\0' || !finite(v)) return false;
    *out = v;
    return true;
}

double ui_hold_multiplier(float held, double range, double step)
{
    double m = held >= UI_HOLD_HUNDREDS ? 100.0 : held >= UI_HOLD_TENS ? 10.0 : 1.0;
    const double unit = step > 0.0 ? step : range / 20.0;
    while (m > 1.0 && m * unit * UI_HOLD_ROOM > range) m /= 10.0;
    return m;
}

double ui_number_hop(double v, int dir, double unit, double origin)
{
    if (dir == 0 || !(unit > 0.0) || !finite(v)) return v;
    /* v counted in units from the origin. The allowance (a thousandth of a
     * unit) takes a float that is a hair below a multiple as on it. */
    const double k = (v - origin) / unit;
    const double next = dir > 0 ? SDL_floor(k + 1e-3) + 1.0 : SDL_ceil(k - 1e-3) - 1.0;
    return origin + next * unit;
}

/* The character a key types into a number's field (0: none). Read by the
 * key's PLACE (its scancode), not by the layout's letter, so the digit row
 * types digits on any keyboard, with or without Shift. */
static char typed_char(int key)
{
    if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_9) return (char)('1' + (key - SDL_SCANCODE_1));
    if (key >= SDL_SCANCODE_KP_1 && key <= SDL_SCANCODE_KP_9) return (char)('1' + (key - SDL_SCANCODE_KP_1));
    switch (key) {
    case SDL_SCANCODE_0: case SDL_SCANCODE_KP_0: return '0';
    case SDL_SCANCODE_PERIOD: case SDL_SCANCODE_KP_PERIOD: case SDL_SCANCODE_COMMA: return '.';
    case SDL_SCANCODE_MINUS: case SDL_SCANCODE_KP_MINUS: return '-';
    case SDL_SCANCODE_EQUALS: case SDL_SCANCODE_KP_PLUS: return '+';   /* '=' is '+' with Shift on many keyboards */
    case SDL_SCANCODE_E: return 'e';
    case SDL_SCANCODE_BACKSPACE: return '\b';
    default: return 0;
    }
}

void ui_input_type(struct UiInput *out, const Uint16 *keys, int count)
{
    int n = 0;
    out->edit = false;
    for (int i = 0; i < count && keys != NULL; i++) {
        const int key = (int)(keys[i] & ~UI_TYPED_REPEAT);
        const bool repeat = (keys[i] & UI_TYPED_REPEAT) != 0u;
        if ((key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER) && !repeat) out->edit = true;
        const char c = typed_char(key);
        if (c != 0 && n < UI_TYPED_CHARS - 1) out->text[n++] = c;
    }
    out->text[n] = '\0';
}

/* ---- The pointer's shape ------------------------------------------------------- */

UiCursor ui_cursor(const struct Ui *ui)
{
    return (UiCursor)ui->number.cursor;
}

/* Sets the system's pointer to 'kind'. Only with SDL's video up (a test
 * without a window: nothing). The cursor made last is kept until the next
 * change and then destroyed; whatever is left at SDL_Quit is SDL's to free
 * (and SDL_DestroyCursor only frees a cursor it still knows of). */
static void apply_cursor(UiCursor kind)
{
    static SDL_Cursor *made = NULL;   /* the one cursor this file made and has not destroyed */
    if (!SDL_WasInit(SDL_INIT_VIDEO)) return;
    SDL_Cursor *now = NULL;
    if (kind == UI_CURSOR_SCRUB) now = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
    else if (kind == UI_CURSOR_TEXT) now = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    SDL_Cursor *const def = SDL_GetDefaultCursor();
    if (now != NULL || def != NULL) (void)SDL_SetCursor(now != NULL ? now : def);
    if (made != NULL) SDL_DestroyCursor(made);
    made = now;
}

/* ---- The pass's start and end -------------------------------------------------- */

/* Closes whatever a number was doing (the field without keeping its text). */
static void number_close(UiNumberState *n)
{
    n->mode = UI_NUMBER_IDLE;
    n->id = 0u;
    n->edit_len = 0;
    SDL_zero(n->edit);
    n->edit_fresh = n->edit_bad = false;
}

void ui_internal_number_begin(Ui *ui)
{
    UiNumberState *n = &ui->number;
    n->cursor_next = UI_CURSOR_ARROW;
    n->edit_seen = false;
    n->confirm = n->cancel = false;
    n->keys_taken = n->mode == UI_NUMBER_EDIT;
    if (!n->keys_taken) return;
    /* A field is open: Enter and Esc are its own, and no direction, page or
     * confirm reaches another piece (nor ui_take_back a screen). Backspace
     * may be the host's BACK as well as a typed '\b': then it is the '\b'. */
    UiInput *in = &ui->in;
    const bool erase = SDL_strchr(in->text, '\b') != NULL;
    n->confirm = in->confirm || in->edit;
    n->cancel = in->back && !erase;
    in->confirm = in->back = in->edit = false;
    in->nav_x = in->nav_y = in->adjust = in->tab = 0;
    ui->fire_tab = 0;
}

void ui_internal_number_end(Ui *ui)
{
    UiNumberState *n = &ui->number;
    /* Not live, or the piece typed into was not called (its panel shut):
     * the field closes and the value stays. A press that ended away from
     * its piece (or whose piece went) ends too. */
    if (ui->disabled || (n->mode == UI_NUMBER_EDIT && !n->edit_seen)) number_close(n);
    if ((n->mode == UI_NUMBER_PRESSED || n->mode == UI_NUMBER_SCRUB) && !ui->in.held) number_close(n);
    if (!ui->in.held) n->hold_id = 0u;
    if (n->mode == UI_NUMBER_EDIT) n->keys_taken = true;
    if (ui->disabled) n->cursor_next = UI_CURSOR_ARROW;
    n->cursor = n->cursor_next;
    if (n->cursor != n->cursor_shown) {
        apply_cursor((UiCursor)n->cursor);
        n->cursor_shown = n->cursor;
    }
}

/* ---- The number part of a piece ------------------------------------------------- */

static void number_open(Ui *ui, Uint32 id, const UiNumberPart *p)
{
    UiNumberState *n = &ui->number;
    number_close(n);
    n->mode = UI_NUMBER_EDIT;
    n->id = id;
    n->click_id = 0u;
    SDL_strlcpy(n->edit, p->shown != NULL ? p->shown : "", sizeof n->edit);   /* (cut to the field, '\0' always written) */
    n->edit_len = (int)SDL_strlen(n->edit);
    n->edit_fresh = true;
    n->edit_seen = n->keys_taken = true;
}

/* One character typed into the open field: '\b' takes one back; the rest
 * of a number's characters are added; anything else is left out. The
 * first key on a fresh field replaces the whole of it. */
static void number_key(UiNumberState *n, char c)
{
    const bool erase = c == '\b';
    if (!erase && !((c >= '0' && c <= '9') || SDL_strchr(".-+eE", c) != NULL)) return;
    if (n->edit_fresh) n->edit_len = 0;
    else if (erase && n->edit_len > 0) n->edit_len--;
    if (!erase && n->edit_len < UI_EDIT_CHARS - 1) n->edit[n->edit_len++] = c;
    n->edit[n->edit_len] = '\0';
    n->edit_fresh = n->edit_bad = false;
}

/* The open field's tick: the keys typed, then Enter, Esc or a press
 * elsewhere. Always true: the field has this tick's pointer and keys. */
static bool number_typing(Ui *ui, bool over_field, const UiNumberPart *p, double *out)
{
    UiNumberState *n = &ui->number;
    n->edit_seen = true;
    n->cursor_next = over_field ? UI_CURSOR_TEXT : UI_CURSOR_ARROW;
    for (const char *c = ui->in.text; *c != '\0' && c < ui->in.text + UI_TYPED_CHARS; c++) number_key(n, *c);
    if (n->cancel) {
        number_close(n);
        return true;
    }
    const bool elsewhere = ui->in.pressed && !over_field;
    if (!n->confirm && !elsewhere) return true;
    double typed = 0.0;
    if (n->edit_fresh) {
        number_close(n);   /* nothing typed: the value as it was (its printed form may be rounded) */
    } else if (ui_number_parse(n->edit, &typed)) {
        *out = ui_number_fit(typed, p->min, p->max, p->step);
        number_close(n);
    } else if (elsewhere) {
        number_close(n);   /* a press elsewhere leaves a text that is no number: the value stays */
    } else {
        n->edit_bad = true;   /* Enter on no number: the field stays, in the warning colour */
    }
    return true;
}

/* A press on the number: the second of a double click opens the field;
 * otherwise the press waits to see whether it becomes a scrub. */
static bool number_press(Ui *ui, Uint32 id, const UiNumberPart *p)
{
    UiNumberState *n = &ui->number;
    const UiInput *in = &ui->in;
    const bool twice = n->click_id == id && ui->time - n->click_time <= UI_DOUBLE_CLICK_TIME &&
                       SDL_fabsf(in->pointer_x - n->click_x) <= UI_DOUBLE_CLICK_REACH &&
                       SDL_fabsf(in->pointer_y - n->click_y) <= UI_DOUBLE_CLICK_REACH;
    if (twice) {
        number_open(ui, id, p);
        return true;
    }
    if (!in->held) {   /* down and up within one tick: a click already */
        n->click_id = id;
        n->click_time = ui->time;
        n->click_x = in->pointer_x;
        n->click_y = in->pointer_y;
        return false;
    }
    n->mode = UI_NUMBER_PRESSED;
    n->id = id;
    n->press_x = in->pointer_x;
    n->extra = 0.0f;
    return false;
}

/* The button let go after a press on the number: a scrub ends (and is no
 * click); a press that never moved is a click, remembered for a double one. */
static bool number_let_go(Ui *ui, Uint32 id)
{
    UiNumberState *n = &ui->number;
    const bool scrubbed = n->mode == UI_NUMBER_SCRUB;
    n->click_id = scrubbed ? 0u : id;
    n->click_time = ui->time;
    n->click_x = ui->in.pointer_x;
    n->click_y = ui->in.pointer_y;
    number_close(n);
    return scrubbed;
}

/* The button held after a press on the number: once the pointer has moved
 * UI_SCRUB_SLOP sideways it scrubs (THE SCRUB'S CARRY above). */
static bool number_scrub(Ui *ui, const UiNumberPart *p, double *out)
{
    UiNumberState *n = &ui->number;
    const UiInput *in = &ui->in;
    const float x = in->pointer_x;
    if (n->mode == UI_NUMBER_PRESSED) {
        const float moved = x - n->press_x;
        if (SDL_fabsf(moved) < UI_SCRUB_SLOP) return false;
        n->mode = UI_NUMBER_SCRUB;
        n->prev_x = n->press_x + (moved > 0.0f ? UI_SCRUB_SLOP : -UI_SCRUB_SLOP);   /* the slop itself moves nothing */
        n->click_id = 0u;
    }
    n->cursor_next = UI_CURSOR_SCRUB;
    const float dx = x - n->prev_x;
    n->prev_x = x;
    const double target = p->value + (double)n->extra + ui_scrub_delta(dx, ui->dt, p->max - p->min, in->fine, in->coarse);
    const double fitted = ui_number_fit(target, p->min, p->max, p->step);
    n->extra = (target <= p->min || target >= p->max) ? 0.0f : (float)(target - fitted);
    *out = fitted;
    return true;
}

bool ui_internal_number(Ui *ui, Uint32 id, const UiTouch *t, const UiNumberPart *p, double *out)
{
    UiNumberState *n = &ui->number;
    *out = p->value;
    if (!ui->acting || ui->disabled) return false;
    const UiInput *in = &ui->in;
    if (n->mode == UI_NUMBER_EDIT) {
        /* One field at a time: while it is open, no other number arms a
         * scrub or opens (a press elsewhere is the open field's to see). */
        if (n->id != id) return false;
        return number_typing(ui, ui->pointer_live && ui_internal_inside(p->field, in->pointer_x, in->pointer_y), p, out);
    }
    const bool over = t->hot && ui_internal_inside(p->box, in->pointer_x, in->pointer_y);
    if (over) n->cursor_next = UI_CURSOR_SCRUB;
    if (t->focus && in->edit) {   /* Enter (the keyboard's) with the focus here */
        number_open(ui, id, p);
        return true;
    }
    if (t->pressed && over) return number_press(ui, id, p);
    if (n->id != id || (n->mode != UI_NUMBER_PRESSED && n->mode != UI_NUMBER_SCRUB)) return false;
    if (!in->held) return number_let_go(ui, id);
    return number_scrub(ui, p, out);
}

bool ui_internal_number_field(Ui *ui, Uint32 id, UiRect field)
{
    const UiNumberState *n = &ui->number;
    if (n->mode != UI_NUMBER_EDIT || n->id != id || ui->disabled) return false;
    if (ui->r == NULL) return true;
    const float s = ui_internal_scale(ui), size = ui->style.text_body * s;
    const float line = SDL_max(ui->style.edge_width, 1.0f) * s, pad = size * 0.4f;
    Color back = ui->style.panel;
    back.a = 1.0f;   /* solid: the track and the number under it do not show through */
    ui_internal_box(ui, field, back);
    ui_internal_frame(ui, field, line, n->edit_bad ? ui->style.warn : ui->style.accent);
    const float room = field.w - 2.0f * pad;
    const float wide = SDL_min(ui_internal_text_width(ui, n->edit, size), room);
    const float top = field.y + field.h * 0.2f, tall = field.h * 0.6f;
    if (n->edit_fresh && n->edit_len > 0) {   /* all of it chosen: a band of the accent behind it */
        Color band = ui->style.accent;
        band.a *= 0.35f;
        ui_internal_box(ui, (UiRect){ field.x + pad - 2.0f * s, top, wide + 4.0f * s, tall }, band);
    }
    ui_internal_text(ui, n->edit, vec2(field.x + pad, ui_internal_text_y(field, size)), size, FONT_ALIGN_LEFT,
                     n->edit_bad ? ui->style.warn : ui->style.value, room);
    /* The caret after the text: blinking, or still with reduce_flashing. */
    const bool shown = ui->reduce_flashing || SDL_fmodf(ui->time, 1.0f) < 0.6f;
    if (!n->edit_fresh && shown) ui_internal_box(ui, (UiRect){ field.x + pad + wide + 2.0f * s, top, line * 1.5f, tall }, ui->style.value);
    return true;
}

/* ---- Held arrows, held keys, the wheel ----------------------------------------- */

int ui_internal_arrows(Ui *ui, Uint32 id, const UiTouch *t, int under, float *held)
{
    UiNumberState *n = &ui->number;
    *held = 0.0f;
    if (!ui->acting || ui->disabled) return 0;
    if (t->pressed) {
        n->hold_id = under != 0 ? id : 0u;
        n->hold_dir = under;
        n->hold_time = 0.0f;
        n->hold_timer = UI_REPEAT_DELAY;
        n->repeats = 0;
        if (!t->clicked) return 0;
        n->hold_id = 0u;   /* down and up within one tick: one step */
        return under;
    }
    if (n->hold_id != id) return 0;
    if (!t->active) {
        /* Let go: a click on the arrow it went down on steps once, unless
         * it has been repeating (those repeats were the steps). */
        const int dir = (t->clicked && n->repeats == 0 && under == n->hold_dir) ? n->hold_dir : 0;
        n->hold_id = 0u;
        return dir;
    }
    n->hold_time += ui->dt;
    if (under != n->hold_dir) return 0;   /* moved off its arrow: the repeats wait */
    n->hold_timer -= ui->dt;
    if (n->hold_timer > 0.0f) return 0;
    n->hold_timer += UI_REPEAT_INTERVAL;
    n->repeats++;
    *held = n->hold_time;
    return n->hold_dir;
}

int ui_internal_wheel(Ui *ui, Uint32 id, bool hot)
{
    UiNumberState *n = &ui->number;
    if (!ui->acting || !hot || ui->in.wheel == 0.0f) return 0;
    if (n->wheel_id != id) {   /* a new number under the wheel: no carry from the last one */
        n->wheel_id = id;
        n->wheel = 0.0f;
    }
    ui->wheel_taken = 1;   /* the number takes the wheel: its panel does not scroll with it */
    n->wheel += ui->in.wheel;
    const float whole = SDL_truncf(n->wheel);   /* a mouse's notches pass whole; a touchpad's parts add up */
    n->wheel -= whole;
    return (int)whole;
}
