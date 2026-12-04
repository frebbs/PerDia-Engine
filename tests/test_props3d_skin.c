/* =============================================================================
 * tests/test_props3d_skin.c: the props' skins and solids, the fittings, and
 * the pattern space under them (render3d/props3d.h, props3d_fittings.h,
 * depth3d_space.h, shape3d.h's chamfered box, block and tube), with no window
 *
 * Everything draws into a COLLECTING Depth3, so the tests read what a frame
 * would hold: a prop with no skin draws the same bytes as before skins and
 * asks for no pattern space; a skinned one writes its surface's number into
 * its body's vertices, leaves its glowing parts unskinned, asks for exactly
 * one space and puts back the surface and space its caller had; a point of
 * a turned, moved thing keeps its place in the thing's own space; every
 * fitting draws inside the box its solid says (a little room for what
 * stands proud) and the same seed gives the same wreckage; a solid's box
 * grows when the thing is turned.
 *
 * Names carry a ps_ prefix: this test is built with every game, and
 * test_common.h brings in that game's own headers.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d_space.h"
#include "render3d/depth3d_surface.h"
#include "render3d/props3d_fittings.h"

enum { PS_CAPACITY = 40000 };
static Depth3Vertex ps_buffer[PS_CAPACITY];   /* static: 1.9 MB, never on the stack */
static Depth3Vertex ps_copy[PS_CAPACITY];
static Depth3 ps_d;

static void ps_begin(void)
{
    depth3_begin_collect(&ps_d, ps_buffer, PS_CAPACITY);
    (void)depth3_begin(&ps_d, NULL);
}

/* How many of the vertices drawn name surface 'surface' (0: none). */
static Uint32 ps_surfaced(int surface)
{
    Uint32 n = 0;
    for (Uint32 i = 0; i < ps_d.count; i++) n += depth3_material_surface_of(ps_buffer[i].pattern) == surface ? 1u : 0u;
    return n;
}

/* True when every vertex drawn lies inside the box mins..maxs grown by 'slack'. */
static bool ps_inside(Vec3 mins, Vec3 maxs, float slack)
{
    for (Uint32 i = 0; i < ps_d.count; i++) {
        const Depth3Vertex *v = &ps_buffer[i];
        if (v->x < mins.x - slack || v->x > maxs.x + slack || v->y < mins.y - slack || v->y > maxs.y + slack ||
            v->z < mins.z - slack || v->z > maxs.z + slack) {
            return false;
        }
    }
    return true;
}

static void test_space(void)
{
    /* A thing at (3, 1, -2) turned a quarter to the right: its own x is the world's -z. */
    const Frame3 f = frame3_yaw(vec3(3, 1, -2), SDL_PI_F * 0.5f);
    const Depth3Space s = depth3_space(f.o, f.x, f.y, f.z, 1.0f);
    const Vec3 origin = depth3_space_point(&s, f.o);
    CHECK(vec3_length(origin) < 1e-5f);
    const Vec3 local = vec3(0.4f, 0.7f, -0.2f);
    const Vec3 back = depth3_space_point(&s, frame3_point(&f, local));
    CHECK(vec3_length(vec3_sub(back, local)) < 1e-5f);
    /* Half the size: the pictures twice as fine; a shift moves them. */
    const Depth3Space fine = depth3_space_shifted(depth3_space(f.o, f.x, f.y, f.z, 0.5f), vec3(0.25f, 0, 0));
    const Vec3 p = depth3_space_point(&fine, frame3_point(&f, local));
    CHECK(SDL_fabsf(p.x - (0.8f + 0.25f)) < 1e-5f && SDL_fabsf(p.y - 1.4f) < 1e-5f && SDL_fabsf(p.z + 0.4f) < 1e-5f);
    const Vec3 n = depth3_space_dir(&fine, f.z);
    CHECK(SDL_fabsf(n.z - 1.0f) < 1e-5f && SDL_fabsf(vec3_length(n) - 1.0f) < 1e-5f);

    /* Runs: none without a space; one for faces under one space, set twice; none for a space with no faces. */
    const Vec3 tri[3] = { vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0) };
    ps_begin();
    CHECK(!depth3_space_now(&ps_d, NULL));
    depth3_polygon(&ps_d, tri, 3, vec3(0, 0, 1), (Color){ 1, 1, 1, 1 }, 0.0f, DEPTH3_PATTERN_PLAIN);
    depth3_set_space(&ps_d, &s);
    depth3_set_space(&ps_d, NULL);   /* empty: not a run */
    depth3_set_space(&ps_d, &s);
    depth3_polygon(&ps_d, tri, 3, vec3(0, 0, 1), (Color){ 1, 1, 1, 1 }, 0.0f, DEPTH3_PATTERN_PLAIN);
    depth3_set_space(&ps_d, &s);     /* the same again: the run goes on */
    depth3_polygon(&ps_d, tri, 3, vec3(0, 0, 1), (Color){ 1, 1, 1, 1 }, 0.0f, DEPTH3_PATTERN_PLAIN);
    Depth3Space now;
    CHECK(depth3_space_now(&ps_d, &now) && SDL_memcmp(&now, &s, sizeof now) == 0);
    depth3_set_space(&ps_d, &fine);
    depth3_polygon(&ps_d, tri, 3, vec3(0, 0, 1), (Color){ 1, 1, 1, 1 }, 0.0f, DEPTH3_PATTERN_PLAIN);
    depth3_end(&ps_d, NULL, NULL);   /* ends the open run */
    CHECK(ps_d.space_count == 2 && ps_d.spaces_dropped == 0 && ps_d.count == 12);
    CHECK(!depth3_space_now(&ps_d, NULL));
}

static void test_skins(void)
{
    const Frame3 f = frame3_yaw(vec3(2, 0, 5), 0.5f);
    /* No skin: no space asked for, no surface written, and a surface the caller set stays set. */
    Props3Crate crate = props3_crate_default();
    ps_begin();
    props3_crate(&ps_d, &f, &crate);
    depth3_end(&ps_d, NULL, NULL);
    const Uint32 plain_count = ps_d.count;
    CHECK(plain_count > 0 && ps_d.space_count == 0 && ps_surfaced(0) == plain_count);
    SDL_memcpy(ps_copy, ps_buffer, plain_count * sizeof ps_copy[0]);
    ps_begin();
    depth3_set_surface(&ps_d, 9);
    props3_crate(&ps_d, &f, &crate);
    CHECK(ps_d.surface == 9 && ps_surfaced(9) == ps_d.count);
    depth3_end(&ps_d, NULL, NULL);

    /* Skinned: the same shape (the same points), surface 3 on the box and 4 on its boards, one space. */
    crate.skin = props3_skin(3, 4, 0.5f);
    ps_begin();
    const Depth3Space mine = depth3_space(vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), 2.0f);
    depth3_set_space(&ps_d, &mine);   /* a space of the caller's, with no faces: put back afterwards */
    props3_crate(&ps_d, &f, &crate);
    Depth3Space now;
    CHECK(ps_d.surface == 0 && depth3_space_now(&ps_d, &now) && SDL_memcmp(&now, &mine, sizeof now) == 0);
    depth3_end(&ps_d, NULL, NULL);
    CHECK(ps_d.count == plain_count && ps_d.space_count == 1);
    CHECK(ps_surfaced(3) == 36 && ps_surfaced(4) == plain_count - 36 && ps_surfaced(0) == 0);
    bool same_points = true, white = true;
    for (Uint32 i = 0; i < plain_count; i++) {
        same_points = same_points && ps_buffer[i].x == ps_copy[i].x && ps_buffer[i].y == ps_copy[i].y && ps_buffer[i].z == ps_copy[i].z;
        white = white && ps_buffer[i].r == 1.0f && ps_buffer[i].g == 1.0f && ps_buffer[i].b == 1.0f;
    }
    CHECK(same_points && white);

    /* What glows or signals is never skinned: a hazard barrel's band and lid, a door's strips. */
    Props3Barrel barrel = props3_barrel_default(true);
    barrel.skin = props3_skin(2, 2, 1.0f);
    ps_begin();
    props3_barrel(&ps_d, &f, &barrel);
    depth3_end(&ps_d, NULL, NULL);
    Uint32 glowing_skinned = 0, striped = 0;
    for (Uint32 i = 0; i < ps_d.count; i++) {
        const bool skinned = depth3_material_surface_of(ps_buffer[i].pattern) != 0;
        if (skinned && ps_buffer[i].emissive > 0.3f) glowing_skinned++;
        if (!skinned && (int)ps_buffer[i].pattern == (int)DEPTH3_PATTERN_STRIPES) striped++;
    }
    CHECK(glowing_skinned == 0 && striped > 0 && ps_surfaced(2) > 0 && ps_d.space_count == 1);
    Props3Door door = props3_door_default((Color){ 0.2f, 0.9f, 1.0f, 1 }, true);
    door.skin = props3_skin(5, 0, 1.0f);
    ps_begin();
    props3_door(&ps_d, &f, vec3(1.0f, 1.2f, 0.07f), &door);
    depth3_end(&ps_d, NULL, NULL);
    CHECK(ps_surfaced(5) == 36 && ps_surfaced(0) == ps_d.count - 36);
    /* A tint colours the skinned part; a rock takes a skin with no frame of its own. */
    Props3Rock rock = props3_rock_default();
    rock.skin = props3_skin(6, 0, 0.7f);
    rock.skin.tint = (Color){ 0.5f, 0.25f, 0.125f, 1.0f };
    const Props3View view = props3_view_default();
    ps_begin();
    props3_rock(&ps_d, &view, vec3(1, 0, 1), &rock, 3u);
    depth3_end(&ps_d, NULL, NULL);
    CHECK(ps_surfaced(6) == ps_d.count && ps_buffer[0].r == 0.5f && ps_buffer[0].b == 0.125f && ps_d.space_count == 1);
}

static void test_solids(void)
{
    Vec3 lo, hi;
    const Props3Crate crate = props3_crate_default();
    const Props3Solid cs = props3_crate_solid(&crate);
    const Frame3 straight = frame3_yaw(vec3(10, 2, -4), 0.0f);
    props3_solid_box(&straight, &cs, &lo, &hi);
    CHECK(SDL_fabsf(lo.x - 9.5f) < 1e-5f && SDL_fabsf(hi.x - 10.5f) < 1e-5f && SDL_fabsf(lo.y - 2.0f) < 1e-5f &&
          SDL_fabsf(hi.y - 3.0f) < 1e-5f && SDL_fabsf(lo.z + 4.5f) < 1e-5f && SDL_fabsf(hi.z + 3.5f) < 1e-5f);
    /* Turned an eighth of a turn: the box round it is wider by the square root of two; scaled: twice. */
    const Frame3 turned = frame3_yaw(vec3(10, 2, -4), SDL_PI_F * 0.25f);
    props3_solid_box(&turned, &cs, &lo, &hi);
    CHECK(SDL_fabsf((hi.x - lo.x) - 1.41421f) < 1e-4f && SDL_fabsf((hi.y - lo.y) - 1.0f) < 1e-5f);
    const Frame3 big = frame3_scaled(straight, 2.0f);
    props3_solid_box(&big, &cs, &lo, &hi);
    CHECK(SDL_fabsf((hi.x - lo.x) - 2.0f) < 1e-5f && SDL_fabsf(hi.y - 4.0f) < 1e-5f);
    /* Each of the older props: its drawing fits its solid (a little slack for boards, rims and feet). */
    ps_begin();
    props3_crate(&ps_d, &straight, &crate);
    props3_solid_box(&straight, &cs, &lo, &hi);
    CHECK(ps_inside(lo, hi, 0.035f));   /* its braces stand 3 cm proud */
    const Props3Barrel barrel = props3_barrel_default(false);
    const Props3Solid bs = props3_barrel_solid(&barrel);
    ps_begin();
    props3_barrel(&ps_d, &straight, &barrel);
    props3_solid_box(&straight, &bs, &lo, &hi);
    CHECK(ps_inside(lo, hi, 0.06f));
    const Props3Pillar pillar = props3_pillar_default();
    const Props3Solid pls = props3_pillar_solid(&pillar);
    ps_begin();
    props3_pillar(&ps_d, &straight, &pillar);
    props3_solid_box(&straight, &pls, &lo, &hi);
    CHECK(ps_inside(lo, hi, 0.02f) && SDL_fabsf((hi.y - lo.y) - pillar.height) < 1e-5f);
    const Props3Rock rock = props3_rock_default();
    const Props3Solid rs = props3_rock_solid(&rock);
    props3_solid_box_at(vec3(0, 0, 0), &rs, &lo, &hi);
    CHECK(hi.x > rock.size * 0.4f && hi.x < rock.size * 0.5f && hi.y < rock.size * rock.height_share && lo.y == 0.0f);
    const Props3Arch arch = props3_arch_default();
    const Props3Solid left = props3_arch_post_solid(&arch, -1), right = props3_arch_post_solid(&arch, 1);
    CHECK(left.centre.x + left.half.x <= -arch.width * 0.5f + 1e-5f && right.centre.x - right.half.x >= arch.width * 0.5f - 1e-5f);
    const Props3Lamp lamp = props3_lamp_default();
    CHECK(props3_lamp_solid(&lamp).half.x < 0.3f && props3_door_solid(vec3(1, 1.2f, 0.1f)).centre.y == 1.2f);
    const Props3Panel panel = props3_panel_default();
    CHECK(props3_panel_solid(&panel).half.z == panel.half.z);
}

/* One fitting drawn in frame 'f' fits its solid's box (grown by 'slack'), draws whole triangles and drops nothing. */
static void ps_check_fit(const Frame3 *f, Props3Solid solid, float slack)
{
    Vec3 lo, hi;
    props3_solid_box(f, &solid, &lo, &hi);
    depth3_end(&ps_d, NULL, NULL);
    CHECK(ps_d.count > 0 && ps_d.count % 3 == 0 && ps_d.dropped == 0);
    const bool fits = ps_inside(lo, hi, slack);
    CHECK(fits);
    if (!fits) fprintf(stderr, "  the fitting given a slack of %.2f does not fit its solid\n", (double)slack);
}

static void test_fittings(void)
{
    const Frame3 f = frame3_yaw(vec3(-3, 1, 2), 0.0f);
    Props3Console console = props3_console_default();
    ps_begin();
    props3_console(&ps_d, &f, &console, 1.3f);
    ps_check_fit(&f, props3_console_solid(&console), 0.08f);
    const Props3Pipes pipes = props3_pipes_default();
    ps_begin();
    props3_pipes(&ps_d, &f, &pipes);
    ps_check_fit(&f, props3_pipes_solid(&pipes), 0.14f);   /* the cable sags under the run */
    const Props3Vent vent = props3_vent_default();
    ps_begin();
    props3_vent(&ps_d, &f, &vent, 0.7f);
    ps_check_fit(&f, props3_vent_solid(&vent), 0.03f);
    Props3Locker locker = props3_locker_default();
    ps_begin();
    props3_locker(&ps_d, &f, &locker);
    ps_check_fit(&f, props3_locker_solid(&locker), 0.03f);
    const Uint32 shut = ps_d.count;
    locker.open = 1.0f;   /* an open door shows the inside: more faces */
    ps_begin();
    props3_locker(&ps_d, &f, &locker);
    depth3_end(&ps_d, NULL, NULL);
    CHECK(ps_d.count > shut);
    const Props3Tank tank = props3_tank_default(true);
    ps_begin();
    props3_tank(&ps_d, &f, &tank);
    ps_check_fit(&f, props3_tank_solid(&tank), 0.26f);   /* the valve stands over it, the drain past its end */
    const Props3CeilingLight light = props3_ceiling_light_default();
    ps_begin();
    const Depth3Light given = props3_ceiling_light(&ps_d, &f, &light);
    ps_check_fit(&f, props3_ceiling_light_solid(&light), 0.01f);
    CHECK(given.pos.y < f.o.y - light.drop && given.radius == light.lamp.light_radius && given.color.b > 1.0f);
    const Props3Railing railing = props3_railing_default();
    ps_begin();
    props3_railing(&ps_d, &f, &railing);
    ps_check_fit(&f, props3_railing_solid(&railing), 0.02f);
    for (int truss = 0; truss <= 1; truss++) {
        const Props3Girder girder = props3_girder_default(truss == 1);
        ps_begin();
        props3_girder(&ps_d, &f, &girder);
        ps_check_fit(&f, props3_girder_solid(&girder), 0.011f);
    }
    /* Skinned fittings: one space each, the glowing screen never skinned. */
    console.skin = props3_skin(1, 2, 0.5f);
    ps_begin();
    props3_console(&ps_d, &f, &console, 0.0f);
    depth3_end(&ps_d, NULL, NULL);
    Uint32 glowing_skinned = 0;
    for (Uint32 i = 0; i < ps_d.count; i++) {
        if (depth3_material_surface_of(ps_buffer[i].pattern) != 0 && ps_buffer[i].emissive > 0.5f) glowing_skinned++;
    }
    CHECK(ps_d.space_count == 1 && ps_surfaced(1) > 0 && ps_surfaced(2) > 0 && ps_surfaced(0) > 0 && glowing_skinned == 0);
}

static void test_wreckage(void)
{
    const Frame3 f = frame3_yaw(vec3(0, 0, 0), 0.0f);
    const Props3Rubble rubble = props3_rubble_default();
    ps_begin();
    props3_rubble(&ps_d, &f, &rubble, 5u);
    depth3_end(&ps_d, NULL, NULL);
    const Uint32 count = ps_d.count;
    CHECK(count > 0 && count % 3 == 0 && ps_d.dropped == 0);
    SDL_memcpy(ps_copy, ps_buffer, count * sizeof ps_copy[0]);
    ps_begin();
    props3_rubble(&ps_d, &f, &rubble, 5u);
    CHECK(ps_d.count == count && SDL_memcmp(ps_copy, ps_buffer, count * sizeof ps_copy[0]) == 0);   /* the same seed */
    ps_begin();
    props3_rubble(&ps_d, &f, &rubble, 6u);
    CHECK(ps_d.count == count && SDL_memcmp(ps_copy, ps_buffer, count * sizeof ps_copy[0]) != 0);   /* another heap */
    const Props3Solid rs = props3_rubble_solid(&rubble);
    CHECK(rs.half.x < rubble.radius && rs.half.y * 2.0f < rubble.height);   /* lower and narrower than what is seen */
    /* The hull: an arch whose two edges rest on the ground, inside its solid but for its torn teeth. */
    const Props3Hull hull = props3_hull_default();
    Vec3 lo, hi;
    ps_begin();
    props3_hull(&ps_d, &f, &hull, 9u);
    depth3_end(&ps_d, NULL, NULL);
    const Props3Solid hs = props3_hull_solid(&hull);
    props3_solid_box(&f, &hs, &lo, &hi);
    CHECK(ps_d.count > 0 && ps_d.dropped == 0 && ps_inside(lo, hi, hull.length * 0.16f));
    float lowest = 1e9f;
    for (Uint32 i = 0; i < ps_d.count; i++) lowest = SDL_min(lowest, ps_buffer[i].y);
    CHECK(lowest > -0.12f && lowest < 0.02f);
}

static void test_shapes(void)
{
    const Frame3 f = frame3_yaw(vec3(1, 2, 3), 0.3f);
    const Paint grey = { { 0.5f, 0.5f, 0.5f, 1 }, 0 };
    /* A chamfered box: 6 faces, 12 strips, 8 corners = 44 triangles, inside the plain box; with no bevel it is the box. */
    ps_begin();
    shape_chamfer_box_in(&ps_d, &f, vec3(0, 0, 0), vec3(0.5f, 0.3f, 0.2f), 0.05f, grey);
    CHECK(ps_d.count == 44 * 3);
    bool unit = true, inside = true;
    for (Uint32 i = 0; i < ps_d.count; i++) {
        const Depth3Vertex *v = &ps_buffer[i];
        unit = unit && SDL_fabsf(vec3_length(vec3(v->nx, v->ny, v->nz)) - 1.0f) < 1e-4f;
        const Vec3 rel = vec3_sub(vec3(v->x, v->y, v->z), f.o);
        inside = inside && SDL_fabsf(vec3_dot(rel, f.x)) <= 0.5001f && SDL_fabsf(vec3_dot(rel, f.y)) <= 0.3001f &&
                 SDL_fabsf(vec3_dot(rel, f.z)) <= 0.2001f;
    }
    CHECK(unit && inside);
    ps_begin();
    shape_chamfer_box_in(&ps_d, &f, vec3(0, 0, 0), vec3(0.5f, 0.3f, 0.2f), 0.0f, grey);
    CHECK(ps_d.count == 12 * 3);
    /* A tube: 'sides' quads and two caps; a cone has one cap; its normals point away from its axis. */
    ps_begin();
    shape_tube_in(&ps_d, &f, vec3(0, 0, 0), vec3(0, 1, 0), 0.2f, 0.2f, 6, grey);
    CHECK(ps_d.count == (Uint32)(6 * 2 + 2 * 4) * 3);
    ps_begin();
    shape_tube_in(&ps_d, &f, vec3(0, 0, 0), vec3(0, 1, 0), 0.2f, 0.0f, 6, grey);
    CHECK(ps_d.count == (Uint32)(6 * 2 + 4) * 3);
    bool outward = true;
    for (Uint32 i = 4 * 3; i < ps_d.count; i++) {   /* past the cap */
        const Depth3Vertex *v = &ps_buffer[i];
        const Vec3 rel = vec3_sub(vec3(v->x, v->y, v->z), f.o);
        const Vec3 radial = vec3_sub(rel, vec3_scale(f.y, vec3_dot(rel, f.y)));
        if (vec3_length(radial) > 0.01f) outward = outward && vec3_dot(radial, vec3(v->nx, v->ny, v->nz)) > 0.0f;
    }
    CHECK(outward);
    ps_begin();
    shape_tube_in(&ps_d, &f, vec3(0, 1, 0), vec3(0, 1, 0), 0.2f, 0.2f, 6, grey);   /* no length: nothing */
    CHECK(ps_d.count == 0);
    /* A block: a box given by its corners is the box. */
    Vec3 k[8];
    for (int i = 0; i < 8; i++) k[i] = vec3((i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.3f : -0.3f, (i & 4) ? 0.2f : -0.2f);
    ps_begin();
    shape_block_in(&ps_d, &f, k, grey);
    CHECK(ps_d.count == 36);
    bool out = true;
    for (Uint32 i = 0; i < ps_d.count; i++) {
        const Depth3Vertex *v = &ps_buffer[i];
        out = out && vec3_dot(vec3_sub(vec3(v->x, v->y, v->z), f.o), vec3(v->nx, v->ny, v->nz)) > 0.0f;
    }
    CHECK(out);
}

/* A skin whose surfaces are not loaded leaves the thing as it was: its own paints, no surface, no space (a pass that is
 * neither a GPU's nor collecting has nothing loaded; a collecting one counts every surface as usable). */
static void test_unloaded_skin(void)
{
    const Frame3 f = frame3_yaw(vec3(2, 0, 5), 0.5f);
    Props3Crate crate = props3_crate_default();
    ps_begin();
    props3_crate(&ps_d, &f, &crate);
    const Uint32 n = ps_d.count;
    SDL_memcpy(ps_copy, ps_buffer, n * sizeof ps_copy[0]);
    crate.skin = props3_skin(3, 4, 0.5f);
    ps_begin();
    ps_d.collecting = false;   /* nothing is loaded now */
    props3_crate(&ps_d, &f, &crate);
    ps_d.collecting = true;
    CHECK(ps_d.count == n && ps_d.space_count == 0 && ps_surfaced(0) == n);
    bool own = true;
    for (Uint32 i = 0; i < n; i++) {
        own = own && ps_buffer[i].r == ps_copy[i].r && ps_buffer[i].g == ps_copy[i].g && ps_buffer[i].b == ps_copy[i].b &&
              ps_buffer[i].x == ps_copy[i].x && ps_buffer[i].emissive == ps_copy[i].emissive;
    }
    CHECK(own);
    /* shape_wear: a surface that is not usable gives 0 and sets nothing; a usable one lays its pictures in the frame. */
    ps_begin();
    ps_d.collecting = false;
    CHECK(shape_wear(&ps_d, &f, 4, 0.5f) == 0 && !depth3_space_now(&ps_d, NULL));
    ps_d.collecting = true;
    CHECK(shape_wear(&ps_d, &f, 0, 0.5f) == 0 && shape_wear(&ps_d, &f, DEPTH3_MAX_SURFACES + 1, 0.5f) == 0);
    const int steel = shape_wear(&ps_d, &f, 4, 0.5f);
    CHECK(steel == 4 && ps_d.surface == 0);   /* the faces that wear it are asked for by depth3_set_surface */
    Depth3Space now;
    const Depth3Space want = depth3_space(f.o, f.x, f.y, f.z, 0.5f);
    CHECK(depth3_space_now(&ps_d, &now) && SDL_memcmp(&now, &want, sizeof now) == 0);
    depth3_set_surface(&ps_d, steel);
    shape_box_in(&ps_d, &f, vec3(0, 0, 0), vec3(0.1f, 0.1f, 0.1f), (Paint){ { 1, 1, 1, 1 }, 0 });
    shape_bare(&ps_d);
    depth3_end(&ps_d, NULL, NULL);
    CHECK(ps_surfaced(4) == 36 && ps_d.surface == 0 && !depth3_space_now(&ps_d, NULL));
}

int main(void)
{
    printf("test_props3d_skin\n");
    test_space();
    test_skins();
    test_solids();
    test_fittings();
    test_wreckage();
    test_shapes();
    test_unloaded_skin();
    return test_finish();
}
