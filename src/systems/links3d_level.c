/* =============================================================================
 * systems/links3d_level.c: a level text's links and lamps (see links3d_level.h)
 *
 * links3_from_level reads the link records TWICE, as the level reader does:
 * once making every link into a local and refusing at the first mistake,
 * then, only if all were good and all fit, adding them. So a bad line never
 * leaves half a level's links in the table.
 * ============================================================================= */
#include "systems/links3d_level.h"

#include <SDL3/SDL.h>

/* The event words' numbers (LINKS3_LEVEL_EVENTS' ids). */
enum { EV_USED, EV_ON, EV_OFF, EV_ENTERED, EV_LEFT, EV_OPENED, EV_CLOSED, EV_KILLED, EV_TAKEN, EV_ARRIVED, EV_START, EV_EVERY, EV_SIGNAL };

const Level3Word LINKS3_LEVEL_EVENTS[LINKS3_LEVEL_EVENT_COUNT] = {
    { "used", EV_USED },       { "on", EV_ON },         { "off", EV_OFF },       { "entered", EV_ENTERED }, { "left", EV_LEFT },
    { "opened", EV_OPENED },   { "closed", EV_CLOSED }, { "killed", EV_KILLED }, { "taken", EV_TAKEN },     { "arrived", EV_ARRIVED },
    { "start", EV_START },     { "every", EV_EVERY },   { "signal", EV_SIGNAL },
};

const Level3Word LINKS3_LEVEL_ACTS[LINKS3_LEVEL_ACT_COUNT] = {
    { "on", LINK3_ON },        { "open", LINK3_ON },     { "go", LINK3_ON },       { "wake", LINK3_ON },    { "fire", LINK3_ON },
    { "off", LINK3_OFF },      { "close", LINK3_OFF },   { "lock", LINK3_OFF },    { "home", LINK3_OFF },   { "hold", LINK3_OFF },
    { "disarm", LINK3_OFF },   { "toggle", LINK3_TOGGLE }, { "flip", LINK3_TOGGLE }, { "free", LINK3_FREE },  { "unlock", LINK3_FREE },
    { "release", LINK3_FREE }, { "arm", LINK3_FREE },    { "set", LINK3_SET },
};

const Level3Word LAMPS3_LEVEL_PATTERNS[LAMP3_PATTERN_COUNT] = {
    { "steady", LAMP3_STEADY }, { "flicker", LAMP3_FLICKER }, { "pulse", LAMP3_PULSE }, { "strobe", LAMP3_STROBE },
};

const Level3Key LINKS3_LEVEL_FIELDS[LINKS3_LEVEL_FIELD_COUNT] = {
    LEVEL3_KEY_NAME("source", LINKS3_FIELD_SOURCE),
    LEVEL3_KEY_WORD("event", LINKS3_FIELD_EVENT, LINKS3_LEVEL_EVENTS),
    LEVEL3_KEY_NAME("target", LINKS3_FIELD_TARGET),
    LEVEL3_KEY_WORD("act", LINKS3_FIELD_ACT, LINKS3_LEVEL_ACTS),
};

const Level3Key LINKS3_LEVEL_KEYS[LINKS3_LEVEL_KEY_COUNT] = {
    LEVEL3_KEY_NUMBERS("delay", LINKS3_KEY_DELAY, 1, 1), LEVEL3_KEY_NUMBERS("count", LINKS3_KEY_COUNT, 1, 1),
    LEVEL3_KEY_NUMBERS("every", LINKS3_KEY_EVERY, 1, 1), LEVEL3_KEY_NUMBERS("wait", LINKS3_KEY_WAIT, 1, 1),
    LEVEL3_KEY_NUMBERS("value", LINKS3_KEY_VALUE, 1, 1), LEVEL3_KEY_FLAG("repeat", LINKS3_KEY_REPEAT),
    LEVEL3_KEY_FLAG("toggles", LINKS3_KEY_TOGGLES),      LEVEL3_KEY_NAME("name", LINKS3_KEY_NAME),
};

/* ---- Names ------------------------------------------------------------------ */

bool links3_level_lights(const Level3 *level, const char *name, Link3Set *set)
{
    bool found = false;
    for (int i = 0; i < level->light_count; i++) {
        const Level3Light *g = &level->lights[i];
        const char *group = level3_value_text(g->values, g->value_count, LAMPS3_KEY_GROUP);
        if (SDL_strcmp(g->name, name) != 0 && SDL_strcmp(group, name) != 0) continue;
        link3_set_add(set, i);
        found = true;
    }
    return found;
}

/* The link the record named 'name' will be: 'first' plus its place among the link records. */
static bool find_link(const Level3 *level, int kind, const char *name, int first, Link3Set *set)
{
    int n = 0;
    for (int r = level3_find_record(level, kind, 0); r >= 0; r = level3_find_record(level, kind, r + 1), n++) {
        const Level3Record *rec = &level->records[r];
        if (SDL_strcmp(level3_value_text(rec->values, rec->value_count, LINKS3_KEY_NAME), name) != 0) continue;
        link3_set_add(set, first + n);
        return true;
    }
    return false;
}

/* What 'name' stands for: the built-in names first, then the game's. */
static Link3Thing resolve(const Level3 *level, int kind, const char *name, int first, Links3Find find, void *user, Link3Set *set)
{
    SDL_zerop(set);
    if (SDL_strcmp(name, "level") == 0) return LINK3_THING_LEVEL;
    if (find_link(level, kind, name, first, set)) return LINK3_THING_LINK;
    bool area = false;
    for (int a = level3_find_area(level, name, 0); a >= 0; a = level3_find_area(level, name, a + 1)) {
        link3_set_add(set, a);
        area = true;
    }
    if (area) return LINK3_THING_AREA;
    if (links3_level_lights(level, name, set)) return LINK3_THING_LAMP;
    Link3Thing thing = LINK3_THING_NONE;
    if (find != NULL && find(user, name, &thing, set)) return thing;
    return LINK3_THING_NONE;
}

/* ---- One line ------------------------------------------------------------------- */

/* The source an event word takes, and the kind of thing it needs. */
static Link3From source_of(int event, Link3Thing *needs)
{
    static const struct { Link3Thing thing; Link3From from; } TABLE[] = {
        [EV_USED] = { LINK3_THING_SWITCH, LINK3_FROM_SWITCH_USED }, [EV_ON] = { LINK3_THING_SWITCH, LINK3_FROM_SWITCH_ON },
        [EV_OFF] = { LINK3_THING_SWITCH, LINK3_FROM_SWITCH_OFF },   [EV_ENTERED] = { LINK3_THING_AREA, LINK3_FROM_AREA_ENTERED },
        [EV_LEFT] = { LINK3_THING_AREA, LINK3_FROM_AREA_LEFT },     [EV_OPENED] = { LINK3_THING_DOOR, LINK3_FROM_DOOR_OPENED },
        [EV_CLOSED] = { LINK3_THING_DOOR, LINK3_FROM_DOOR_CLOSED }, [EV_KILLED] = { LINK3_THING_WALKER, LINK3_FROM_WALKER_KILLED },
        [EV_TAKEN] = { LINK3_THING_PICKUP, LINK3_FROM_PICKUP_TAKEN }, [EV_ARRIVED] = { LINK3_THING_LIFT, LINK3_FROM_LIFT_ARRIVED },
        [EV_START] = { LINK3_THING_LEVEL, LINK3_FROM_START },       [EV_EVERY] = { LINK3_THING_LEVEL, LINK3_FROM_TIMER },
        [EV_SIGNAL] = { LINK3_THING_GAME, LINK3_FROM_GAME },
    };
    const int e = SDL_clamp(event, 0, (int)SDL_arraysize(TABLE) - 1);
    *needs = TABLE[e].thing;
    return TABLE[e].from;
}

/* The target kind a thing is, LINK3_TO_NONE for one that cannot be acted on. */
static Link3To target_of(Link3Thing thing)
{
    switch (thing) {
    case LINK3_THING_DOOR:   return LINK3_TO_DOOR;
    case LINK3_THING_SWITCH: return LINK3_TO_SWITCH;
    case LINK3_THING_LIFT:   return LINK3_TO_LIFT;
    case LINK3_THING_LAMP:   return LINK3_TO_LAMP;
    case LINK3_THING_WALKER: return LINK3_TO_WALKER;
    case LINK3_THING_LINK:   return LINK3_TO_LINK;
    case LINK3_THING_GAME:   return LINK3_TO_GAME;
    default:                 return LINK3_TO_NONE;
    }
}

/* True if 'act' means something to 'to' (the header's table of links3d.h). */
static bool act_fits(Link3To to, Link3Act act)
{
    if (to == LINK3_TO_WALKER) return act == LINK3_ON || act == LINK3_OFF || act == LINK3_FREE;
    if (to == LINK3_TO_LAMP) return act != LINK3_FREE;
    if (to == LINK3_TO_LINK) return act != LINK3_SET;
    return true;
}

/* The keys after the fields: when, how often, the value. */
static void read_keys(const Level3Record *rec, Link3 *l)
{
    const Level3Value *v = rec->values;
    const int n = rec->value_count;
    l->delay = SDL_max(0.0f, level3_value_number(v, n, LINKS3_KEY_DELAY, 0, 0.0f));
    l->count = (int)SDL_max(1.0f, level3_value_number(v, n, LINKS3_KEY_COUNT, 0, 1.0f));
    l->period = SDL_max(0.0f, level3_value_number(v, n, LINKS3_KEY_EVERY, 0, 0.0f));
    l->wait = SDL_max(0.0f, level3_value_number(v, n, LINKS3_KEY_WAIT, 0, 0.0f));
    l->value = (int)level3_value_number(v, n, LINKS3_KEY_VALUE, 0, 0.0f);
    l->mode = level3_value(v, n, LINKS3_KEY_TOGGLES) != NULL ? LINK3_TOGGLES
            : level3_value(v, n, LINKS3_KEY_REPEAT) != NULL ? LINK3_REPEAT : LINK3_ONCE;
}

/* Makes record 'rec' into '*out'. False: '*err' says why. */
static bool make_link(const Level3 *level, int kind, const Level3Record *rec, int first, Links3Find find, void *user,
                      Link3 *out, Level3Error *err)
{
    const char *src = level3_value_text(rec->values, rec->value_count, LINKS3_FIELD_SOURCE);
    const char *dst = level3_value_text(rec->values, rec->value_count, LINKS3_FIELD_TARGET);
    const int event = (int)level3_value_number(rec->values, rec->value_count, LINKS3_FIELD_EVENT, 0, 0.0f);
    const Link3Act act = (Link3Act)level3_value_number(rec->values, rec->value_count, LINKS3_FIELD_ACT, 0, 0.0f);
    Link3Thing needs;
    const Link3From from = source_of(event, &needs);
    Link3Set sources, targets;
    const Link3Thing s = resolve(level, kind, src, first, find, user, &sources);
    if (s == LINK3_THING_NONE) return level3_refuse(err, rec->line, "'link': nothing is named '%s'", src);
    if (s != needs) return level3_refuse(err, rec->line, "'link': '%s' cannot be %s", src, LINKS3_LEVEL_EVENTS[SDL_clamp(event, 0, LINKS3_LEVEL_EVENT_COUNT - 1)].word);
    const Link3Thing t = resolve(level, kind, dst, first, find, user, &targets);
    if (t == LINK3_THING_NONE) return level3_refuse(err, rec->line, "'link': nothing is named '%s'", dst);
    const Link3To to = target_of(t);
    if (to == LINK3_TO_NONE || !act_fits(to, act)) return level3_refuse(err, rec->line, "'link': '%s' cannot be acted on so", dst);
    *out = link3_make(from, -1, to, -1, act);
    out->any_source = needs == LINK3_THING_LEVEL;
    out->sources = sources;
    out->targets = targets;
    read_keys(rec, out);
    if (from == LINK3_FROM_TIMER && out->period <= 0.0f) return level3_refuse(err, rec->line, "'link': 'every' needs 'every <seconds>'");
    return true;
}

int links3_from_level(Links3 *ls, const Level3 *level, int record_kind, Links3Find find, void *user, Level3Error *err)
{
    Level3Error spare;
    if (err == NULL) err = &spare;
    const int first = ls->count;
    int n = 0;
    Link3 l;
    for (int r = level3_find_record(level, record_kind, 0); r >= 0; r = level3_find_record(level, record_kind, r + 1), n++) {
        if (!make_link(level, record_kind, &level->records[r], first, find, user, &l, err)) return -1;
    }
    if (first + n > LINKS3_MAX) {
        (void)level3_refuse(err, 0, "%d links do not fit the table (%d)", first + n, LINKS3_MAX);
        return -1;
    }
    for (int r = level3_find_record(level, record_kind, 0); r >= 0; r = level3_find_record(level, record_kind, r + 1)) {
        (void)make_link(level, record_kind, &level->records[r], first, find, user, &l, err);
        (void)links3_add(ls, &l);
    }
    return n;
}

/* ---- Lamps ------------------------------------------------------------------------ */

int lamps3_add_level(Lamps3 *ls, const Level3Light *g)
{
    const Color c = { g->r * g->strength, g->g * g->strength, g->b * g->strength, 1.0f };
    Depth3Lamp lamp = { .light = { g->pos, g->radius, c } };
    if (g->spot) {
        lamp.dir = g->dir;
        lamp.cone_inner = g->cone_inner;
        lamp.cone_outer = g->cone_outer;
    }
    const Level3Value *v = g->values;
    const int n = g->value_count;
    const int k = lamps3_add(ls, &lamp, level3_value(v, n, LAMPS3_KEY_OFF) == NULL);
    if (k < 0) return -1;
    Lamp3 *l = &ls->items[k];
    lamps3_set_pattern(ls, k, (Lamp3Pattern)level3_value_number(v, n, LAMPS3_KEY_PATTERN, 0, (float)LAMP3_STEADY));
    l->rate = SDL_max(0.0f, level3_value_number(v, n, LAMPS3_KEY_RATE, 0, l->rate));
    l->depth = SDL_clamp(level3_value_number(v, n, LAMPS3_KEY_DEPTH, 0, l->depth), 0.0f, 1.0f);
    l->fade = SDL_max(0.0f, level3_value_number(v, n, LAMPS3_KEY_FADE, 0, 0.0f));
    l->seed = (Uint32)g->line * 2654435761u;   /* its own flicker, from where it stands in the file */
    return k;
}
