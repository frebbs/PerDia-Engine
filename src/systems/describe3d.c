/* =============================================================================
 * systems/describe3d.c: the descriptions of the world toolset's structs: the
 * bodies, the brushes, and the level's living parts (see describe3d.h; the
 * walkers and the walking map are in describe3d_walkers.c)
 *
 * Each table lists its struct's fields in the order the struct declares
 * them (desc_check and tools/check_describe.py hold them to it). An enum's
 * names follow its enum's order; a _Static_assert checks each count.
 * ============================================================================= */
#include "systems/describe3d.h"

#include "physics/brush3d.h"
#include "physics/mover3d.h"
#include "physics/pmove3d.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "systems/areas3d.h"
#include "systems/doors3d.h"
#include "systems/hazards3d.h"
#include "systems/lamps3d.h"
#include "systems/lifts3d.h"
#include "systems/links3d.h"
#include "systems/pickups3d.h"
#include "systems/switches3d.h"

/* The names of an enum, its count checked against its last value. */
#define NAMES(var, array, last) \
    _Static_assert(sizeof(array) / sizeof((array)[0]) == (size_t)(last) + 1, #array ": a name for every value"); \
    static const DescNames var = DESC_NAMES(array)

/* ---- Shapes and bodies -------------------------------------------------------------- */

static const DescField COLOR_FIELDS[] = {
    DESC_FIELD(Color, r), DESC_FIELD(Color, g), DESC_FIELD(Color, b), DESC_FIELD(Color, a),
};
const DescType desc_color = DESC_TYPE(Color, COLOR_FIELDS);

static const DescField PLANE3_FIELDS[] = {
    DESC_FIELD(Plane3, normal),
    DESC_FIELD(Plane3, dist),
};
const DescType desc_plane3 = DESC_TYPE(Plane3, PLANE3_FIELDS);

static const DescField BRUSH3_FIELDS[] = {
    DESC_STRUCTS_COUNTED(Brush3, planes, Plane3, &desc_plane3, plane_count),
    DESC_FIELD(Brush3, plane_count),
    DESC_FIELD(Brush3, mins),
    DESC_FIELD(Brush3, maxs),
    DESC_FIELD(Brush3, material),
    DESC_STRUCTS_COUNTED(Brush3, bevels, Plane3, &desc_plane3, bevel_count),
    DESC_FIELD(Brush3, bevel_count),
};
const DescType desc_brush3 = DESC_TYPE(Brush3, BRUSH3_FIELDS);

static const DescField MOVER3_FIELDS[] = {
    DESC_STRUCT(Mover3, shape, Brush3, &desc_brush3),
    DESC_FIELD(Mover3, offset),
    DESC_FIELD(Mover3, passable),
};
const DescType desc_mover3 = DESC_TYPE(Mover3, MOVER3_FIELDS);

static const DescField PMOVE_TUNING_FIELDS[] = {
    DESC_FIELD(PmoveTuning, half_width),        DESC_FIELD(PmoveTuning, height),
    DESC_FIELD(PmoveTuning, crouch_height),     DESC_FIELD(PmoveTuning, eye_height),
    DESC_FIELD(PmoveTuning, crouch_eye_height), DESC_FIELD(PmoveTuning, eye_ease_speed),
    DESC_FIELD(PmoveTuning, eye_near),          DESC_FIELD(PmoveTuning, move_speed),
    DESC_FIELD(PmoveTuning, crouch_speed),      DESC_FIELD(PmoveTuning, ground_accelerate),
    DESC_FIELD(PmoveTuning, friction),          DESC_FIELD(PmoveTuning, stop_speed),
    DESC_FIELD(PmoveTuning, air_accelerate),    DESC_FIELD(PmoveTuning, air_speed_cap),
    DESC_FIELD(PmoveTuning, gravity),           DESC_FIELD(PmoveTuning, jump_speed),
    DESC_FIELD(PmoveTuning, jump_hold_repeats), DESC_FIELD(PmoveTuning, step_height),
    DESC_FIELD(PmoveTuning, max_slope_degrees), DESC_FIELD(PmoveTuning, fly_speed),
    DESC_FIELD(PmoveTuning, fly_response),
    DESC_FIELD(PmoveTuning, wade_speed_scale),  DESC_FIELD(PmoveTuning, swim_depth),
    DESC_FIELD(PmoveTuning, float_depth),       DESC_FIELD(PmoveTuning, swim_speed),
    DESC_FIELD(PmoveTuning, swim_response),     DESC_FIELD(PmoveTuning, swim_drag),
    DESC_FIELD(PmoveTuning, swim_float_speed),  DESC_FIELD(PmoveTuning, swim_sink_speed),
    DESC_FIELD(PmoveTuning, swim_climb_height),
};
const DescType desc_pmove_tuning = DESC_TYPE(PmoveTuning, PMOVE_TUNING_FIELDS);

static const DescField PMOVE_BODY_FIELDS[] = {
    DESC_FIELD(PmoveBody, pos),       DESC_FIELD(PmoveBody, prev_pos),
    DESC_FIELD(PmoveBody, vel),
    DESC_FIELD(PmoveBody, yaw),       DESC_FIELD(PmoveBody, prev_yaw),
    DESC_FIELD(PmoveBody, pitch),     DESC_FIELD(PmoveBody, prev_pitch),
    DESC_FIELD(PmoveBody, eye),       DESC_FIELD(PmoveBody, prev_eye),
    DESC_FIELD(PmoveBody, on_ground), DESC_FIELD(PmoveBody, ground_normal),
    DESC_FIELD(PmoveBody, ground_hit),
    DESC_FIELD(PmoveBody, crouched),  DESC_FIELD(PmoveBody, jump_held),
    DESC_FIELD(PmoveBody, speed_scale),
    DESC_FIELD(PmoveBody, swimming),  DESC_FIELD(PmoveBody, liquid),
    DESC_FIELD(PmoveBody, water_jump),
};
const DescType desc_pmove_body = DESC_TYPE(PmoveBody, PMOVE_BODY_FIELDS);

/* ---- Doors ------------------------------------------------------------------------- */

static const char *const DOOR3_STATE_NAMES[] = { "DOOR3_SHUT", "DOOR3_OPENING", "DOOR3_OPEN", "DOOR3_CLOSING" };
NAMES(DOOR3_STATES, DOOR3_STATE_NAMES, DOOR3_CLOSING);
static const char *const DOOR3_HOLD_NAMES[] = { "DOOR3_FREE", "DOOR3_HELD_OPEN", "DOOR3_HELD_SHUT" };
NAMES(DOOR3_HOLDS, DOOR3_HOLD_NAMES, DOOR3_HELD_SHUT);
static const char *const DOOR3_EVENT_NAMES[] = { "DOOR3_EV_OPENED", "DOOR3_EV_CLOSED", "DOOR3_EV_LOCKED_BUMP", "DOOR3_EV_BLOCKED" };
NAMES(DOOR3_EVENTS_NAMED, DOOR3_EVENT_NAMES, DOOR3_EV_BLOCKED);

static const DescField DOOR3_FIELDS[] = {
    DESC_FIELD(Door3, active),
    DESC_STRUCT(Door3, mover, Mover3, &desc_mover3),
    DESC_FIELD(Door3, slide),
    DESC_FIELD(Door3, key),
    DESC_FIELD(Door3, material),
    DESC_ENUM(Door3, state, &DOOR3_STATES),
    DESC_FIELD(Door3, open),
    DESC_FIELD(Door3, prev_open),
    DESC_FIELD(Door3, hold),
    DESC_FIELD(Door3, refused),
    DESC_ENUM(Door3, held, &DOOR3_HOLDS),
    DESC_FIELD(Door3, relink),
};
const DescType desc_door3 = DESC_TYPE(Door3, DOOR3_FIELDS);

static const DescField DOOR3_EVENT_FIELDS[] = {
    DESC_ENUM(Door3Event, kind, &DOOR3_EVENTS_NAMED),
    DESC_FIELD(Door3Event, door),
    DESC_FIELD(Door3Event, key),
    DESC_FIELD(Door3Event, body),
};
static const DescType DESC_DOOR3_EVENT = DESC_TYPE(Door3Event, DOOR3_EVENT_FIELDS);

static const DescField DOORS3_CONFIG_FIELDS[] = {
    DESC_FIELD(Doors3Config, speed), DESC_FIELD(Doors3Config, hold_time),
    DESC_FIELD(Doors3Config, trigger_range), DESC_FIELD(Doors3Config, lock_range),
};
static const DescType DESC_DOORS3_CONFIG = DESC_TYPE(Doors3Config, DOORS3_CONFIG_FIELDS);

static const DescField DOORS3_FIELDS[] = {
    DESC_STRUCT_F(Doors3, cfg, Doors3Config, &DESC_DOORS3_CONFIG, DESC_SETUP),
    DESC_SLOTS_COUNTED(Doors3, doors, Door3, &desc_door3, count, active),
    DESC_FIELD(Doors3, count),
    DESC_STRUCTS_COUNTED(Doors3, events, Door3Event, &DESC_DOOR3_EVENT, event_count),
    DESC_FIELD(Doors3, event_count),
    DESC_FIELD(Doors3, dropped),
};
const DescType desc_doors3 = DESC_TYPE(Doors3, DOORS3_FIELDS);

/* ---- Pickups ----------------------------------------------------------------------- */

static const char *const PICKUP3_EVENT_NAMES[] = { "PICKUP3_EV_TAKEN", "PICKUP3_EV_BACK" };
NAMES(PICKUP3_EVENTS_NAMED, PICKUP3_EVENT_NAMES, PICKUP3_EV_BACK);

static const DescField PICKUP3_FIELDS[] = {
    DESC_FIELD(Pickup3, active),
    DESC_FIELD(Pickup3, kind),
    DESC_FIELD(Pickup3, amount),
    DESC_FIELD(Pickup3, pos),
    DESC_FIELD(Pickup3, respawn_time),
    DESC_FIELD(Pickup3, wait),
    DESC_FIELD(Pickup3, phase),
};
const DescType desc_pickup3 = DESC_TYPE(Pickup3, PICKUP3_FIELDS);

static const DescField PICKUP3_EVENT_FIELDS[] = {
    DESC_ENUM(Pickup3Event, kind, &PICKUP3_EVENTS_NAMED),
    DESC_FIELD(Pickup3Event, pickup), DESC_FIELD(Pickup3Event, type), DESC_FIELD(Pickup3Event, amount),
    DESC_FIELD(Pickup3Event, body), DESC_FIELD(Pickup3Event, pos),
};
static const DescType DESC_PICKUP3_EVENT = DESC_TYPE(Pickup3Event, PICKUP3_EVENT_FIELDS);

static const DescField PICKUPS3_CONFIG_FIELDS[] = {
    DESC_FIELD(Pickups3Config, radius), DESC_FIELD(Pickups3Config, height), DESC_FIELD(Pickups3Config, bob),
    DESC_FIELD(Pickups3Config, bob_rate), DESC_FIELD(Pickups3Config, lift), DESC_FIELD(Pickups3Config, spin_rate),
};
static const DescType DESC_PICKUPS3_CONFIG = DESC_TYPE(Pickups3Config, PICKUPS3_CONFIG_FIELDS);

static const DescField PICKUPS3_FIELDS[] = {
    DESC_STRUCT_F(Pickups3, cfg, Pickups3Config, &DESC_PICKUPS3_CONFIG, DESC_SETUP),
    DESC_SLOTS_COUNTED(Pickups3, items, Pickup3, &desc_pickup3, count, active),
    DESC_FIELD(Pickups3, count),
    DESC_STRUCTS_COUNTED(Pickups3, events, Pickup3Event, &DESC_PICKUP3_EVENT, event_count),
    DESC_FIELD(Pickups3, event_count),
    DESC_FIELD(Pickups3, dropped),
};
const DescType desc_pickups3 = DESC_TYPE(Pickups3, PICKUPS3_FIELDS);

/* ---- Barrels ----------------------------------------------------------------------- */

static const char *const HAZARD3_EVENT_NAMES[] = { "HAZARD3_EV_LIT", "HAZARD3_EV_BLAST" };
NAMES(HAZARD3_EVENTS_NAMED, HAZARD3_EVENT_NAMES, HAZARD3_EV_BLAST);

static const DescField BARREL3_FIELDS[] = {
    DESC_FIELD(Barrel3, active), DESC_FIELD(Barrel3, pos), DESC_FIELD(Barrel3, health), DESC_FIELD(Barrel3, lit),
    DESC_FIELD(Barrel3, fuse), DESC_FIELD(Barrel3, hurt_flash), DESC_FIELD(Barrel3, kind),
};
const DescType desc_barrel3 = DESC_TYPE(Barrel3, BARREL3_FIELDS);

static const DescField BLAST3_FIELDS[] = {
    DESC_FIELD(Blast3, pos), DESC_FIELD(Blast3, radius), DESC_FIELD(Blast3, damage),
    DESC_FIELD(Blast3, barrel), DESC_FIELD(Blast3, source),
};
static const DescType DESC_BLAST3 = DESC_TYPE(Blast3, BLAST3_FIELDS);

static const DescField HAZARD3_EVENT_FIELDS[] = {
    DESC_ENUM(Hazard3Event, kind, &HAZARD3_EVENTS_NAMED),
    DESC_FIELD(Hazard3Event, barrel),
    DESC_STRUCT(Hazard3Event, blast, Blast3, &DESC_BLAST3),
};
static const DescType DESC_HAZARD3_EVENT = DESC_TYPE(Hazard3Event, HAZARD3_EVENT_FIELDS);

static const DescField HAZARDS3_CONFIG_FIELDS[] = {
    DESC_FIELD(Hazards3Config, health), DESC_FIELD(Hazards3Config, half_width), DESC_FIELD(Hazards3Config, height),
    DESC_FIELD(Hazards3Config, blast_radius), DESC_FIELD(Hazards3Config, blast_damage), DESC_FIELD(Hazards3Config, shot_fuse),
    DESC_FIELD(Hazards3Config, chain_delay),
};
static const DescType DESC_HAZARDS3_CONFIG = DESC_TYPE(Hazards3Config, HAZARDS3_CONFIG_FIELDS);

static const DescField HAZARDS3_FIELDS[] = {
    DESC_STRUCT_F(Hazards3, cfg, Hazards3Config, &DESC_HAZARDS3_CONFIG, DESC_SETUP),
    DESC_SLOTS_COUNTED(Hazards3, barrels, Barrel3, &desc_barrel3, count, active),
    DESC_FIELD(Hazards3, count),
    DESC_STRUCTS_COUNTED(Hazards3, events, Hazard3Event, &DESC_HAZARD3_EVENT, event_count),
    DESC_FIELD(Hazards3, event_count),
    DESC_FIELD(Hazards3, dropped),
    DESC_FIELD(Hazards3, ticked_events),
};
const DescType desc_hazards3 = DESC_TYPE(Hazards3, HAZARDS3_FIELDS);

/* ---- Lamps ------------------------------------------------------------------------- */

static const char *const LAMP3_PATTERN_NAMES[] = { "LAMP3_STEADY", "LAMP3_FLICKER", "LAMP3_PULSE", "LAMP3_STROBE" };
NAMES(LAMP3_PATTERNS, LAMP3_PATTERN_NAMES, LAMP3_PATTERN_COUNT - 1);

static const DescField DEPTH3_LIGHT_FIELDS[] = {
    DESC_FIELD(Depth3Light, pos),
    DESC_FIELD(Depth3Light, radius),
    DESC_STRUCT(Depth3Light, color, Color, &desc_color),
};
static const DescType DESC_DEPTH3_LIGHT = DESC_TYPE(Depth3Light, DEPTH3_LIGHT_FIELDS);

static const DescField DEPTH3_LAMP_FIELDS[] = {
    DESC_STRUCT(Depth3Lamp, light, Depth3Light, &DESC_DEPTH3_LIGHT),
    DESC_FIELD(Depth3Lamp, dir),
    DESC_FIELD(Depth3Lamp, cone_inner),
    DESC_FIELD(Depth3Lamp, cone_outer),
    DESC_FIELD(Depth3Lamp, fade_distance),
    DESC_FIELD(Depth3Lamp, shadow),
};
static const DescType DESC_DEPTH3_LAMP = DESC_TYPE(Depth3Lamp, DEPTH3_LAMP_FIELDS);

static const DescField LAMP3_FIELDS[] = {
    DESC_FIELD(Lamp3, active),
    DESC_STRUCT(Lamp3, lamp, Depth3Lamp, &DESC_DEPTH3_LAMP),
    DESC_ENUM(Lamp3, pattern, &LAMP3_PATTERNS),
    DESC_FIELD(Lamp3, rate),
    DESC_FIELD(Lamp3, depth),
    DESC_FIELD(Lamp3, seed),
    DESC_FIELD(Lamp3, fade),
    DESC_FIELD(Lamp3, on),
    DESC_FIELD(Lamp3, level),
    DESC_FIELD(Lamp3, prev_level),
};
const DescType desc_lamp3 = DESC_TYPE(Lamp3, LAMP3_FIELDS);

static const DescField LAMPS3_FIELDS[] = {
    DESC_SLOTS_COUNTED(Lamps3, items, Lamp3, &desc_lamp3, count, active),
    DESC_FIELD(Lamps3, count),
    DESC_FIELD(Lamps3, ticks),
    DESC_FIELD(Lamps3, tick_dt),
    DESC_FIELD(Lamps3, dropped),
};
const DescType desc_lamps3 = DESC_TYPE(Lamps3, LAMPS3_FIELDS);

/* ---- Switches ---------------------------------------------------------------------- */

static const char *const SWITCH3_KIND_NAMES[] = { "SWITCH3_LEVER", "SWITCH3_BUTTON" };
NAMES(SWITCH3_KINDS, SWITCH3_KIND_NAMES, SWITCH3_BUTTON);
static const char *const SWITCH3_EVENT_NAMES[] = { "SWITCH3_EV_ON", "SWITCH3_EV_OFF", "SWITCH3_EV_REFUSED" };
NAMES(SWITCH3_EVENTS_NAMED, SWITCH3_EVENT_NAMES, SWITCH3_EV_REFUSED);

static const DescField SWITCH3_FIELDS[] = {
    DESC_FIELD(Switch3, active), DESC_FIELD(Switch3, pos), DESC_FIELD(Switch3, yaw), DESC_FIELD(Switch3, size),
    DESC_ENUM(Switch3, kind, &SWITCH3_KINDS),
    DESC_FIELD(Switch3, reset), DESC_FIELD(Switch3, on), DESC_FIELD(Switch3, locked), DESC_FIELD(Switch3, timer),
    DESC_FIELD(Switch3, lever), DESC_FIELD(Switch3, prev_lever), DESC_FIELD(Switch3, uses),
};
const DescType desc_switch3 = DESC_TYPE(Switch3, SWITCH3_FIELDS);

static const DescField SWITCH3_EVENT_FIELDS[] = {
    DESC_ENUM(Switch3Event, kind, &SWITCH3_EVENTS_NAMED),
    DESC_FIELD(Switch3Event, sw), DESC_FIELD(Switch3Event, body), DESC_FIELD(Switch3Event, pos),
};
static const DescType DESC_SWITCH3_EVENT = DESC_TYPE(Switch3Event, SWITCH3_EVENT_FIELDS);

static const DescField SWITCHES3_CONFIG_FIELDS[] = {
    DESC_FIELD(Switches3Config, reach), DESC_FIELD(Switches3Config, grace),
    DESC_FIELD(Switches3Config, lever_speed), DESC_FIELD(Switches3Config, button_reset),
};
static const DescType DESC_SWITCHES3_CONFIG = DESC_TYPE(Switches3Config, SWITCHES3_CONFIG_FIELDS);

static const DescField SWITCHES3_FIELDS[] = {
    DESC_STRUCT_F(Switches3, cfg, Switches3Config, &DESC_SWITCHES3_CONFIG, DESC_SETUP),
    DESC_SLOTS_COUNTED(Switches3, items, Switch3, &desc_switch3, count, active),
    DESC_FIELD(Switches3, count),
    DESC_STRUCTS_COUNTED(Switches3, events, Switch3Event, &DESC_SWITCH3_EVENT, event_count),
    DESC_FIELD(Switches3, event_count),
    DESC_FIELD(Switches3, dropped),
};
const DescType desc_switches3 = DESC_TYPE(Switches3, SWITCHES3_FIELDS);

/* ---- Lifts ------------------------------------------------------------------------- */

static const char *const LIFT3_MODE_NAMES[] = { "LIFT3_CALLED", "LIFT3_RIDE", "LIFT3_LOOP" };
NAMES(LIFT3_MODES, LIFT3_MODE_NAMES, LIFT3_LOOP);
static const char *const LIFT3_BLOCKED_NAMES[] = { "LIFT3_REVERSE", "LIFT3_CRUSH" };
NAMES(LIFT3_BLOCKEDS, LIFT3_BLOCKED_NAMES, LIFT3_CRUSH);
static const char *const LIFT3_EVENT_NAMES[] = { "LIFT3_EV_LEFT", "LIFT3_EV_ARRIVED", "LIFT3_EV_BLOCKED", "LIFT3_EV_CRUSH" };
NAMES(LIFT3_EVENTS_NAMED, LIFT3_EVENT_NAMES, LIFT3_EV_CRUSH);

static const DescField LIFT3_FIELDS[] = {
    DESC_FIELD(Lift3, active),
    DESC_STRUCT(Lift3, mover, Mover3, &desc_mover3),
    DESC_ARRAY_COUNTED(Lift3, stops, stop_count),
    DESC_FIELD(Lift3, stop_count),
    DESC_ENUM(Lift3, mode, &LIFT3_MODES),
    DESC_ENUM(Lift3, blocked, &LIFT3_BLOCKEDS),
    DESC_FIELD(Lift3, speed), DESC_FIELD(Lift3, wait), DESC_FIELD(Lift3, crush), DESC_FIELD(Lift3, held),
    DESC_FIELD(Lift3, paused), DESC_FIELD(Lift3, at), DESC_FIELD(Lift3, from), DESC_FIELD(Lift3, to),
    DESC_FIELD(Lift3, prev_offset), DESC_FIELD(Lift3, timer), DESC_FIELD(Lift3, riders), DESC_FIELD(Lift3, boarded),
    DESC_FIELD(Lift3, crush_clock), DESC_FIELD(Lift3, relink),
};
const DescType desc_lift3 = DESC_TYPE(Lift3, LIFT3_FIELDS);

static const DescField LIFT3_EVENT_FIELDS[] = {
    DESC_ENUM(Lift3Event, kind, &LIFT3_EVENTS_NAMED),
    DESC_FIELD(Lift3Event, lift), DESC_FIELD(Lift3Event, stop), DESC_FIELD(Lift3Event, body),
    DESC_FIELD(Lift3Event, amount), DESC_FIELD(Lift3Event, pos),
};
static const DescType DESC_LIFT3_EVENT = DESC_TYPE(Lift3Event, LIFT3_EVENT_FIELDS);

static const DescField LIFTS3_FIELDS[] = {
    DESC_SLOTS_COUNTED(Lifts3, items, Lift3, &desc_lift3, count, active),
    DESC_FIELD(Lifts3, count),
    DESC_STRUCTS_COUNTED(Lifts3, events, Lift3Event, &DESC_LIFT3_EVENT, event_count),
    DESC_FIELD(Lifts3, event_count),
    DESC_FIELD(Lifts3, dropped),
};
const DescType desc_lifts3 = DESC_TYPE(Lifts3, LIFTS3_FIELDS);

/* ---- Areas ------------------------------------------------------------------------- */

static const char *const AREA3_EVENT_NAMES[] = { "AREA3_EV_ENTERED", "AREA3_EV_LEFT" };
NAMES(AREA3_EVENTS_NAMED, AREA3_EVENT_NAMES, AREA3_EV_LEFT);

static const DescField AREA3_FIELDS[] = {
    DESC_FIELD(Area3, active), DESC_FIELD(Area3, lo), DESC_FIELD(Area3, hi), DESC_FIELD(Area3, who), DESC_FIELD(Area3, inside),
};
const DescType desc_area3 = DESC_TYPE(Area3, AREA3_FIELDS);

static const DescField AREA3_EVENT_FIELDS[] = {
    DESC_ENUM(Area3Event, kind, &AREA3_EVENTS_NAMED), DESC_FIELD(Area3Event, area), DESC_FIELD(Area3Event, body),
};
static const DescType DESC_AREA3_EVENT = DESC_TYPE(Area3Event, AREA3_EVENT_FIELDS);

static const DescField AREAS3_FIELDS[] = {
    DESC_SLOTS_COUNTED(Areas3, items, Area3, &desc_area3, count, active),
    DESC_FIELD(Areas3, count),
    DESC_STRUCTS_COUNTED(Areas3, events, Area3Event, &DESC_AREA3_EVENT, event_count),
    DESC_FIELD(Areas3, event_count),
    DESC_FIELD(Areas3, dropped),
};
const DescType desc_areas3 = DESC_TYPE(Areas3, AREAS3_FIELDS);

/* ---- Links ------------------------------------------------------------------------- */

static const char *const LINK3_FROM_NAMES[] = {
    "LINK3_FROM_NONE", "LINK3_FROM_SWITCH_ON", "LINK3_FROM_SWITCH_OFF", "LINK3_FROM_SWITCH_USED", "LINK3_FROM_AREA_ENTERED",
    "LINK3_FROM_AREA_LEFT", "LINK3_FROM_DOOR_OPENED", "LINK3_FROM_DOOR_CLOSED", "LINK3_FROM_WALKER_KILLED",
    "LINK3_FROM_PICKUP_TAKEN", "LINK3_FROM_LIFT_ARRIVED", "LINK3_FROM_START", "LINK3_FROM_TIMER", "LINK3_FROM_GAME",
};
NAMES(LINK3_FROMS, LINK3_FROM_NAMES, LINK3_FROM_COUNT - 1);
static const char *const LINK3_TO_NAMES[] = {
    "LINK3_TO_NONE", "LINK3_TO_DOOR", "LINK3_TO_LIFT", "LINK3_TO_LAMP", "LINK3_TO_SWITCH", "LINK3_TO_WALKER", "LINK3_TO_LINK", "LINK3_TO_GAME",
};
NAMES(LINK3_TOS, LINK3_TO_NAMES, LINK3_TO_COUNT - 1);
static const char *const LINK3_ACT_NAMES[] = { "LINK3_ON", "LINK3_OFF", "LINK3_TOGGLE", "LINK3_FREE", "LINK3_SET" };
NAMES(LINK3_ACTS, LINK3_ACT_NAMES, LINK3_ACT_COUNT - 1);
static const char *const LINK3_MODE_NAMES[] = { "LINK3_ONCE", "LINK3_REPEAT", "LINK3_TOGGLES" };
NAMES(LINK3_MODES, LINK3_MODE_NAMES, LINK3_TOGGLES);

static const DescField LINK3_SET_FIELDS[] = {
    DESC_ARRAY(Link3Set, bits),
};
static const DescType DESC_LINK3_SET = DESC_TYPE(Link3Set, LINK3_SET_FIELDS);

static const DescField LINK3_FIELDS[] = {
    DESC_FIELD(Link3, active),
    DESC_ENUM(Link3, from, &LINK3_FROMS),
    DESC_STRUCT(Link3, sources, Link3Set, &DESC_LINK3_SET),
    DESC_FIELD(Link3, any_source),
    DESC_FIELD(Link3, count),
    DESC_FIELD(Link3, period),
    DESC_ENUM(Link3, to, &LINK3_TOS),
    DESC_STRUCT(Link3, targets, Link3Set, &DESC_LINK3_SET),
    DESC_ENUM(Link3, act, &LINK3_ACTS),
    DESC_FIELD(Link3, value),
    DESC_ENUM(Link3, mode, &LINK3_MODES),
    DESC_FIELD(Link3, delay), DESC_FIELD(Link3, wait), DESC_FIELD(Link3, enabled), DESC_FIELD(Link3, spent),
    DESC_FIELD(Link3, flipped), DESC_FIELD(Link3, counted), DESC_FIELD(Link3, clock), DESC_FIELD(Link3, waiting),
    DESC_FIELD(Link3, fired_tick), DESC_FIELD(Link3, fired),
};
const DescType desc_link3 = DESC_TYPE(Link3, LINK3_FIELDS);

static const DescField LINK3_PENDING_FIELDS[] = {
    DESC_FIELD(Link3Pending, active), DESC_FIELD(Link3Pending, link), DESC_ENUM(Link3Pending, act, &LINK3_ACTS),
    DESC_FIELD(Link3Pending, left), DESC_FIELD(Link3Pending, born),
};
static const DescType DESC_LINK3_PENDING = DESC_TYPE(Link3Pending, LINK3_PENDING_FIELDS);

static const DescField LINK3_SIGNAL_FIELDS[] = {
    DESC_ENUM(Link3Signal, from, &LINK3_FROMS), DESC_FIELD(Link3Signal, index),
};
static const DescType DESC_LINK3_SIGNAL = DESC_TYPE(Link3Signal, LINK3_SIGNAL_FIELDS);

static const DescField LINK3_EVENT_FIELDS[] = {
    DESC_FIELD(Link3Event, link), DESC_ENUM(Link3Event, to, &LINK3_TOS), DESC_FIELD(Link3Event, index),
    DESC_ENUM(Link3Event, act, &LINK3_ACTS), DESC_FIELD(Link3Event, value),
};
static const DescType DESC_LINK3_EVENT = DESC_TYPE(Link3Event, LINK3_EVENT_FIELDS);

static const DescField LINKS3_FIELDS[] = {
    DESC_SLOTS_COUNTED(Links3, links, Link3, &desc_link3, count, active),
    DESC_FIELD(Links3, count),
    DESC_SLOTS(Links3, pending, Link3Pending, &DESC_LINK3_PENDING, active),
    DESC_STRUCTS_COUNTED(Links3, signals, Link3Signal, &DESC_LINK3_SIGNAL, signal_count),
    DESC_FIELD(Links3, signal_count),
    DESC_STRUCTS_COUNTED(Links3, events, Link3Event, &DESC_LINK3_EVENT, event_count),
    DESC_FIELD(Links3, event_count),
    DESC_FIELD(Links3, tick),
    DESC_FIELD(Links3, dropped),
};
const DescType desc_links3 = DESC_TYPE(Links3, LINKS3_FIELDS);
