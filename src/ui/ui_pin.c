/* =============================================================================
 * ui/ui_pin.c: a label pinned to a point of the world (see ui.h: ui_pin)
 *
 * A pin is the one piece that is placed by the WORLD, not by a panel: its
 * place on the screen is asked of a UiView (render/uiview.h), which hides
 * which renderer drew the world. Two cases:
 *   IN THE PICTURE  a small diamond on the point, a short line, and the
 *                   words on a small panel beside it (to the right; to the
 *                   left when the right edge is near).
 *   OUT OF IT       the point is behind the camera or beyond the edge: an
 *                   arrow at the picture's edge, on the line from the
 *                   picture's middle towards the point, the words inside.
 * Everything is worked out first, as a plain value (a Pin), by one pure
 * function; drawing and the pointer then use the same boxes, so what can
 * be clicked is exactly what is seen.
 *
 * PINS THAT CROWD. Several things of a world often lie the same way: their
 * arrows meet at one edge and their labels would lie on each other, or on
 * a panel. The Ui keeps this pass's boxes (Ui.taken: the panels closed so
 * far and the labels of the pins called so far), and a new label that
 * overlaps one SLIDES clear of it: along its edge for an arrow, up or down
 * for a pin in the picture. It is a few compares a pin, the same in a
 * tick's pass and a frame's (so what is clicked is what is seen), and the
 * order of the calls decides who keeps its place: nothing is sorted and
 * nothing is remembered from pass to pass, so labels do not swap places
 * from one frame to the next for any reason but the calls' order. What it
 * does not do is in ui.h (ui_pin).
 *
 * WHICH WAY IS A POINT THAT CANNOT BE PROJECTED? ui_view_project refuses
 * a point behind the camera. Its direction on the screen is still known:
 * how far it lies to the camera's right and how far above. Turning that
 * way brings it into view, which is what the arrow is for.
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <SDL3/SDL.h>
#include "core/config.h"

/* The pin's measures, logical units at the normal HUD size. */
static const float EDGE_MARGIN = 34.0f;   /* how far inside the picture's edge an arrow stands */
static const float MARK_RADIUS = 7.0f;    /* the diamond: from its middle to a corner */
static const float MARK_GAP    = 14.0f;   /* from the diamond's corner to the words' panel */
static const float ARROW_SIZE  = 13.0f;   /* the arrow: from its middle to its tip */
static const float PIN_RADIUS  = 6.0f;    /* the most a pin's panel is rounded (a small box) */
static const float PIN_CLEAR   = 5.0f;    /* the least room left between a label and a box it was moved clear of */
enum { PIN_TRIES = 8 };                   /* how many boxes one label may be moved past before it gives up */

/* One pin, laid out. */
typedef struct Pin {
    bool   inside;       /* the point is in the picture: a diamond; else an arrow at the edge */
    bool   slide_x;      /* a crowded label slides sideways (an arrow at the top or bottom edge); false: up or down */
    bool   moved;        /* ...and this one did: a thin line joins it to its mark */
    Vec2   mark;         /* the diamond's or the arrow's middle */
    Vec2   dir;          /* an arrow: the way it points, length 1 */
    UiRect box;          /* the words' panel */
    UiRect touch;        /* the box and the mark together: where the pointer chooses it */
    float  size, sub_size;   /* the two lines' capitals' heights */
    float  pad_x, pad_y;     /* from the panel's edge to its words */
} Pin;

/* The way to a point the view could not project, on the screen (y down). */
static Vec2 way_to(const UiView *view, DVec3 point)
{
    const DVec3 d = dvec3_sub(point, view->eye);   /* in doubles first: the view's rule for big worlds */
    const float right = (float)dvec3_dot(d, dvec3_from_vec3(view->right));
    const float up = view->kind == UI_VIEW_STRIP ? 0.0f : (float)dvec3_dot(d, dvec3_from_vec3(view->up));
    return vec2_normalise(vec2(right, -up), vec2(0.0f, 1.0f));   /* straight behind: the arrow points down */
}

/* The smallest box holding both. */
static UiRect join(UiRect a, UiRect b)
{
    const float x0 = SDL_min(a.x, b.x), y0 = SDL_min(a.y, b.y);
    const float x1 = SDL_max(a.x + a.w, b.x + b.w), y1 = SDL_max(a.y + a.h, b.y + b.h);
    return (UiRect){ x0, y0, x1 - x0, y1 - y0 };
}

/* Lays the pin out. False: it is not shown (out of the picture, and the
 * arrows are switched off). Pure: reads the Ui's style and scale only. */
static bool pin_layout(const Ui *ui, const UiView *view, DVec3 point, const char *text, const char *sub, Pin *pin)
{
    const float s = ui_internal_scale(ui);
    const float w = (float)GAME_WIDTH, h = (float)GAME_HEIGHT, margin = EDGE_MARGIN * s;
    const Vec2 middle = vec2(w * 0.5f, h * 0.5f);
    Vec2 at = middle;
    const bool seen = ui_view_project(view, point, &at, NULL);
    pin->inside = seen && at.x >= margin && at.x <= w - margin && at.y >= margin && at.y <= h - margin;
    if (!pin->inside && ui->pin_no_arrows) return false;
    pin->slide_x = pin->moved = false;

    /* The words' panel: as wide as the wider line. */
    const bool has_sub = sub != NULL && sub[0] != '\0';
    pin->size = ui->style.text_small * 1.15f * s;
    pin->sub_size = ui->style.text_small * 0.95f * s;
    pin->pad_x = pin->size * 0.7f;
    pin->pad_y = pin->size * 0.55f;
    const float words = SDL_max(ui_internal_text_width(ui, text != NULL ? text : "", pin->size),
                                has_sub ? ui_internal_text_width(ui, sub, pin->sub_size) : 0.0f);
    pin->box.w = words + 2.0f * pin->pad_x;
    pin->box.h = pin->size + 2.0f * pin->pad_y + (has_sub ? pin->sub_size + pin->pad_y * 0.8f : 0.0f);

    float reach = MARK_RADIUS * s;   /* half the mark's own box */
    if (pin->inside) {
        pin->mark = at;
        pin->dir = vec2(1.0f, 0.0f);
        const float gap = (MARK_RADIUS + MARK_GAP) * s;
        pin->box.x = at.x + gap;
        if (pin->box.x + pin->box.w > w - margin * 0.5f) pin->box.x = at.x - gap - pin->box.w;   /* no room: to the left */
        pin->box.y = at.y - pin->box.h * 0.5f;
    } else {
        /* From the middle of the picture towards the point, as far as the
         * margin inside the edge: whichever of the two edges comes first. */
        pin->dir = seen ? vec2_normalise(vec2_sub(at, middle), vec2(0.0f, 1.0f)) : way_to(view, point);
        const float far_x = (w * 0.5f - margin) / SDL_max(SDL_fabsf(pin->dir.x), 0.0001f);
        const float far_y = (h * 0.5f - margin) / SDL_max(SDL_fabsf(pin->dir.y), 0.0001f);
        pin->mark = vec2_add(middle, vec2_scale(pin->dir, SDL_min(far_x, far_y)));
        pin->slide_x = far_y < far_x;   /* the top or bottom edge came first: its labels line up sideways */
        /* The panel stands inside the arrow: its middle far enough back
         * along the arrow's line that its near edge clears the arrow. */
        reach = ARROW_SIZE * s;
        const float back = reach + MARK_GAP * 0.5f * s
                         + SDL_fabsf(pin->dir.x) * pin->box.w * 0.5f + SDL_fabsf(pin->dir.y) * pin->box.h * 0.5f;
        const Vec2 centre = vec2_sub(pin->mark, vec2_scale(pin->dir, back));
        pin->box.x = centre.x - pin->box.w * 0.5f;
        pin->box.y = centre.y - pin->box.h * 0.5f;
    }
    /* Kept inside the picture, whatever the point does. */
    pin->box.x = SDL_clamp(pin->box.x, 0.0f, SDL_max(w - pin->box.w, 0.0f));
    pin->box.y = SDL_clamp(pin->box.y, 0.0f, SDL_max(h - pin->box.h, 0.0f));
    pin->touch = join(pin->box, (UiRect){ pin->mark.x - reach, pin->mark.y - reach, reach * 2.0f, reach * 2.0f });
    return true;
}

/* The first box taken this pass that 'box' comes within 'room' of, or
 * NULL. (A pointer into the Ui's own array.) */
static const UiRect *first_in_the_way(const Ui *ui, UiRect box, float room)
{
    for (int i = 0; i < ui->taken_count; i++) {
        const UiRect *t = &ui->taken[i];
        if (box.x < t->x + t->w + room && box.x + box.w + room > t->x
            && box.y < t->y + t->h + room && box.y + box.h + room > t->y) return t;
    }
    return NULL;
}

/* Slides the pin's label clear of the boxes taken so far in this pass
 * (see the top of this file), then takes its own box. It goes the nearer
 * way past the first box in its way and keeps going that way past any
 * more; if that runs off the picture it starts again the other way; if
 * neither way is free within PIN_TRIES boxes it stays where it was. */
static void pin_clear(Ui *ui, Pin *pin)
{
    const float room = PIN_CLEAR * ui_internal_scale(ui);
    /* 'at' points at the one coordinate that slides: the box's x or its y. */
    float *at = pin->slide_x ? &pin->box.x : &pin->box.y;
    const float own = *at;
    const float limit = pin->slide_x ? (float)GAME_WIDTH - pin->box.w : (float)GAME_HEIGHT - pin->box.h;
    int way = 0;            /* -1 / +1 once chosen */
    bool turned = false;    /* the other way was tried too */
    bool clear = false;
    for (int i = 0; i < PIN_TRIES && !clear; i++) {
        const UiRect *t = first_in_the_way(ui, pin->box, room * 0.5f);
        if (t == NULL) {
            clear = true;
            break;
        }
        const float before = pin->slide_x ? t->x - pin->box.w - room : t->y - pin->box.h - room;
        const float after = pin->slide_x ? t->x + t->w + room : t->y + t->h + room;
        if (way == 0) way = (*at - before) < (after - *at) ? -1 : 1;
        const float to = way < 0 ? before : after;
        if (to >= 0.0f && to <= limit) {
            *at = to;
        } else if (!turned) {   /* off the picture: once more from its own place, the other way */
            turned = true;
            way = -way;
            *at = own;
        } else {
            break;
        }
    }
    if (!clear && first_in_the_way(ui, pin->box, room * 0.5f) != NULL) *at = own;   /* no free place found: as it was */
    pin->moved = *at != own;
    if (pin->moved) pin->touch = pin->box;   /* the label alone is chosen: its mark may lie behind another's label */
    ui_internal_take(ui, pin->box);
}

/* The thin line from a mark to a label that was moved away from it: to
 * the nearest point of the label's box. */
static void draw_tie(Ui *ui, const Pin *pin, Vec2 from)
{
    const Vec2 to = vec2(SDL_clamp(from.x, pin->box.x, pin->box.x + pin->box.w), SDL_clamp(from.y, pin->box.y, pin->box.y + pin->box.h));
    const float line = SDL_max(ui->style.edge_width, 1.5f) * ui_internal_scale(ui) * 0.6f;
    renderer_line(ui->r, from, to, line, ui->style.panel_edge);
}

/* The diamond on the point, and the short line from it to the panel. */
static void draw_mark(Ui *ui, const Pin *pin, Color color)
{
    const float s = ui_internal_scale(ui), d = MARK_RADIUS * s, line = SDL_max(ui->style.edge_width, 1.5f) * s;
    const Vec2 m = pin->mark;
    const Vec2 corner[4] = { { m.x, m.y - d }, { m.x + d, m.y }, { m.x, m.y + d }, { m.x - d, m.y } };
    for (int i = 0; i < 4; i++) renderer_line(ui->r, corner[i], corner[(i + 1) % 4], line, color);   /* % 4: the last joins the first */
    const bool right = pin->box.x > m.x;   /* which side the panel went to */
    const float from = right ? m.x + d : m.x - d, to = right ? pin->box.x : pin->box.x + pin->box.w;
    if (pin->moved) draw_tie(ui, pin, vec2(from, m.y));   /* slid up or down: the line slants after it */
    else renderer_line(ui->r, vec2(from, m.y), vec2(to, m.y), line * 0.6f, ui->style.panel_edge);
}

/* The arrow at the edge: a triangle with its tip towards the point. */
static void draw_arrow(Ui *ui, const Pin *pin, Color color)
{
    const float a = ARROW_SIZE * ui_internal_scale(ui);
    const Vec2 side = vec2_perp(pin->dir);   /* at right angles to the arrow's way */
    const Vec2 tip = vec2_add(pin->mark, vec2_scale(pin->dir, a));
    const Vec2 base = vec2_sub(pin->mark, vec2_scale(pin->dir, a * 0.6f));
    if (pin->moved) draw_tie(ui, pin, base);   /* first, so the arrow lies over the line's end */
    renderer_triangle(ui->r, tip, vec2_add(base, vec2_scale(side, a * 0.75f)), vec2_sub(base, vec2_scale(side, a * 0.75f)), color);
}

/* Draws a laid-out pin; 't' says how an acting one is being touched (all
 * false for a plain pin). */
static void pin_draw(Ui *ui, const Pin *pin, const char *text, const char *sub, const UiTouch *t)
{
    if (ui->r == NULL) return;
    const UiStyle *st = &ui->style;
    const float s = ui_internal_scale(ui);
    const float radius = SDL_min(st->panel_radius, PIN_RADIUS) * s;
    Color back = st->panel;
    back.a *= st->panel_opacity;
    ui_internal_round_box(ui, pin->box, radius, back);
    /* Pointed at or held: the acting pieces' own background over it, brighter. */
    if (t->active) ui_internal_round_box(ui, pin->box, radius, color_scale(st->bar_back, 2.2f));
    else if (t->hot) ui_internal_round_box(ui, pin->box, radius, color_scale(st->bar_back, 1.6f));
    const float line = st->edge_width * s;
    if (t->focus) {
        const float pulse = ui->reduce_flashing ? 1.0f : 0.8f + 0.2f * SDL_sinf(ui->time * 5.0f);
        ui_internal_frame(ui, pin->box, SDL_max(line, 1.0f), color_scale(st->focus, pulse));
    } else if (radius <= 0.0f) {
        ui_internal_frame(ui, pin->box, line, st->panel_edge);   /* a square panel has a line round it */
    }
    const Color mark = (t->hot || t->focus) ? st->focus : st->accent;
    if (pin->inside) draw_mark(ui, pin, mark);
    else draw_arrow(ui, pin, mark);

    const Vec2 at = vec2(pin->box.x + pin->pad_x, pin->box.y + pin->pad_y);
    ui_internal_text(ui, text, at, pin->size, FONT_ALIGN_LEFT, st->text, 0.0f);
    ui_internal_text(ui, sub, vec2(at.x, at.y + pin->size + pin->pad_y * 0.8f), pin->sub_size, FONT_ALIGN_LEFT, st->dim, 0.0f);
}

void ui_pin(Ui *ui, const UiView *view, DVec3 point, const char *text, const char *sub)
{
    ui_internal_count(ui);
    Pin pin;
    if (!pin_layout(ui, view, point, text, sub, &pin)) return;
    pin_clear(ui, &pin);
    const UiTouch none = { 0 };   /* every field false */
    pin_draw(ui, &pin, text, sub, &none);
}

bool ui_pin_button(Ui *ui, const UiView *view, DVec3 point, const char *text, const char *sub)
{
    ui_internal_count(ui);
    Pin pin;
    if (!pin_layout(ui, view, point, text, sub, &pin)) return false;   /* not shown: not in the focus's walk either */
    pin_clear(ui, &pin);
    const UiTouch t = ui_internal_touch(ui, ui_id(ui, text), pin.touch);
    /* Parked or not, a pointer on a pin is on the interface: the host does
     * not also take the click for the world behind it. */
    if (ui->in.pointer_valid && ui_internal_inside(pin.touch, ui->in.pointer_x, ui->in.pointer_y)) ui->over_panel = true;
    pin_draw(ui, &pin, text, sub, &t);
    return t.clicked;
}
