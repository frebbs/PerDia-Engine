/* =============================================================================
 * game/ship.h: the one "craft" of the labs (the engine's launch screen asks)
 *
 * The engine's launch screen offers a game's craft (GAME_WORD_CRAFT names
 * them: here BENCH). The labs have one, always open, so the contract is met
 * and nothing more: ShipType, SHIP_BALANCED, SHIP_COUNT, ship_def (name,
 * about, unlock_text, color), ship_unlocked_by and ship_draw. The labs fire
 * no shots, so the launch screen's lines under the bench are their own
 * (labs_launch_lines, GAME_LAUNCH_LINES in game/game_info.h), and ShipDef
 * needs no speed or shot numbers.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/events.h"
#include "core/math.h"
#include "render/renderer.h"
#include "render/art.h"

typedef enum ShipType {
    SHIP_BALANCED,   /* "THE BENCH": the only one */
    SHIP_COUNT
} ShipType;

typedef struct ShipDef {
    const char *name;         /* on the launch screen and in the score tables */
    const char *about;        /* one line for the launch screen */
    const char *unlock_text;  /* how to earn it ("" for one that is always open) */
    ArtId       art;          /* its picture, if the file exists */
    Color       color;        /* its neon colour */
} ShipDef;

/* The craft's row (an out-of-range type gives the first one's): a pointer
 * into a static table, never free it. */
const ShipDef *ship_def(ShipType type);

/* Always false: the one craft is open from the start. */
bool ship_unlocked_by(ShipType type, const GameEvent *e);

/* Draws craft 'type' centred on 'pos', 'height' units tall, leaning by
 * 'tilt' (-1..1), lit by 'lit' (1 = normal): its picture, or its badge in
 * vectors. 'art' may be NULL. */
void ship_draw(Renderer *r, const Art *art, ShipType type, Vec2 pos, float height, float tilt, float lit);
