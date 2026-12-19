/* =============================================================================
 * systems/spawn3d.c: the spawner's rules, its tick and its despawning
 * (systems/spawn3d.h; one attempt is in spawn3d_try.c)
 *
 * A tick is two passes over fixed arrays: every thing in the pool is looked
 * at once (has it gone, is it too far, does it burn), then the rules take
 * turns at the tick's attempts, starting with a different rule each tick.
 * ============================================================================= */

#include "systems/spawn3d.h"
#include "systems/spawn3d_internal.h"

#include <SDL3/SDL.h>

/* ---- The names (core/why.h) ---------------------------------------------------------- */

static const char *const CHOICES[] = { "SPAWN", "REFUSE", "WAIT", "DESPAWN" };

/* Each reason with the numbers its notes carry (spawn3_note's a, b, c). */
static const WhyReason REASONS[SPAWN3_REASON_COUNT] = {
    [SPAWN3_SPAWNED] = { "SPAWNED", { "group", "alive", "cap" } },
    [SPAWN3_NOT_THE_HOUR] = { "NOT_THE_HOUR", { "hour", "from", "to" } },
    [SPAWN3_DAYLIGHT] = { "DAYLIGHT", { "daylight", "min", "max" } },
    [SPAWN3_RULE_FULL] = { "RULE_FULL", { "alive", "cap", NULL } },
    [SPAWN3_ALL_FULL] = { "ALL_FULL", { "alive", "total_cap", NULL } },
    [SPAWN3_OUT_OF_BAND] = { "OUT_OF_BAND", { "distance", "near", "far" } },
    [SPAWN3_NO_GROUND] = { "NO_GROUND", { "x", "z", NULL } },
    [SPAWN3_TOO_NEAR] = { "TOO_NEAR", { "distance", "near", "player" } },
    [SPAWN3_WRONG_ZONE] = { "WRONG_ZONE", { "zone", "wanted", NULL } },
    [SPAWN3_TOO_DARK] = { "TOO_DARK", { "light", "min", NULL } },
    [SPAWN3_TOO_LIGHT] = { "TOO_LIGHT", { "light", "max", NULL } },
    [SPAWN3_IN_VIEW] = { "IN_VIEW", { "player", "distance", NULL } },
    [SPAWN3_AREA_FULL] = { "AREA_FULL", { "near_it", "area_cap", NULL } },
    [SPAWN3_REFUSED] = { "REFUSED", { "x", "z", NULL } },
    [SPAWN3_GONE_FAR] = { "GONE_FAR", { "distance", "despawn_far", "seconds" } },
    [SPAWN3_GONE_BURNED] = { "GONE_BURNED", { "sky_light", "burn_light", NULL } },
    [SPAWN3_GONE_OLDEST] = { "GONE_OLDEST", { "age_seconds", "alive", "cap" } },
    [SPAWN3_GONE_LOST] = { "GONE_LOST", { "slot", NULL, NULL } },
};

const WhyRule spawn3_why_rule = {
    "spawn", "rule", CHOICES, (int)SDL_arraysize(CHOICES), REASONS, SPAWN3_REASON_COUNT,
};

const char *spawn3_reason_name(int reason)
{
    if (reason < 0 || reason >= SPAWN3_REASON_COUNT) return "?";
    return REASONS[reason].name;
}

/* ---- Notes --------------------------------------------------------------------------- */

void spawn3_note(Spawn3 *s, int rule, int choice, int reason, Vec3 at, float a, float b, float c)
{
    why_note(&spawn3_why_rule, rule, choice, reason, a, b, c);   /* observed only: nothing reads it back */
    if (reason >= 0 && reason < SPAWN3_REASON_COUNT) s->outcomes[reason]++;
    /* The ring: an outcome of a rule already in it (the same rule, the same
     * reason) raises that note's repeats and moves its tick on instead of
     * taking another place, so the ring holds the last SPAWN3_RECENT
     * DIFFERENT outcomes, not one that repeats every tick eight times. */
    const Uint32 kept = SDL_min(s->recent_total, (Uint32)SPAWN3_RECENT);
    for (Uint32 i = 0; i < kept; i++) {
        Spawn3Note *k = &s->recent[i];
        if (k->rule == rule && k->reason == reason) {
            k->tick = s->tick;
            k->at = at;
            k->repeats++;
            return;
        }
    }
    Spawn3Note *n = &s->recent[s->recent_total % SPAWN3_RECENT];   /* field by field: its padding stays zeroed */
    n->tick = s->tick;
    n->rule = rule;
    n->reason = reason;
    n->repeats = 0;
    n->at = at;
    s->recent_total++;
}

const Spawn3Note *spawn3_recent(const Spawn3 *s, Uint32 age)
{
    if (age >= s->recent_total || age >= SPAWN3_RECENT) return NULL;
    return &s->recent[(s->recent_total - 1 - age) % SPAWN3_RECENT];
}

/* ---- Rules and the pool ------------------------------------------------------------------ */

Spawn3Rule spawn3_rule_default(int kind)
{
    return (Spawn3Rule){
        .kind = kind, .zone = SPAWN3_ANY_ZONE,
        .hour_from = 0.0f, .hour_to = 0.0f,
        .daylight_min = 0.0f, .daylight_max = 1.0f,
        .light_min = 0.0f, .light_max = 1.0f,
        .near = 16.0f, .far = 48.0f,
        .hidden = true, .recycle = false,
        .cap = 8, .area_cap = 0, .area_radius = 0.0f,
        .group_min = 1, .group_max = 1, .group_radius = 3.0f,
        .rate = 1.0f,
        .despawn_far = 64.0f, .despawn_after = 10.0f,
        .burn_light = 0.0f,
    };
}

Spawn3Config spawn3_config_default(void)
{
    return (Spawn3Config){ .total_cap = 256, .attempts_per_tick = 16, .view_cos = 0.5f, .view_range = 128.0f };
}

void spawn3_init(Spawn3 *s, const Spawn3Config *cfg, Uint64 seed)
{
    SDL_memset(s, 0, sizeof *s);   /* sizeof *s: the whole pool, every array in it */
    s->cfg = cfg != NULL ? *cfg : spawn3_config_default();
    s->cfg.total_cap = SDL_clamp(s->cfg.total_cap, 1, SPAWN3_MAX);
    s->cfg.attempts_per_tick = SDL_clamp(s->cfg.attempts_per_tick, 1, SPAWN3_ATTEMPTS_MAX);
    s->cfg.view_cos = SDL_clamp(s->cfg.view_cos, -1.0f, 1.0f);
    s->cfg.view_range = SDL_max(s->cfg.view_range, 0.0f);
    s->seed = seed;
}

int spawn3_add_rule(Spawn3 *s, const Spawn3Rule *rule)
{
    if (s->rule_count >= SPAWN3_RULES) return -1;
    /* A copy, FIELD BY FIELD into the slot spawn3_init zeroed: a struct
     * assignment may copy the padding after 'recycle' too, which holds
     * whatever was on the game's stack, and two equal spawners would then
     * differ byte for byte. The numbers are kept within their limits. */
    Spawn3Rule *r = &s->rules[s->rule_count];
    r->kind = rule->kind;
    r->zone = rule->zone;
    r->hour_from = rule->hour_from;
    r->hour_to = rule->hour_to;
    r->daylight_min = rule->daylight_min;
    r->daylight_max = rule->daylight_max;
    r->light_min = rule->light_min;
    r->light_max = rule->light_max;
    r->near = SDL_max(rule->near, 0.0f);
    r->far = SDL_max(rule->far, r->near);
    r->hidden = rule->hidden;
    r->recycle = rule->recycle;
    r->cap = SDL_clamp(rule->cap, 0, SPAWN3_MAX);
    r->area_cap = SDL_max(rule->area_cap, 0);
    r->area_radius = rule->area_radius;
    r->group_min = SDL_clamp(rule->group_min, 1, SPAWN3_GROUP_MAX);
    r->group_max = SDL_clamp(rule->group_max, r->group_min, SPAWN3_GROUP_MAX);
    r->group_radius = rule->group_radius;
    r->rate = SDL_max(rule->rate, 0.0f);
    r->despawn_far = rule->despawn_far;
    r->despawn_after = rule->despawn_after;
    r->burn_light = rule->burn_light;
    return s->rule_count++;
}

bool spawn3_rule_awake(const Spawn3Rule *rule, double hour, float daylight)
{
    if (daylight < rule->daylight_min || daylight > rule->daylight_max) return false;
    const double from = (double)rule->hour_from, to = (double)rule->hour_to;
    if (from == to) return true;                          /* every hour */
    if (from < to) return hour >= from && hour < to;
    return hour >= from || hour < to;                     /* past midnight: 20 .. 6 */
}

void spawn3_free_slot(Spawn3 *s, int slot)
{
    Spawn3Thing *t = &s->things[slot];
    s->counts[t->rule].alive--;
    s->counts[t->rule].despawned++;
    s->alive--;
    t->active = false;
}

void spawn3_despawn(Spawn3 *s, const Spawn3Game *g, int slot, int reason, float a, float b, float c)
{
    const Spawn3Thing *t = &s->things[slot];
    spawn3_note(s, t->rule, SPAWN3_CHOICE_DESPAWN, reason, t->pos, a, b, c);
    if (g != NULL && g->remove != NULL && reason != SPAWN3_GONE_LOST) g->remove(g->user, t->thing, reason);
    spawn3_free_slot(s, slot);
}

bool spawn3_forget(Spawn3 *s, int slot)
{
    if (slot < 0 || slot >= SPAWN3_MAX || !s->things[slot].active) return false;
    spawn3_despawn(s, NULL, slot, SPAWN3_GONE_LOST, (float)slot, 0.0f, 0.0f);
    return true;
}

void spawn3_shift(Spawn3 *s, Vec3 by)
{
    if (s == NULL) return;
    for (int i = 0; i < SPAWN3_MAX; i++) {
        if (s->things[i].active) s->things[i].pos = vec3_sub(s->things[i].pos, by);
    }
    const Uint32 kept = SDL_min(s->recent_total, (Uint32)SPAWN3_RECENT);   /* notes not yet written stay zero */
    for (Uint32 i = 0; i < kept; i++) s->recent[i].at = vec3_sub(s->recent[i].at, by);
}

void spawn3_clear(Spawn3 *s, const Spawn3Game *g)
{
    for (int i = 0; i < SPAWN3_MAX; i++) {
        if (!s->things[i].active) continue;
        if (g != NULL && g->remove != NULL) g->remove(g->user, s->things[i].thing, SPAWN3_GONE_LOST);
        spawn3_despawn(s, NULL, i, SPAWN3_GONE_LOST, (float)i, 0.0f, 0.0f);
    }
}

float spawn3_nearest_sq(const Spawn3Player *players, int n, Vec3 at, int *which)
{
    float best = 1.0e30f;   /* farther than any world: "no player" */
    int who = -1;
    for (int p = 0; p < n; p++) {
        const Vec3 d = vec3_sub(at, players[p].eye);
        const float d2 = vec3_dot(d, d);
        if (d2 < best) { best = d2; who = p; }
    }
    if (which != NULL) *which = who;
    return best;
}

/* ---- The tick --------------------------------------------------------------------------- */

/* Looks at thing 'slot' once: gone, too far for too long, burned. */
static void check_thing(Spawn3 *s, const Spawn3Game *g, int slot, const Spawn3Player *players, int n,
                        float daylight, float dt)
{
    Spawn3Thing *t = &s->things[slot];
    const Spawn3Rule *r = &s->rules[t->rule];
    if (g->where != NULL && !g->where(g->user, t->thing, &t->pos)) {
        spawn3_despawn(s, g, slot, SPAWN3_GONE_LOST, (float)slot, 0.0f, 0.0f);
        return;
    }
    const float d2 = spawn3_nearest_sq(players, n, t->pos, NULL);
    t->near_sq = d2;   /* kept for recycling: one look a tick, not one an attempt */
    if (r->despawn_far > 0.0f) {
        t->far_ticks = d2 > r->despawn_far * r->despawn_far ? t->far_ticks + 1 : 0;
        const float seconds = (float)t->far_ticks * dt;
        if (t->far_ticks > 0 && seconds >= r->despawn_after) {
            spawn3_despawn(s, g, slot, SPAWN3_GONE_FAR, SDL_sqrtf(d2), r->despawn_far, seconds);
            return;
        }
    }
    if (r->burn_light > 0.0f && daylight > 0.0f) {
        const Spawn3Light l = g->light != NULL ? g->light(g->user, t->pos) : (Spawn3Light){ 1.0f, 0.0f };
        const float sky = l.sky * daylight;
        if (sky >= r->burn_light) spawn3_despawn(s, g, slot, SPAWN3_GONE_BURNED, sky, r->burn_light, 0.0f);
    }
}

/* Why rule 'i' makes no attempt this tick (SPAWN3_SPAWNED: it may). */
static int rule_waits(const Spawn3 *s, int i, double hour, float daylight)
{
    const Spawn3Rule *r = &s->rules[i];
    if (!spawn3_rule_awake(r, hour, daylight)) {
        return daylight < r->daylight_min || daylight > r->daylight_max ? SPAWN3_DAYLIGHT : SPAWN3_NOT_THE_HOUR;
    }
    if (r->recycle) return SPAWN3_SPAWNED;   /* full or not, it makes room */
    if (s->counts[i].alive >= r->cap) return SPAWN3_RULE_FULL;
    if (s->alive >= s->cfg.total_cap) return SPAWN3_ALL_FULL;
    return SPAWN3_SPAWNED;
}

/* The numbers a wait is noted with. */
static void note_wait(Spawn3 *s, int i, int why, double hour, float daylight)
{
    const Spawn3Rule *r = &s->rules[i];
    const Vec3 none = vec3(0.0f, 0.0f, 0.0f);
    if (why == SPAWN3_NOT_THE_HOUR) spawn3_note(s, i, SPAWN3_CHOICE_WAIT, why, none, (float)hour, r->hour_from, r->hour_to);
    else if (why == SPAWN3_DAYLIGHT) spawn3_note(s, i, SPAWN3_CHOICE_WAIT, why, none, daylight, r->daylight_min, r->daylight_max);
    else if (why == SPAWN3_RULE_FULL) spawn3_note(s, i, SPAWN3_CHOICE_WAIT, why, none, (float)s->counts[i].alive, (float)r->cap, 0.0f);
    else spawn3_note(s, i, SPAWN3_CHOICE_WAIT, why, none, (float)s->alive, (float)s->cfg.total_cap, 0.0f);
}

/* How many attempts rule 'i' makes round one player this tick: the whole
 * part of rate x dt, and one more with the chance of what is left (a hash
 * of the tick: no running total to keep). */
static int attempts_for(const Spawn3 *s, int i, int player, float dt)
{
    const float n = s->rules[i].rate * dt;
    const float whole = SDL_floorf(n);
    const float u = spawn3_random01(s, i, player, SPAWN3_SALT_RATE);
    return (int)whole + (u < n - whole ? 1 : 0);
}

void spawn3_tick(Spawn3 *s, const Spawn3Game *g, const Spawn3Player *players, int player_count, double hour,
                 float daylight, float dt)
{
    s->tick++;
    s->attempts_last = 0;
    const int n = SDL_clamp(player_count, 0, SPAWN3_PLAYERS);
    for (int i = 0; i < SPAWN3_MAX; i++) {
        if (s->things[i].active) check_thing(s, g, i, players, n, daylight, dt);
    }
    if (s->rule_count == 0) return;
    s->first_rule = (int)(s->tick % (Uint64)s->rule_count);   /* a different rule goes first each tick */
    for (int k = 0; k < s->rule_count; k++) {
        const int i = (s->first_rule + k) % s->rule_count;
        const int why = rule_waits(s, i, hour, daylight);
        s->counts[i].waiting = why;
        if (why != SPAWN3_SPAWNED) {
            note_wait(s, i, why, hour, daylight);
            continue;
        }
        for (int q = 0; q < n; q++) {
            /* The players take turns too: under a tight budget the first player must not take it all. */
            const int p = (int)((s->tick + (Uint64)q) % (Uint64)n);
            const int tries = attempts_for(s, i, p, dt);
            for (int a = 0; a < tries && s->attempts_last < s->cfg.attempts_per_tick; a++) {
                s->attempts_last++;
                s->counts[i].attempts++;
                spawn3_try(s, g, i, players, n, p, daylight);
            }
        }
    }
}
