/* =============================================================================
 * game/ship.c: the one craft, and its badge (see ship.h)
 * ============================================================================= */

#include "game/ship.h"

#include <SDL3/SDL.h>   /* SDL_snprintf */
#include "game/game_info.h"   /* labs_launch_lines */
#include "game/lab.h"         /* lab_count */
#include "render/neon.h"

/* Names, texts and colours: design, so they stay in code. 'static const':
 * read-only, built into the program. */
static const ShipDef SHIPS[SHIP_COUNT] = {
    [SHIP_BALANCED] = { .name = "THE BENCH", .about = "EVERY LAB ON ONE BENCH", .unlock_text = "",
                        .art = ART_BADGE, .color = { 0.3f, 0.95f, 1.0f, 1.0f } },
};

const ShipDef *ship_def(ShipType type)
{
    return &SHIPS[(type >= 0 && type < SHIP_COUNT) ? type : SHIP_BALANCED];
}

bool ship_unlocked_by(ShipType type, const GameEvent *e)
{
    (void)type;
    (void)e;
    return false;
}

int labs_launch_lines(int ship, char lines[][LAUNCH_LINE_LEN], int max)
{
    (void)ship;   /* one bench: every craft number gets its lines */
    int n = 0;
    if (n < max) SDL_snprintf(lines[n++], LAUNCH_LINE_LEN, "LABS ON THE BENCH  %d", lab_count());
    if (n < max) SDL_snprintf(lines[n++], LAUNCH_LINE_LEN, "NO SHOTS: EACH LAB HAS ITS OWN CONTROLS");
    return n;
}

void ship_draw(Renderer *r, const Art *art, ShipType type, Vec2 pos, float height, float tilt, float lit)
{
    const ShipDef *def = ship_def(type);
    const Texture *tex = art_get(art, def->art);
    const Color c = color_scale(def->color, lit);
    if (tex != NULL) {
        renderer_sprite(r, tex, pos, height * (float)tex->width / (float)tex->height, height, tilt * 0.2f, c);
        return;
    }
    /* The badge: a square in a ring, as the HELLO lab's. */
    const float a = height * 0.5f;
    neon_ring(r, pos, a * 0.9f, 32, 3.0f, c);
    neon_ngon(r, pos, a * 0.6f, 4, tilt * 0.3f, 3.0f, c);
}
