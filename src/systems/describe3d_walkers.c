/* =============================================================================
 * systems/describe3d_walkers.c: the descriptions of the walkers and of the
 * walking map (see describe3d.h)
 *
 * The map's big arrays (its columns, its nodes, its search's rows, its own
 * queue) are DESC_CACHE: made again from the level and the doors, or working
 * space between two questions. Its sizes and counts, its build's progress
 * and its search's targets, slots and budget are described in full, so two
 * runs whose searches went differently differ there.
 * ============================================================================= */
#include "systems/describe3d.h"

#include "systems/nav3d.h"
#include "systems/walker3d.h"

/* ---- The walkers ------------------------------------------------------------------- */

static const char *const WALKER3_STATE_NAMES[] = {
    "WALKER3_IDLE", "WALKER3_WANDER", "WALKER3_CHASE", "WALKER3_ATTACK", "WALKER3_HURT", "WALKER3_DEAD", "WALKER3_LEAP",
};
_Static_assert(sizeof WALKER3_STATE_NAMES / sizeof WALKER3_STATE_NAMES[0] == WALKER3_LEAP + 1, "a name for every Walker3State");
static const DescNames WALKER3_STATES = DESC_NAMES(WALKER3_STATE_NAMES);

static const char *const WALKER3_LEAP_NAMES[] = { "WALKER3_LEAP_CROUCH", "WALKER3_LEAP_AIR", "WALKER3_LEAP_LAND" };
_Static_assert(sizeof WALKER3_LEAP_NAMES / sizeof WALKER3_LEAP_NAMES[0] == WALKER3_LEAP_LAND + 1, "a name for every Walker3LeapPhase");
static const DescNames WALKER3_LEAPS = DESC_NAMES(WALKER3_LEAP_NAMES);

static const char *const WALKER3_EVENT_NAMES[] = {
    "WALKER3_EV_SPOTTED", "WALKER3_EV_SWING", "WALKER3_EV_HIT", "WALKER3_EV_FIRE", "WALKER3_EV_HURT",
    "WALKER3_EV_DIED", "WALKER3_EV_CROUCH", "WALKER3_EV_LEAP", "WALKER3_EV_BITE", "WALKER3_EV_LAND",
};
_Static_assert(sizeof WALKER3_EVENT_NAMES / sizeof WALKER3_EVENT_NAMES[0] == WALKER3_EV_LAND + 1, "a name for every Walker3EventKind");
static const DescNames WALKER3_EVENTS_NAMED = DESC_NAMES(WALKER3_EVENT_NAMES);

static const DescField WALKER3_CONFIG_FIELDS[] = {
    DESC_FIELD(Walker3Config, health),        DESC_FIELD(Walker3Config, speed),
    DESC_FIELD(Walker3Config, wander_speed),  DESC_FIELD(Walker3Config, turn_rate),
    DESC_FIELD(Walker3Config, sight_range),   DESC_FIELD(Walker3Config, lose_time),
    DESC_FIELD(Walker3Config, reach),         DESC_FIELD(Walker3Config, reach_height),
    DESC_FIELD(Walker3Config, fire_range),    DESC_FIELD(Walker3Config, keep_distance),
    DESC_FIELD(Walker3Config, retreat_speed), DESC_FIELD(Walker3Config, claw_reach),
    DESC_FIELD(Walker3Config, claw_damage),   DESC_FIELD(Walker3Config, muzzle_ahead),
    DESC_FIELD(Walker3Config, damage),        DESC_FIELD(Walker3Config, windup),
    DESC_FIELD(Walker3Config, recover),       DESC_FIELD(Walker3Config, cooldown),
    DESC_FIELD(Walker3Config, hurt_time),     DESC_FIELD(Walker3Config, pain_chance),
    DESC_FIELD(Walker3Config, idle_time),     DESC_FIELD(Walker3Config, wander_time),
    DESC_FIELD(Walker3Config, wander_radius), DESC_FIELD(Walker3Config, repath),
    DESC_FIELD(Walker3Config, eye_height),    DESC_FIELD(Walker3Config, stride),
    DESC_FIELD(Walker3Config, knockback),     DESC_FIELD(Walker3Config, box_half_x),
    DESC_FIELD(Walker3Config, box_half_z),    DESC_FIELD(Walker3Config, box_offset_x),
    DESC_FIELD(Walker3Config, box_offset_z),  DESC_FIELD(Walker3Config, box_height),
    DESC_FIELD(Walker3Config, body_half_width), DESC_FIELD(Walker3Config, body_height),
    DESC_FIELD(Walker3Config, leap_min),      DESC_FIELD(Walker3Config, leap_max),
    DESC_FIELD(Walker3Config, leap_rise),     DESC_FIELD(Walker3Config, leap_crouch),
    DESC_FIELD(Walker3Config, leap_height),   DESC_FIELD(Walker3Config, leap_speed),
    DESC_FIELD(Walker3Config, leap_time),     DESC_FIELD(Walker3Config, leap_reach),
    DESC_FIELD(Walker3Config, leap_below),    DESC_FIELD(Walker3Config, leap_above),
    DESC_FIELD(Walker3Config, leap_damage),   DESC_FIELD(Walker3Config, leap_recover),
    DESC_FIELD(Walker3Config, leap_cooldown), DESC_FIELD(Walker3Config, leap_jitter),
};
const DescType desc_walker3_config = DESC_TYPE(Walker3Config, WALKER3_CONFIG_FIELDS);

static const DescField WALKER3_FIELDS[] = {
    DESC_FIELD(Walker3, active),
    DESC_FIELD(Walker3, kind),
    DESC_ENUM(Walker3, state, &WALKER3_STATES),
    DESC_FIELD(Walker3, state_time),
    DESC_STRUCT(Walker3, body, PmoveBody, &desc_pmove_body),
    DESC_FIELD(Walker3, health),
    DESC_FIELD(Walker3, attack_clock),
    DESC_FIELD(Walker3, struck),
    DESC_FIELD(Walker3, sees),
    DESC_FIELD(Walker3, unseen),
    DESC_FIELD(Walker3, node),
    DESC_FIELD(Walker3, goal),
    DESC_FIELD(Walker3, path_clock),
    DESC_FIELD(Walker3, aim),
    DESC_FIELD(Walker3, home),
    DESC_FIELD(Walker3, wander_to),
    DESC_FIELD(Walker3, wander_node),
    DESC_FIELD(Walker3, wander_next),
    DESC_FIELD(Walker3, wander_dir),
    DESC_FIELD(Walker3, wander_left),
    DESC_FIELD(Walker3, headway_at),
    DESC_FIELD(Walker3, no_headway),
    DESC_FIELD(Walker3, walk),
    DESC_FIELD(Walker3, prev_walk),
    DESC_FIELD(Walker3, hurt_flash),
    DESC_FIELD(Walker3, held),
    DESC_FIELD(Walker3, clawing),
    DESC_ENUM(Walker3, leap_phase, &WALKER3_LEAPS),
    DESC_FIELD(Walker3, leap_clock),
    DESC_FIELD(Walker3, path_owned),
    DESC_FIELD(Walker3, path_at),
    DESC_FIELD(Walker3, path_serial),
    DESC_STRUCT(Walker3, rng, Rng, &desc_rng),
};
const DescType desc_walker3 = DESC_TYPE(Walker3, WALKER3_FIELDS);

static const DescField WALKER3_EVENT_FIELDS[] = {
    DESC_ENUM(Walker3Event, kind, &WALKER3_EVENTS_NAMED),
    DESC_FIELD(Walker3Event, walker), DESC_FIELD(Walker3Event, type), DESC_FIELD(Walker3Event, damage),
    DESC_FIELD(Walker3Event, pos), DESC_FIELD(Walker3Event, muzzle), DESC_FIELD(Walker3Event, aim),
};
static const DescType DESC_WALKER3_EVENT = DESC_TYPE(Walker3Event, WALKER3_EVENT_FIELDS);

static const DescField WALKERS3_FIELDS[] = {
    DESC_STRUCTS_F(Walkers3, kinds, Walker3Config, &desc_walker3_config, DESC_SETUP),
    DESC_SLOTS(Walkers3, items, Walker3, &desc_walker3, active),
    DESC_STRUCTS_COUNTED(Walkers3, events, Walker3Event, &DESC_WALKER3_EVENT, event_count),
    DESC_FIELD(Walkers3, event_count),
    DESC_FIELD(Walkers3, dropped),
    DESC_FIELD(Walkers3, ticked_events),
    DESC_FIELD(Walkers3, floods_left),
};
const DescType desc_walkers3 = DESC_TYPE(Walkers3, WALKERS3_FIELDS);

/* ---- The walking map --------------------------------------------------------------- */

static const DescField NAV3D_CONFIG_FIELDS[] = {
    DESC_FIELD(Nav3dConfig, lo_x), DESC_FIELD(Nav3dConfig, lo_z), DESC_FIELD(Nav3dConfig, hi_x), DESC_FIELD(Nav3dConfig, hi_z),
    DESC_FIELD(Nav3dConfig, keep_x), DESC_FIELD(Nav3dConfig, keep_z), DESC_FIELD(Nav3dConfig, cell), DESC_FIELD(Nav3dConfig, cell_most),
    DESC_FIELD(Nav3dConfig, half), DESC_FIELD(Nav3dConfig, step_height), DESC_FIELD(Nav3dConfig, max_drop),
    DESC_FIELD(Nav3dConfig, edge_cost), DESC_FIELD(Nav3dConfig, max_slope_degrees), DESC_FIELD(Nav3dConfig, forbidden_margin),
};
static const DescType DESC_NAV3D_CONFIG = DESC_TYPE(Nav3dConfig, NAV3D_CONFIG_FIELDS);

static const DescField NAV_NODE3D_FIELDS[] = {
    DESC_FIELD(NavNode3d, y), DESC_FIELD(NavNode3d, col), DESC_FIELD(NavNode3d, link_layer),
    DESC_FIELD(NavNode3d, links), DESC_FIELD(NavNode3d, flags),
};
static const DescType DESC_NAV_NODE3D = DESC_TYPE(NavNode3d, NAV_NODE3D_FIELDS);

static const DescField NAV3D_SEARCH_ROW_FIELDS[] = {
    DESC_ARRAY(Nav3dSearchRow, walk), DESC_ARRAY(Nav3dSearchRow, heap), DESC_ARRAY(Nav3dSearchRow, heap_pos),
};
static const DescType DESC_NAV3D_SEARCH_ROW = DESC_TYPE(Nav3dSearchRow, NAV3D_SEARCH_ROW_FIELDS);

static const DescField NAV3D_SEARCH_FIELDS[] = {
    DESC_FIELD(Nav3dSearch, map_key),
    DESC_FIELD(Nav3dSearch, rows),
    DESC_FIELD(Nav3dSearch, flow_target),
    DESC_FIELD(Nav3dSearch, flow_slot),
    DESC_ARRAY(Nav3dSearch, flow_targets),
    DESC_ARRAY(Nav3dSearch, flow_used),
    DESC_FIELD(Nav3dSearch, flow_clock),
    DESC_FIELD(Nav3dSearch, follow_front),
    DESC_FIELD(Nav3dSearch, follow_back),
    DESC_ARRAY(Nav3dSearch, heap_count),
    DESC_FIELD(Nav3dSearch, search_budget),
    DESC_FIELD(Nav3dSearch, new_searches),
    DESC_STRUCTS_F(Nav3dSearch, row, Nav3dSearchRow, &DESC_NAV3D_SEARCH_ROW, DESC_CACHE),
};
static const DescType DESC_NAV3D_SEARCH = DESC_TYPE(Nav3dSearch, NAV3D_SEARCH_FIELDS);

static const DescField NAV3D_MAP_FIELDS[] = {
    DESC_FIELD(Nav3d, built),
    DESC_STRUCT(Nav3d, cfg, Nav3dConfig, &DESC_NAV3D_CONFIG),
    DESC_FIELD(Nav3d, min_normal_y),
    DESC_FIELD(Nav3d, cell),
    DESC_FIELD(Nav3d, x0),
    DESC_FIELD(Nav3d, z0),
    DESC_FIELD(Nav3d, side_x),
    DESC_FIELD(Nav3d, side_z),
    DESC_ARRAY_F(Nav3d, col_first, DESC_CACHE),
    DESC_ARRAY_F(Nav3d, col_count, DESC_CACHE),
    DESC_STRUCTS_COUNTED_F(Nav3d, nodes, NavNode3d, &DESC_NAV_NODE3D, node_count, DESC_CACHE),
    DESC_FIELD(Nav3d, node_count),
    DESC_FIELD(Nav3d, dropped),
    DESC_FIELD(Nav3d, build_step),
    DESC_FIELD(Nav3d, build_steps),
    DESC_ARRAY_F(Nav3d, scratch, DESC_CACHE),
    DESC_ARRAY_F(Nav3d, seen, DESC_CACHE),
    DESC_STRUCT(Nav3d, search, Nav3dSearch, &DESC_NAV3D_SEARCH),
};
const DescType desc_nav3d = DESC_TYPE(Nav3d, NAV3D_MAP_FIELDS);
