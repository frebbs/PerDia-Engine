/* =============================================================================
 * systems/links3d_level.h: a level text's links and living lamps, read into
 * the engine's tables
 *
 * A level written as text (systems/level3d_text.h, docs/level_format.md)
 * names its things; its LINK lines say what drives what, by those names:
 *
 *     link  hall_switch  used     closet_door  open                 # a switch opens a door
 *     link  store        entered  store_lamps  on   once            # an area lights a group of lamps
 *     link  guards       killed   vault        open  count 3        # the third of the named walkers
 *     link  level        every    beacon       toggle  every 2 repeat
 *     link  lever        used     gate         toggle  toggles  delay 0.5  name gate_link
 *
 * The reader knows no 'link' word of its own: a game puts the engine's
 * record kind into its own records table, under the word and number it
 * likes (LINKS3_LEVEL_RECORD), and after a good read hands the level to
 * links3_from_level, which resolves every name and adds a link (systems/
 * links3d.h) for each line, in the file's order.
 *
 * THE LINE: four fields, then keys in any order.
 *   <source name> <event> <target name> <act>
 *   events: used, on, off (a switch); entered, left (an area); opened,
 *           closed (a door); killed (walkers); taken (pickups); arrived (a
 *           lift); start, every (the source name 'level': the first tick,
 *           a timer); signal (a game's own source)
 *   acts:   on, open, go, wake, fire (ON); off, close, lock, home, hold,
 *           disarm (OFF); toggle; free, unlock, release, arm (FREE); set
 *   keys:   delay <s>  count <n>  every <s>  wait <s>  value <n>
 *           repeat | toggles (else once)  name <word> (other links' target)
 * NAMES are resolved in this order: 'level'; a link's own 'name'; the
 * level's AREAS (every area of that name: area index i is the Areas3's
 * index i, so add the level's areas in its order); its LIGHTS by 'name' or
 * by their 'group' key (light index i is the Lamps3's index i: add the
 * level's lights in its order, lamps3_add_level); then the GAME's callback
 * (Links3Find), which knows what its things became: a door, a switch, a
 * lift, walkers, pickups, or a target of its own (LINK3_THING_GAME, its own
 * numbers, which reach it as Link3Events). A name nothing knows, or an
 * event or act its thing cannot take, is a mistake on its line.
 *
 * LIGHTS. The keys a 'light' line takes for a living lamp (LAMPS3_LEVEL_
 * LIGHT_KEYS, put into the game's light_keys table): off (it starts dark),
 * pattern steady|flicker|pulse|strobe, rate <n>, depth <0..1>, fade <s>,
 * group <word>. lamps3_add_level turns one level light into a lamp.
 *
 * Nothing here is kept: the level, the tables and the callback are only
 * read during the calls. The key numbers are the engine's (LINKS3_KEY_...,
 * LAMPS3_KEY_...): a game's own keys use other numbers.
 *
 * Example (from halls/game/level_text.c):
 *     static const Level3Key LIGHT_KEYS[] = { LAMPS3_LEVEL_LIGHT_KEYS };
 *     static const Level3RecordKind RECORDS[] = { LINKS3_LEVEL_RECORD("link", REC_LINK) };
 *     ...
 *     for (int i = 0; i < g_level.light_count; i++) (void)lamps3_add_level(&w->lamps, &g_lights[i]);
 *     ok = links3_from_level(&w->links, &g_level, REC_LINK, find_name, NULL, &err) >= 0;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "systems/lamps3d.h"
#include "systems/level3d_text.h"
#include "systems/links3d.h"

/* The engine's key numbers (a game's own keys must not use 0x4C00 .. 0x4CFF). */
enum {
    LINKS3_FIELD_SOURCE = 0x4C00, LINKS3_FIELD_EVENT, LINKS3_FIELD_TARGET, LINKS3_FIELD_ACT,
    LINKS3_KEY_DELAY, LINKS3_KEY_COUNT, LINKS3_KEY_EVERY, LINKS3_KEY_WAIT, LINKS3_KEY_VALUE,
    LINKS3_KEY_REPEAT, LINKS3_KEY_TOGGLES, LINKS3_KEY_NAME,
    LAMPS3_KEY_OFF = 0x4C40, LAMPS3_KEY_PATTERN, LAMPS3_KEY_RATE, LAMPS3_KEY_DEPTH, LAMPS3_KEY_FADE, LAMPS3_KEY_GROUP,
};

/* The words of the line's event and act fields, and the light's patterns
 * (the arrays the tables below point at; sized here so sizeof counts them). */
enum { LINKS3_LEVEL_EVENT_COUNT = 13, LINKS3_LEVEL_ACT_COUNT = 18, LINKS3_LEVEL_FIELD_COUNT = 4, LINKS3_LEVEL_KEY_COUNT = 8 };
extern const Level3Word LINKS3_LEVEL_EVENTS[LINKS3_LEVEL_EVENT_COUNT];
extern const Level3Word LINKS3_LEVEL_ACTS[LINKS3_LEVEL_ACT_COUNT];
extern const Level3Word LAMPS3_LEVEL_PATTERNS[LAMP3_PATTERN_COUNT];
extern const Level3Key  LINKS3_LEVEL_FIELDS[LINKS3_LEVEL_FIELD_COUNT];
extern const Level3Key  LINKS3_LEVEL_KEYS[LINKS3_LEVEL_KEY_COUNT];

/* A row of a game's Level3RecordKind table: the link line under 'word'
 * (normally "link"), its records numbered 'id' (the game's). */
#define LINKS3_LEVEL_RECORD(word, id) \
    { (word), (id), LINKS3_LEVEL_FIELDS, LINKS3_LEVEL_FIELD_COUNT, LINKS3_LEVEL_KEYS, LINKS3_LEVEL_KEY_COUNT }

/* The rows of a light-key table for living lamps (a game may add its own after them). */
#define LAMPS3_LEVEL_LIGHT_KEYS                                                                              \
    LEVEL3_KEY_FLAG("off", LAMPS3_KEY_OFF), LEVEL3_KEY_WORD("pattern", LAMPS3_KEY_PATTERN, LAMPS3_LEVEL_PATTERNS), \
    LEVEL3_KEY_NUMBERS("rate", LAMPS3_KEY_RATE, 1, 1), LEVEL3_KEY_NUMBERS("depth", LAMPS3_KEY_DEPTH, 1, 1),        \
    LEVEL3_KEY_NUMBERS("fade", LAMPS3_KEY_FADE, 1, 1), LEVEL3_KEY_NAME("group", LAMPS3_KEY_GROUP)

/* What a name stands for (the answer of a Links3Find). */
typedef enum Link3Thing {
    LINK3_THING_NONE,
    LINK3_THING_DOOR,
    LINK3_THING_SWITCH,
    LINK3_THING_AREA,
    LINK3_THING_LIFT,
    LINK3_THING_LAMP,
    LINK3_THING_WALKER,
    LINK3_THING_PICKUP,
    LINK3_THING_LINK,
    LINK3_THING_GAME,      /* the game's own: its numbers in the set */
    LINK3_THING_LEVEL,     /* 'level': start and every */
} Link3Thing;

/* The game's answer for a name the engine does not know: what it is and
 * which indices of its system (a name several things share gives them all).
 * False: the game knows no such name. '*set' is zeroed before the call. */
typedef bool (*Links3Find)(void *user, const char *name, Link3Thing *thing, Link3Set *set);

/* Adds a link for every record of kind 'record_kind' in 'level', in the
 * file's order, names resolved (above; 'find' may be NULL). Returns how
 * many were added; -1 on a mistake ('*err', may be NULL, says the line and
 * why), and then the table is as it was. */
int links3_from_level(Links3 *ls, const Level3 *level, int record_kind, Links3Find find, void *user, Level3Error *err);

/* Adds level light 'light' to 'ls' as a lamp: its place, reach, colour
 * times strength and a spot's cone, and the keys above (on unless 'off').
 * Returns its index, -1 if full. */
int lamps3_add_level(Lamps3 *ls, const Level3Light *light);

/* The lamps of 'level' named 'name' or in the group 'name' (light index i
 * is bit i). False when none is. */
bool links3_level_lights(const Level3 *level, const char *name, Link3Set *set);
