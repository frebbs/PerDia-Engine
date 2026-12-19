/* =============================================================================
 * systems/walker3d_why.c: the names the walkers' decisions are noted with
 * (core/why.h; the enums are in walker3d.h)
 *
 * Static tables only. Each table follows its enum's order: a test checks the
 * counts (WALKER3_WHY_COUNT and the others), and a _Static_assert here
 * checks them at compile time.
 * ============================================================================= */
#include "systems/walker3d.h"

/* The mind's choices are its states (Walker3State). */
static const char *const MIND_CHOICES[] = {
    "WALKER3_IDLE", "WALKER3_WANDER", "WALKER3_CHASE", "WALKER3_ATTACK", "WALKER3_HURT", "WALKER3_DEAD", "WALKER3_LEAP",
};
_Static_assert(sizeof MIND_CHOICES / sizeof MIND_CHOICES[0] == WALKER3_LEAP + 1, "a name for every Walker3State");

static const WhyReason MIND_REASONS[] = {
    { "SAW_TARGET", { "distance", "sight_range", NULL } },
    { "TARGET_GONE", { NULL, NULL, NULL } },
    { "LOST_TARGET", { "unseen", "lose_time", NULL } },
    { "IN_REACH", { "distance", "reach", NULL } },
    { "IDLED", { "seconds", "idle_time", NULL } },
    { "ARRIVED", { "seconds", "wander_time", NULL } },
    { "WANDERED", { "seconds", "wander_time", NULL } },
    { "NO_HEADWAY", { "seconds", "most", NULL } },
    { "BLOW_DONE", { "seconds", NULL, NULL } },
    { "STAGGER_DONE", { "seconds", NULL, NULL } },
    { "HIT", { "damage", "health", "pain_chance" } },
    { "KILLED", { "damage", "health", NULL } },
    { "WOKEN", { NULL, NULL, NULL } },
    { "LEAP_BAND", { "distance", "leap_min", "leap_max" } },
    { "NO_SPRING", { NULL, NULL, NULL } },
    { "LANDED", { NULL, NULL, NULL } },
};
_Static_assert(sizeof MIND_REASONS / sizeof MIND_REASONS[0] == WALKER3_WHY_COUNT, "a name for every Walker3Why");

const WhyRule walker3_mind_rule = {
    "mind", "walker", MIND_CHOICES, (int)(sizeof MIND_CHOICES / sizeof MIND_CHOICES[0]), MIND_REASONS, WALKER3_WHY_COUNT,
};

static const char *const PATH_CHOICES[] = { "NEAREST", "STAND", "WAIT" };
_Static_assert(sizeof PATH_CHOICES / sizeof PATH_CHOICES[0] == WALKER3_PATH_CHOICES, "a name for every Walker3PathChoice");

static const WhyReason PATH_REASONS[] = {
    { "NO_WAY", { "node", "goal_node", "nearest_node" } },
    { "AS_NEAR", { "node", "goal_node", "nearest_node" } },
    { "NO_FLOOD", { "node", "goal_node", NULL } },
};
_Static_assert(sizeof PATH_REASONS / sizeof PATH_REASONS[0] == WALKER3_PATH_REASONS, "a name for every Walker3PathWhy");

const WhyRule walker3_path_rule = {
    "path", "walker", PATH_CHOICES, WALKER3_PATH_CHOICES, PATH_REASONS, WALKER3_PATH_REASONS,
};
