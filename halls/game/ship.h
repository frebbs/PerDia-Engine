/* =============================================================================
 * game/ship.h: the three ENGINES a walk through the halls starts with
 *
 * The engine's launch screen offers three "craft" (its word; this game's is
 * ENGINE, GAME_WORD_CRAFT in game/game_info.h):
 *
 *   RANGER   balanced, always open
 *   RUNNER   quicker on foot, less health (opened by finding the key)
 *   WARDEN   slower, more health and ammo (opened by reaching the exit)
 *
 * The table is data in code; its NUMBERS come from data/tuning.cfg (a column
 * per engine: ship_speed, ship_health, ship_ammo). The engine uses ShipType,
 * SHIP_BALANCED, SHIP_COUNT, ship_def (name, about, unlock_text, color),
 * ship_unlocked_by and ship_draw.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/events.h"
#include "core/math.h"
#include "render/renderer.h"
#include "render/art.h"

typedef enum ShipType {
    SHIP_BALANCED,   /* "RANGER" */
    SHIP_FAST,       /* "RUNNER" */
    SHIP_HEAVY,      /* "WARDEN" */
    SHIP_COUNT
} ShipType;

typedef struct ShipDef {
    const char *name;
    const char *about;
    const char *unlock_text;
    ArtId       art;
    Color       color;
    /* Filled in from the tuning file every time the row is read: */
    float speed;     /* x the walking speed */
    float health;    /* x tune.player_health */
    int   ammo;      /* rounds on top of tune.player_start_ammo */
} ShipDef;

/* The engine's row (an out-of-range type gives the ranger's): a static table, never freed. */
const ShipDef *ship_def(ShipType type);

/* True if event 'e' earns engine 'type': the runner on finding the key, the
 * warden on reaching the exit. Never from a cheated game or the demo. */
bool ship_unlocked_by(ShipType type, const GameEvent *e);

/* Draws engine 'type''s badge centred on 'pos', 'height' units tall (its picture if 'art' has one). */
void ship_draw(Renderer *r, const Art *art, ShipType type, Vec2 pos, float height, float tilt, float lit);
