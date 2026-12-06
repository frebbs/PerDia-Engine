/* =============================================================================
 * render3d/traffic3d.c: making the streets' meshes, drawing the vehicles and
 * the people, and their headlights (see render3d/traffic3d.h)
 *
 * traffic3_init draws each shape into a collecting pass (one scratch area,
 * allocated for the call and freed before it returns) and makes a mesh of
 * what was written. traffic3_draw reads each thing's pose from the Traffic
 * (in the plan's frame: x east, y north), turns it into the world through
 * the Town3's place, and adds one copy of each of its meshes; the nearest
 * driving vehicles (kept in a small sorted list while they are drawn) light
 * the road ahead by night.
 * ============================================================================= */

#include "render3d/traffic3d.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d_lights.h"

enum { SCRATCH_VERTICES = 16384 };   /* room for one shape's mesh while it is made */

/* The heights render3d/town3d.h draws its ground at (town3d_internal.h):
 * the carriageway, the pavements, the lots. */
static const float ROAD_Y = 0.04f, PAVEMENT_Y = 0.15f, LOT_Y = 0.02f;
static const float STRIDE = 0.75f;          /* metres a leg swings forward and back again: one step */
static const float LEG_SWING = 0.42f, ARM_SWING = 0.35f;   /* radians at a full walk */
static const Color HEADLIGHT = { 1.9f, 1.75f, 1.45f, 1.0f };

/* What traffic3_init needs only while it makes the meshes. */
typedef struct Traffic3Init {
    Depth3       collect;
    Depth3Vertex scratch[SCRATCH_VERTICES];
} Traffic3Init;

Traffic3Desc traffic3_desc_default(void)
{
    return (Traffic3Desc){
        .vehicle_detail = 90.0f,
        .vehicle_reach = 700.0f,
        .person_detail = 60.0f,
        .people_reach = 260.0f,
        .lights = 24,
        .light_reach = 30.0f,
        .draw_person = NULL,
        .person_ctx = NULL,
    };
}

/* Collects one shape (a body's part, or a person's when 'kind' < 0) and makes 'm' of it. */
static bool make_mesh(Traffic3Init *in, Depth3 *d, Depth3Mesh *m, int kind, int part)
{
    depth3_begin_collect(&in->collect, in->scratch, SCRATCH_VERTICES);
    (void)depth3_begin(&in->collect, NULL);
    if (kind >= 0) {
        traffic3_shape_body(&in->collect, (TrafficVehicleKind)kind, (Traffic3BodyPart)part);
    } else {
        traffic3_shape_person(&in->collect, (Traffic3PersonPart)part);
    }
    depth3_end(&in->collect, NULL, NULL);
    const Uint32 n = in->collect.count - in->collect.count % 3u;
    return n >= 3 && depth3_mesh_init(m, d, in->scratch, n);
}

bool traffic3_init(Traffic3 *t3, Depth3 *d, const Traffic3Desc *desc)
{
    if (t3 == NULL) return false;
    SDL_memset(t3, 0, sizeof *t3);
    if (d == NULL || desc == NULL) return false;
    Traffic3Init *in = (Traffic3Init *)SDL_malloc(sizeof *in);   /* ~0.8 MB: the heap, for this call only */
    if (in == NULL) {
        SDL_Log("traffic3: no memory to make the meshes");
        return false;
    }
    bool ok = true;
    for (int k = 0; ok && k < TRAFFIC_VEHICLE_KIND_COUNT; k++) {
        for (int p = 0; ok && p < TRAFFIC3_BODY_PART_COUNT; p++) ok = make_mesh(in, d, &t3->body[k][p], k, p);
    }
    for (int p = 0; ok && p < TRAFFIC3_PERSON_PART_COUNT; p++) ok = make_mesh(in, d, &t3->person[p], -1, p);
    SDL_free(in);
    if (!ok) {
        SDL_Log("traffic3: the meshes could not be made");
        traffic3_release(t3);
        return false;
    }
    t3->desc = *desc;
    t3->desc.lights = SDL_clamp(desc->lights, 0, TRAFFIC3_MAX_LIGHTS);
    t3->made = true;
    return true;
}

void traffic3_release(Traffic3 *t3)
{
    if (t3 == NULL) return;
    for (int k = 0; k < TRAFFIC_VEHICLE_KIND_COUNT; k++) {
        for (int p = 0; p < TRAFFIC3_BODY_PART_COUNT; p++) depth3_mesh_release(&t3->body[k][p]);
    }
    for (int p = 0; p < TRAFFIC3_PERSON_PART_COUNT; p++) depth3_mesh_release(&t3->person[p]);
    SDL_memset(t3, 0, sizeof *t3);
}

/* ---- The rigid figure ---------------------------------------------------------------- */

/* A copy of a limb hanging from 'joint' (the world), swung 'angle' radians forward about the figure's right. */
static Depth3Instance limb(Vec3 joint, Vec3 right, Vec3 forward, float angle, float scale, Color tint)
{
    const Vec3 up = vec3(0.0f, 1.0f, 0.0f);
    const float c = SDL_cosf(angle), s = SDL_sinf(angle);
    return (Depth3Instance){
        .pos = joint,
        .x = vec3_scale(right, scale),
        .y = vec3_scale(vec3_sub(vec3_scale(up, c), vec3_scale(forward, s)), scale),   /* the hanging limb's foot goes forward */
        .z = vec3_scale(vec3_add(vec3_scale(forward, c), vec3_scale(up, s)), scale),
        .tint = tint,
        .glow = 1.0f,
    };
}

void traffic3_draw_rigid(const Traffic3 *t3, Depth3 *d, const Traffic3Person *p)
{
    if (t3 == NULL || !t3->made || d == NULL || p == NULL) return;
    Color top, legs, skin;
    const float scale = traffic3_person_colors(p->look, &top, &legs, &skin);
    Depth3Instance body = depth3_instance(p->feet, p->yaw, scale);
    body.tint = top;
    if (p->distance > t3->desc.person_detail) {
        depth3_mesh_draw(d, &t3->person[TRAFFIC3_FIGURE], &body);
        return;
    }
    depth3_mesh_draw(d, &t3->person[TRAFFIC3_TORSO], &body);
    Depth3Instance head = body;
    head.tint = skin;
    depth3_mesh_draw(d, &t3->person[TRAFFIC3_HEAD], &head);
    const Vec3 right = vec3_scale(body.x, 1.0f / scale), forward = vec3_scale(body.z, 1.0f / scale);
    const float walk = SDL_clamp(p->speed / 1.2f, 0.0f, 1.0f);
    const float swing = SDL_sinf(p->stride * SDL_PI_F / STRIDE) * walk;
    for (int side = -1; side <= 1; side += 2) {
        const float sd = (float)side;
        const Vec3 hip = vec3_add(p->feet, vec3_add(vec3(0.0f, TRAFFIC3_HIP_Y * scale, 0.0f), vec3_scale(right, TRAFFIC3_HIP_X * scale * sd)));
        const Vec3 shoulder =
            vec3_add(p->feet, vec3_add(vec3(0.0f, TRAFFIC3_SHOULDER_Y * scale, 0.0f), vec3_scale(right, TRAFFIC3_SHOULDER_X * scale * sd)));
        const Depth3Instance leg = limb(hip, right, forward, LEG_SWING * swing * sd, scale, legs);
        const Depth3Instance arm = limb(shoulder, right, forward, -ARM_SWING * swing * sd, scale, top);
        depth3_mesh_draw(d, &t3->person[TRAFFIC3_LEG], &leg);
        depth3_mesh_draw(d, &t3->person[TRAFFIC3_ARM], &arm);
    }
}

/* ---- Drawing ----------------------------------------------------------------------------- */

/* The nearest driving vehicles seen, nearest first (a small sorted list). */
typedef struct Nearest {
    int   count;
    int   index[TRAFFIC3_MAX_LIGHTS];
    float distance[TRAFFIC3_MAX_LIGHTS];
} Nearest;

static void keep_nearest(Nearest *n, int max, int i, float distance)
{
    if (max <= 0 || (n->count == max && distance >= n->distance[max - 1])) return;
    int at = n->count < max ? n->count++ : max - 1;
    while (at > 0 && n->distance[at - 1] > distance) {
        n->index[at] = n->index[at - 1];
        n->distance[at] = n->distance[at - 1];
        at--;
    }
    n->index[at] = i;
    n->distance[at] = distance;
}

/* A plan-frame point (x east, y north) at 'height' over the town's ground,
 * in the world (no town: the plan's frame is the world's, flat, at y = 0). */
static Vec3 world_at(const Town3 *town, Vec2 p, float height)
{
    return town != NULL ? town3_to_world(town, vec3(p.x, height, p.y)) : vec3(p.x, height, p.y);
}

/* The town's turn about y (no town: none). */
static float town_yaw(const Town3 *town)
{
    return town != NULL ? town->desc.yaw : 0.0f;
}

/* One vehicle's copies (its full meshes or its low one; its lamps glowing 'night'). */
static void draw_vehicle(Traffic3 *t3, Depth3 *d, const TrafficPose *p, Vec3 at, float yaw, float distance, float night)
{
    const int kind = SDL_clamp(p->kind, 0, TRAFFIC_VEHICLE_KIND_COUNT - 1);
    Depth3Instance in = depth3_instance(at, yaw, 1.0f);
    const Color paint = traffic3_paint(p->look, (TrafficVehicleKind)kind);
    const bool full = distance <= t3->desc.vehicle_detail;
    in.tint = paint;
    depth3_mesh_draw(d, &t3->body[kind][full ? TRAFFIC3_PAINT : TRAFFIC3_LOW], &in);
    if (full) {
        in.tint = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
        depth3_mesh_draw(d, &t3->body[kind][TRAFFIC3_TRIM], &in);
        t3->stats.vehicles_full++;
    }
    if (full || night > 0.0f) {
        in.tint = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
        in.glow = night;
        depth3_mesh_draw(d, &t3->body[kind][TRAFFIC3_LAMPS], &in);
    }
    t3->stats.vehicles++;
}

/* The chosen vehicles' headlights, 'night' strong. */
static void add_headlights(Traffic3 *t3, Depth3 *d, const Traffic *traffic, const Town3 *town, const Nearest *n, float night)
{
    for (int k = 0; k < n->count; k++) {
        TrafficPose p;
        if (!traffic_vehicle_pose(traffic, n->index[k], &p)) continue;
        const Vec2 way = vec2(SDL_sinf(p.heading), SDL_cosf(p.heading));
        const Vec3 from = world_at(town, vec2_add(p.pos, vec2_scale(way, p.length * 0.5f + 0.2f)), ROAD_Y + 0.75f);
        const Vec3 ahead = vec3_sub(world_at(town, vec2_add(p.pos, vec2_scale(way, p.length * 0.5f + 10.0f)), ROAD_Y), from);
        const Color c = { HEADLIGHT.r * night, HEADLIGHT.g * night, HEADLIGHT.b * night, 1.0f };
        Depth3Lamp lamp = depth3_spot(from, vec3_normalise(ahead, vec3(0.0f, 0.0f, 1.0f)), t3->desc.light_reach, c, 0.32f, 0.62f);
        lamp.fade_distance = t3->desc.vehicle_detail * 3.0f;
        depth3_add_light(d, &lamp);
        t3->stats.lights++;
    }
}

/* The people within reach, each through draw_person or the rigid figure. */
static void draw_people(Traffic3 *t3, Depth3 *d, const Traffic *traffic, const Town3 *town, Vec3 eye_town)
{
    for (int i = 0; i < TRAFFIC_MAX_PEOPLE; i++) {
        TrafficPose p;
        if (!traffic_person_pose(traffic, i, &p)) continue;
        const float dx = p.pos.x - eye_town.x, dz = p.pos.y - eye_town.z;
        const float distance = SDL_sqrtf(dx * dx + dz * dz + eye_town.y * eye_town.y);
        if (distance > t3->desc.people_reach) continue;
        const float height = p.surface == TRAFFIC_ON_ROAD ? ROAD_Y : p.surface == TRAFFIC_ON_PAVEMENT ? PAVEMENT_Y : LOT_Y;
        const Vec2 way = vec2(SDL_sinf(p.heading), SDL_cosf(p.heading));
        const Traffic3Person person = {
            .feet = world_at(town, p.pos, height), .yaw = p.heading + town_yaw(town), .speed = p.speed,
            .stride = vec2_dot(p.pos, way), .look = p.look, .distance = distance,
        };
        if (t3->desc.draw_person != NULL) {
            t3->desc.draw_person(t3->desc.person_ctx, d, &person);
        } else {
            traffic3_draw_rigid(t3, d, &person);
        }
        t3->stats.people++;
        t3->stats.people_full += distance <= t3->desc.person_detail ? 1 : 0;
    }
}

void traffic3_draw(Traffic3 *t3, Depth3 *d, const Traffic *traffic, const Town3 *town, Vec3 eye, float night)
{
    if (t3 == NULL) return;
    SDL_memset(&t3->stats, 0, sizeof t3->stats);
    if (!t3->made || d == NULL || traffic == NULL || !traffic->made) return;
    night = SDL_clamp(night, 0.0f, 1.0f);
    const Vec3 eye_town = town != NULL ? town3_to_town(town, eye) : eye;
    Nearest nearest = { 0 };
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        TrafficPose p;
        if (!traffic_vehicle_pose(traffic, i, &p)) continue;
        const float dx = p.pos.x - eye_town.x, dz = p.pos.y - eye_town.z;
        const float distance = SDL_sqrtf(dx * dx + dz * dz + eye_town.y * eye_town.y);
        if (distance > t3->desc.vehicle_reach) continue;
        draw_vehicle(t3, d, &p, world_at(town, p.pos, ROAD_Y), p.heading + town_yaw(town), distance, night);
        if (night > 0.0f && traffic->vehicles[i].state == TRAFFIC_VEHICLE_DRIVING) keep_nearest(&nearest, t3->desc.lights, i, distance);
    }
    draw_people(t3, d, traffic, town, eye_town);
    if (night > 0.0f) add_headlights(t3, d, traffic, town, &nearest, night);
}
