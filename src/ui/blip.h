/* =============================================================================
 * ui/blip.h: one thing marked on a map or a radar
 *
 * A HUD map (ui/minimap.h) and a radar (ui/radar.h) both show things as
 * small squares: where the thing is in the world, its colour and how big
 * its square is. A game fills an array of HudBlip each frame (a fixed
 * array of its own, on the stack or static) and hands it over; the map
 * only reads it during the call.
 *
 * Used by orbit/ (its radar). A plain struct, no functions.
 *
 * Example (from orbit/game/hud_draw.c):
 *     HudBlip blips[FOE_MAX + PICKUP_MAX];   // a local array, gone when the function returns
 *     int count = 0;
 *     for (int i = 0; i < FOE_MAX; i++)
 *         if (w->foes[i].active)
 *             blips[count++] = (HudBlip){ .pos = w->foes[i].pos, .color = shapes_foe_color(w->foes[i].kind), .size = 7.0f };
 *     radar_blips(&radar, r, blips, count, &style);
 * ============================================================================= */
#pragma once

#include "render/renderer.h"   /* Color */
#include "render3d/math3d.h"   /* Vec3 */

/* One mark: a world place, a colour, a square's side. */
typedef struct HudBlip {
    Vec3  pos;     /* where it is in the world (a map uses x and z; a radar all three) */
    Color color;
    float size;    /* the square's side, screen units */
} HudBlip;
