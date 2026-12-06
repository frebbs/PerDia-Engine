/* =============================================================================
 * render3d/traffic3d_mesh.c: the shapes of the vehicles and the people, and
 * their colours (see render3d/traffic3d.h)
 *
 * Every shape is drawn round the origin in a frame facing +z
 * (render3d/shape3d.h's boxes, blocks, tapers and prisms), so traffic3_init
 * can collect it into a mesh once. Sizes are real ones, in metres: a hatch
 * 3.9 m long and 1.45 m tall, a double-decker 10.6 m and 4.3 m. The PAINT
 * is drawn white so a copy's tint is its colour; the TRIM keeps its own
 * colours (dark glass, black tyres, silver hubs).
 * ============================================================================= */

#include "render3d/traffic3d.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "render3d/shape3d.h"

static const Paint WHITE = { { 1.0f, 1.0f, 1.0f, 1.0f }, 0.0f };
static const Paint GLASS = { { 0.05f, 0.07f, 0.09f, 1.0f }, 0.0f };
static const Paint TYRE = { { 0.035f, 0.035f, 0.04f, 1.0f }, 0.0f };
static const Paint HUB = { { 0.55f, 0.56f, 0.58f, 1.0f }, 0.0f };
static const Paint PLASTIC = { { 0.09f, 0.09f, 0.1f, 1.0f }, 0.0f };
static const Paint HEAD = { { 1.0f, 0.95f, 0.82f, 1.0f }, 2.5f };
static const Paint TAIL = { { 0.85f, 0.04f, 0.03f, 1.0f }, 2.0f };

/* Each body's height (metres) and wheels' radius. */
static const float HEIGHT[TRAFFIC_VEHICLE_KIND_COUNT] = { 1.45f, 1.42f, 1.48f, 2.3f, 4.3f, 3.6f };
static const float WHEEL[TRAFFIC_VEHICLE_KIND_COUNT] = { 0.31f, 0.32f, 0.32f, 0.36f, 0.5f, 0.5f };

/* The frame every shape is drawn in: at the origin, facing +z. */
static Frame3 origin_frame(void)
{
    return frame3_yaw(vec3(0.0f, 0.0f, 0.0f), 0.0f);
}

/* A wheel (tyre and hub) at (x, r, z), its axle along x. */
static void wheel(Depth3 *d, float x, float z, float r)
{
    /* A prism runs along its frame's z: turn the frame so its z is the world's x. */
    const Frame3 f = frame3_axes(vec3(0.0f, 0.0f, 0.0f), vec3(0.0f, 0.0f, -1.0f), vec3(0.0f, 1.0f, 0.0f), vec3(1.0f, 0.0f, 0.0f));
    shape_prism_in(d, &f, vec3(-z, r, x), r, 0.12f, 10, TYRE);
    shape_prism_in(d, &f, vec3(-z, r, x + (x > 0.0f ? 0.01f : -0.01f)), r * 0.55f, 0.12f, 8, HUB);
}

/* The four (or six) wheels of a body. */
static void wheels(Depth3 *d, TrafficVehicleKind kind)
{
    const float L = traffic_vehicle_length(kind), hw = traffic_vehicle_width(kind) * 0.5f, r = WHEEL[kind];
    const bool big = kind == TRAFFIC_BUS || kind == TRAFFIC_LORRY;
    const float x = hw - (big ? 0.2f : 0.12f);
    const float front = L * 0.5f - (big ? 1.6f : 0.75f), back = -L * 0.5f + (big ? 2.2f : 0.7f);
    for (int s = -1; s <= 1; s += 2) {
        wheel(d, x * (float)s, front, r);
        wheel(d, x * (float)s, back, r);
        if (kind == TRAFFIC_LORRY) wheel(d, x * (float)s, back + 1.1f, r);
    }
}

/* The cabin's glass and its roof of a car: a block whose top is shorter
 * than its foot (sloped screens front and back). */
static void car_cabin(Depth3 *d, TrafficVehicleKind kind, bool paint)
{
    const Frame3 f = origin_frame();
    const float L = traffic_vehicle_length(kind), hw = traffic_vehicle_width(kind) * 0.5f, H = HEIGHT[kind], y0 = 0.94f;
    float zr0 = -L * 0.5f + 0.2f, zr1 = -L * 0.5f + 0.38f;   /* a hatch's: an upright back */
    float zf0 = L * 0.5f - 1.25f, zf1 = L * 0.5f - 1.95f;    /* the windscreen's foot and top */
    if (kind == TRAFFIC_SALOON) {
        zr0 = -L * 0.5f + 0.9f;   /* a boot behind */
        zr1 = -L * 0.5f + 1.35f;
        zf0 = L * 0.5f - 1.4f;
        zf1 = L * 0.5f - 2.1f;
    } else if (kind == TRAFFIC_ESTATE) {
        zr0 = -L * 0.5f + 0.15f;
        zr1 = -L * 0.5f + 0.22f;
        zf0 = L * 0.5f - 1.4f;
        zf1 = L * 0.5f - 2.1f;
    }
    if (paint) {   /* the roof: a thin lid over the glass, in the body's colour */
        shape_box_in(d, &f, vec3(0.0f, H - 0.03f, (zr1 + zf1) * 0.5f + 0.05f), vec3(hw - 0.21f, 0.035f, (zf1 - zr1) * 0.5f - 0.02f), WHITE);
        return;
    }
    const float bw = hw - 0.05f, tw = hw - 0.22f;
    const Vec3 c[8] = {
        { -bw, y0, zr0 }, { bw, y0, zr0 }, { -tw, H - 0.05f, zr1 }, { tw, H - 0.05f, zr1 },
        { -bw, y0, zf0 }, { bw, y0, zf0 }, { -tw, H - 0.05f, zf1 }, { tw, H - 0.05f, zf1 },
    };
    shape_block_in(d, &f, c, GLASS);
}

/* A car's paint or trim. */
static void car(Depth3 *d, TrafficVehicleKind kind, bool paint)
{
    const Frame3 f = origin_frame();
    const float L = traffic_vehicle_length(kind), hw = traffic_vehicle_width(kind) * 0.5f;
    if (paint) {
        shape_chamfer_box_in(d, &f, vec3(0.0f, 0.63f, 0.0f), vec3(hw, 0.32f, L * 0.5f - 0.06f), 0.1f, WHITE);
        car_cabin(d, kind, true);
        return;
    }
    car_cabin(d, kind, false);
    shape_box_in(d, &f, vec3(0.0f, 0.42f, L * 0.5f - 0.06f), vec3(hw - 0.04f, 0.11f, 0.08f), PLASTIC);    /* bumpers */
    shape_box_in(d, &f, vec3(0.0f, 0.42f, -L * 0.5f + 0.06f), vec3(hw - 0.04f, 0.11f, 0.08f), PLASTIC);
    shape_box_in(d, &f, vec3(0.0f, 0.62f, L * 0.5f + 0.005f), vec3(0.35f, 0.07f, 0.01f), PLASTIC);         /* the grille */
    wheels(d, kind);
}

/* A van's paint or trim: a tall box behind a short bonnet. */
static void van(Depth3 *d, bool paint)
{
    const Frame3 f = origin_frame();
    const TrafficVehicleKind k = TRAFFIC_VAN;
    const float L = traffic_vehicle_length(k), hw = traffic_vehicle_width(k) * 0.5f, H = HEIGHT[k];
    if (paint) {
        shape_chamfer_box_in(d, &f, vec3(0.0f, (H + 0.35f) * 0.5f, -0.45f), vec3(hw, (H - 0.35f) * 0.5f, L * 0.5f - 0.45f), 0.08f, WHITE);
        shape_chamfer_box_in(d, &f, vec3(0.0f, 0.72f, L * 0.5f - 0.45f), vec3(hw - 0.03f, 0.38f, 0.45f), 0.08f, WHITE);
        return;
    }
    const float z0 = L * 0.5f - 0.92f;
    const Vec3 c[8] = {   /* the windscreen: a sloped slab over the bonnet's back */
        { -hw + 0.08f, 1.1f, z0 }, { hw - 0.08f, 1.1f, z0 }, { -hw + 0.1f, H - 0.12f, z0 - 0.45f }, { hw - 0.1f, H - 0.12f, z0 - 0.45f },
        { -hw + 0.08f, 1.1f, z0 + 0.06f }, { hw - 0.08f, 1.1f, z0 + 0.06f }, { -hw + 0.1f, H - 0.12f, z0 - 0.39f }, { hw - 0.1f, H - 0.12f, z0 - 0.39f },
    };
    shape_block_in(d, &f, c, GLASS);
    shape_box_in(d, &f, vec3(0.0f, 1.62f, z0 - 0.62f), vec3(hw + 0.01f, 0.28f, 0.32f), GLASS);   /* the cab's side windows */
    shape_box_in(d, &f, vec3(0.0f, 0.42f, L * 0.5f - 0.04f), vec3(hw - 0.03f, 0.12f, 0.07f), PLASTIC);
    shape_box_in(d, &f, vec3(0.0f, 0.42f, -L * 0.5f + 0.04f), vec3(hw - 0.03f, 0.12f, 0.07f), PLASTIC);
    wheels(d, k);
}

/* A double-decker's paint or trim: two bands of windows round a tall body. */
static void bus(Depth3 *d, bool paint)
{
    const Frame3 f = origin_frame();
    const TrafficVehicleKind k = TRAFFIC_BUS;
    const float L = traffic_vehicle_length(k), hw = traffic_vehicle_width(k) * 0.5f, H = HEIGHT[k];
    if (paint) {
        shape_chamfer_box_in(d, &f, vec3(0.0f, (H + 0.4f) * 0.5f, 0.0f), vec3(hw, (H - 0.4f) * 0.5f, L * 0.5f), 0.14f, WHITE);
        return;
    }
    shape_box_in(d, &f, vec3(0.0f, 1.8f, 0.25f), vec3(hw + 0.01f, 0.45f, L * 0.5f - 0.75f), GLASS);   /* the lower deck */
    shape_box_in(d, &f, vec3(0.0f, 3.45f, 0.0f), vec3(hw + 0.01f, 0.45f, L * 0.5f - 0.35f), GLASS);   /* the upper deck */
    shape_box_in(d, &f, vec3(0.0f, 2.05f, L * 0.5f + 0.005f), vec3(hw - 0.12f, 0.7f, 0.01f), GLASS);  /* the windscreen */
    shape_box_in(d, &f, vec3(0.0f, 3.45f, L * 0.5f + 0.005f), vec3(hw - 0.12f, 0.4f, 0.01f), GLASS);
    shape_box_in(d, &f, vec3(0.0f, 0.42f, 0.0f), vec3(hw - 0.03f, 0.1f, L * 0.5f + 0.03f), PLASTIC);  /* the skirt and bumpers */
    wheels(d, k);
}

/* A lorry's paint or trim: a cab and a box body on a chassis. */
static void lorry(Depth3 *d, bool paint)
{
    const Frame3 f = origin_frame();
    const TrafficVehicleKind k = TRAFFIC_LORRY;
    const float L = traffic_vehicle_length(k), hw = traffic_vehicle_width(k) * 0.5f, H = HEIGHT[k];
    const float cab = 2.2f;
    if (paint) {
        shape_chamfer_box_in(d, &f, vec3(0.0f, 1.75f, L * 0.5f - cab * 0.5f), vec3(hw - 0.02f, 1.3f, cab * 0.5f), 0.12f, WHITE);
        shape_chamfer_box_in(d, &f, vec3(0.0f, (H + 0.95f) * 0.5f, -cab * 0.5f - 0.1f), vec3(hw, (H - 0.95f) * 0.5f, (L - cab) * 0.5f - 0.1f),
                             0.05f, WHITE);
        return;
    }
    shape_box_in(d, &f, vec3(0.0f, 2.35f, L * 0.5f + 0.005f), vec3(hw - 0.2f, 0.45f, 0.01f), GLASS);   /* the windscreen */
    shape_box_in(d, &f, vec3(0.0f, 2.35f, L * 0.5f - 0.7f), vec3(hw + 0.005f, 0.38f, 0.45f), GLASS);   /* the doors' windows */
    shape_box_in(d, &f, vec3(0.0f, 0.75f, -0.4f), vec3(hw - 0.35f, 0.22f, L * 0.5f - 0.5f), PLASTIC);  /* the chassis */
    shape_box_in(d, &f, vec3(0.0f, 0.55f, L * 0.5f - 0.04f), vec3(hw - 0.02f, 0.15f, 0.07f), PLASTIC);
    wheels(d, k);
}

/* The head and tail lights: small glowing slabs at the corners. */
static void lamps(Depth3 *d, TrafficVehicleKind kind)
{
    const Frame3 f = origin_frame();
    const float L = traffic_vehicle_length(kind), hw = traffic_vehicle_width(kind) * 0.5f;
    static const float HEAD_Y[TRAFFIC_VEHICLE_KIND_COUNT] = { 0.72f, 0.72f, 0.74f, 0.85f, 0.72f, 0.8f };
    static const float TAIL_Y[TRAFFIC_VEHICLE_KIND_COUNT] = { 0.82f, 0.8f, 0.85f, 1.0f, 0.75f, 0.8f };
    for (int s = -1; s <= 1; s += 2) {
        shape_box_in(d, &f, vec3((hw - 0.28f) * (float)s, HEAD_Y[kind], L * 0.5f + 0.01f), vec3(0.15f, 0.06f, 0.02f), HEAD);
        shape_box_in(d, &f, vec3((hw - 0.18f) * (float)s, TAIL_Y[kind], -L * 0.5f - 0.01f), vec3(0.1f, 0.08f, 0.02f), TAIL);
    }
}

/* The whole body in a few boxes (tinted: the glass and wheels go dark under any paint). */
static void low_body(Depth3 *d, TrafficVehicleKind kind)
{
    const Frame3 f = origin_frame();
    const float L = traffic_vehicle_length(kind), hw = traffic_vehicle_width(kind) * 0.5f, H = HEIGHT[kind];
    if (kind == TRAFFIC_HATCH || kind == TRAFFIC_SALOON || kind == TRAFFIC_ESTATE) {
        shape_box_in(d, &f, vec3(0.0f, 0.62f, 0.0f), vec3(hw, 0.32f, L * 0.5f), WHITE);
        shape_box_in(d, &f, vec3(0.0f, (0.94f + H) * 0.5f, -0.25f), vec3(hw - 0.12f, (H - 0.94f) * 0.5f, L * 0.25f), GLASS);
    } else {
        shape_box_in(d, &f, vec3(0.0f, (H + 0.35f) * 0.5f, 0.0f), vec3(hw, (H - 0.35f) * 0.5f, L * 0.5f), WHITE);
    }
    shape_box_in(d, &f, vec3(0.0f, WHEEL[kind], L * 0.5f - 0.8f), vec3(hw - 0.05f, WHEEL[kind], WHEEL[kind]), TYRE);
    shape_box_in(d, &f, vec3(0.0f, WHEEL[kind], -L * 0.5f + 0.8f), vec3(hw - 0.05f, WHEEL[kind], WHEEL[kind]), TYRE);
}

void traffic3_shape_body(Depth3 *d, TrafficVehicleKind kind, Traffic3BodyPart part)
{
    if (d == NULL || kind < 0 || kind >= TRAFFIC_VEHICLE_KIND_COUNT) return;
    if (part == TRAFFIC3_LAMPS) {
        lamps(d, kind);
        return;
    }
    if (part == TRAFFIC3_LOW) {
        low_body(d, kind);
        return;
    }
    const bool paint = part == TRAFFIC3_PAINT;
    switch (kind) {
    case TRAFFIC_VAN: van(d, paint); break;
    case TRAFFIC_BUS: bus(d, paint); break;
    case TRAFFIC_LORRY: lorry(d, paint); break;
    default: car(d, kind, paint); break;
    }
}

/* ---- People ----------------------------------------------------------------------- */

static const float HIP_Y = TRAFFIC3_HIP_Y, SHOULDER_Y = TRAFFIC3_SHOULDER_Y, SHOULDER_X = TRAFFIC3_SHOULDER_X;

void traffic3_shape_person(Depth3 *d, Traffic3PersonPart part)
{
    if (d == NULL) return;
    const Frame3 f = origin_frame();
    const Paint shoe = { { 0.12f, 0.1f, 0.09f, 1.0f }, 0.0f }, hair = { { 0.32f, 0.24f, 0.17f, 1.0f }, 0.0f };
    switch (part) {
    case TRAFFIC3_TORSO:
        shape_taper_in(d, &f, vec3(0.0f, 1.18f, 0.0f), 0.28f, 0.21f, 0.11f, 0.17f, 0.1f, WHITE);
        shape_box_in(d, &f, vec3(0.0f, 0.9f, 0.0f), vec3(0.17f, 0.04f, 0.1f), WHITE);
        break;
    case TRAFFIC3_ARM:
        shape_box_in(d, &f, vec3(0.0f, -0.29f, 0.0f), vec3(0.05f, 0.29f, 0.055f), WHITE);
        break;
    case TRAFFIC3_LEG:
        shape_box_in(d, &f, vec3(0.0f, -0.44f, 0.0f), vec3(0.075f, 0.44f, 0.08f), WHITE);
        shape_box_in(d, &f, vec3(0.0f, -HIP_Y + 0.04f, 0.04f), vec3(0.065f, 0.04f, 0.12f), shoe);
        break;
    case TRAFFIC3_HEAD:
        shape_box_in(d, &f, vec3(0.0f, 1.49f, 0.0f), vec3(0.045f, 0.05f, 0.045f), WHITE);
        shape_chamfer_box_in(d, &f, vec3(0.0f, 1.63f, 0.01f), vec3(0.09f, 0.115f, 0.1f), 0.03f, WHITE);
        shape_box_in(d, &f, vec3(0.0f, 1.73f, -0.01f), vec3(0.095f, 0.035f, 0.105f), hair);
        break;
    case TRAFFIC3_FIGURE:
    default:
        shape_taper_in(d, &f, vec3(0.0f, 1.18f, 0.0f), 0.28f, 0.21f, 0.11f, 0.17f, 0.1f, WHITE);
        shape_box_in(d, &f, vec3(0.0f, HIP_Y * 0.5f, 0.0f), vec3(0.16f, HIP_Y * 0.5f, 0.08f), WHITE);
        shape_box_in(d, &f, vec3(0.0f, 1.62f, 0.0f), vec3(0.09f, 0.14f, 0.1f), WHITE);
        shape_box_in(d, &f, vec3(-SHOULDER_X, SHOULDER_Y - 0.29f, 0.0f), vec3(0.05f, 0.29f, 0.055f), WHITE);
        shape_box_in(d, &f, vec3(SHOULDER_X, SHOULDER_Y - 0.29f, 0.0f), vec3(0.05f, 0.29f, 0.055f), WHITE);
        break;
    }
}

/* ---- Colours --------------------------------------------------------------------------- */

/* Picks from 'n' colours by 'h' (0..1), each with its weight. */
static Color pick(const Color *colors, const float *weights, int n, float h)
{
    float total = 0.0f;
    for (int i = 0; i < n; i++) total += weights[i];
    float at = h * total;
    for (int i = 0; i < n; i++) {
        if (at < weights[i]) return colors[i];
        at -= weights[i];
    }
    return colors[n - 1];
}

Color traffic3_paint(Uint32 look, TrafficVehicleKind kind)
{
    static const Color CARS[] = {
        { 0.62f, 0.63f, 0.65f, 1 }, { 0.82f, 0.82f, 0.8f, 1 }, { 0.04f, 0.04f, 0.05f, 1 }, { 0.3f, 0.31f, 0.33f, 1 },
        { 0.06f, 0.12f, 0.3f, 1 },  { 0.55f, 0.06f, 0.05f, 1 }, { 0.12f, 0.25f, 0.5f, 1 },  { 0.08f, 0.2f, 0.12f, 1 },
        { 0.5f, 0.42f, 0.3f, 1 },   { 0.7f, 0.35f, 0.08f, 1 },
    };
    static const float CAR_WEIGHTS[] = { 20, 18, 16, 14, 7, 8, 6, 4, 4, 3 };
    static const Color BUSES[] = { { 0.62f, 0.04f, 0.04f, 1 }, { 0.08f, 0.3f, 0.18f, 1 }, { 0.12f, 0.2f, 0.5f, 1 } };
    static const float BUS_WEIGHTS[] = { 6, 2, 2 };
    static const Color LORRIES[] = { { 0.85f, 0.85f, 0.83f, 1 }, { 0.6f, 0.62f, 0.64f, 1 }, { 0.15f, 0.25f, 0.45f, 1 }, { 0.2f, 0.35f, 0.2f, 1 } };
    static const float LORRY_WEIGHTS[] = { 6, 3, 2, 2 };
    const float h = hash_mix01(look ^ 0x51ED27u);
    if (kind == TRAFFIC_BUS) return pick(BUSES, BUS_WEIGHTS, 3, h);
    if (kind == TRAFFIC_LORRY) return pick(LORRIES, LORRY_WEIGHTS, 4, h);
    if (kind == TRAFFIC_VAN && h < 0.5f) return CARS[1];   /* most vans are white */
    return pick(CARS, CAR_WEIGHTS, (int)(sizeof CARS / sizeof CARS[0]), h);
}

float traffic3_person_colors(Uint32 look, Color *top, Color *legs, Color *skin)
{
    static const Color TOPS[] = {
        { 0.12f, 0.15f, 0.25f, 1 }, { 0.6f, 0.08f, 0.08f, 1 }, { 0.85f, 0.85f, 0.82f, 1 }, { 0.15f, 0.15f, 0.16f, 1 },
        { 0.3f, 0.45f, 0.25f, 1 },  { 0.55f, 0.45f, 0.3f, 1 },  { 0.2f, 0.4f, 0.65f, 1 },  { 0.7f, 0.55f, 0.15f, 1 },
    };
    static const Color LEGS[] = { { 0.1f, 0.12f, 0.2f, 1 }, { 0.08f, 0.08f, 0.09f, 1 }, { 0.35f, 0.3f, 0.24f, 1 }, { 0.25f, 0.27f, 0.3f, 1 }, { 0.2f, 0.3f, 0.5f, 1 } };
    static const Color SKINS[] = { { 0.92f, 0.74f, 0.62f, 1 }, { 0.8f, 0.6f, 0.45f, 1 }, { 0.6f, 0.42f, 0.3f, 1 }, { 0.4f, 0.27f, 0.18f, 1 }, { 0.95f, 0.8f, 0.68f, 1 } };
    const Uint32 h = hash_mix_u32(look ^ 0xA5F1u);
    if (top != NULL) *top = TOPS[h % 8u];
    if (legs != NULL) *legs = LEGS[(h >> 8) % 5u];
    if (skin != NULL) *skin = SKINS[(h >> 16) % 5u];
    return 0.9f + 0.17f * hash_mix01(h);
}
