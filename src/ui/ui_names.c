/* =============================================================================
 * ui/ui_names.c: names in the world (ui_names.h): the choice, and the pins
 * that show it
 * ============================================================================= */
#include "ui/ui_names.h"
#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH, GAME_HEIGHT: the picture's logical size */

/* The picture's units a world unit covers at 'p', laid across the view (along the camera's right); 0 when
 * 'p' is not ahead of the eye. */
static float units_at(const UiView *view, Vec3 p)
{
    Vec2 a, b;
    if (!ui_view_project(view, dvec3_from_vec3(p), &a, NULL)) return 0.0f;
    if (!ui_view_project(view, dvec3_from_vec3(vec3_add(p, view->right)), &b, NULL)) return 0.0f;
    return vec2_length(vec2_sub(b, a));
}

float ui_name_hold(const UiView *view, const UiName *l)
{
    if (!(l->width > 0.0f) || !(l->travel > 0.0f)) return 0.0f;
    const float units = units_at(view, l->at);
    if (!(units > 0.0f)) return 0.0f;
    const float wide = SDL_max(l->width * units, UI_NAME_MOVER_PX);
    const float q = l->travel * units / wide;   /* its widths a frame, as seen */
    const float t = SDL_clamp((q - UI_NAME_FAST) / UI_NAME_FAST, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* A way's length (world). */
static float way_length(const Vec3 *way, int count)
{
    float length = 0.0f;
    for (int i = 1; i < count; i++) length += vec3_length(vec3_sub(way[i], way[i - 1]));
    return length;
}

/* The point 'share' (0..1) of a way's length along it, from its start. */
static Vec3 way_along(const Vec3 *way, int count, float share)
{
    float want = share * way_length(way, count);
    for (int i = 1; i < count; i++) {
        const float piece = vec3_length(vec3_sub(way[i], way[i - 1]));
        if (want <= piece && piece > 0.0f) return vec3_add(way[i - 1], vec3_scale(vec3_sub(way[i], way[i - 1]), want / piece));
        want -= piece;
    }
    return way[count - 1];
}

float ui_name_side(float way, float other)
{
    if (!(way + other > 0.0f)) return 1.0f;
    const float u = way / (way + other);   /* the share of the whole round that 'way' is: 0 .. 1 */
    const float t = SDL_clamp((u - (0.5f - UI_NAME_CROSS)) / (2.0f * UI_NAME_CROSS), 0.0f, 1.0f);
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

Vec3 ui_name_point(const UiView *view, const UiName *l)
{
    const float w = ui_name_hold(view, l);
    if (!(w > 0.0f)) return l->at;
    if (l->way == NULL || l->way_count < 2) return vec3_add(l->at, vec3_scale(vec3_sub(l->calm, l->at), w));
    /* That share of the way's length along it ... */
    const Vec3 one = way_along(l->way, l->way_count, w);
    if (l->way_other == NULL) return one;
    /* ... and along the other way round, the two mixed by how far round each goes (THE TWO WAYS ROUND). */
    const Vec3 two = way_along(l->way_other, l->way_count, w);
    const float a = ui_name_side(way_length(l->way, l->way_count), way_length(l->way_other, l->way_count));
    return vec3_add(two, vec3_scale(vec3_sub(one, two), a));
}

void ui_name_see(const UiView *view, const UiName *l, UiNameSeen *out)
{
    SDL_zero(*out);
    const Vec3 point = ui_name_point(view, l);
    Vec2 at;
    if (!ui_view_project(view, dvec3_from_vec3(point), &at, NULL)) return;
    out->at = at;
    out->ahead = true;
    out->inside = at.x >= 0.0f && at.x <= (float)GAME_WIDTH && at.y >= 0.0f && at.y <= (float)GAME_HEIGHT;
    if (l->span > 0.0f) {
        /* The span laid across the view at the point (along the camera's right), so its length on the picture
         * is its size seen from here whichever way it lies. */
        Vec2 side;
        if (ui_view_project(view, dvec3_from_vec3(vec3_add(point, vec3_scale(view->right, l->span))), &side, NULL))
            out->span_px = vec2_length(vec2_sub(side, at));
    }
}

int ui_name_choose(const UiName *labels, const UiNameSeen *seen, int count, int *order)
{
    count = SDL_clamp(count, 0, UI_NAMES_MAX);
    /* The candidates: in the picture (or with an arrow), large enough. */
    int cand[UI_NAMES_MAX], n = 0;
    for (int i = 0; i < count; i++) {
        const UiName *l = &labels[i];
        if (l->text == NULL || l->text[0] == '\0') continue;
        if (!seen[i].inside && !l->arrow) continue;
        if (seen[i].inside && l->span > 0.0f && seen[i].span_px < UI_NAME_MIN_PX) continue;
        cand[n++] = i;
    }
    /* By rank, the highest first; a tie keeps the order given (an insertion sort: stable, and a few dozen). */
    for (int a = 1; a < n; a++) {
        const int v = cand[a];
        int b = a - 1;
        while (b >= 0 && labels[cand[b]].rank < labels[v].rank) {
            cand[b + 1] = cand[b];
            b--;
        }
        cand[b + 1] = v;
    }
    /* A name whose mark falls on a higher one's is left out (marks in the picture only: arrows stand at the edge). */
    int shown = 0;
    for (int a = 0; a < n; a++) {
        const int i = cand[a];
        bool crowded = false;
        for (int k = 0; k < shown && seen[i].inside; k++) {
            const int j = order[k];
            if (!seen[j].inside) continue;
            const float dx = seen[i].at.x - seen[j].at.x, dy = seen[i].at.y - seen[j].at.y;
            if (dx * dx + dy * dy < UI_NAME_CROWD_PX * UI_NAME_CROWD_PX) crowded = true;
        }
        if (!crowded) order[shown++] = i;
    }
    return shown;
}

int ui_names(Ui *ui, const UiView *view, const UiName *labels, int count)
{
    return ui_names_click(ui, view, labels, count, NULL);
}

int ui_names_click(Ui *ui, const UiView *view, const UiName *labels, int count, int *clicked)
{
    if (clicked != NULL) *clicked = -1;
    count = SDL_clamp(count, 0, UI_NAMES_MAX);
    UiNameSeen seen[UI_NAMES_MAX];
    int order[UI_NAMES_MAX];
    for (int i = 0; i < count; i++) ui_name_see(view, &labels[i], &seen[i]);
    const int shown = ui_name_choose(labels, seen, count, order);
    const bool no_arrows = ui->pin_no_arrows;   /* (put back after: the setting lasts until changed) */
    for (int k = 0; k < shown; k++) {
        const UiName *l = &labels[order[k]];
        ui_set_pin_arrows(ui, l->arrow);
        const DVec3 at = dvec3_from_vec3(ui_name_point(view, l));
        if (!l->button) ui_pin(ui, view, at, l->text, l->sub);
        else if (ui_pin_button(ui, view, at, l->text, l->sub) && clicked != NULL) *clicked = order[k];
    }
    ui_set_pin_arrows(ui, !no_arrows);
    return shown;
}
