/* =============================================================================
 * systems/describe3d_day.c: the descriptions (core/describe.h) of the day
 * clock (systems/dayclock.h) and the spawner (systems/spawn3d.h), declared
 * in systems/describe3d.h
 *
 * Both are World state: the clock is a few whole numbers, the spawner its
 * pool, its counts and its ring of notes. The spawner's numbers and rules
 * are DESC_SETUP (set when the World is made: hashed, dumped only when
 * asked for), as every pool's config is.
 * ============================================================================= */

#include "systems/describe3d.h"

#include "systems/dayclock.h"
#include "systems/spawn3d.h"

/* ---- The day clock -------------------------------------------------------------------- */

static const DescField DAY_CLOCK_FIELDS[] = {
    DESC_FIELD(DayClock, day),
    DESC_FIELD(DayClock, tick),
    DESC_FIELD(DayClock, ticks_per_day),
    DESC_FIELD(DayClock, rate),
    DESC_FIELD(DayClock, event_count),
    DESC_ARRAY_COUNTED(DayClock, event_tick, event_count),
};
const DescType desc_day_clock = DESC_TYPE(DayClock, DAY_CLOCK_FIELDS);

/* ---- The spawner ----------------------------------------------------------------------- */

/* A reason's name, for the dump (DescNames.name_of). */
static const char *reason_name(int reason)
{
    return reason >= 0 && reason < SPAWN3_REASON_COUNT ? spawn3_reason_name(reason) : NULL;
}

static const DescNames SPAWN3_REASONS = { NULL, 0, reason_name };

static const DescField SPAWN3_RULE_FIELDS[] = {
    DESC_FIELD(Spawn3Rule, kind),
    DESC_FIELD(Spawn3Rule, zone),
    DESC_FIELD(Spawn3Rule, hour_from),
    DESC_FIELD(Spawn3Rule, hour_to),
    DESC_FIELD(Spawn3Rule, daylight_min),
    DESC_FIELD(Spawn3Rule, daylight_max),
    DESC_FIELD(Spawn3Rule, light_min),
    DESC_FIELD(Spawn3Rule, light_max),
    DESC_FIELD(Spawn3Rule, near),
    DESC_FIELD(Spawn3Rule, far),
    DESC_FIELD(Spawn3Rule, hidden),
    DESC_FIELD(Spawn3Rule, recycle),
    DESC_FIELD(Spawn3Rule, cap),
    DESC_FIELD(Spawn3Rule, area_cap),
    DESC_FIELD(Spawn3Rule, area_radius),
    DESC_FIELD(Spawn3Rule, group_min),
    DESC_FIELD(Spawn3Rule, group_max),
    DESC_FIELD(Spawn3Rule, group_radius),
    DESC_FIELD(Spawn3Rule, rate),
    DESC_FIELD(Spawn3Rule, despawn_far),
    DESC_FIELD(Spawn3Rule, despawn_after),
    DESC_FIELD(Spawn3Rule, burn_light),
};
const DescType desc_spawn3_rule = DESC_TYPE(Spawn3Rule, SPAWN3_RULE_FIELDS);

static const DescField SPAWN3_CONFIG_FIELDS[] = {
    DESC_FIELD(Spawn3Config, total_cap),
    DESC_FIELD(Spawn3Config, attempts_per_tick),
    DESC_FIELD(Spawn3Config, view_cos),
    DESC_FIELD(Spawn3Config, view_range),
};
static const DescType DESC_SPAWN3_CONFIG = DESC_TYPE(Spawn3Config, SPAWN3_CONFIG_FIELDS);

static const DescField SPAWN3_THING_FIELDS[] = {
    DESC_FIELD(Spawn3Thing, active),
    DESC_FIELD(Spawn3Thing, rule),
    DESC_FIELD(Spawn3Thing, thing),
    DESC_FIELD(Spawn3Thing, pos),
    DESC_FIELD(Spawn3Thing, born),
    DESC_FIELD(Spawn3Thing, far_ticks),
    DESC_FIELD(Spawn3Thing, near_sq),
};
const DescType desc_spawn3_thing = DESC_TYPE(Spawn3Thing, SPAWN3_THING_FIELDS);

static const DescField SPAWN3_COUNT_FIELDS[] = {
    DESC_FIELD(Spawn3Count, alive),
    DESC_ENUM(Spawn3Count, waiting, &SPAWN3_REASONS),
    DESC_FIELD(Spawn3Count, attempts),
    DESC_FIELD(Spawn3Count, spawned),
    DESC_FIELD(Spawn3Count, despawned),
};
static const DescType DESC_SPAWN3_COUNT = DESC_TYPE(Spawn3Count, SPAWN3_COUNT_FIELDS);

static const DescField SPAWN3_NOTE_FIELDS[] = {
    DESC_FIELD(Spawn3Note, tick),
    DESC_FIELD(Spawn3Note, rule),
    DESC_ENUM(Spawn3Note, reason, &SPAWN3_REASONS),
    DESC_FIELD(Spawn3Note, repeats),
    DESC_FIELD(Spawn3Note, at),
};
static const DescType DESC_SPAWN3_NOTE = DESC_TYPE(Spawn3Note, SPAWN3_NOTE_FIELDS);

static const DescField SPAWN3_FIELDS[] = {
    DESC_STRUCT_F(Spawn3, cfg, Spawn3Config, &DESC_SPAWN3_CONFIG, DESC_SETUP),
    DESC_STRUCTS_COUNTED_F(Spawn3, rules, Spawn3Rule, &desc_spawn3_rule, rule_count, DESC_SETUP),
    DESC_FIELD(Spawn3, rule_count),
    DESC_SLOTS(Spawn3, things, Spawn3Thing, &desc_spawn3_thing, active),
    DESC_FIELD(Spawn3, alive),
    DESC_STRUCTS_COUNTED(Spawn3, counts, Spawn3Count, &DESC_SPAWN3_COUNT, rule_count),
    DESC_ARRAY(Spawn3, outcomes),
    DESC_STRUCTS(Spawn3, recent, Spawn3Note, &DESC_SPAWN3_NOTE),
    DESC_FIELD(Spawn3, recent_total),
    DESC_FIELD(Spawn3, seed),
    DESC_FIELD(Spawn3, tick),
    DESC_FIELD(Spawn3, attempts_last),
    DESC_FIELD(Spawn3, first_rule),
};
const DescType desc_spawn3 = DESC_TYPE(Spawn3, SPAWN3_FIELDS);
