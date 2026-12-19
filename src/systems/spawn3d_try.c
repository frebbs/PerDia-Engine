/* =============================================================================
 * systems/spawn3d_try.c: one attempt of a spawner's rule (systems/spawn3d.h)
 *
 * An attempt picks a spot in the band round its player, asks the game for
 * the ground there, checks the spot against every rule of "where" (each
 * refusal noted with its reason), makes room if the rule recycles, and
 * spawns a group there. Only additions, multiplications, comparisons and
 * square roots make the spot: the same on every machine.
 * ============================================================================= */

#include "systems/spawn3d_internal.h"

#include <SDL3/SDL.h>

/* Tries of a spot in the square round the player before the attempt gives
 * up (each try is two hashes, no callback): a ring of near = far / 2
 * covers 59 % of its square, so four tries miss under 3 % of the time. */
enum { SPOT_TRIES = 4 };

/* A spot in the ring 'near' .. 'far' round 'centre' (sideways: x and z),
 * by trying points in the square round it until one is in the ring (no
 * angle, so no sine or cosine). False when every try missed. */
static bool pick_in_band(const Spawn3 *s, int rule, int index, Vec3 centre, float near, float far, Vec3 *at)
{
    for (int k = 0; k < SPOT_TRIES; k++) {
        const float u = spawn3_random01(s, rule, index * 2 * SPOT_TRIES + 2 * k, SPAWN3_SALT_SPOT) * 2.0f - 1.0f;
        const float v = spawn3_random01(s, rule, index * 2 * SPOT_TRIES + 2 * k + 1, SPAWN3_SALT_SPOT) * 2.0f - 1.0f;
        const float dx = u * far, dz = v * far;
        const float d2 = dx * dx + dz * dz;
        if (d2 >= near * near && d2 <= far * far) {
            *at = vec3(centre.x + dx, centre.y, centre.z + dz);
            return true;
        }
    }
    return false;
}

/* True when a player sees 'at': in its view's cone and range, and (when
 * the game says) with nothing between. '*who' and '*dist' say which and how
 * far. */
static bool seen(const Spawn3 *s, const Spawn3Game *g, const Spawn3Player *players, int n, Vec3 at, int *who, float *dist)
{
    for (int p = 0; p < n; p++) {
        const Vec3 d = vec3_sub(at, players[p].eye);
        const float d2 = vec3_dot(d, d);
        if (s->cfg.view_range > 0.0f && d2 > s->cfg.view_range * s->cfg.view_range) continue;
        const float look = vec3_length(players[p].look);
        const float len = SDL_sqrtf(d2);
        if (look <= 0.0f || len <= 0.0f) continue;
        if (vec3_dot(d, players[p].look) < s->cfg.view_cos * len * look) continue;   /* outside the cone */
        if (g->sees != NULL && !g->sees(g->user, p, at)) continue;                    /* a wall between */
        *who = p;
        *dist = len;
        return true;
    }
    return false;
}

/* Checks 'spot' (on the ground already) against rule 'rule''s band round
 * player 'origin' and its zone, light and view. Returns SPAWN3_SPAWNED when
 * it passes, else the reason, with the numbers for the note in 'num'. */
static int check_spot(const Spawn3 *s, const Spawn3Game *g, int rule, const Spawn3Player *players, int n, int origin,
                      Vec3 spot, float daylight, float num[3])
{
    const Spawn3Rule *r = &s->rules[rule];
    int who;
    const float d2 = spawn3_nearest_sq(players, n, spot, &who);
    if (d2 < r->near * r->near) {   /* too near any player: its own or another */
        num[0] = SDL_sqrtf(d2); num[1] = r->near; num[2] = (float)who;
        return SPAWN3_TOO_NEAR;
    }
    const Vec3 off = vec3_sub(spot, players[origin].eye);
    const float o2 = vec3_dot(off, off);
    if (o2 > r->far * r->far) {   /* 'stand' moved it out of the band (a cliff's foot far below) */
        num[0] = SDL_sqrtf(o2); num[1] = r->near; num[2] = r->far;
        return SPAWN3_OUT_OF_BAND;
    }
    if (r->zone != SPAWN3_ANY_ZONE) {
        const int zone = g->zone != NULL ? g->zone(g->user, spot) : 0;
        if (zone != r->zone) { num[0] = (float)zone; num[1] = (float)r->zone; return SPAWN3_WRONG_ZONE; }
    }
    const Spawn3Light l = g->light != NULL ? g->light(g->user, spot) : (Spawn3Light){ 1.0f, 0.0f };
    const float light = SDL_max(l.block, l.sky * daylight);
    if (light < r->light_min) { num[0] = light; num[1] = r->light_min; return SPAWN3_TOO_DARK; }
    if (light > r->light_max) { num[0] = light; num[1] = r->light_max; return SPAWN3_TOO_LIGHT; }
    float dist;
    if (r->hidden && seen(s, g, players, n, spot, &who, &dist)) {
        num[0] = (float)who; num[1] = dist;
        return SPAWN3_IN_VIEW;
    }
    return SPAWN3_SPAWNED;
}

/* How many of rule 'rule''s things are within its area radius of 'at'. */
static int count_near(const Spawn3 *s, int rule, Vec3 at)
{
    const float r2 = s->rules[rule].area_radius * s->rules[rule].area_radius;
    int k = 0;
    for (int i = 0; i < SPAWN3_MAX; i++) {
        const Spawn3Thing *t = &s->things[i];
        if (!t->active || t->rule != rule) continue;
        const Vec3 d = vec3_sub(t->pos, at);
        k += vec3_dot(d, d) <= r2;
    }
    return k;
}

/* Full rule that recycles: despawns its oldest thing that is no nearer
 * than 'near' to any player (by the distances this tick's look kept: a
 * thing made this tick counts as near). False when it has none to give. */
static bool recycle_oldest(Spawn3 *s, const Spawn3Game *g, int rule)
{
    const Spawn3Rule *r = &s->rules[rule];
    int oldest = -1;
    for (int i = 0; i < SPAWN3_MAX; i++) {
        const Spawn3Thing *t = &s->things[i];
        if (!t->active || t->rule != rule) continue;
        if (t->near_sq < r->near * r->near) continue;   /* in front of someone (as at this tick's look) */
        if (oldest < 0 || t->born < s->things[oldest].born) oldest = i;
    }
    if (oldest < 0) return false;
    const float age = (float)(s->tick - s->things[oldest].born);
    spawn3_despawn(s, g, oldest, SPAWN3_GONE_OLDEST, age, (float)s->counts[rule].alive, (float)r->cap);
    return true;
}

/* Room for how many more of rule 'rule' now (its cap, the total cap),
 * after recycling one if the rule does and is full. */
static int make_room(Spawn3 *s, const Spawn3Game *g, int rule)
{
    const Spawn3Rule *r = &s->rules[rule];
    int room = SDL_min(r->cap - s->counts[rule].alive, s->cfg.total_cap - s->alive);
    if (room <= 0 && r->recycle && recycle_oldest(s, g, rule)) {
        room = SDL_min(r->cap - s->counts[rule].alive, s->cfg.total_cap - s->alive);
    }
    return room;
}

/* Makes one thing of rule 'rule' at 'at' in the first free slot; false
 * when the game refuses (or, which the caps prevent, the pool is full). */
static bool make_one(Spawn3 *s, const Spawn3Game *g, int rule, Vec3 at, int index)
{
    int slot = 0;
    while (slot < SPAWN3_MAX && s->things[slot].active) slot++;
    if (slot == SPAWN3_MAX) return false;
    const Uint32 random = (Uint32)(spawn3_random01(s, rule, index, SPAWN3_SALT_MAKE) * 16777216.0f);
    const int id = g->make(g->user, rule, s->rules[rule].kind, at, slot, random);
    if (id < 0) return false;
    /* Field by field, not a compound literal: the slot's padding stays as
     * spawn3_init zeroed it, so two equal spawners are equal byte for byte. */
    Spawn3Thing *t = &s->things[slot];
    t->active = true;
    t->rule = rule;
    t->thing = id;
    t->pos = at;
    t->born = s->tick;
    t->far_ticks = 0;
    t->near_sq = 0.0f;
    s->counts[rule].alive++;
    s->counts[rule].spawned++;
    s->alive++;
    return true;
}

/* The rest of a group round its first, at 'first' (each member on the
 * ground, passing the same checks as the first; one that fails is left
 * out). Returns how many it made. */
static int make_members(Spawn3 *s, const Spawn3Game *g, int rule, const Spawn3Player *players, int n, int origin,
                        Vec3 first, int count, int index, float daylight)
{
    const Spawn3Rule *r = &s->rules[rule];
    int made = 0;
    for (int m = 1; m < count; m++) {
        const int key = index * SPAWN3_GROUP_MAX * 2 + m * 2;
        const float u = spawn3_random01(s, rule, key, SPAWN3_SALT_MEMBER) * 2.0f - 1.0f;
        const float v = spawn3_random01(s, rule, key + 1, SPAWN3_SALT_MEMBER) * 2.0f - 1.0f;
        Vec3 spot;
        const Vec3 at = vec3(first.x + u * r->group_radius, first.y, first.z + v * r->group_radius);
        if (!g->stand(g->user, r->kind, at, &spot)) continue;
        float num[3];
        if (check_spot(s, g, rule, players, n, origin, spot, daylight, num) != SPAWN3_SPAWNED) continue;
        made += make_one(s, g, rule, spot, index * SPAWN3_GROUP_MAX + m);
    }
    return made;
}

void spawn3_try(Spawn3 *s, const Spawn3Game *g, int rule, const Spawn3Player *players, int n, int player, float daylight)
{
    const Spawn3Rule *r = &s->rules[rule];
    const int index = s->attempts_last;   /* this tick's attempt number: unique within the tick */
    float num[3] = { 0.0f, 0.0f, 0.0f };
    Vec3 at, spot;
    if (!pick_in_band(s, rule, index, players[player].eye, r->near, r->far, &at)) {
        spawn3_note(s, rule, SPAWN3_CHOICE_REFUSE, SPAWN3_OUT_OF_BAND, players[player].eye, 0.0f, r->near, r->far);
        return;
    }
    if (!g->stand(g->user, r->kind, at, &spot)) {
        spawn3_note(s, rule, SPAWN3_CHOICE_REFUSE, SPAWN3_NO_GROUND, at, at.x, at.z, 0.0f);
        return;
    }
    const int why = check_spot(s, g, rule, players, n, player, spot, daylight, num);
    if (why != SPAWN3_SPAWNED) {
        spawn3_note(s, rule, SPAWN3_CHOICE_REFUSE, why, spot, num[0], num[1], num[2]);
        return;
    }
    int room = SDL_MAX_SINT32;
    if (r->area_cap > 0) {
        const int near_it = count_near(s, rule, spot);
        if (near_it >= r->area_cap) {
            spawn3_note(s, rule, SPAWN3_CHOICE_REFUSE, SPAWN3_AREA_FULL, spot, (float)near_it, (float)r->area_cap, 0.0f);
            return;
        }
        room = r->area_cap - near_it;
    }
    room = SDL_min(room, make_room(s, g, rule));
    if (room <= 0) {
        const bool all = s->alive >= s->cfg.total_cap;
        spawn3_note(s, rule, SPAWN3_CHOICE_REFUSE, all ? SPAWN3_ALL_FULL : SPAWN3_RULE_FULL, spot,
                    (float)(all ? s->alive : s->counts[rule].alive), (float)(all ? s->cfg.total_cap : r->cap), 0.0f);
        return;
    }
    const int span = r->group_max - r->group_min + 1;
    const int size = r->group_min + (int)(spawn3_random01(s, rule, index, SPAWN3_SALT_GROUP) * (float)span);
    const int count = SDL_min(SDL_min(size, r->group_max), room);
    if (!make_one(s, g, rule, spot, index * SPAWN3_GROUP_MAX)) {
        spawn3_note(s, rule, SPAWN3_CHOICE_REFUSE, SPAWN3_REFUSED, spot, spot.x, spot.z, 0.0f);
        return;
    }
    const int group = 1 + make_members(s, g, rule, players, n, player, spot, count, index, daylight);
    spawn3_note(s, rule, SPAWN3_CHOICE_SPAWN, SPAWN3_SPAWNED, spot, (float)group, (float)s->counts[rule].alive, (float)r->cap);
}
