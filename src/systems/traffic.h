/* =============================================================================
 * systems/traffic.h: life on a town's streets: cars on the roads, people on
 * the pavements, deterministic and in fixed memory
 *
 * RULES, NOT DRAWING. A town's plan (systems/cityplan.h) in, moving things
 * out: where every vehicle and every person is, which way it faces and how
 * fast it goes. No GPU, no clock, no allocation, no rand(): the same plan,
 * description and steps (dt and eye) give the same streets, byte for byte,
 * on every machine (tests/test_traffic.c checks it). render3d/traffic3d.h
 * draws what this module moves.
 *
 * THE FRAME is the plan's: metres, x east, y north (a Vec2), the town's
 * centre at the origin; drawn, the plan's y is the world's z.
 *
 * VEHICLES (cars of three bodies, vans, buses, lorries) drive in LANES: each
 * road of the plan but footpaths has one lane each way, on the right-hand or
 * the left-hand side (TrafficDesc.drive), trimmed short of the junctions. A
 * vehicle's place is its lane (road and direction) and 's', metres of its
 * CENTRE along the lane; a negative 's' means it is still turning into the
 * lane through the junction, on a curve from the lane it came from.
 *   - FOLLOWING: it keeps its distance from the vehicle ahead (in its lane,
 *     or the last one of the lane it turns into), with the "intelligent
 *     driver" rule: speed up towards the road's limit, brake as the gap and
 *     the closing speed ask. A hard limit after the rule keeps every gap
 *     at least TRAFFIC_MIN_GAP: no two vehicles of a lane ever overlap.
 *   - JUNCTIONS: it slows for the turn ahead. Where three or more roads
 *     meet, the vehicles at the line CLAIM the junction: the bigger road
 *     first (an arterial over a street over a lane), then the one that has
 *     waited longest (a long enough wait beats the bigger road, so no side
 *     street waits for ever). A claim is granted when the way through does
 *     not cross the way of anyone crossing now (opposite vehicles going
 *     straight on cross together; a turn across them waits), at most
 *     TRAFFIC_HOLDS at once, and only when the lane it turns into has room
 *     for it (it never blocks the box). That is the GIVE-WAY rule.
 *   - ROUTES: a vehicle drives to a destination (a lot of the plan, or a
 *     GATE: a main road leaving the town) along the shortest route by time,
 *     searched over the roads (Dijkstra) a few searches a step
 *     (TrafficDesc.searches); until it has one it goes straight on.
 *   - PARKING: one that arrives on a residential street parks at the kerb
 *     (half on the pavement, as such streets are), and leaves again later;
 *     elsewhere it drives into the lot's yard (and is gone).
 *   - NUMBERS: vehicles come in at the gates and leave by them; how many
 *     are on the roads follows the time of day, a curve of 24 hourly shares
 *     the caller gives (TrafficDesc.demand: rush hours at 8 and 17 by default).
 * PEOPLE live in the town: each has a HOME lot (a house, a flat, a flat
 * over a shop) and most a WORK lot (a shop, an office, a civic building,
 * industry), chosen by the plan's uses. A day's routine (from the person's
 * seed) sends them out at their hours: to work in the morning, home in the
 * evening, to the shops now and then. Inside a building a person is not on
 * the street; walking, it leaves by its DOOR (the middle of the building's
 * front), walks down to the pavement, along the pavements of its route,
 * across the roads at the junctions (waiting while a vehicle crosses
 * there), and in at the door of its destination.
 *
 * LEVELS OF SIMULATION. Within TrafficDesc.full_radius of the EYE (given to
 * every step) everything is simulated each step. Farther away a vehicle or
 * a person is COARSE: moved once every TRAFFIC_COARSE_STEPS steps with
 * that much time, a vehicle at the speed its gap allows without the
 * smooth rule and without claiming junctions (still never overlapping),
 * a person straight along its legs. On purpose the eye is an input of the
 * step: the same eyes give the same streets.
 *
 * MEMORY. Everything is in the Traffic (about 3.6 MB: fixed arrays, no
 * pointer it owns): a static, or one allocation at load time, never on the
 * stack. The plan is only READ during traffic_init: the traffic copies
 * what it needs (the roads, the junctions, the lots' doors), so the plan
 * may go afterwards. Pools: TRAFFIC_MAX_VEHICLES vehicles and
 * TRAFFIC_MAX_PEOPLE people, each with an 'active' state; when one is
 * full nothing more is added (counted in the stats), nothing overruns.
 * Part: core (it needs only core/math.h, core/rng.h, core/hash.h and the
 * plan).
 *
 * Example (from labs/game/lab_streets.c):
 *     static CityPlan g_plan;                      // about 4 MB: static
 *     static Traffic g_traffic;                    // about 3.6 MB: static
 *     TrafficDesc td = traffic_desc_default(seed);
 *     td.time_of_day = 8.0f * 3600.0f;            // the morning's rush
 *     if (!traffic_init(&g_traffic, &g_plan, &td)) return;
 *     ...                                          // each tick:
 *     traffic_step(&g_traffic, dt, eye);           // the eye in the plan's frame (x, z of the town)
 *     for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
 *         TrafficPose p;
 *         if (traffic_vehicle_pose(&g_traffic, i, &p)) { ... p.pos, p.heading ... }
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/math.h"
#include "core/rng.h"
#include "systems/cityplan.h"

/* The pools and the other fixed numbers. */
enum {
    TRAFFIC_MAX_VEHICLES = 2000,
    TRAFFIC_MAX_PEOPLE   = 5000,
    TRAFFIC_ROUTE        = 48,    /* route steps an agent holds; a longer route is searched on from its end */
    TRAFFIC_HOURS        = 24,    /* the demand curve's points: one an hour */
    TRAFFIC_MAX_GATES    = 16,    /* main roads leaving the town, where vehicles come and go */
    TRAFFIC_COARSE_STEPS = 4,     /* a coarse agent moves once in this many steps */
    TRAFFIC_HOLDS        = 4,     /* vehicles crossing one junction at once, on ways that do not cross */
    TRAFFIC_LANES        = 2 * CITYPLAN_MAX_ROADS,   /* one lane each way of every road */
    TRAFFIC_HEAP         = 2 * CITYPLAN_MAX_ROADS + 16,   /* the route search's queue */
};

/* The least space, metres, between two vehicles of a lane (bumper to bumper). */
#define TRAFFIC_MIN_GAP 0.5f

/* Seconds in a day: the clock of the routines and the demand. */
#define TRAFFIC_DAY 86400.0f

/* Which side of the road vehicles drive on. */
typedef enum TrafficDrive {
    TRAFFIC_DRIVE_RIGHT,   /* most of the world */
    TRAFFIC_DRIVE_LEFT,    /* Britain, Ireland, Japan, Australia ... */
} TrafficDrive;

/* A vehicle's body: its size (traffic_vehicle_size) and its mesh. */
typedef enum TrafficVehicleKind {
    TRAFFIC_HATCH,    /* a small car */
    TRAFFIC_SALOON,
    TRAFFIC_ESTATE,
    TRAFFIC_VAN,
    TRAFFIC_BUS,      /* a double-decker, on the main roads */
    TRAFFIC_LORRY,    /* to and from industry */
    TRAFFIC_VEHICLE_KIND_COUNT
} TrafficVehicleKind;

/* What a slot of the vehicles' pool holds. */
typedef enum TrafficVehicleState {
    TRAFFIC_VEHICLE_FREE,      /* nothing: the slot is free */
    TRAFFIC_VEHICLE_DRIVING,   /* in a lane (or turning into one) */
    TRAFFIC_VEHICLE_PARKED,    /* at the kerb of a residential street, waiting to leave */
    TRAFFIC_VEHICLE_ARRIVED,   /* a kept vehicle (traffic_add_vehicle) that reached its destination: stopped there */
} TrafficVehicleState;

/* What a slot of the people's pool holds. */
typedef enum TrafficPersonState {
    TRAFFIC_PERSON_FREE,       /* nobody: the slot is free */
    TRAFFIC_PERSON_INSIDE,     /* in a building, off the street */
    TRAFFIC_PERSON_WALKING,
} TrafficPersonState;

/* The kind of straight leg a walking person is on. */
typedef enum TrafficWalk {
    TRAFFIC_WALK_DOOR,         /* between a building's door and the pavement */
    TRAFFIC_WALK_PAVEMENT,     /* along a road's pavement (or a footpath) */
    TRAFFIC_WALK_CROSSING,     /* across a junction, from one pavement corner to another */
} TrafficWalk;

/* What a thing stands on (TrafficPose.surface), for the height it is drawn at. */
typedef enum TrafficSurface {
    TRAFFIC_ON_ROAD,           /* the carriageway */
    TRAFFIC_ON_PAVEMENT,       /* a pavement (raised by its kerb) */
    TRAFFIC_ON_LOT,            /* a lot's ground: a front garden, a yard */
} TrafficSurface;

/* How the streets are filled. Start from traffic_desc_default. */
typedef struct TrafficDesc {
    Uint64       seed;
    TrafficDrive drive;
    int          vehicles;          /* vehicles on the roads at a demand of 1 (0 .. TRAFFIC_MAX_VEHICLES) */
    int          parked;            /* vehicles parked on the residential streets at the start (with 'vehicles':
                                     * at most TRAFFIC_MAX_VEHICLES) */
    int          people;            /* people living in the town (0 .. TRAFFIC_MAX_PEOPLE) */
    float        demand[TRAFFIC_HOURS];   /* the share of 'vehicles' on the roads at each hour, 0..1, read
                                           * between the hours as a straight line */
    float        time_of_day;       /* seconds after midnight at the start (0 .. TRAFFIC_DAY) */
    float        time_scale;        /* seconds of the day that pass in one second of dt (1: as it happens) */
    float        full_radius;       /* metres from the eye inside which everything is simulated fully */
    int          searches;          /* route searches a step at most (vehicles and people together) */
    float        spawn_rate;        /* vehicles a second at most that come in at the gates */
} TrafficDesc;

/* One road as the traffic keeps it (copied from the plan by traffic_init). */
typedef struct TrafficRoad {
    int          a, b;              /* its junctions */
    CityRoadKind kind;
    float        width, pavement;   /* the carriageway, kerb to kerb; one pavement */
    Vec2         start;             /* junction a's place */
    Vec2         dir;               /* a to b, length 1 */
    float        length;            /* a to b, metres */
    float        lane_from;         /* the lanes run from this far along a to b ... */
    float        lane_to;           /* ... to this far (short of the junctions) */
    float        limit;             /* the speed limit, metres a second (0: no vehicles: a footpath) */
    int          rank;              /* the give-way rank: 3 arterial, 2 high street and industrial, 1 street, 0 lane */
} TrafficRoad;

/* One junction as the traffic keeps it. */
typedef struct TrafficJunction {
    Vec2  pos;
    int   first, count;      /* its roads: Traffic.links[first .. first + count) */
    int   degree;            /* roads meeting here that vehicles use */
    float clear;             /* metres from its middle where the lanes stop */
    float corner;            /* metres from its middle where the pavements' corners are */
} TrafficJunction;

/* A lot people come and go from (and vehicles drive to): copied from the plan. */
typedef struct TrafficPlace {
    int        road, side;   /* the road its front faces; 0: on that road's left going a to b, 1: its right */
    float      along;        /* where the middle of its front is along the road, metres from a */
    Vec2       door;         /* its building's door: the middle of the building's front */
    CityLotUse use;
} TrafficPlace;

/* One vehicle. Read it; change it only through the calls. */
typedef struct TrafficVehicle {
    Uint8  state;            /* TrafficVehicleState */
    Uint8  kind;             /* TrafficVehicleKind */
    Uint8  dir;              /* its lane: 0 along its road a to b, 1 b to a */
    Uint8  from_dir;         /* the lane it turned from (with from_road) */
    bool   coarse;           /* far from the eye: moved coarsely */
    bool   keep;             /* added by traffic_add_vehicle: stops at its destination, never removed */
    bool   exiting;          /* its destination is a gate: it leaves the town there */
    bool   route_more;       /* its route goes on past its last step: searched again there */
    bool   want_route;       /* waiting for a route search */
    bool   braking;          /* it slowed in the last step it moved */
    int    road;             /* its lane's road (parked: the road it is parked beside) */
    float  s;                /* its centre along its lane, metres (negative: turning into it) */
    float  speed;            /* metres a second */
    float  length;           /* bumper to bumper */
    int    from_road;        /* the road it turned from (-1: none: it started in this lane) */
    float  turn;             /* the length of the curve from that lane into this one */
    int    dest_road;        /* where it goes: a road (-1: a gate) ... */
    float  dest_along;       /* ... and how far along it, from a */
    int    dest_lot;         /* the lot it goes to (-1: none) */
    int    gate;             /* exiting: the gate's junction */
    int    holding;          /* the junction it has claimed and is crossing (-1: none) */
    Uint32 look;             /* its seed: colour and details */
    float  pace;             /* its driver's share of the limit (0.85 .. 1.1) */
    float  wait;             /* seconds stopped at a junction's line */
    float  until;            /* parked: the clock (seconds since the start) it leaves at */
    Uint16 route_len, route_pos;          /* its route: steps [route_pos .. route_len) to go */
    Sint16 route[TRAFFIC_ROUTE];          /* each step a lane: road * 2 + dir */
    int    trips;            /* destinations reached */
} TrafficVehicle;

/* One person. Read it; change it only through the calls. */
typedef struct TrafficPerson {
    Uint8  state;            /* TrafficPersonState */
    Uint8  walk;             /* TrafficWalk: the leg it is on */
    Uint8  side;             /* walking on a pavement: 0 the road's left going a to b, 1 its right */
    bool   coarse;
    bool   want_route;
    bool   route_more;
    bool   arriving;         /* on its last pavement leg or going in at the door */
    int    home, work, shop; /* lots (-1: none) */
    int    at;               /* inside: the lot it is in; walking: the lot it walks to */
    int    from_lot;         /* walking: the lot it left */
    int    road;             /* walking: the road whose pavement (or crossing) it is on */
    int    junction;         /* crossing: the junction it crosses */
    Vec2   from, to;         /* the straight leg it walks now */
    float  u, leg;           /* metres along it; its length */
    float  pace;             /* metres a second */
    float  lane;             /* where across a pavement it walks, a share of the width (0.3 .. 0.75) */
    float  wait;             /* seconds waited at a crossing */
    Uint32 look;             /* its seed: clothes, build */
    int    task;             /* the day's next trip */
    int    day;              /* the day its trips are counted in */
    Uint16 route_len, route_pos;
    Sint16 route[TRAFFIC_ROUTE];          /* each step a road walked: road * 2 + (0: towards b, 1: towards a) */
    int    trips;            /* destinations reached */
} TrafficPerson;

/* Where a vehicle or a person is, to draw it (traffic_vehicle_pose,
 * traffic_person_pose). A value. */
typedef struct TrafficPose {
    Vec2           pos;      /* the plan's frame, metres (a vehicle: its centre; a person: its feet) */
    float          heading;  /* radians: 0 faces north (+y of the plan, the world's +z), a quarter turn east (+x) */
    float          speed;    /* metres a second */
    float          length;   /* a vehicle's, bumper to bumper (a person: 0) */
    int            kind;     /* a vehicle's TrafficVehicleKind (a person: 0) */
    Uint32         look;     /* its seed */
    TrafficSurface surface;
    bool           braking;  /* a vehicle that is slowing (its brake lights) */
} TrafficPose;

/* A vehicle's claim on a junction in one step (the step's scratch). */
typedef struct TrafficClaim {
    float score;            /* the bigger road and the longer wait: the higher, the sooner */
    int   vehicle, junction;
    int   from, to;         /* the lanes it crosses from and into */
} TrafficClaim;

/* What the last step did. */
typedef struct TrafficStats {
    int   driving, parked, arrived;      /* vehicles in each state */
    int   walking, inside;               /* people */
    int   coarse;                        /* agents moved coarsely */
    int   target;                        /* vehicles the demand asks for on the roads now */
    int   searches;                      /* route searches made in the step */
    int   searches_waiting;              /* agents still waiting for one */
    int   spawned, despawned;            /* vehicles in and out (through the gates, parking, yards) since the start */
    int   pool_full;                     /* vehicles that could not be added: the pool was full */
    int   claims;                        /* vehicles crossing a junction they claimed */
} TrafficStats;

/* The streets. Caller-owned (a static), zeroed = not made; the fields are
 * the traffic's own: read them, change them only through the calls. */
typedef struct Traffic {
    bool            made;
    TrafficDesc     desc;
    double          clock;               /* simulated seconds since the start (doubles: days of them) */
    float           day_time;            /* seconds after midnight now */
    int             day;                 /* days passed since the start */
    Uint64          steps;
    Rng             rng;                 /* the one random stream: spawns and choices, in step order */
    float           spawn_budget;        /* vehicles owed to the gates */
    float           town_radius;
    int             road_count, junction_count;
    TrafficRoad     roads[CITYPLAN_MAX_ROADS];
    TrafficJunction junctions[CITYPLAN_MAX_JUNCTIONS];
    int             links[2 * CITYPLAN_MAX_ROADS];   /* each junction's roads, junction by junction */
    TrafficPlace    places[CITYPLAN_MAX_LOTS];       /* one a plan lot (road -1: none) */
    int             home_count, work_count, shop_count;
    int             homes[CITYPLAN_MAX_LOTS], works[CITYPLAN_MAX_LOTS], shops[CITYPLAN_MAX_LOTS];   /* lot numbers */
    int             gate_count;
    int             gates[TRAFFIC_MAX_GATES];        /* junctions at the town's edge on main roads */
    TrafficVehicle  vehicles[TRAFFIC_MAX_VEHICLES];
    TrafficPerson   people[TRAFFIC_MAX_PEOPLE];
    TrafficStats    stats;
    /* The step's scratch (meaningless between steps). */
    int             lane_first[TRAFFIC_LANES + 1];   /* each lane's vehicles in lane_items, front first */
    int             lane_items[TRAFFIC_MAX_VEHICLES];
    float           lane_tail[TRAFFIC_LANES];        /* the rearmost vehicle's s in each lane (huge: none) */
    float           lane_tail_len[TRAFFIC_LANES];    /* ... its length */
    float           lane_tail_speed[TRAFFIC_LANES];  /* ... and its speed */
    int             holder[CITYPLAN_MAX_JUNCTIONS][TRAFFIC_HOLDS];   /* the vehicles crossing each junction, the first
                                                                      * places filled (-1: a free place) */
    int             hold_from[CITYPLAN_MAX_JUNCTIONS][TRAFFIC_HOLDS];   /* ... the lanes they cross from */
    int             hold_to[CITYPLAN_MAX_JUNCTIONS][TRAFFIC_HOLDS];     /* ... and into */
    TrafficClaim    claims[TRAFFIC_MAX_VEHICLES];    /* the step's claims, best first */
    int             cursor_vehicle, cursor_person;   /* where the next step's route searches start (round robin) */
    /* The route search's scratch. */
    Uint32          search_id;
    Uint32          seen[CITYPLAN_MAX_JUNCTIONS];    /* search_id when 'cost' and 'via' are this search's */
    float           cost[CITYPLAN_MAX_JUNCTIONS];
    int             via[CITYPLAN_MAX_JUNCTIONS];     /* the road a junction was reached by (-1: a source) */
    int             heap_count;
    float           heap_key[TRAFFIC_HEAP];
    int             heap_item[TRAFFIC_HEAP];
    int             path[CITYPLAN_MAX_JUNCTIONS];    /* a found path, its roads from the end back */
} Traffic;

/* A description to start from: 'seed', driving on the right, 600 vehicles
 * at a demand of 1 and 300 parked, 3000 people, rush hours at 8:00 and
 * 17:00 and quiet nights, the day starting at 8:00 and passing as it
 * happens, full simulation within 400 m of the eye, 24 searches a step,
 * 6 vehicles a second at the gates. */
TrafficDesc traffic_desc_default(Uint64 seed);

/* Fills the streets of 'plan' (only read, during the call) into 't'
 * (written whole): the roads and junctions copied, the lanes and the
 * doors worked out, the gates found, the people given homes, work and a
 * place for the start's time of day, parked vehicles on the residential
 * streets and vehicles on the roads as the demand asks. False (logged, 't'
 * left zeroed) on a NULL argument or a description out of range. A plan
 * with no roads gives empty streets (true). */
bool traffic_init(Traffic *t, const CityPlan *plan, const TrafficDesc *desc);

/* Moves everything 'dt' seconds on (0 .. 1: a step of the game's tick).
 * 'eye' is where the viewer is, in the plan's frame: within
 * desc.full_radius of it everything is fully simulated. Allocates nothing. */
void traffic_step(Traffic *t, float dt, Vec2 eye);

/* Adds a vehicle of 'kind' in lane (road, dir) at 's' metres along it,
 * still, KEPT (never removed: it stops at its destination, state
 * TRAFFIC_VEHICLE_ARRIVED), driving to 'dest_along' metres along road
 * 'dest_road' from its a. Returns its slot, or -1: the pool is full, a
 * road out of range or one vehicles do not use, or no room at 's'. */
int traffic_add_vehicle(Traffic *t, TrafficVehicleKind kind, int road, int dir, float s, int dest_road, float dest_along);

/* Vehicle or person 'i' as it is to be drawn (out: '*pose'); false for a
 * free slot (and an index out of range), and for a person inside. */
bool traffic_vehicle_pose(const Traffic *t, int i, TrafficPose *pose);
bool traffic_person_pose(const Traffic *t, int i, TrafficPose *pose);

/* A lane's length, metres (0 for a footpath or a road out of range). */
float traffic_lane_length(const Traffic *t, int road);

/* The point 's' metres along lane (road, dir), on its middle line (out:
 * its way, length 1, in '*dir_out'; may be NULL). */
Vec2 traffic_lane_point(const Traffic *t, int road, int dir, float s, Vec2 *dir_out);

/* A body's size: its length and width, metres. Pure. */
float traffic_vehicle_length(TrafficVehicleKind kind);
float traffic_vehicle_width(TrafficVehicleKind kind);

/* The share of desc.vehicles the demand curve 'demand' asks for at
 * 'day_time' seconds after midnight (wrapped into the day). Pure. */
float traffic_demand_at(const float demand[TRAFFIC_HOURS], float day_time);

/* A body's name in capitals ("HATCH", "LORRY"); "?" out of range. */
const char *traffic_vehicle_kind_name(TrafficVehicleKind kind);
