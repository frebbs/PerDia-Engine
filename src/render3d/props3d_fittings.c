/* =============================================================================
 * render3d/props3d_fittings.c: the console, the pipe run, the vent, the
 * locker and the tank (see render3d/props3d_fittings.h; the other five
 * fittings are in render3d/props3d_wreck.c)
 *
 * Each is a handful of boxes, blocks and tubes placed in the caller's
 * frame (render3d/shape3d.h), standing on its origin with y up, its front
 * facing z. A skinned one is drawn between props3i_skin_begin and
 * props3i_skin_end, each part's paint asked from props3i_skin_paint
 * (render3d/props3d_skin.c): what glows (a screen, a gauge, a cable) is
 * asked with surface 0 and so never wears a picture. The proportions in
 * the code are the shapes' own (shares of the sizes a game gives); the
 * solids below read the same sizes. Drawing only; no allocation.
 * ============================================================================= */
#include "render3d/props3d_fittings.h"
#include "render3d/props3d_parts.h"

#include <SDL3/SDL.h>

/* A paint the same colour, 'k' times as bright (a part in its own shade). */
static Paint shade(Paint p, float k)
{
    return (Paint){ { p.color.r * k, p.color.g * k, p.color.b * k, p.color.a }, p.glow };
}

/* ---- The console -------------------------------------------------------------------- */

Props3Console props3_console_default(void)
{
    return (Props3Console){ .width = 0.9f, .height = 1.35f, .depth = 0.6f, .keys = 3, .flicker = 0.25f,
                            .body = { { 0.30f, 0.33f, 0.38f, 1 }, 0 }, .trim = { { 0.14f, 0.15f, 0.18f, 1 }, 0 },
                            .screen = { { 0.20f, 0.85f, 1.00f, 1 }, 1.0f }, .key = { { 0.55f, 0.60f, 0.66f, 1 }, 0.12f },
                            .light = { { 1.00f, 0.55f, 0.12f, 1 }, 1.4f } };
}

/* The deck of keys and its row of status lights, in the deck's own frame (sloping to the front). */
static void console_deck(Depth3 *d, const Props3Skinned *k, const Frame3 *deck, const Props3Console *c)
{
    const float w = c->width, dp = c->depth;
    shape_chamfer_box_in(d, deck, vec3(0, 0, 0), vec3(w * 0.5f, 0.03f, dp * 0.3f), 0.012f, props3i_skin_paint(k, c->skin.trim, c->trim));
    (void)props3i_skin_paint(k, 0, c->key);   /* keys and lights: their own colours */
    const int rows = SDL_clamp(c->keys, 0, 5);
    for (int i = 0; i < rows; i++) {
        const float z = dp * (0.2f - 0.36f * ((float)i + 0.5f) / (float)rows);
        for (int j = -1; j <= 1; j++) {
            shape_box_in(d, deck, vec3((float)j * w * 0.28f, 0.034f, z), vec3(w * 0.125f, 0.006f, dp * 0.12f / (float)SDL_max(rows, 1)), c->key);
        }
    }
    for (int j = -1; j <= 1; j++) {   /* three status lights on the front lip */
        shape_box_in(d, deck, vec3((float)j * w * 0.1f - w * 0.25f, 0.0f, dp * 0.3f + 0.003f), vec3(0.022f, 0.012f, 0.004f),
                     (Paint){ c->light.color, c->light.glow * (j == 0 ? 1.0f : 0.35f) });
    }
}

void props3_console(Depth3 *d, const Frame3 *f, const Props3Console *c, float time)
{
    const float w = c->width, h = c->height, dp = c->depth;
    const Props3Skinned k = props3i_skin_begin(d, f, &c->skin);
    const Paint trim = props3i_skin_paint(&k, c->skin.trim, c->trim);
    shape_box_in(d, f, vec3(0, 0.04f, -dp * 0.08f), vec3(w * 0.48f, 0.04f, dp * 0.42f), trim);   /* the plinth */
    /* The pedestal: wider and deeper at the top, where the deck sits on it. */
    const float y0 = 0.08f, y1 = h * 0.55f;
    const Vec3 ped[8] = { vec3(-w * 0.40f, y0, -dp * 0.5f), vec3(w * 0.40f, y0, -dp * 0.5f), vec3(-w * 0.46f, y1, -dp * 0.5f),
                          vec3(w * 0.46f, y1, -dp * 0.5f),  vec3(-w * 0.40f, y0, dp * 0.12f), vec3(w * 0.40f, y0, dp * 0.12f),
                          vec3(-w * 0.46f, y1, dp * 0.3f),  vec3(w * 0.46f, y1, dp * 0.3f) };
    shape_block_in(d, f, ped, props3i_skin_paint(&k, c->skin.body, c->body));
    const Frame3 deck = frame3_turn(frame3_move(*f, vec3(0, h * 0.57f, dp * 0.2f)), 0.3f, 0.0f, 0.0f);
    console_deck(d, &k, &deck, c);
    /* The screen's housing, leaning back, a hood over it. */
    const Frame3 back = frame3_turn(frame3_move(*f, vec3(0, h * 0.61f, -dp * 0.3f)), -0.2f, 0.0f, 0.0f);
    const float sh = h * 0.195f;   /* half the housing's height */
    shape_chamfer_box_in(d, &back, vec3(0, sh, 0), vec3(w * 0.5f, sh, 0.05f), 0.02f, props3i_skin_paint(&k, c->skin.body, c->body));
    shape_box_in(d, &back, vec3(0, sh * 2.0f + 0.012f, 0.03f), vec3(w * 0.52f, 0.014f, 0.09f), props3i_skin_paint(&k, c->skin.trim, c->trim));
    /* The screen: glowing, wavering a little, a brighter line running down it. */
    (void)props3i_skin_paint(&k, 0, c->screen);
    const float waver = 1.0f - c->flicker * (0.5f + 0.5f * SDL_sinf(time * 13.0f) * SDL_sinf(time * 3.1f));
    shape_box_in(d, &back, vec3(0, sh, 0.052f), vec3(w * 0.44f, sh * 0.8f, 0.006f), (Paint){ c->screen.color, c->screen.glow * waver });
    const float scan = 1.0f - (time * 0.35f - SDL_floorf(time * 0.35f));   /* 1 at the top .. 0 at the foot */
    shape_box_in(d, &back, vec3(0, sh * (0.25f + 1.5f * scan), 0.058f), vec3(w * 0.44f, 0.007f, 0.004f),
                 (Paint){ c->screen.color, c->screen.glow * 2.2f });
    props3i_skin_end(&k);
}

Props3Solid props3_console_solid(const Props3Console *c)
{
    return (Props3Solid){ vec3(0, c->height * 0.5f, 0), vec3(c->width * 0.5f, c->height * 0.5f, c->depth * 0.5f) };
}

/* ---- The pipe run ------------------------------------------------------------------- */

Props3Pipes props3_pipes_default(void)
{
    return (Props3Pipes){ .length = 4.0f, .height = 2.1f, .stand_off = 0.16f, .count = 3, .radius = 0.06f, .gap = 0.04f,
                          .bracket_gap = 1.3f, .coupling_gap = 2.0f, .cable = true,
                          .pipe = { { 0.42f, 0.44f, 0.46f, 1 }, 0 }, .pipe_alt = { { 0.55f, 0.36f, 0.18f, 1 }, 0 },
                          .bracket = { { 0.16f, 0.17f, 0.19f, 1 }, 0 }, .cable_paint = { { 1.00f, 0.60f, 0.15f, 1 }, 0.9f } };
}

/* How many pipes, and the height of the stack from the lowest axis to the highest. */
static float pipes_stack(const Props3Pipes *p, int *count)
{
    *count = SDL_clamp(p->count, 1, 4);
    return (float)(*count - 1) * (2.0f * p->radius + p->gap);
}

/* The brackets: a plate on the wall, an arm under the pipes, a strap round them; and the cable from one to the next. */
static void pipes_brackets(Depth3 *d, const Props3Skinned *k, const Frame3 *f, const Props3Pipes *p, float stack)
{
    const float half = p->length * 0.5f, r = p->radius, z = p->stand_off, mid = p->height + stack * 0.5f;
    const int n = SDL_clamp((int)SDL_ceilf(p->length / SDL_max(p->bracket_gap, 0.3f)) + 1, 2, 24);
    const Paint bracket = props3i_skin_paint(k, p->skin.trim, p->bracket);
    for (int i = 0; i < n; i++) {
        const float x = -half + 0.12f + (p->length - 0.24f) * (float)i / (float)(n - 1);
        shape_box_in(d, f, vec3(x, mid, 0.01f), vec3(0.05f, stack * 0.5f + r + 0.07f, 0.01f), bracket);
        shape_box_in(d, f, vec3(x, p->height - r - 0.02f, z * 0.5f + r * 0.5f), vec3(0.022f, 0.016f, z * 0.5f + r * 0.5f), bracket);
        shape_box_in(d, f, vec3(x, mid, z), vec3(0.016f, stack * 0.5f + r + 0.012f, r + 0.012f), bracket);
    }
    if (!p->cable) return;
    (void)props3i_skin_paint(k, 0, p->cable_paint);
    enum { STEPS = 4 };
    for (int i = 0; i + 1 < n; i++) {
        const float x0 = -half + 0.12f + (p->length - 0.24f) * (float)i / (float)(n - 1);
        const float x1 = -half + 0.12f + (p->length - 0.24f) * (float)(i + 1) / (float)(n - 1);
        for (int s = 0; s < STEPS; s++) {   /* a sagging curve, as a few straight pieces */
            const float t0 = (float)s / (float)STEPS, t1 = (float)(s + 1) / (float)STEPS;
            const float y0 = p->height - r - 0.05f - 0.12f * (1.0f - (2.0f * t0 - 1.0f) * (2.0f * t0 - 1.0f));
            const float y1 = p->height - r - 0.05f - 0.12f * (1.0f - (2.0f * t1 - 1.0f) * (2.0f * t1 - 1.0f));
            shape_tube_in(d, f, vec3(x0 + (x1 - x0) * t0, y0, z), vec3(x0 + (x1 - x0) * t1, y1, z), 0.012f, 0.012f, 5, p->cable_paint);
        }
    }
}

void props3_pipes(Depth3 *d, const Frame3 *f, const Props3Pipes *p)
{
    int count;
    const float stack = pipes_stack(p, &count), half = p->length * 0.5f, r = p->radius, z = p->stand_off;
    const Props3Skinned k = props3i_skin_begin(d, f, &p->skin);
    for (int i = 0; i < count; i++) {
        const float y = p->height + (float)i * (2.0f * r + p->gap);
        const Paint pipe = props3i_skin_paint(&k, p->skin.body, i % 2 == 0 ? p->pipe : p->pipe_alt);
        shape_tube_in(d, f, vec3(-half, y, z), vec3(half, y, z), r, r, 8, pipe);
        for (int s = -1; s <= 1; s += 2) {   /* each end turns into the wall through a flange */
            shape_tube_in(d, f, vec3((float)s * half, y, z + r), vec3((float)s * half, y, 0.0f), r, r, 8, pipe);
            shape_tube_in(d, f, vec3((float)s * half, y, 0.03f), vec3((float)s * half, y, 0.0f), r * 1.5f, r * 1.5f, 8,
                          props3i_skin_paint(&k, p->skin.trim, p->bracket));
        }
        if (p->coupling_gap <= 0.0f) continue;
        const Paint ring = props3i_skin_paint(&k, p->skin.trim, shade(p->bracket, 1.6f));
        const int rings = SDL_clamp((int)(p->length / p->coupling_gap), 0, 16);
        for (int c = 0; c < rings; c++) {   /* couplings, each pipe's a little out of step with the next */
            const float x = -half + p->coupling_gap * ((float)c + 0.5f + 0.2f * (float)(i % 2));
            if (x > half - 0.1f) break;
            shape_tube_in(d, f, vec3(x - 0.035f, y, z), vec3(x + 0.035f, y, z), r * 1.3f, r * 1.3f, 8, ring);
        }
    }
    pipes_brackets(d, &k, f, p, stack);
    props3i_skin_end(&k);
}

Props3Solid props3_pipes_solid(const Props3Pipes *p)
{
    int count;
    const float stack = pipes_stack(p, &count), r = p->radius;
    const float depth = p->stand_off + r + 0.012f;   /* from the wall to the strap's front */
    return (Props3Solid){ vec3(0, p->height + stack * 0.5f, depth * 0.5f), vec3(p->length * 0.5f, stack * 0.5f + r + 0.07f, depth * 0.5f) };
}

/* ---- The vent ------------------------------------------------------------------------ */

Props3Vent props3_vent_default(void)
{
    return (Props3Vent){ .half = vec3(0.5f, 0.4f, 0.2f), .slats = 6, .blades = 5,
                         .body = { { 0.34f, 0.36f, 0.40f, 1 }, 0 }, .trim = { { 0.20f, 0.21f, 0.24f, 1 }, 0 },
                         .inside = { { 0.03f, 0.03f, 0.04f, 1 }, 0 }, .fan = { { 0.50f, 0.52f, 0.55f, 1 }, 0 } };
}

void props3_vent(Depth3 *d, const Frame3 *f, const Props3Vent *v, float spin)
{
    const Vec3 h = v->half;
    const float rim = SDL_min(0.07f, SDL_min(h.x, h.y) * 0.3f);   /* the housing's wall */
    const Props3Skinned k = props3i_skin_begin(d, f, &v->skin);
    /* An open box: four walls and a back, so the fan is seen inside it. */
    const Paint body = props3i_skin_paint(&k, v->skin.body, v->body);
    for (int s = -1; s <= 1; s += 2) {
        shape_box_in(d, f, vec3((float)s * (h.x - rim * 0.5f), h.y, 0), vec3(rim * 0.5f, h.y, h.z), body);
        shape_box_in(d, f, vec3(0, h.y + (float)s * (h.y - rim * 0.5f), 0), vec3(h.x - rim, rim * 0.5f, h.z), body);
    }
    const Paint trim = props3i_skin_paint(&k, v->skin.trim, v->trim);
    for (int s = -1; s <= 1; s += 2) {   /* a rim round the opening, proud of the walls */
        shape_box_in(d, f, vec3((float)s * (h.x - rim * 0.5f), h.y, h.z + 0.008f), vec3(rim * 0.62f, h.y + 0.012f, 0.012f), trim);
        shape_box_in(d, f, vec3(0, h.y + (float)s * (h.y - rim * 0.5f), h.z + 0.008f), vec3(h.x - rim, rim * 0.62f, 0.012f), trim);
    }
    const int slats = SDL_clamp(v->slats, 0, 16);
    for (int i = 0; i < slats; i++) {   /* slats leaning down and out */
        const float y = rim + (2.0f * h.y - 2.0f * rim) * ((float)i + 0.5f) / (float)slats;
        const Frame3 slat = frame3_turn(frame3_move(*f, vec3(0, y, h.z - 0.04f)), 0.6f, 0.0f, 0.0f);
        shape_box_in(d, &slat, vec3(0, 0, 0), vec3(h.x - rim, 0.006f, 0.04f), trim);
    }
    (void)props3i_skin_paint(&k, 0, v->inside);
    shape_box_in(d, f, vec3(0, h.y, -h.z + 0.015f), vec3(h.x - rim, h.y - rim, 0.015f), v->inside);
    const float reach = SDL_min(h.x, h.y) - rim - 0.02f;   /* the fan's radius */
    const int blades = SDL_clamp(v->blades, 0, 9);
    if (blades > 0 && reach > 0.05f) {
        shape_prism_in(d, f, vec3(0, h.y, -h.z * 0.35f), reach * 0.2f, 0.035f, 8, v->fan);
        for (int i = 0; i < blades; i++) {
            const Frame3 arm = frame3_turn(frame3_move(*f, vec3(0, h.y, -h.z * 0.35f)), 0.0f, 0.0f,
                                           spin + 2.0f * SDL_PI_F * (float)i / (float)blades);
            const Frame3 blade = frame3_turn(frame3_move(arm, vec3(0, reach * 0.58f, 0)), 0.0f, 0.45f, 0.0f);   /* its pitch */
            shape_box_in(d, &blade, vec3(0, 0, 0), vec3(reach * 0.17f, reach * 0.4f, 0.006f), v->fan);
        }
    }
    props3i_skin_end(&k);
}

Props3Solid props3_vent_solid(const Props3Vent *v)
{
    return (Props3Solid){ vec3(0, v->half.y, 0), v->half };
}

/* ---- The locker ----------------------------------------------------------------------- */

Props3Locker props3_locker_default(void)
{
    return (Props3Locker){ .half = vec3(0.45f, 0.95f, 0.25f), .open = 0.0f,
                           .body = { { 0.26f, 0.32f, 0.36f, 1 }, 0 }, .door = { { 0.34f, 0.42f, 0.46f, 1 }, 0 },
                           .trim = { { 0.12f, 0.13f, 0.15f, 1 }, 0 }, .plate = { { 0.30f, 1.00f, 0.45f, 1 }, 0.8f } };
}

/* One door in its own frame: the frame's origin at the foot of its hinge,
 * the door reaching 'dir' x 'wide' along the frame's x (dir -1 or 1). */
static void locker_door(Depth3 *d, const Props3Skinned *k, const Frame3 *hinge, const Props3Locker *l, float dir, float wide)
{
    const float top = l->half.y * 2.0f, foot = 0.08f, cy = (top + foot) * 0.5f, hy = (top - foot) * 0.5f - 0.015f;
    const float cx = dir * wide * 0.5f;
    shape_chamfer_box_in(d, hinge, vec3(cx, cy, 0), vec3(wide * 0.5f - 0.008f, hy, 0.012f), 0.006f, props3i_skin_paint(k, l->skin.trim, l->door));
    (void)props3i_skin_paint(k, 0, l->trim);
    for (int i = 0; i < 4; i++) {   /* louvres near the top */
        shape_box_in(d, hinge, vec3(cx, top - 0.16f - 0.045f * (float)i, 0.014f), vec3(wide * 0.3f, 0.009f, 0.004f), l->trim);
    }
    /* The handle near the free edge, and the plate over it. */
    shape_box_in(d, hinge, vec3(dir * (wide - 0.07f), cy, 0.022f), vec3(0.012f, 0.07f, 0.012f), l->trim);
    shape_box_in(d, hinge, vec3(dir * (wide - 0.07f), cy + 0.14f, 0.014f), vec3(0.028f, 0.018f, 0.004f), l->plate);
}

void props3_locker(Depth3 *d, const Frame3 *f, const Props3Locker *l)
{
    const Vec3 h = l->half;
    const float foot = 0.08f, front = h.z - 0.024f;   /* the cabinet's front face: the doors hang before it */
    const Props3Skinned k = props3i_skin_begin(d, f, &l->skin);
    const Paint trim = props3i_skin_paint(&k, 0, l->trim);
    for (int i = 0; i < 4; i++) {   /* four short feet */
        shape_box_in(d, f, vec3(((i & 1) ? 1.0f : -1.0f) * (h.x - 0.06f), foot * 0.5f, ((i & 2) ? 1.0f : -1.0f) * (h.z - 0.07f)),
                     vec3(0.035f, foot * 0.5f, 0.035f), trim);
    }
    const Vec3 c = vec3(0, foot + (h.y * 2.0f - foot) * 0.5f, (front - h.z) * 0.5f);
    shape_chamfer_box_in(d, f, c, vec3(h.x, (h.y * 2.0f - foot) * 0.5f, (front + h.z) * 0.5f), 0.012f,
                         props3i_skin_paint(&k, l->skin.body, l->body));
    if (l->open > 0.0f) {   /* what an open door shows: the dark inside, two shelves */
        (void)props3i_skin_paint(&k, 0, l->trim);
        shape_box_in(d, f, vec3(h.x * 0.5f, c.y, front + 0.002f), vec3(h.x * 0.5f - 0.02f, c.y - foot - 0.03f, 0.002f), shade(l->trim, 0.3f));
        for (int i = 1; i <= 2; i++) {
            shape_box_in(d, f, vec3(h.x * 0.5f, foot + (h.y * 2.0f - foot) * (float)i / 3.0f, front + 0.004f),
                         vec3(h.x * 0.5f - 0.02f, 0.01f, 0.004f), l->trim);
        }
    }
    const Frame3 left = frame3_move(*f, vec3(-h.x, 0, front + 0.012f));
    locker_door(d, &k, &left, l, 1.0f, h.x);
    /* The right door turns about its hinge on the cabinet's right edge: its free edge swings out to the front. */
    const Frame3 right = frame3_turn(frame3_move(*f, vec3(h.x, 0, front + 0.012f)), 0.0f, SDL_clamp(l->open, 0.0f, 2.2f), 0.0f);
    locker_door(d, &k, &right, l, -1.0f, h.x);
    props3i_skin_end(&k);
}

Props3Solid props3_locker_solid(const Props3Locker *l)
{
    return (Props3Solid){ vec3(0, l->half.y, 0), l->half };
}

/* ---- The tank -------------------------------------------------------------------------- */

Props3Tank props3_tank_default(bool hazard)
{
    Props3Tank t = { .length = 2.2f, .radius = 0.55f, .sides = 10, .cradle = 0.25f, .hazard = hazard,
                     .body = { { 0.62f, 0.64f, 0.62f, 1 }, 0 }, .band = { { 0.22f, 0.24f, 0.27f, 1 }, 0 },
                     .cradle_paint = { { 0.18f, 0.19f, 0.21f, 1 }, 0 }, .gauge = { { 0.40f, 1.00f, 0.55f, 1 }, 1.3f } };
    if (hazard) {
        t.body = (Paint){ { 0.66f, 0.30f, 0.10f, 1 }, 0 };
        t.gauge = (Paint){ { 1.00f, 0.35f, 0.10f, 1 }, 1.6f };
    }
    return t;
}

/* A band round the tank's axis (along the frame's x at height 'yc') from x0 to x1, wearing 'pattern'. */
static void tank_band(Depth3 *d, const Frame3 *f, float yc, float r, float x0, float x1, int sides, Paint p, Depth3Pattern pattern)
{
    for (int i = 0; i < sides; i++) {
        const float a0 = 2.0f * SDL_PI_F * (float)i / (float)sides, a1 = 2.0f * SDL_PI_F * (float)(i + 1) / (float)sides;
        const float am = 0.5f * (a0 + a1);
        /* The corners where shape_tube_in puts the shell's (it starts its ring on the frame's z). */
        const Vec3 q[4] = { frame3_point(f, vec3(x0, yc - SDL_sinf(a0) * r, SDL_cosf(a0) * r)),
                            frame3_point(f, vec3(x1, yc - SDL_sinf(a0) * r, SDL_cosf(a0) * r)),
                            frame3_point(f, vec3(x1, yc - SDL_sinf(a1) * r, SDL_cosf(a1) * r)),
                            frame3_point(f, vec3(x0, yc - SDL_sinf(a1) * r, SDL_cosf(a1) * r)) };
        depth3_polygon(d, q, 4, frame3_dir(f, vec3(0, -SDL_sinf(am), SDL_cosf(am))), p.color, p.glow, pattern);
    }
}

/* The cradles, the skids under them, and the pipework: a valve on top, a gauge on the front, a drain at one end. */
static void tank_fittings(Depth3 *d, const Props3Skinned *k, const Frame3 *f, const Props3Tank *t, float yc)
{
    const float r = t->radius, half = t->length * 0.5f;
    const Paint cradle = props3i_skin_paint(k, t->skin.trim, t->cradle_paint);
    for (int s = -1; s <= 1; s += 2) {
        const float x = (float)s * half * 0.62f, top = t->cradle + r * 0.4f;
        const Vec3 saddle[8] = { vec3(x - 0.05f, 0, -r * 0.92f), vec3(x + 0.05f, 0, -r * 0.92f), vec3(x - 0.05f, top, -r * 0.8f),
                                 vec3(x + 0.05f, top, -r * 0.8f), vec3(x - 0.05f, 0, r * 0.92f),  vec3(x + 0.05f, 0, r * 0.92f),
                                 vec3(x - 0.05f, top, r * 0.8f),  vec3(x + 0.05f, top, r * 0.8f) };
        shape_block_in(d, f, saddle, cradle);
        shape_box_in(d, f, vec3(0, 0.03f, (float)s * r * 0.7f), vec3(half * 0.8f, 0.03f, 0.045f), cradle);   /* a skid */
    }
    const Paint pipe = props3i_skin_paint(k, 0, t->cradle_paint);
    shape_tube_in(d, f, vec3(half * 0.3f, yc + r * 0.95f, 0), vec3(half * 0.3f, yc + r + 0.2f, 0), 0.05f, 0.05f, 6, pipe);
    shape_tube_in(d, f, vec3(half * 0.3f, yc + r + 0.2f, 0), vec3(half * 0.3f, yc + r + 0.225f, 0), 0.13f, 0.13f, 8, shade(pipe, 2.2f));
    shape_tube_in(d, f, vec3(half + r * 0.45f, yc, 0), vec3(half + r * 0.45f + 0.12f, yc, 0), 0.045f, 0.045f, 6, pipe);
    shape_tube_in(d, f, vec3(half + r * 0.45f + 0.12f, yc + 0.045f, 0), vec3(half + r * 0.45f + 0.12f, 0, 0), 0.045f, 0.045f, 6, pipe);
    shape_tube_in(d, f, vec3(-half * 0.3f, yc, r * 0.95f), vec3(-half * 0.3f, yc, r + 0.07f), 0.1f, 0.1f, 8, pipe);
    shape_tube_in(d, f, vec3(-half * 0.3f, yc, r + 0.07f), vec3(-half * 0.3f, yc, r + 0.076f), 0.08f, 0.08f, 8, t->gauge);
}

void props3_tank(Depth3 *d, const Frame3 *f, const Props3Tank *t)
{
    const float r = t->radius, half = t->length * 0.5f, yc = t->cradle + r;
    const int sides = SDL_clamp(t->sides, 6, 12);
    const Props3Skinned k = props3i_skin_begin(d, f, &t->skin);
    const Paint body = props3i_skin_paint(&k, t->skin.body, t->body);
    shape_tube_in(d, f, vec3(-half, yc, 0), vec3(half, yc, 0), r, r, sides, body);
    for (int s = -1; s <= 1; s += 2) {   /* a dome at each end: two cones, the second nearly flat */
        const float e = (float)s;
        shape_tube_in(d, f, vec3(e * half, yc, 0), vec3(e * (half + r * 0.32f), yc, 0), r, r * 0.74f, sides, body);
        shape_tube_in(d, f, vec3(e * (half + r * 0.32f), yc, 0), vec3(e * (half + r * 0.46f), yc, 0), r * 0.74f, r * 0.3f, sides, body);
    }
    const Paint band = props3i_skin_paint(&k, 0, t->band);
    for (int s = -1; s <= 1; s += 2) {
        shape_tube_in(d, f, vec3((float)s * half * 0.62f - 0.04f, yc, 0), vec3((float)s * half * 0.62f + 0.04f, yc, 0), r * 1.03f, r * 1.03f, sides, band);
    }
    if (t->hazard) {
        const float cornered = r * 1.012f;   /* a hair proud of the shell's corners */
        tank_band(d, f, yc, cornered, -half * 0.22f, half * 0.22f, sides, (Paint){ { 1.0f, 0.75f, 0.1f, 1 }, 0.25f }, DEPTH3_PATTERN_STRIPES);
    }
    tank_fittings(d, &k, f, t, yc);
    props3i_skin_end(&k);
}

Props3Solid props3_tank_solid(const Props3Tank *t)
{
    const float top = t->cradle + 2.0f * t->radius;
    return (Props3Solid){ vec3(0, top * 0.5f, 0), vec3(t->length * 0.5f + t->radius * 0.46f, top * 0.5f, t->radius) };
}
