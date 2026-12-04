/* =============================================================================
 * defaults/game/ship.h: one unnamed craft, for a game with no craft to choose
 *
 * Found only when the game has no game/ship.h (the build's wrapper for it,
 * written by perdia_add_game, then names this file). The engine's launch
 * screen, save file and high-score tables speak of the craft the player
 * chooses; a game with nothing to choose (one hero, a walk on foot) leaves the
 * header out and gets this: ONE entry, always open, with no name, earned by
 * nothing and drawn as nothing. With GAME_FRONT_NO_LAUNCH it is never shown.
 *
 * Everything here is 'static inline' (each file that includes the header gets
 * its own copy the compiler may fold away; an unused one costs nothing and is
 * no warning) and the one ShipDef is a 'static const' inside ship_def: built
 * into the program, never freed, never changed. A game with craft of its own
 * writes its own game/ship.h with the same names (ARCHITECTURE.md, the contract).
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/events.h"
#include "core/math.h"
#include "render/art.h"
#include "render/renderer.h"

typedef enum ShipType {
    SHIP_ONLY,    /* the one entry: the player, whatever it is */
    SHIP_COUNT
} ShipType;

/* What the launch screen would print about a craft (its name and lines,
 * and the three numbers of its default line, states/launch_lines.h). */
typedef struct ShipDef {
    const char *name;         /* "": nothing to name */
    const char *about;        /* "" */
    const char *unlock_text;  /* "": always open */
    Color       color;        /* white */
    float       speed;        /* x the plain speed: 1 */
    float       shot_speed;   /* x the plain shot speed: 1 */
    int         extra_shots;  /* 0 */
} ShipDef;

/* The one entry, whatever 'type' is (a pointer into static memory: never freed). */
static inline const ShipDef *ship_def(ShipType type)
{
    (void)type;   /* "(void)x": unused on purpose, there is only one */
    static const ShipDef ONLY = { "", "", "", { 1.0f, 1.0f, 1.0f, 1.0f }, 1.0f, 1.0f, 0 };
    return &ONLY;
}

/* Nothing earns it: it is always open. */
static inline bool ship_unlocked_by(ShipType type, const GameEvent *e)
{
    (void)type; (void)e;
    return false;
}

/* Draws nothing: there is no craft to show. */
static inline void ship_draw(Renderer *r, const Art *art, ShipType type, Vec2 pos, float height, float tilt, float lit)
{
    (void)r; (void)art; (void)type; (void)pos; (void)height; (void)tilt; (void)lit;
}
