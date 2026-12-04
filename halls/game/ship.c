/* =============================================================================
 * game/ship.c: the engine table, how each is earned, and its badge (see ship.h)
 * ============================================================================= */
#include "game/ship.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/tuning.h"
#include "game/game_info.h"   /* halls_launch_lines */
#include "render/neon.h"

/* Names, texts, pictures and colours: design, so they stay in code. */
static ShipDef SHIPS[SHIP_COUNT] = {
    [SHIP_BALANCED] = { .name = "RANGER", .about = "BALANCED. A GOOD FIRST WALK", .unlock_text = "",
                        .art = ART_SHIP_A, .color = { 0.3f, 0.95f, 1.0f, 1.0f } },
    [SHIP_FAST] = { .name = "RUNNER", .about = "QUICK ON FOOT. LESS HEALTH", .unlock_text = "FIND THE RED KEY TO UNLOCK",
                    .art = ART_SHIP_B, .color = { 0.55f, 1.0f, 0.45f, 1.0f } },
    [SHIP_HEAVY] = { .name = "WARDEN", .about = "SLOW. MORE HEALTH AND AMMO", .unlock_text = "REACH THE EXIT TO UNLOCK",
                     .art = ART_SHIP_C, .color = { 1.0f, 0.65f, 0.25f, 1.0f } },
};

static const ShipDef *row(int i)
{
    ShipDef *p = &SHIPS[i];
    p->speed = tune.ship_speed[i];
    p->health = tune.ship_health[i];
    p->ammo = tune.ship_ammo[i];
    return p;
}

const ShipDef *ship_def(ShipType type)
{
    return row((type >= 0 && type < SHIP_COUNT) ? (int)type : (int)SHIP_BALANCED);
}

bool ship_unlocked_by(ShipType type, const GameEvent *e)
{
    if (e->cheated) return false;
    switch (type) {
    case SHIP_FAST:  return e->type == EVT_KEY_TAKEN;
    case SHIP_HEAVY: return e->type == EVT_WAVE_CLEARED;
    case SHIP_BALANCED:
    case SHIP_COUNT:
    default:         return false;
    }
}

int halls_launch_lines(int ship, char lines[][LAUNCH_LINE_LEN], int max)
{
    if (max < 1) return 0;
    const ShipDef *def = ship_def((ShipType)ship);
    snprintf(lines[0], LAUNCH_LINE_LEN, "HEALTH %d   SPEED %d%%   AMMO %d", (int)((float)tune.player_health * def->health + 0.5f),
             (int)(def->speed * 100.0f + 0.5f), tune.player_start_ammo + def->ammo);
    return 1;
}

void ship_draw(Renderer *r, const Art *art, ShipType type, Vec2 pos, float height, float tilt, float lit)
{
    const ShipDef *def = ship_def(type);
    const Texture *tex = art_get(art, def->art);
    if (tex != NULL) {
        const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
        renderer_sprite(r, tex, pos, height * (float)tex->width / (float)tex->height, height, tilt * 0.2f, color_scale(white, lit));
        return;
    }
    /* A badge: a shield outline with a figure in it, wider for the warden, leaner for the runner. */
    const float a = height * 0.5f, k = type == SHIP_HEAVY ? 1.15f : type == SHIP_FAST ? 0.8f : 1.0f;
    const Vec2 shield[6] = { { -0.7f * k * a, -0.8f * a }, { 0.7f * k * a, -0.8f * a }, { 0.75f * k * a, 0.1f * a },
                             { 0.0f, 0.95f * a }, { -0.75f * k * a, 0.1f * a }, { -0.7f * k * a, -0.8f * a } };
    const Color c = color_scale(def->color, lit);
    neon_poly(r, shield, 5, pos, tune.vector_line_width, c);
    neon_ring(r, vec2(pos.x, pos.y - 0.38f * a), 0.16f * a, 12, tune.vector_line_width, c);
    renderer_line(r, vec2(pos.x, pos.y - 0.2f * a), vec2(pos.x, pos.y + 0.3f * a), tune.vector_line_width, c);
    renderer_line(r, vec2(pos.x - 0.32f * k * a, pos.y - 0.02f * a), vec2(pos.x + 0.32f * k * a, pos.y - 0.02f * a), tune.vector_line_width, c);
    renderer_line(r, vec2(pos.x, pos.y + 0.3f * a), vec2(pos.x - 0.22f * a, pos.y + 0.66f * a), tune.vector_line_width, c);
    renderer_line(r, vec2(pos.x, pos.y + 0.3f * a), vec2(pos.x + 0.22f * a, pos.y + 0.66f * a), tune.vector_line_width, c);
}
