/* =============================================================================
 * tests/test_traffic.c: life on a town's streets (systems/traffic.h)
 *
 *   - a description out of range is refused, the traffic left zeroed;
 *   - DETERMINISM: one plan, one description, the same steps and eyes give
 *     the same vehicles and people, byte for byte; another seed others;
 *   - NO OVERLAP: after every step, no two driving vehicles of a lane
 *     overlap (their centres at least half their lengths apart);
 *   - ON THE ROADS: every driving vehicle stands on a carriageway (within
 *     half a road's width of the nearest road's centre line, or inside a
 *     junction); PEOPLE walk on pavements and footpaths, at crossings, or
 *     inside lots (their front gardens, between door and pavement);
 *   - THE POOLS: never more than their sizes, the states counted right, a
 *     demand larger than the pool only fills it;
 *   - A JOURNEY: a vehicle sent across the town reaches its destination;
 *   - THE HOURS: the morning's rush has many more vehicles on the roads
 *     than the small hours, and people walking;
 *   - THE DRAWING (render3d/traffic3d.h) on a collecting pass: the meshes
 *     made the same twice, vehicles and people drawn near the eye, none
 *     past the reach, a figure of one's own called once a person.
 * The checks are written from the definitions with the plan's own data
 * (cityplan_road_at, the lots), not with the module's helpers.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/math.h"
#include "systems/cityplan.h"
#include "systems/traffic.h"
#include "render3d/traffic3d.h"

/* Megabytes each: static, never on the stack. */
static CityPlan g_plan;
static Traffic g_a, g_b;

static const float DT = 0.1f;   /* a coarse tick, so minutes of traffic run quickly */

static void make_plan(Uint64 seed)
{
    CityPlanDesc d = cityplan_desc_default(seed);
    REQUIRE(cityplan_generate(&d, &g_plan));
}

static void test_refused(void)
{
    make_plan(5);
    TrafficDesc d = traffic_desc_default(1);
    d.vehicles = TRAFFIC_MAX_VEHICLES;
    d.parked = 1;   /* together more than the pool */
    CHECK(!traffic_init(&g_a, &g_plan, &d) && !g_a.made);
    d = traffic_desc_default(1);
    d.people = TRAFFIC_MAX_PEOPLE + 1;
    CHECK(!traffic_init(&g_a, &g_plan, &d));
    d = traffic_desc_default(1);
    d.searches = 0;
    CHECK(!traffic_init(&g_a, &g_plan, &d));
    CHECK(!traffic_init(&g_a, NULL, &d) && !traffic_init(NULL, &g_plan, &d));
}

/* No two driving vehicles of one lane overlap; returns the vehicles driving. */
static int check_lanes(const Traffic *t)
{
    static int lane_of[TRAFFIC_MAX_VEHICLES];
    int n = 0, bad = 0;
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        const TrafficVehicle *v = &t->vehicles[i];
        lane_of[i] = v->state == TRAFFIC_VEHICLE_DRIVING ? v->road * 2 + v->dir : -1;
        n += lane_of[i] >= 0 ? 1 : 0;
    }
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        if (lane_of[i] < 0) continue;
        for (int k = i + 1; k < TRAFFIC_MAX_VEHICLES; k++) {
            if (lane_of[k] != lane_of[i]) continue;
            const TrafficVehicle *a = &t->vehicles[i], *b = &t->vehicles[k];
            if (SDL_fabsf(a->s - b->s) < (a->length + b->length) * 0.5f - 0.01f) {
                if (bad++ < 3) fprintf(stderr, "  overlap: lane %d, s %.2f and %.2f\n", lane_of[i], (double)a->s, (double)b->s);
            }
        }
    }
    CHECK(bad == 0);
    return n;
}

/* Every driving vehicle on a carriageway. */
static void check_on_roads(const Traffic *t)
{
    int bad = 0;
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        TrafficPose p;
        if (!traffic_vehicle_pose(t, i, &p) || t->vehicles[i].state != TRAFFIC_VEHICLE_DRIVING) continue;
        float d;
        const int r = cityplan_road_at(&g_plan, p.pos, &d);
        if (r < 0 || d > g_plan.roads[r].width * 0.5f + 1.0f) {
            if (bad++ < 3) fprintf(stderr, "  off the road: vehicle %d at %.1f, %.1f, %.2f m from road %d\n", i, (double)p.pos.x, (double)p.pos.y, (double)d, r);
        }
    }
    CHECK(bad == 0);
}

/* True when p is on a pavement or footpath of some road (lateral band), give or take 'tol'. */
static bool on_pavement(Vec2 p, float tol)
{
    for (int i = 0; i < g_plan.road_count; i++) {
        const CityRoad *r = &g_plan.roads[i];
        const Vec2 a = g_plan.junctions[r->a].pos, b = g_plan.junctions[r->b].pos;
        const Vec2 ab = vec2_sub(b, a);
        const float len = vec2_length(ab);
        if (len <= 0.0f) continue;
        const Vec2 u = vec2_scale(ab, 1.0f / len);
        const float along = vec2_dot(vec2_sub(p, a), u), lat = SDL_fabsf(vec2_cross(u, vec2_sub(p, a)));
        if (along < -tol || along > len + tol) continue;
        const float h = r->width * 0.5f;
        if (r->pavement > 0.0f ? (lat >= h - tol && lat <= h + r->pavement + tol) : lat <= h + tol) return true;
    }
    return false;
}

/* True when p is at a junction's crossing: within the reach of its widest road and its pavement, both ways. */
static bool at_crossing(const Traffic *t, Vec2 p)
{
    for (int j = 0; j < g_plan.junction_count; j++) {
        const float d = vec2_length(vec2_sub(p, g_plan.junctions[j].pos));
        if (d > 40.0f) continue;
        float reach = 0.0f;
        for (int k = 0; k < g_plan.road_count; k++) {
            const CityRoad *r = &g_plan.roads[k];
            if (r->a == j || r->b == j) reach = SDL_max(reach, r->width * 0.5f + r->pavement);
        }
        const float corner = t->junctions[j].corner;
        if (d <= SDL_sqrtf(corner * corner + reach * reach) + 0.5f) return true;
    }
    return false;
}

/* Every walking person on a pavement, a crossing, or a lot. */
static int check_people(const Traffic *t)
{
    int bad = 0, walking = 0;
    for (int i = 0; i < TRAFFIC_MAX_PEOPLE; i++) {
        TrafficPose p;
        if (!traffic_person_pose(t, i, &p)) continue;
        walking++;
        if (on_pavement(p.pos, 0.3f) || at_crossing(t, p.pos) || cityplan_lot_at(&g_plan, p.pos) >= 0) continue;
        if (bad++ < 3) fprintf(stderr, "  person %d off the pavements at %.1f, %.1f (leg %d)\n", i, (double)p.pos.x, (double)p.pos.y, t->people[i].walk);
    }
    CHECK(bad == 0);
    return walking;
}

/* The pools: states counted as the stats say, nothing past the sizes. */
static void check_pools(const Traffic *t)
{
    int driving = 0, parked = 0, arrived = 0, walking = 0, inside = 0;
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        const Uint8 s = t->vehicles[i].state;
        driving += s == TRAFFIC_VEHICLE_DRIVING;
        parked += s == TRAFFIC_VEHICLE_PARKED;
        arrived += s == TRAFFIC_VEHICLE_ARRIVED;
    }
    for (int i = 0; i < TRAFFIC_MAX_PEOPLE; i++) {
        walking += t->people[i].state == TRAFFIC_PERSON_WALKING;
        inside += t->people[i].state == TRAFFIC_PERSON_INSIDE;
    }
    CHECK(driving == t->stats.driving && parked == t->stats.parked && arrived == t->stats.arrived);
    CHECK(walking == t->stats.walking && inside == t->stats.inside && walking + inside <= t->desc.people);
    CHECK(driving + parked + arrived <= TRAFFIC_MAX_VEHICLES);
}

/* An eye that circles the centre, so vehicles go full and coarse. */
static Vec2 eye_at(int step)
{
    const float a = (float)step * 0.002f;
    return vec2(SDL_cosf(a) * 300.0f, SDL_sinf(a) * 300.0f);
}

static void test_determinism_and_invariants(void)
{
    make_plan(5);
    TrafficDesc d = traffic_desc_default(3);
    REQUIRE(traffic_init(&g_a, &g_plan, &d));
    REQUIRE(traffic_init(&g_b, &g_plan, &d));
    CHECK(g_a.gate_count > 0 && g_a.home_count > 0 && g_a.work_count > 0);
    int most_driving = 0, most_walking = 0;
    for (int s = 0; s < 1200; s++) {   /* two minutes */
        traffic_step(&g_a, DT, eye_at(s));
        traffic_step(&g_b, DT, eye_at(s));
        const int driving = check_lanes(&g_a);
        most_driving = SDL_max(most_driving, driving);
        if (s % 100 == 99) {
            check_on_roads(&g_a);
            most_walking = SDL_max(most_walking, check_people(&g_a));
            check_pools(&g_a);
        }
    }
    CHECK(same_bytes(g_a.vehicles, g_b.vehicles, sizeof g_a.vehicles));
    CHECK(same_bytes(g_a.people, g_b.people, sizeof g_a.people));
    CHECK(same_bytes(&g_a.stats, &g_b.stats, sizeof g_a.stats));
    CHECK(most_driving > 100 && most_walking > 20 && g_a.stats.coarse > 0);
    int trips = 0, people_trips = 0;
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) trips += g_a.vehicles[i].trips;
    for (int i = 0; i < TRAFFIC_MAX_PEOPLE; i++) people_trips += g_a.people[i].trips;
    fprintf(stderr, "  2 min at 8:00: %d driving (target %d), %d parked, %d walking, %d vehicle trips, %d people's, %d spawned, %d gone\n",
            g_a.stats.driving, g_a.stats.target, g_a.stats.parked, g_a.stats.walking, trips, people_trips, g_a.stats.spawned,
            g_a.stats.despawned);
    CHECK(trips > 0 && people_trips > 0);
    d.seed = 4;
    REQUIRE(traffic_init(&g_b, &g_plan, &d));
    for (int s = 0; s < 10; s++) traffic_step(&g_b, DT, eye_at(s));
    CHECK(!same_bytes(g_a.vehicles, g_b.vehicles, sizeof g_a.vehicles));
}

static void test_hours(void)
{
    make_plan(5);
    TrafficDesc d = traffic_desc_default(9);
    d.time_of_day = 8.0f * 3600.0f;
    REQUIRE(traffic_init(&g_a, &g_plan, &d));
    d.time_of_day = 3.0f * 3600.0f;
    REQUIRE(traffic_init(&g_b, &g_plan, &d));
    for (int s = 0; s < 600; s++) {
        traffic_step(&g_a, DT, vec2(0.0f, 0.0f));
        traffic_step(&g_b, DT, vec2(0.0f, 0.0f));
    }
    fprintf(stderr, "  8:00 %d driving, %d walking; 3:00 %d driving, %d walking\n", g_a.stats.driving, g_a.stats.walking, g_b.stats.driving,
            g_b.stats.walking);
    CHECK(g_a.stats.driving > 3 * g_b.stats.driving && g_a.stats.driving > 200);
    CHECK(g_a.stats.walking > g_b.stats.walking);
    CHECK(traffic_demand_at(d.demand, 8.0f * 3600.0f) > traffic_demand_at(d.demand, 3.0f * 3600.0f) * 5.0f);
}

static void test_full_pool(void)
{
    make_plan(5);
    TrafficDesc d = traffic_desc_default(2);
    d.vehicles = TRAFFIC_MAX_VEHICLES;
    d.parked = 0;
    d.people = TRAFFIC_MAX_PEOPLE;
    d.spawn_rate = 1000.0f;
    REQUIRE(traffic_init(&g_a, &g_plan, &d));
    for (int s = 0; s < 300; s++) {
        traffic_step(&g_a, DT, vec2(0.0f, 0.0f));
        check_lanes(&g_a);
    }
    check_pools(&g_a);
    CHECK(g_a.stats.driving <= TRAFFIC_MAX_VEHICLES && g_a.stats.driving > 1000);
}

/* The road (vehicles use it) farthest from the centre towards 'way'. */
static int road_towards(Vec2 way)
{
    int best = -1;
    float best_d = 0.0f;
    for (int i = 0; i < g_plan.road_count; i++) {
        const CityRoad *r = &g_plan.roads[i];
        if (r->kind == CITYPLAN_ROAD_PATH || r->kind == CITYPLAN_ROAD_ARTERIAL || traffic_lane_length(&g_a, i) < 20.0f) continue;
        const Vec2 m = vec2_scale(vec2_add(g_plan.junctions[r->a].pos, g_plan.junctions[r->b].pos), 0.5f);
        const float d = vec2_dot(m, way);
        if (d > best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static void test_journey(void)
{
    make_plan(5);
    TrafficDesc d = traffic_desc_default(6);
    d.vehicles = 0;
    d.parked = 0;
    d.people = 0;
    REQUIRE(traffic_init(&g_a, &g_plan, &d));
    const int from = road_towards(vec2(1.0f, 0.2f)), to = road_towards(vec2(-1.0f, -0.2f));
    REQUIRE(from >= 0 && to >= 0 && from != to);
    const float along = vec2_length(vec2_sub(g_plan.junctions[g_plan.roads[to].b].pos, g_plan.junctions[g_plan.roads[to].a].pos)) * 0.5f;
    const int v = traffic_add_vehicle(&g_a, TRAFFIC_SALOON, from, 0, 5.0f, to, along);
    REQUIRE(v >= 0);
    CHECK(traffic_add_vehicle(&g_a, TRAFFIC_SALOON, from, 0, 5.0f, to, along) < 0);   /* no room: the first one is there */
    const Vec2 start = g_plan.junctions[g_plan.roads[from].a].pos;
    int s = 0;
    for (; s < 12000 && g_a.vehicles[v].state == TRAFFIC_VEHICLE_DRIVING; s++) traffic_step(&g_a, DT, start);
    TrafficPose p;
    REQUIRE(traffic_vehicle_pose(&g_a, v, &p));
    const Vec2 dest = vec2_add(g_plan.junctions[g_plan.roads[to].a].pos,
                               vec2_scale(vec2_normalise(vec2_sub(g_plan.junctions[g_plan.roads[to].b].pos, g_plan.junctions[g_plan.roads[to].a].pos),
                                                         vec2(0.0f, 1.0f)), along));
    fprintf(stderr, "  journey: %.0f m across, %.0f s, %.1f m from its destination\n",
            (double)vec2_length(vec2_sub(dest, start)), (double)((float)s * DT), (double)vec2_length(vec2_sub(p.pos, dest)));
    CHECK(g_a.vehicles[v].state == TRAFFIC_VEHICLE_ARRIVED && g_a.vehicles[v].road == to && g_a.vehicles[v].trips == 1);
    CHECK(vec2_length(vec2_sub(p.pos, dest)) < g_plan.roads[to].width + 6.0f);
    CHECK(vec2_length(vec2_sub(dest, start)) > 600.0f);
}

static Depth3 g_collect;
static Depth3Vertex g_verts[262144];
static Traffic3 g_cars, g_cars2;
static int g_figures;

/* A figure of one's own: counts the calls (the seam skinned people come in at). */
static void own_figure(void *ctx, Depth3 *d, const Traffic3Person *p)
{
    (void)d;
    (void)p;
    (*(int *)ctx)++;
}

static void test_draw(void)
{
    make_plan(5);
    TrafficDesc td = traffic_desc_default(3);
    REQUIRE(traffic_init(&g_a, &g_plan, &td));
    for (int s = 0; s < 300; s++) traffic_step(&g_a, DT, vec2(0.0f, 0.0f));
    depth3_begin_collect(&g_collect, g_verts, 262144);
    Traffic3Desc desc = traffic3_desc_default();
    desc.vehicle_reach = 160.0f;
    REQUIRE(traffic3_init(&g_cars, &g_collect, &desc) && traffic3_init(&g_cars2, &g_collect, &desc));
    for (int k = 0; k < TRAFFIC_VEHICLE_KIND_COUNT; k++) {
        for (int p = 0; p < TRAFFIC3_BODY_PART_COUNT; p++) {
            const Depth3Mesh *m = &g_cars.body[k][p], *m2 = &g_cars2.body[k][p];
            CHECK(m->count >= 12 && m->count == m2->count && same_bytes(m->vertices, m2->vertices, m->count * sizeof m->vertices[0]));
        }
        CHECK(g_cars.body[k][TRAFFIC3_LOW].count < g_cars.body[k][TRAFFIC3_PAINT].count + g_cars.body[k][TRAFFIC3_TRIM].count);
    }
    (void)depth3_begin(&g_collect, NULL);
    traffic3_draw(&g_cars, &g_collect, &g_a, NULL, vec3(0.0f, 2.0f, 0.0f), 1.0f);
    depth3_end(&g_collect, NULL, NULL);
    const Traffic3Stats st = g_cars.stats;
    fprintf(stderr, "  drawn: %d vehicles (%d full), %d people (%d full), %d headlights, %u vertices\n", st.vehicles, st.vehicles_full, st.people,
            st.people_full, st.lights, (unsigned)g_collect.count);
    CHECK(st.vehicles > 10 && st.vehicles_full > 0 && st.people > 0 && st.lights == desc.lights && g_collect.count > 1000);
    int near = 0;
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        TrafficPose p;
        if (traffic_vehicle_pose(&g_a, i, &p) && vec2_length(p.pos) * vec2_length(p.pos) + 4.0f <= 160.0f * 160.0f) near++;
    }
    CHECK(st.vehicles == near);
    g_figures = 0;
    g_cars.desc.draw_person = own_figure;
    g_cars.desc.person_ctx = &g_figures;
    (void)depth3_begin(&g_collect, NULL);
    traffic3_draw(&g_cars, &g_collect, &g_a, NULL, vec3(0.0f, 2.0f, 0.0f), 0.0f);
    depth3_end(&g_collect, NULL, NULL);
    CHECK(g_figures == g_cars.stats.people && g_figures > 0 && g_cars.stats.lights == 0);
    traffic3_release(&g_cars);
    traffic3_release(&g_cars2);
    CHECK(!g_cars.made && g_cars.body[0][0].count == 0);
}

int main(void)
{
    test_refused();
    test_determinism_and_invariants();
    test_hours();
    test_full_pool();
    test_journey();
    test_draw();
    return test_finish();
}
