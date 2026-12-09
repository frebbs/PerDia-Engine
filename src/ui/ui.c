/* =============================================================================
 * ui/ui.c: the interface's passes, and its pointer, keys and focus (see ui.h)
 *
 * Three jobs:
 *   THE PASS. ui_begin takes in the tick's input (if there is one) and
 *     clears what belongs to one pass; ui_end settles what could only be
 *     known once every piece had been called (the focus wrapping round,
 *     whether the pointer was over a panel).
 *   THE INPUT. The pointer's parking (the keys keep the last word: ui.h),
 *     and a held direction turned into a first push and repeats.
 *   THE TOUCH. ui_internal_touch is called by every acting piece, in
 *     order, and is the only place hot, active and focus change.
 *
 * HOW THE FOCUS MOVES with no list of pieces kept: the pieces are called in
 * order, so "the next one" is simply the next call. DOWN on the piece in
 * focus sets a flag, and the next acting piece called takes the focus; if
 * none follows, ui_end gives it to the first of the pass (the wrap). UP
 * gives it to the piece called just before (remembered in prev_id); from
 * the first piece there is none, and ui_end gives it to the last.
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "render/layer.h"   /* which layer the pieces are drawn in */

/* Directions as small numbers, so "the same as last tick" is one compare. */
enum { DIR_NONE, DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT };

void ui_init(Ui *ui, const UiStyle *style)
{
    SDL_zerop(ui);   /* every byte of *ui: 'sizeof *ui', the struct's size, not the pointer's */
    ui->style = style != NULL ? *style : ui_style_holo();
    ui->parked = true;
}

void ui_set_style(Ui *ui, const UiStyle *style)
{
    ui->style = *style;
}

void ui_set_show(Ui *ui, bool show)
{
    ui->show = show;
}

void ui_set_enabled(Ui *ui, bool enabled)
{
    if (ui->disabled == !enabled) return;
    ui->disabled = !enabled;
    /* Either way nothing is pointed at or held now, and the pointer is
     * parked where it is next seen: coming back, it must move before it
     * takes the focus from the piece the keys left it on. */
    ui->hot = ui->active = 0u;
    ui->drag = false;
    ui->wants_pointer = ui->wants_keys = false;
    ui->parked = true;
    ui->park_known = false;
}

bool ui_enabled(const Ui *ui)
{
    return !ui->disabled;
}

void ui_set_access(Ui *ui, bool large, bool reduce_flashing)
{
    ui->large = large;
    ui->reduce_flashing = reduce_flashing;
}

void ui_set_scale(Ui *ui, float scale)
{
    ui->scale = SDL_clamp(scale, 0.5f, 2.0f);
}

float ui_scale(const Ui *ui)
{
    return ui->scale > 0.0f ? ui->scale : 1.0f;   /* kept as 0 by a zeroed Ui: that is 1 */
}

float ui_internal_scale(const Ui *ui)
{
    const float large = (ui->large && ui->style.large_scale > 0.0f) ? ui->style.large_scale : 1.0f;
    return ui_scale(ui) * large;
}

void ui_internal_count(Ui *ui)
{
    ui->pieces++;
}

void ui_internal_spot(Ui *ui, Uint32 id, UiRect at)
{
    if (id != 0u && id == ui->scroll_to_id) ui_internal_reveal(ui, 0u, at);   /* ui_scroll_to */
    if (ui->spot_id == 0u || id != ui->spot_id || ui->spot_box.w > 0.0f) return;   /* the first found keeps it */
    ui_internal_reveal(ui, id, at);         /* a panel that scrolls brings the light into view, once */
    ui->spot_box = ui_internal_seen(ui, at);   /* lit where it shows (at the cut edge while out of sight) */
    ui->spot_shift = ui->panel.open;
}

void ui_internal_take(Ui *ui, UiRect box)
{
    if (ui->taken_count < UI_MAX_TAKEN) ui->taken[ui->taken_count++] = box;
}

bool ui_internal_inside(UiRect at, float x, float y)
{
    return x >= at.x && x < at.x + at.w && y >= at.y && y < at.y + at.h;
}

/* ---- Ids ---------------------------------------------------------------------- */

Uint32 ui_id(const Ui *ui, const char *label)
{
    /* FNV-1a: start from a fixed number; for every byte, mix it in (xor)
     * and multiply by a prime. Then one more scramble with the salt, so
     * "A" under salts 1 and 2 are unrelated numbers. */
    Uint32 h = 2166136261u;
    for (const char *c = label != NULL ? label : ""; *c != '\0'; c++) {
        h = (h ^ (Uint32)(unsigned char)*c) * 16777619u;
    }
    h = hash_mix_u32(h ^ hash_mix_u32(ui->salt + 0x9E3779B1u));
    return h != 0u ? h : 1u;   /* 0 means "no piece" */
}

void ui_set_salt(Ui *ui, Uint32 salt)
{
    ui->salt = salt;
}

void ui_set_focus(Ui *ui, const char *label)
{
    ui->focus = label != NULL ? ui_id(ui, label) : 0u;
    ui->focus_reveal = ui->focus;   /* scrolled into view when next called */
}

/* ---- The tick's input --------------------------------------------------------- */

/* Copies the input field by field (the Ui's own copy then has no stray
 * bytes between its fields, whatever the caller's had) and works out the
 * edges an adapter may have left out: a button that is down and was not is
 * pressed, one that was and is not is released. */
static void copy_input(Ui *ui, const UiInput *in)
{
    UiInput *to = &ui->in;
    to->pointer_x = in->pointer_x;
    to->pointer_y = in->pointer_y;
    to->pointer_valid = in->pointer_valid;
    to->held = in->held;
    to->pressed = in->pressed || (in->held && !ui->was_held);
    to->released = in->released || (!in->held && ui->was_held);
    to->confirm = in->confirm;
    to->back = in->back;
    to->nav_x = in->nav_x;
    to->nav_y = in->nav_y;
    to->adjust = in->adjust;
    to->wheel = in->wheel;
    to->tab = in->tab;
    to->fine = in->fine;
    to->coarse = in->coarse;
    to->edit = in->edit;
    SDL_memcpy(to->text, in->text, sizeof to->text);
    to->text[UI_TYPED_CHARS - 1] = '\0';   /* ended, whatever the caller left in the last byte */
    /* A page is asked for on the tick 'tab' changes to -1 or +1: held, it
     * does not leaf on through the pages. */
    ui->fire_tab = in->tab != ui->tab_held ? in->tab : 0;
    ui->tab_held = in->tab;
    ui->was_held = in->held;
}

/* The pointer's part: did it move, and is it parked (ui.h). */
static void read_pointer(Ui *ui)
{
    const UiInput *in = &ui->in;
    if (!in->pointer_valid) return;   /* pointer_live and pointer_moved stay false */
    ui->pointer_moved = ui->pointer_known && (in->pointer_x != ui->last_x || in->pointer_y != ui->last_y);
    ui->last_x = in->pointer_x;
    ui->last_y = in->pointer_y;
    ui->pointer_known = true;
    if (in->pressed) {
        ui->parked = false;                /* a click always counts */
    } else if (ui->parked) {
        if (!ui->park_known) {             /* first sight of the pointer since it was parked: this is where it lies */
            ui->park_known = true;
            ui->park_x = in->pointer_x;
            ui->park_y = in->pointer_y;
        }
        const float dx = in->pointer_x - ui->park_x, dy = in->pointer_y - ui->park_y;
        if (dx * dx + dy * dy >= UI_POINTER_WAKE * UI_POINTER_WAKE) ui->parked = false;
    }
    ui->pointer_live = !ui->parked;
}

/* The keys' part: a direction "fires" when first pushed, then again every
 * UI_REPEAT_INTERVAL once it has been held for UI_REPEAT_DELAY (as
 * ui/menu.c does). Up and down win over left and right. */
static void read_direction(Ui *ui, float dt)
{
    const UiInput *in = &ui->in;
    const int side = in->adjust != 0 ? in->adjust : in->nav_x;
    int dir = DIR_NONE;
    if (in->nav_y < 0) dir = DIR_UP;
    else if (in->nav_y > 0) dir = DIR_DOWN;
    else if (side < 0) dir = DIR_LEFT;
    else if (side > 0) dir = DIR_RIGHT;

    /* How long this direction has been held: a held key moves a number
     * faster the longer (ui/ui_number.h, HOLD). */
    ui->number.key_time = (dir == ui->held_dir && dir != DIR_NONE) ? ui->number.key_time + dt : 0.0f;
    bool fire = false;
    if (dir != ui->held_dir) {
        fire = dir != DIR_NONE;
        ui->repeat_timer = UI_REPEAT_DELAY;
    } else if (dir != DIR_NONE) {
        ui->repeat_timer -= dt;
        if (ui->repeat_timer <= 0.0f) {
            fire = true;
            ui->repeat_timer += UI_REPEAT_INTERVAL;
        }
    }
    ui->held_dir = dir;
    if (!fire) return;
    ui->fire_y = dir == DIR_UP ? -1 : dir == DIR_DOWN ? 1 : 0;
    ui->fire_x = dir == DIR_LEFT ? -1 : dir == DIR_RIGHT ? 1 : 0;
}

/* ---- The pass ----------------------------------------------------------------- */

void ui_begin(Ui *ui, Renderer *r, const UiInput *in, float dt)
{
    ui->r = r;
    ui->acting = in != NULL;
    ui->salt = 0u;
    /* What belongs to one pass. SDL_zero clears the whole of a struct;
     * the single fields are cleared one by one. */
    SDL_zero(ui->in);
    SDL_zero(ui->panel);
    ui->pointer_live = ui->pointer_moved = false;
    ui->nav_used = ui->focus_next = ui->focus_last = ui->focus_seen = ui->focus_moved = false;
    ui->over_panel = ui->modal = false;
    ui->fire_x = ui->fire_y = ui->fire_tab = 0;
    ui->dt = in != NULL ? dt : 0.0f;
    ui->next_hot = ui->first_id = ui->prev_id = 0u;
    ui->panels = ui->pieces = ui->acting_pieces = 0;
    ui->taken_count = 0;   /* the boxes themselves are overwritten as they are taken */
    SDL_zero(ui->last_box);
    SDL_zero(ui->spot_box);
    SDL_zero(ui->tip_box);
    ui->last_touch = ui->tip_next = ui->spot_id = 0u;
    ui->wheel_panel = ui->scroll_to_id = ui->next_panel_id = 0u;
    ui->wheel_taken = 0;
    SDL_zero(ui->last_panel);
    ui->spot_shift = ui->tip_shift = ui->spot_free = ui->spot_round = false;
    SDL_zero(ui->coach_box);
    ui->coach_alpha = 0.0f;

    if (r != NULL) {
        /* The picture honours the accessibility settings the renderer was
         * given (render/renderer.h, RenderStyle). */
        ui->large = r->style.hud_large;
        ui->reduce_flashing = r->style.reduce_flashing;
        /* The layer (render/layer.h): the scene's when the style says so
         * (bloomed, the arcade look), else the interface's, drawn over the
         * finished picture. ui_end puts back the one that was in force. */
        const RenderLayer layer = ui->style.in_scene ? RENDER_LAYER_SCENE : ui->show ? RENDER_LAYER_SHOW : RENDER_LAYER_UI;
        ui->layer_before = (int)renderer_set_layer(r, layer);
    }
    if (in != NULL) {
        copy_input(ui, in);
        ui->time += dt;
        if (ui->disabled) {
            /* Not live: what is held is still noted (so a key held as the
             * Ui comes back does not count as pushed then), and after that
             * this pass has no input at all. */
            read_direction(ui, dt);
            SDL_zero(ui->in);
            ui->fire_x = ui->fire_y = ui->fire_tab = 0;
        } else {
            ui_internal_number_begin(ui);   /* an open number field takes its keys first */
            read_pointer(ui);
            read_direction(ui, dt);
        }
    }
}

/* What only the end of a tick's pass can settle. */
static void end_acting(Ui *ui)
{
    const UiInput *in = &ui->in;
    if (ui->disabled) {   /* a readout: nothing pointed at or held, and the focus kept as it was for later */
        ui->hot = ui->active = 0u;
        ui->drag = false;
        ui->wants_pointer = ui->wants_keys = false;
        ui_internal_number_end(ui);   /* an open field closes; the pointer's shape goes back */
        return;
    }
    /* The focus: off the end and round again; or no piece had it and a
     * direction was pushed, which gives it to the first (down) or the
     * last (up). A piece that was not called this pass loses it. */
    const Uint32 before = ui->focus;
    if (ui->focus_next) ui->focus = ui->first_id;
    else if (ui->focus_last) ui->focus = ui->prev_id;
    else if (!ui->focus_seen) ui->focus = ui->fire_y > 0 ? ui->first_id : ui->fire_y < 0 ? ui->prev_id : 0u;
    if (ui->focus != before) ui->focus_reveal = ui->focus;   /* round the end: scrolled into view next tick */

    ui->hot = ui->next_hot;
    if (!in->held) {            /* let go, on the piece or off it */
        ui->active = 0u;
        ui->drag = false;
    }
    /* A screen that is open takes the pointer wherever it is, and the keys. */
    ui->wants_pointer = ui->over_panel || ui->active != 0u || ui->modal;
    ui_internal_number_end(ui);
    ui->wants_keys = ui->modal || ui->number.keys_taken;   /* a number's open field types with the keys */

    /* A key was used: the pointer points at nothing until it moves well
     * away from where it lies now. */
    if (ui->fire_x != 0 || ui->fire_y != 0 || ui->fire_tab != 0 || in->confirm) {
        ui->parked = true;
        ui->park_known = in->pointer_valid;
        ui->park_x = in->pointer_x;
        ui->park_y = in->pointer_y;
        ui->hot = 0u;
    }
}

void ui_end(Ui *ui)
{
    if (ui->panel.open) ui_panel_end(ui);
    ui_internal_scroll_wheel(ui);   /* the wheel scrolls the panel on top under the pointer (ui_scroll.c) */
    if (ui->acting) end_acting(ui);
    ui_internal_teach_end(ui);   /* the tip's clock; in a frame, the spotlight and the tip over the rest */
    /* The renderer's layer goes back to what it was (see ui_begin), so
     * whatever the host draws next is not in the interface. */
    if (ui->r != NULL) renderer_set_layer(ui->r, (RenderLayer)ui->layer_before);
    ui->r = NULL;
    ui->acting = false;
}

bool ui_wants_pointer(const Ui *ui)
{
    return ui->wants_pointer;
}

bool ui_wants_keys(const Ui *ui)
{
    return ui->wants_keys;
}

bool ui_take_back(Ui *ui)
{
    const bool back = ui->acting && ui->in.back;
    ui->in.back = false;   /* the Ui's own copy of the tick's input: the caller's is untouched */
    return back;
}

void ui_set_pin_arrows(Ui *ui, bool arrows)
{
    ui->pin_no_arrows = !arrows;   /* kept the other way round, so a zeroed Ui draws them */
}

/* ---- The touch ---------------------------------------------------------------- */

/* The keys' part of a touch, for the piece in focus. */
static void touch_keys(Ui *ui, UiTouch *t)
{
    ui->focus_seen = true;
    if (ui->focus_moved) return;   /* it took the focus this very tick: the same key does not also act on it */
    if (ui->fire_y != 0 && !ui->nav_used) {
        ui->nav_used = true;
        ui->focus_moved = true;
        if (ui->fire_y > 0) ui->focus_next = true;            /* the next piece called takes it */
        else if (ui->prev_id != 0u) ui->focus = ui->focus_reveal = ui->prev_id;  /* the one called just before (scrolled to next tick) */
        else ui->focus_last = true;                           /* up from the first: the last, at ui_end */
        return;
    }
    if (ui->in.confirm) t->clicked = true;
    t->adjust = ui->fire_x;
}

UiTouch ui_internal_touch(Ui *ui, Uint32 id, UiRect at)
{
    UiTouch t = { 0 };   /* every field false / 0 */
    ui->acting_pieces++;
    ui->last_touch = id;
    ui_internal_spot(ui, id, at);
    if (ui->disabled) return t;   /* a readout: not hot, not in focus, never clicked, in either pass */
    if (!ui->acting) {   /* a frame's pass: only how it looks */
        t.hot = ui->hot == id;
        t.focus = ui->focus == id;
        t.active = ui->active == id;
        return t;
    }
    const UiInput *in = &ui->in;
    if (ui->first_id == 0u) ui->first_id = id;
    if (ui->focus_next) {            /* DOWN was pushed on the piece before this one */
        ui->focus_next = false;
        ui->focus = id;
        ui->focus_reveal = id;
    }
    if (ui->focus_reveal == id) {    /* the keys brought the focus here: a panel that scrolls shows it */
        ui->focus_reveal = 0u;
        ui_internal_reveal(ui, 0u, at);
    }

    /* On the piece, and on the part of its panel that shows (ui_scroll.c). */
    const bool over = ui->pointer_live && ui_internal_inside(at, in->pointer_x, in->pointer_y) &&
                      ui_internal_visible(ui, in->pointer_y);
    if (over) {
        ui->next_hot = id;
        if (ui->pointer_moved || in->pressed) ui->focus = id;   /* only a MOVING pointer takes the focus from the keys */
        if (in->pressed) {
            ui->active = id;
            t.pressed = true;
        }
    }
    if (ui->active == id && in->released && !t.pressed) {
        t.clicked = over;            /* let go on the piece it went down on: a click */
        t.by_pointer = over;
    } else if (ui->active == id && in->released && t.pressed && !in->held) {
        t.clicked = true;            /* down AND up within one tick (a quick tap): a click too */
        t.by_pointer = true;
    }
    if (ui->focus == id) touch_keys(ui, &t);

    t.hot = over;
    t.focus = ui->focus == id;
    t.active = ui->active == id && in->held;
    ui->prev_id = id;
    return t;
}
