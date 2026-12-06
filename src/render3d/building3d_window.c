/* =============================================================================
 * render3d/building3d_window.c: a window's or a door's depth (NEAR) and its
 * flat pane (MID)
 *
 * At NEAR an opening is a real hole in the wall (building3d_mesh.c cuts the
 * wall round it): its REVEALS (the wall's thickness, four faces going in),
 * the pane or the door leaf at the back, a FRAME round it a little in front
 * of the pane, glazing bars by the window's kind (a sash's meeting rail and
 * bars, a casement's mullion and transom, a shop's top lights), a SILL that
 * stands out under it and a LINTEL over it. A pane's material glows only by
 * night (depth3_material_night): a lit one has a warm albedo and a glow,
 * an unlit one a dark, shiny glass.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* A flat rectangle on side 's' at depth 'd' (negative: into the wall), lit on the outside. */
static void face(B3Out *o, const B3Side *s, float a0, float a1, float y0, float y1, float d, Color c, float code, float glow)
{
    if (a1 - a0 < 0.002f || y1 - y0 < 0.002f) return;
    b3_quad(o, b3_side_pt(s, a0, y0, d), b3_side_pt(s, a1, y0, d), b3_side_pt(s, a1, y1, d), b3_side_pt(s, a0, y1, d), s->out,
            c, code, glow);
}

/* How deep the pane or leaf sits behind the wall's face. */
static float recess(const B3Opening *op)
{
    switch (op->kind) {
    case B3_OPEN_DOOR:   return 0.12f;
    case B3_OPEN_ROLLER: return 0.2f;
    case B3_OPEN_SHOP:   return 0.1f;
    default:             return 0.13f;
    }
}

/* The four reveals: the wall's thickness round the hole, from its face to depth r. */
static void reveals(B3Out *o, const Building3Mass *m, const B3Side *s, const B3Opening *op, float r)
{
    const Color c = op->kind == B3_OPEN_SHOP ? m->trim : b3_shade(m->wall, 0.92f);
    const float a0 = op->a0, a1 = op->a1, y0 = op->y0, y1 = op->y1, code = o->mat.plain;
    b3_quad(o, b3_side_pt(s, a0, y0, 0), b3_side_pt(s, a0, y1, 0), b3_side_pt(s, a0, y1, -r), b3_side_pt(s, a0, y0, -r),
            s->along, c, code, 0.0f);
    b3_quad(o, b3_side_pt(s, a1, y0, 0), b3_side_pt(s, a1, y1, 0), b3_side_pt(s, a1, y1, -r), b3_side_pt(s, a1, y0, -r),
            vec3_scale(s->along, -1.0f), c, code, 0.0f);
    b3_quad(o, b3_side_pt(s, a0, y1, 0), b3_side_pt(s, a1, y1, 0), b3_side_pt(s, a1, y1, -r), b3_side_pt(s, a0, y1, -r),
            vec3(0, -1, 0), c, code, 0.0f);
    b3_quad(o, b3_side_pt(s, a0, y0, 0), b3_side_pt(s, a1, y0, 0), b3_side_pt(s, a1, y0, -r), b3_side_pt(s, a0, y0, -r),
            vec3(0, 1, 0), c, code, 0.0f);
}

/* The glass at depth d: lit warm by night, or dark. */
static void pane(B3Out *o, const B3Side *s, const B3Opening *op, float y0, float y1, float d)
{
    const float glow = op->lit ? (op->kind == B3_OPEN_SHOP ? 5.2f : 4.0f) : 0.0f;
    face(o, s, op->a0, op->a1, y0, y1, d, op->lit ? B3_GLASS_LIT : B3_GLASS, o->mat.glass, glow);
}

/* A frame of width f round a0..a1, y0..y1 at depth d, and bars by 'style'. */
static void frame_and_bars(B3Out *o, const B3Side *s, const B3Opening *op, float d, Color c)
{
    const float a0 = op->a0, a1 = op->a1, y0 = op->y0, y1 = op->y1, w = a1 - a0, h = y1 - y0;
    const float f = op->kind == B3_OPEN_SHOP ? 0.09f : 0.07f, bar = 0.045f, code = o->mat.plain;
    face(o, s, a0, a0 + f, y0, y1, d, c, code, 0.0f);
    face(o, s, a1 - f, a1, y0, y1, d, c, code, 0.0f);
    face(o, s, a0 + f, a1 - f, y1 - f, y1, d, c, code, 0.0f);
    face(o, s, a0 + f, a1 - f, y0, y0 + f, d, c, code, 0.0f);
    int verticals = 0;
    float transom = -1.0f;
    switch (op->kind == B3_OPEN_WINDOW ? op->style : 255) {
    case BUILDING3_WINDOWS_SASH:     verticals = w > 1.15f ? 2 : 1; transom = y0 + h * 0.52f; break;
    case BUILDING3_WINDOWS_CASEMENT: verticals = w > 0.9f ? 1 : 0; transom = y1 - SDL_min(0.42f, h * 0.3f); break;
    case BUILDING3_WINDOWS_WIDE:     verticals = 2; transom = y1 - SDL_min(0.42f, h * 0.3f); break;
    case BUILDING3_WINDOWS_RIBBON:   verticals = (int)(w / 1.4f); break;
    case BUILDING3_WINDOWS_TALL:     verticals = 1; transom = y0 + h * 0.66f; break;
    case BUILDING3_WINDOWS_HIGH:     verticals = (int)(w / 1.2f); break;
    default: break;
    }
    if (op->kind == B3_OPEN_FRENCH) verticals = 1;
    if (op->kind == B3_OPEN_SHOP) {
        verticals = (int)(w / 2.2f);
        transom = y1 - 0.45f;
    }
    for (int i = 1; i <= verticals; i++) {
        const float a = a0 + w * (float)i / (float)(verticals + 1);
        face(o, s, a - bar * 0.5f, a + bar * 0.5f, y0 + f, y1 - f, d + 0.004f, c, code, 0.0f);
    }
    if (transom > y0) face(o, s, a0 + f, a1 - f, transom - bar * 0.5f, transom + bar * 0.5f, d + 0.006f, c, code, 0.0f);
}

/* A door's leaf at depth d: panelled with a fanlight over it, or glazed. */
static void door_leaf(B3Out *o, const B3Side *s, const B3Opening *op, float d)
{
    const float a0 = op->a0, a1 = op->a1, y0 = op->y0, y1 = op->y1;
    if (op->style == 2) {   /* glazed: a shop's or a block's door */
        pane(o, s, op, y0, y1, d);
        return;
    }
    const float fan = (y1 - y0) > 2.35f ? 0.4f : 0.0f;
    face(o, s, a0, a1, y0, y1 - fan, d, op->color, o->mat.slate, 0.0f);
    if (fan > 0.0f) pane(o, s, op, y1 - fan, y1, d);
    const float w = a1 - a0, h = y1 - fan - y0;   /* two raised panels on the leaf */
    const Color raised = b3_shade(op->color, 1.15f);
    b3_side_box(o, s, a0 + w * 0.2f, a1 - w * 0.2f, y0 + h * 0.1f, y0 + h * 0.42f, d, d + 0.02f, raised, o->mat.slate, 0.0f, false);
    b3_side_box(o, s, a0 + w * 0.2f, a1 - w * 0.2f, y0 + h * 0.52f, y0 + h * 0.9f, d, d + 0.02f, raised, o->mat.slate, 0.0f, false);
}

/* A roller door's slats at depth d, and its coil box over the opening. */
static void roller(B3Out *o, const Building3Mass *m, const B3Side *s, const B3Opening *op, float d)
{
    face(o, s, op->a0, op->a1, op->y0, op->y1, d, op->color, o->mat.metal, 0.0f);
    const Color rib = b3_shade(op->color, 0.8f);
    for (int i = 1; op->y0 + 0.3f * (float)i < op->y1 - 0.1f; i++) {
        const float y = op->y0 + 0.3f * (float)i;
        face(o, s, op->a0, op->a1, y - 0.02f, y + 0.02f, d + 0.012f, rib, o->mat.metal, 0.0f);
    }
    const float top = SDL_min(op->y1 + 0.5f, b3_wall_top(m) - 0.05f);
    if (top > op->y1 + 0.1f) {
        b3_side_box(o, s, op->a0 - 0.1f, op->a1 + 0.1f, op->y1, top, 0.0f, 0.32f, b3_shade(op->color, 0.9f), o->mat.metal, 0.0f, false);
    }
    face(o, s, op->a0 - 0.12f, op->a0, op->y0, op->y1, 0.03f, (Color){ 0.95f, 0.75f, 0.1f, 1 }, o->mat.plain, 0.0f);   /* guide posts */
    face(o, s, op->a1, op->a1 + 0.12f, op->y0, op->y1, 0.03f, (Color){ 0.95f, 0.75f, 0.1f, 1 }, o->mat.plain, 0.0f);
}

void b3_opening_near(B3Out *o, const Building3Mass *m, const B3Side *s, const B3Opening *op)
{
    const float r = recess(op);
    reveals(o, m, s, op, r);
    if (op->kind == B3_OPEN_ROLLER) {
        roller(o, m, s, op, -r);
        return;
    }
    if (op->kind == B3_OPEN_DOOR) {
        door_leaf(o, s, op, -r);
        frame_and_bars(o, s, op, -r + 0.03f, m->frame);
        if (op->y0 <= m->base + 0.01f && op->style != 2) {   /* a stone step out from the door */
            b3_side_box(o, s, op->a0 - 0.12f, op->a1 + 0.12f, op->y0, op->y0 + 0.13f, 0.0f, 0.34f, b3_stone(0), o->mat.plain, 0.0f, false);
        }
        return;
    }
    pane(o, s, op, op->y0, op->y1, -r);
    frame_and_bars(o, s, op, -r + 0.035f, op->kind == B3_OPEN_SHOP ? m->frame : op->color);
    if (op->kind != B3_OPEN_WINDOW) return;
    b3_side_box(o, s, op->a0 - 0.07f, op->a1 + 0.07f, op->y0 - 0.07f, op->y0, -0.02f, 0.07f, m->trim, o->mat.plain, 0.0f, false);
    const bool lintel = op->style == BUILDING3_WINDOWS_SASH || op->style == BUILDING3_WINDOWS_CASEMENT ||
                        op->style == BUILDING3_WINDOWS_TALL || op->style == BUILDING3_WINDOWS_WIDE;
    if (lintel && op->y1 + 0.16f < b3_wall_top(m) - 0.05f) {
        b3_side_box(o, s, op->a0 - 0.1f, op->a1 + 0.1f, op->y1, op->y1 + 0.16f, -0.01f, 0.02f, b3_shade(m->trim, 0.95f),
                    o->mat.plain, 0.0f, false);
    }
}

void b3_opening_flat(B3Out *o, const Building3Mass *m, const B3Side *s, const B3Opening *op)
{
    (void)m;
    const float d = 0.03f;
    switch (op->kind) {
    case B3_OPEN_DOOR:
        if (op->style == 2) pane(o, s, op, op->y0, op->y1, d);
        else face(o, s, op->a0, op->a1, op->y0, op->y1, d, op->color, o->mat.plain, 0.0f);
        break;
    case B3_OPEN_ROLLER:
        face(o, s, op->a0, op->a1, op->y0, op->y1, d, op->color, o->mat.metal, 0.0f);
        break;
    default:
        pane(o, s, op, op->y0, op->y1, d);
        break;
    }
}
