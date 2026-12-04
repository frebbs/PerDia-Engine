/* =============================================================================
 * systems/places2d.h: places of their own joined by doors, with a fade between
 *
 * For 2D games whose world is more than one map: the rooms of a house, the
 * streets of a town, the floors of a tower. Each PLACE is its own space
 * (its own Tilemap, physics/tilemap.h, or just its bounds); only one is
 * being played at a time. A DOOR is a rectangle in one place: a body that
 * walks into it is taken to ANOTHER place, to an arrival point there,
 * facing a given way. A door may need a KEY (a small number the game
 * names: "the brass key"); without it the door is locked and the body is
 * told so, once each time it walks up to it.
 *
 * THE TABLE (Places2) is the map of the whole world: places and doors
 * added once, when the game starts or a level loads, and only read
 * afterwards. places2_check is the pure question "which door is this box
 * touching?", for a game that runs its own transitions.
 *
 * THE TRIP (Travel2) is one body's way through the doors: which place it
 * is in, and the FADE when it goes through a door, ticked by
 * travel2_tick:
 *     IDLE      doors are checked; a door touched (and passable) starts...
 *     FADE_OUT  the screen darkens over 'out_time' seconds (fade 0 -> 1),
 *               then the place is SWAPPED (the ARRIVED step: the game puts
 *               the body at the door's arrival point, travel2's place is
 *               the new one) and
 *     DARK      the screen stays black 'dark_time' seconds (may be 0),
 *     FADE_IN   then lightens over 'in_time' (fade 1 -> 0), and IDLE again.
 * travel2_fade gives the 0..1 darkness between two ticks, for drawing;
 * places2_draw_fade draws it over the whole screen.
 *
 * THE RE-ARM RULE. An arrival point is usually just inside the door back
 * (a room's west door leads to the next room's east door), so the body
 * may arrive STANDING IN a door. Such a door does not take it straight
 * back: every door the body's box overlaps at its arrival is DISARMED, and
 * each is armed again once the box has left it. A door that is walked
 * into later works as usual.
 *
 * Pure rules: no drawing (but places2_draw_fade), no clock (dt counts the
 * time), fixed arrays, deterministic. The body's size is the box handed
 * in each tick (lo..hi, in the place's units); nothing is kept from it
 * but the doors it stands in on arrival.
 *
 * Ownership: a Places2 and a Travel2 are plain data the game owns (in its
 * World). Nothing here points anywhere: places and doors are numbers
 * (indexes into the table), a place's map is the game's own index into its
 * own array of Tilemaps ('map', -1 none). Out-parameters are written only
 * when a function returns true.
 *
 * Used by labs/ (the DOORS2D lab: three rooms, a locked door, a key). The
 * pattern: a table filled once; a Travel2 per body that travels (usually
 * the player only); each tick, travel2_tick with the body's box and keys,
 * and the step it returns turned into the game's sounds and moves.
 *
 * Example (from labs/game/lab_doors2d.c):
 *     places2_init(ps);
 *     const int hall = places2_add_place(ps, HALL_LO, HALL_HI, -1);
 *     const int study = places2_add_place(ps, STUDY_LO, STUDY_HI, -1);
 *     (void)places2_add_door(ps, hall, vec2(1420, 510), vec2(1460, 630), study, vec2(632, 570), vec2(1, 0), 0);
 *     travel2_start(&s->trip, hall, NULL);
 *     // each tick: no walking while the screen is dark, then the box to the trip
 *     if (!travel2_frozen(&s->trip)) walk(s, t->in, t->dt);
 *     take_step(s, t, travel2_tick(&s->trip, &s->places, lo, hi, s->keys, t->dt));
 *     // take_step turns the step into the lab's sounds and moves:
 *     case TRAVEL2_ARRIVED: {
 *         const Door2 *d = &s->places.doors[step.door];
 *         s->pos = s->prev_pos = d->arrive;   // both: the drawing does not slide it across the room
 *         if (d->facing.x != 0.0f || d->facing.y != 0.0f) s->facing = d->facing;
 *     // drawing: the room tr.place, then the fade over it
 *     places2_draw_fade(r, travel2_fade(&s->trip, alpha), FADE);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/math.h"
#include "physics/tilemap.h"
#include "render/renderer.h"

/* The table's fixed sizes (they size the arrays in a Places2). */
enum {
    PLACES2_MAX = 32,        /* places a table holds */
    DOORS2_MAX = 64,         /* doors a table holds (Travel2's disarmed set has a bit for each) */
    PLACES2_KEYS = 32,       /* key numbers 0..31: 0 is no key (an open door), 1..31 the game's keys */
};

/* A set of keys a body holds: bit k is key k. */
typedef Uint32 Keys2;

/* 'set' with key 'key' added (a key picked up). A key outside
 * 1..PLACES2_KEYS - 1 (0 included) leaves the set as it was. Returns the
 * new set by value: write it back (s->keys = keys2_with(s->keys, k)). */
static inline Keys2 keys2_with(Keys2 set, int key)
{
    return (key > 0 && key < PLACES2_KEYS) ? (set | (1u << key)) : set;
}

/* True if 'set' holds key 'key'. Key 0 (no key needed) is always held; a
 * key out of range never is. */
static inline bool keys2_has(Keys2 set, int key)
{
    return key <= 0 || (key < PLACES2_KEYS && (set & (1u << key)) != 0);
}

/* One place of the table (Places2.places): a space of its own. */
typedef struct Place2 {
    bool active;
    Vec2 lo, hi;             /* its bounds: top-left and bottom-right, in its own units */
    int  map;                /* the game's index of its Tilemap, -1 none (the bounds are the place) */
} Place2;

/* One door of the table (Places2.doors): a rectangle in place 'place'
 * leading to point 'arrive' in place 'to'. */
typedef struct Door2 {
    bool active;
    int  place;              /* where it is */
    Vec2 lo, hi;             /* its rectangle there: a box overlapping it goes through */
    int  to;                 /* the place it leads to */
    Vec2 arrive;             /* where a body is put in 'to' (its middle) */
    Vec2 facing;             /* the way it faces on arrival; (0, 0): as it was */
    int  key;                /* 0 open, 1..PLACES2_KEYS - 1 the key it needs (locked without it) */
} Door2;

/* The places and the doors between them: fixed arrays, plain data. */
typedef struct Places2 {
    Place2 places[PLACES2_MAX];
    int    place_count;      /* places[0 .. place_count - 1] were added */
    Door2  doors[DOORS2_MAX];
    int    door_count;
    int    dropped;          /* places or doors refused (full, or a bad place number): should stay 0 */
} Places2;

/* Empties the table. */
void places2_init(Places2 *ps);

/* Adds a place with bounds lo..hi (top-left, bottom-right) and the game's
 * map index 'map' (-1: none). Returns its number, -1 if the table is full. */
int places2_add_place(Places2 *ps, Vec2 lo, Vec2 hi, int map);

/* Adds a place whose bounds are Tilemap 'm''s cells (its origin to its far
 * corner), 'map' the game's index of 'm' in its own array. 'm' is only
 * read during the call. Returns its number, -1 if full. */
int places2_add_place_map(Places2 *ps, const Tilemap *m, int map);

/* Adds a door: rectangle lo..hi in place 'place', leading to point
 * 'arrive' in place 'to', the body turned to 'facing' ((0, 0): not turned),
 * needing key 'key' (0: none). Returns its number, -1 if full or if either
 * place is not in the table. */
int places2_add_door(Places2 *ps, int place, Vec2 lo, Vec2 hi, int to, Vec2 arrive, Vec2 facing, int key);

/* What a box is touching (places2_check's answer). */
typedef struct Place2Touch {
    int  door;               /* the door, -1 none */
    bool locked;             /* true: it needs a key the body does not hold */
} Place2Touch;

/* Which door of place 'place' the box lo..hi overlaps (only touching an
 * edge does not count), skipping the doors whose bit is set in 'skip'
 * (bit k: door k; 0 skips none). The first in the table's order wins, but
 * a door the body may pass (holding 'keys') wins over a locked one. Pure:
 * reads the table only. {-1, false} when none. */
Place2Touch places2_check(const Places2 *ps, int place, Vec2 lo, Vec2 hi, Keys2 keys, Uint64 skip);

/* The set of doors of 'place' the box lo..hi overlaps, bit k for door k
 * (what travel2 disarms on arrival). */
Uint64 places2_doors_touching(const Places2 *ps, int place, Vec2 lo, Vec2 hi);

/* 'pos' moved the least so that a square of half-size 'half' centred on it
 * is inside place 'place''s bounds (a place smaller than the square: its
 * middle). For a place of bounds only; a place with a map keeps a body in
 * with tilemap_move. 'pos' unchanged for a place not in the table. */
Vec2 places2_keep_inside(const Places2 *ps, int place, Vec2 pos, float half);

/* The middle of door 'k''s rectangle ((0, 0) for a 'k' not in the table). */
Vec2 places2_door_center(const Places2 *ps, int k);

/* Where a trip is in its passage through a door (Travel2.phase). */
typedef enum Travel2Phase {
    TRAVEL2_IDLE,            /* in a place, doors checked */
    TRAVEL2_FADE_OUT,        /* going through a door: darkening */
    TRAVEL2_DARK,            /* swapped, the screen black */
    TRAVEL2_FADE_IN,         /* in the new place, lightening */
} Travel2Phase;

/* What a tick of a trip did (Travel2Step.kind): one at most a tick. */
typedef enum Travel2StepKind {
    TRAVEL2_NOTHING,
    TRAVEL2_LOCKED,          /* the body walked up to a locked door (once a visit) */
    TRAVEL2_LEAVING,         /* it went into a door: the fade out starts */
    TRAVEL2_ARRIVED,         /* the place is swapped: put the body at the door's 'arrive' now */
    TRAVEL2_SETTLED,         /* the fade in ended: IDLE again */
} Travel2StepKind;

/* One tick's step: what happened and at which door (-1 for NOTHING). */
typedef struct Travel2Step {
    Travel2StepKind kind;
    int door;
} Travel2Step;

/* The fade's times, seconds (travel2_config_default gives the engine's). */
typedef struct Travel2Config {
    float out_time;          /* darkening, > 0 */
    float dark_time;         /* black between, >= 0 */
    float in_time;           /* lightening, > 0 */
} Travel2Config;

/* The engine's times: 0.25 s out, 0.1 s black, 0.3 s in. Returned by value. */
Travel2Config travel2_config_default(void);

/* One body's trip through the places: plain data the game owns. */
typedef struct Travel2 {
    Travel2Config cfg;
    int          place;      /* the place it is in now (the new one from the ARRIVED tick on) */
    Travel2Phase phase;
    float        clock;      /* seconds into the phase */
    int          door;       /* the door being gone through, -1 when IDLE */
    int          bumped;     /* the locked door it was told of on this visit, -1 none */
    Uint64       disarmed;   /* doors it arrived standing in, not armed until it leaves them (bit k: door k) */
    float        fade, prev_fade;   /* 0 clear .. 1 black, now and a tick ago */
} Travel2;

/* Starts a trip in place 'place', IDLE and clear, with the times 'cfg'
 * (NULL: the defaults; copied). Times below their least (out and in at
 * least 0.001 s, dark at least 0) are raised to it. */
void travel2_start(Travel2 *tr, int place, const Travel2Config *cfg);

/* One tick of the trip of a body with box lo..hi (in its place's units)
 * holding 'keys'. IDLE: re-arms the disarmed doors it has left, then a
 * passable door touched starts the fade (LEAVING), a locked one is told
 * once a visit (LOCKED). Fading: the clock runs; at the end of the fade
 * out the place is swapped (ARRIVED): the doors a box of the same size
 * standing at the arrival point overlaps are disarmed. Doors are not
 * checked while fading. The table is only read. */
Travel2Step travel2_tick(Travel2 *tr, const Places2 *ps, Vec2 lo, Vec2 hi, Keys2 keys, float dt);

/* True while going through a door (any phase but IDLE). A game usually
 * stops the body's moves while the screen is dark (travel2_frozen). */
bool travel2_busy(const Travel2 *tr);

/* True in FADE_OUT and DARK: the body should not move (it is leaving, or
 * not yet put at its arrival). In FADE_IN it may already walk. */
bool travel2_frozen(const Travel2 *tr);

/* The darkness between the last tick and this one ('alpha' 0..1): 0 clear,
 * 1 black, for drawing. */
float travel2_fade(const Travel2 *tr, float alpha);

/* Draws the fade: a rectangle of 'color' (black, usually) covering the whole 1920 x 1080
 * screen (and a margin round it, for a shaken screen), as opaque as 'fade'
 * (0: nothing drawn; colours are premultiplied, so its red, green and blue
 * are scaled with it). Draw it after the place, before the HUD that stays. */
void places2_draw_fade(Renderer *r, float fade, Color color);
