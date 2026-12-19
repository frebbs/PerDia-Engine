/* =============================================================================
 * game/level_text.c: the halls' living parts, read from their level text
 *
 * data/halls.level (baked into the program: "baked/halls_level_file.h")
 * holds what responds: the lights, the closet's switch, the lookout's lift,
 * the store's area and the links between them. Each time the halls start,
 * level_text_load reads it with the reader of systems/level3d_text.h and
 * fills the World's engine systems from it, in the file's order: the
 * lights become lamps (lamps3_add_level: light i is lamp i), the areas
 * areas (area i is area i), the 'switch' and 'lift' things switches and
 * lifts, and the 'link' lines links (links3_from_level), whose names this
 * file resolves for the engine: the doors level.c built, and the things.
 *
 * The level's arrays are this file's, static: they are only read during
 * the load, and nothing in the World points at them (the World is plain
 * data). The rest of the halls stays C (game/level.c).
 * ============================================================================= */
#include "game/level_text.h"

#include <SDL3/SDL.h>
#include "systems/level3d_text.h"
#include "systems/links3d_level.h"
#include "baked/halls_level_file.h"   /* halls_level_file: data/halls.level as a string */

/* The game's words for its level text. */
enum { KIND_SWITCH, KIND_LIFT };
enum { KEY_SIZE, KEY_RISE, KEY_MODE, KEY_BUTTON };
enum { REC_LINK };

static const Level3Word LIFT_MODES[] = { { "called", LIFT3_CALLED }, { "ride", LIFT3_RIDE }, { "loop", LIFT3_LOOP } };
static const Level3Key SWITCH_KEYS[] = { LEVEL3_KEY_FLAG("button", KEY_BUTTON) };
static const Level3Key LIFT_KEYS[] = { LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 3, 3), LEVEL3_KEY_NUMBERS("rise", KEY_RISE, 1, 1),
                                       LEVEL3_KEY_WORD("mode", KEY_MODE, LIFT_MODES) };
static const Level3Kind KINDS[] = {
    { "switch", KIND_SWITCH, SWITCH_KEYS, (int)SDL_arraysize(SWITCH_KEYS) },
    { "lift", KIND_LIFT, LIFT_KEYS, (int)SDL_arraysize(LIFT_KEYS) },
};
static const Level3Key LIGHT_KEYS[] = { LAMPS3_LEVEL_LIGHT_KEYS };
static const Level3RecordKind RECORDS[] = { LINKS3_LEVEL_RECORD("link", REC_LINK) };
static const Level3Words WORDS = {
    .kinds = KINDS, .kind_count = (int)SDL_arraysize(KINDS),
    .light_keys = LIGHT_KEYS, .light_key_count = (int)SDL_arraysize(LIGHT_KEYS),
    .records = RECORDS, .record_count = (int)SDL_arraysize(RECORDS),
};

/* The reader's arrays: as many as the file needs, with room to spare. */
enum { MAX_THINGS = 16, MAX_LIGHTS = 24, MAX_AREAS = 8, MAX_RECORDS = 32 };
static Level3Thing  g_things[MAX_THINGS];
static Level3Light  g_lights[MAX_LIGHTS];
static Level3Area   g_areas[MAX_AREAS];
static Level3Record g_records[MAX_RECORDS];
static Level3       g_level;

/* Which switch or lift each thing became (-1: none), by thing index. */
static int g_made[MAX_THINGS];

/* The engine asks what a name is: the doors of level.c, then the things. */
static bool find_name(void *user, const char *name, Link3Thing *thing, Link3Set *set)
{
    (void)user;
    static const char *DOORS[] = { [LEVEL_HALL_DOOR] = "hall_door", [LEVEL_RED_DOOR] = "red_door", [LEVEL_CLOSET_DOOR] = "closet_door" };
    for (int d = 0; d < (int)SDL_arraysize(DOORS); d++) {
        if (SDL_strcmp(DOORS[d], name) != 0) continue;
        *thing = LINK3_THING_DOOR;
        link3_set_add(set, d);
        return true;
    }
    bool found = false;
    for (int i = level3_find_thing(&g_level, name, 0); i >= 0; i = level3_find_thing(&g_level, name, i + 1)) {
        if (g_made[i] < 0) continue;
        *thing = g_things[i].kind == KIND_SWITCH ? LINK3_THING_SWITCH : LINK3_THING_LIFT;
        link3_set_add(set, g_made[i]);
        found = true;
    }
    return found;
}

/* A 'lift' thing: its brush from its foot's middle and size, one stop 'rise' up. */
static int add_lift(Lifts3 *lifts, const Level3Thing *t)
{
    const Vec3 size = vec3(level3_thing_number(t, KEY_SIZE, 0, 2.0f), level3_thing_number(t, KEY_SIZE, 1, 0.3f),
                           level3_thing_number(t, KEY_SIZE, 2, 2.0f));
    const Vec3 lo = vec3(t->pos.x - size.x * 0.5f, t->pos.y, t->pos.z - size.z * 0.5f);
    const int k = lifts3_add(lifts, lo, vec3_add(lo, size), MAT_LIFT);
    if (k < 0) return -1;
    (void)lifts3_add_stop(lifts, k, vec3(0.0f, level3_thing_number(t, KEY_RISE, 0, 3.0f), 0.0f));
    lifts->items[k].mode = (Lift3Mode)level3_thing_number(t, KEY_MODE, 0, (float)LIFT3_CALLED);
    lifts->items[k].wait = 1.0f;
    return k;
}

static void make_things(World *w)
{
    for (int i = 0; i < g_level.thing_count; i++) {
        const Level3Thing *t = &g_things[i];
        if (t->kind == KIND_SWITCH) {
            const Switch3Kind kind = level3_thing_value(t, KEY_BUTTON) != NULL ? SWITCH3_BUTTON : SWITCH3_LEVER;
            g_made[i] = switches3_add(&w->switches, t->pos, t->yaw, kind);
        } else {
            g_made[i] = add_lift(&w->lifts, t);
        }
    }
}

bool level_text_load(World *w, char *error, size_t size)
{
    g_level = (Level3){ .things = g_things, .thing_max = MAX_THINGS, .lights = g_lights, .light_max = MAX_LIGHTS,
                        .areas = g_areas, .area_max = MAX_AREAS, .records = g_records, .record_max = MAX_RECORDS };
    lamps3_init(&w->lamps);
    switches3_init(&w->switches, NULL);
    lifts3_init(&w->lifts);
    areas3_init(&w->areas);
    links3_init(&w->links);
    Level3Error err = { 0 };
    bool ok = level3_parse(&g_level, halls_level_file, &WORDS, &err);
    if (ok && level3_dropped(&g_level) != 0) {
        ok = false;
        SDL_snprintf(err.message, sizeof err.message, "data/halls.level: an array of game/level_text.c is too small");
    }
    if (ok) {
        for (int i = 0; i < MAX_THINGS; i++) g_made[i] = -1;
        for (int i = 0; i < g_level.light_count; i++) (void)lamps3_add_level(&w->lamps, &g_lights[i]);
        for (int i = 0; i < g_level.area_count; i++) (void)areas3_add(&w->areas, g_areas[i].lo, g_areas[i].hi, BODY_PLAYER);
        make_things(w);
        ok = links3_from_level(&w->links, &g_level, REC_LINK, find_name, NULL, &err) >= 0;
    }
    if (!ok && error != NULL && size > 0) SDL_strlcpy(error, err.message, size);
    return ok;
}

const Level3 *level_text_level(void)
{
    return &g_level;
}
