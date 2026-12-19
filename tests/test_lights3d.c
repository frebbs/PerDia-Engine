/* =============================================================================
 * tests/test_lights3d.c: the lit pass's many lights (render3d/depth3d_lights.h)
 * and a mesh instance's look (render3d/depth3d_mesh.h), with no GPU
 *
 * The clusters' grid, which boxes a point or spot light touches (never
 * leaving out one it lights), the fade with distance, the importance and the
 * pick; an instance's glow colour and see-through through a collecting pass.
 * Moved out of test_depth3d.c, which had reached its size limit.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_mesh.h"

static bool near_f(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}


/* The scene the light tests look through: level, north, 90 degrees across. */
static Depth3Scene light_scene(void)
{
    Depth3Scene s;
    SDL_memset(&s, 0, sizeof s);
    s.eye = vec3(0.0f, 1.7f, 0.0f);
    s.view = basis3_identity();   /* north, level: a zeroed view would look nowhere */
    s.fov_x = SDL_PI_F * 0.5f;
    s.near = 0.05f;
    return s;
}

/* The box a world point falls in, worked out as the shader does it: its
 * place on the screen (tile) and its distance ahead (slice). -1: not seen. */
static int box_of(const Depth3LightGrid *g, Vec3 p)
{
    const Vec3 d = vec3_sub(p, g->eye);
    const float x = vec3_dot(d, g->right), y = vec3_dot(d, g->up), z = vec3_dot(d, g->forward);
    if (z <= g->near) return -1;
    const float nx = x / (z * g->tan_x), ny = y / (z * g->tan_y);
    if (nx <= -1.0f || nx >= 1.0f || ny <= -1.0f || ny >= 1.0f) return -1;
    const int col = (int)((nx + 1.0f) * 0.5f * (float)DEPTH3_CLUSTER_X), row = (int)((1.0f - ny) * 0.5f * (float)DEPTH3_CLUSTER_Y);
    return (depth3_light_slice(g, z) * DEPTH3_CLUSTER_Y + row) * DEPTH3_CLUSTER_X + col;
}

static bool listed(const Uint16 *cells, int n, int box)
{
    for (int i = 0; i < n; i++) {
        if (cells[i] == box) return true;
    }
    return false;
}

/* Every point a lamp can light (sampled through its sphere, and inside its
 * cone for a spot) that is in view falls in a box the lamp listed. */
static bool lists_all_it_lights(const Depth3LightGrid *g, const Depth3Lamp *l)
{
    static Uint16 cells[DEPTH3_CLUSTER_CELLS];
    const int n = depth3_lamp_cells(g, l, cells, DEPTH3_CLUSTER_CELLS);
    const float r = l->light.radius;
    const Vec3 dir = vec3_normalise(l->dir, vec3(0, -1, 0));
    bool ok = n <= DEPTH3_CLUSTER_CELLS;
    for (int i = 0; i < 9 && ok; i++) {
        for (int j = 0; j < 9 && ok; j++) {
            for (int k = 0; k < 9 && ok; k++) {
                const Vec3 off = vec3(((float)i / 4.0f - 1.0f) * r, ((float)j / 4.0f - 1.0f) * r, ((float)k / 4.0f - 1.0f) * r);
                const float len = vec3_length(off);
                if (len > r * 0.98f) continue;
                if (l->cone_outer > 0.0f && len > 1e-4f && vec3_dot(off, dir) / len < SDL_cosf(l->cone_outer)) continue;
                const int box = box_of(g, vec3_add(l->light.pos, off));
                ok = box < 0 || listed(cells, n, box);
            }
        }
    }
    return ok;
}

/* The grid's slices grow outwards and agree with depth3_light_slice; a lamp
 * ahead touches the middle tiles, one behind or aside none, one round the
 * eye every tile of the first slice; nothing it lights is ever left out. */
static void test_light_cells(void)
{
    const Depth3Scene s = light_scene();
    Depth3LightGrid g;
    depth3_light_grid(&g, &s, 16.0f / 9.0f);
    CHECK(near_f(g.tile_x[0], -1.0f, 1e-5f) && near_f(g.tile_x[DEPTH3_CLUSTER_X], 1.0f, 1e-5f));
    CHECK(near_f(g.tile_y[0], 9.0f / 16.0f, 1e-5f) && g.tile_y[DEPTH3_CLUSTER_Y] < 0.0f);
    CHECK(depth3_light_slice(&g, 0.5f) == 0 && depth3_light_slice(&g, DEPTH3_CLUSTER_NEAR) == 1);
    CHECK(depth3_light_slice(&g, 1e7f) == DEPTH3_CLUSTER_SLICES - 1);
    bool grows = true;
    for (int k = 1; k < DEPTH3_CLUSTER_SLICES; k++) {
        grows = grows && g.slice_z[k + 1] > g.slice_z[k] && depth3_light_slice(&g, g.slice_z[k] * 1.001f) == k;
    }
    /* The last slice starts one ratio short of the far end and reaches on. */
    const float ratio = g.slice_z[2] / g.slice_z[1];
    CHECK(grows && near_f(g.slice_z[DEPTH3_CLUSTER_SLICES - 1] * ratio, DEPTH3_CLUSTER_FAR, 1.0f));

    static Uint16 cells[DEPTH3_CLUSTER_CELLS];
    const Color white = { 1, 1, 1, 1 };
    const Depth3Lamp ahead = { .light = { vec3(0.0f, 1.7f, 10.0f), 1.0f, white } };
    const int n = depth3_lamp_cells(&g, &ahead, cells, DEPTH3_CLUSTER_CELLS);
    CHECK(n > 0 && n < 40 && listed(cells, n, box_of(&g, ahead.light.pos)));
    bool middle = true;
    for (int i = 0; i < n; i++) {
        const int col = cells[i] % DEPTH3_CLUSTER_X, row = cells[i] / DEPTH3_CLUSTER_X % DEPTH3_CLUSTER_Y;
        const int slice = cells[i] / (DEPTH3_CLUSTER_X * DEPTH3_CLUSTER_Y);
        middle = middle && col >= 7 && col <= 8 && row >= 3 && row <= 5 && slice >= depth3_light_slice(&g, 9.0f) &&
                 slice <= depth3_light_slice(&g, 11.0f);
    }
    CHECK(middle);
    CHECK(depth3_lamp_cells(&g, &ahead, cells, 2) == n);   /* fewer written, still counted */
    const Depth3Lamp behind = { .light = { vec3(0.0f, 1.7f, -10.0f), 1.0f, white } };
    const Depth3Lamp aside = { .light = { vec3(-50.0f, 1.7f, 10.0f), 1.0f, white } };
    CHECK(depth3_lamp_cells(&g, &behind, cells, DEPTH3_CLUSTER_CELLS) == 0);
    CHECK(depth3_lamp_cells(&g, &aside, cells, DEPTH3_CLUSTER_CELLS) == 0);
    const Depth3Lamp round = { .light = { vec3(0.0f, 1.7f, 0.5f), 3.0f, white } };
    CHECK(depth3_lamp_cells(&g, &round, cells, DEPTH3_CLUSTER_CELLS) >= DEPTH3_CLUSTER_X * DEPTH3_CLUSTER_Y);

    /* Conservative, for points, a lamp round the eye, a wide and a narrow spot. */
    const Depth3Lamp near_left = { .light = { vec3(-3.0f, 0.5f, 4.0f), 6.0f, white } };
    const Depth3Lamp beam = depth3_spot(vec3(2.0f, 1.0f, 3.0f), vec3(-0.3f, -0.2f, 1.0f), 25.0f, white, 0.2f, 0.4f);
    const Depth3Lamp wide = depth3_spot(vec3(0.0f, 6.0f, 12.0f), vec3(0.0f, -1.0f, 0.0f), 9.0f, white, 0.6f, 1.1f);
    CHECK(lists_all_it_lights(&g, &ahead) && lists_all_it_lights(&g, &near_left) && lists_all_it_lights(&g, &round));
    CHECK(lists_all_it_lights(&g, &beam) && lists_all_it_lights(&g, &wide));
    /* A narrow cone's sphere is smaller than its reach and holds its apex and its rim. */
    Vec3 c;
    float r;
    depth3_lamp_sphere(&beam, &c, &r);
    const Vec3 axis = vec3_normalise(beam.dir, vec3(0, -1, 0));
    CHECK(r < 25.0f && vec3_length(vec3_sub(c, beam.light.pos)) <= r * 1.0001f);
    const Vec3 side = vec3_normalise(vec3_cross(axis, vec3(0, 1, 0)), vec3(1, 0, 0));
    const Vec3 rim = vec3_add(beam.light.pos, vec3_add(vec3_scale(axis, 25.0f * SDL_cosf(0.4f)), vec3_scale(side, 25.0f * SDL_sinf(0.4f))));
    CHECK(vec3_length(vec3_sub(c, rim)) <= r * 1.0001f);
    depth3_lamp_sphere(&ahead, &c, &r);   /* a point light: its own sphere */
    CHECK(r == 1.0f && c.z == 10.0f);
}

/* The fade with distance from the eye, the importance, and the pick: all
 * kept in the order given when they fit, the most important when not. */
static void test_light_pick(void)
{
    const Depth3Scene s = light_scene();
    Depth3LightGrid g;
    depth3_light_grid(&g, &s, 16.0f / 9.0f);
    const Color white = { 1, 1, 1, 1 };
    Depth3Lamp l = { .light = { vec3(0.0f, 1.7f, 45.0f), 5.0f, white } };
    CHECK(depth3_lamp_fade(&l, s.eye, 0.0f) == 1.0f);                     /* no fade distance: never fades */
    CHECK(depth3_lamp_fade(&l, s.eye, 100.0f) == 1.0f);
    const float mid = depth3_lamp_fade(&l, s.eye, 50.0f);                 /* in the last fifth: part way */
    CHECK(mid > 0.0f && mid < 1.0f && depth3_lamp_fade(&l, s.eye, 40.0f) == 0.0f);
    l.fade_distance = 200.0f;                                             /* its own wins over the pass's */
    CHECK(depth3_lamp_fade(&l, s.eye, 40.0f) == 1.0f);
    const Depth3Lamp dim = { .light = { vec3(0.0f, 1.7f, 10.0f), 5.0f, { 0.2f, 0.2f, 0.2f, 1 } } };
    const Depth3Lamp bright = { .light = { vec3(0.0f, 1.7f, 10.0f), 5.0f, { 2.0f, 1.0f, 1.0f, 1 } } };
    const Depth3Lamp far = { .light = { vec3(0.0f, 1.7f, 60.0f), 5.0f, { 2.0f, 1.0f, 1.0f, 1 } } };
    CHECK(depth3_lamp_importance(&bright, s.eye, 0.0f) > depth3_lamp_importance(&dim, s.eye, 0.0f));
    CHECK(depth3_lamp_importance(&bright, s.eye, 0.0f) > depth3_lamp_importance(&far, s.eye, 0.0f));

    enum { N = 20 };
    Depth3Lamp lamps[N];
    Depth3LampRank work[N];
    for (int i = 0; i < N; i++) {   /* ahead, the farther the later; the same light each */
        lamps[i] = (Depth3Lamp){ .light = { vec3(0.0f, 1.7f, 5.0f + 3.0f * (float)(N - 1 - i)), 2.0f, white } };
    }
    int visible = 0;
    CHECK(depth3_lamp_pick(&g, lamps, N, work, 64, &visible) == N && visible == N);
    bool in_order = true;
    for (int i = 0; i < N; i++) in_order = in_order && work[i].index == (Uint32)i;
    CHECK(in_order);
    CHECK(depth3_lamp_pick(&g, lamps, N, work, 5, &visible) == 5 && visible == N);
    bool nearest = true;   /* the five nearest: the last five given, nearest first */
    for (int i = 0; i < 5; i++) nearest = nearest && work[i].index == (Uint32)(N - 1 - i);
    CHECK(nearest);
    /* Left out without counting as seen: behind, black, no radius, faded out. */
    lamps[0].light.pos = vec3(0.0f, 1.7f, -30.0f);
    lamps[1].light.color = (Color){ 0, 0, 0, 1 };
    lamps[2].light.radius = 0.0f;
    lamps[3].fade_distance = 10.0f;
    CHECK(depth3_lamp_pick(&g, lamps, N, work, 64, &visible) == N - 4 && visible == N - 4);
}

/* An instance's look: none or all zero is exactly as before; a see-through
 * joins the face's own (a veil stays a veil); the collecting pass applies it. */
static void test_instance_look(void)
{
    const Depth3Instance at = depth3_instance(vec3(1.0f, 2.0f, 3.0f), 0.3f, 1.5f);
    Depth3Vertex v = { 0.5f, 0.2f, -0.1f, 0, 1, 0, 0.4f, 0.5f, 0.6f, 2.0f, 1.0f, 0.0f, 0.0f };
    const Depth3InstanceLook none = { { 0, 0, 0, 0 }, 0.0f };
    const Depth3Vertex a = depth3_instance_vertex(&at, &v), b = depth3_instance_vertex_look(&at, &none, &v);
    const Depth3Vertex c = depth3_instance_vertex_look(&at, NULL, &v);
    CHECK(same_bytes(&a, &b, sizeof a) && same_bytes(&a, &c, sizeof a));
    const Depth3InstanceLook half = { { 1.0f, 0.5f, 0.2f, 1.0f }, 0.5f };
    CHECK(near_f(depth3_instance_vertex_look(&at, &half, &v).see_through, 0.5f, 1e-6f));
    v.see_through = 0.5f;
    CHECK(near_f(depth3_instance_vertex_look(&at, &half, &v).see_through, 0.75f, 1e-6f));
    v.see_through = DEPTH3_VEIL + 0.4f;
    CHECK(near_f(depth3_instance_vertex_look(&at, &half, &v).see_through, DEPTH3_VEIL + 0.7f, 1e-5f));
    CHECK(depth3_instance_vertex_look(&at, &half, &v).emissive == a.emissive);   /* the glow's strength is unchanged */

    static Depth3Vertex shape[3], out[9];
    for (int i = 0; i < 3; i++) shape[i] = (Depth3Vertex){ (float)i, 0, (float)(i % 2), 0, 1, 0, 1, 1, 1, 0, 0, 0, 0 };
    Depth3 d;
    depth3_begin_collect(&d, out, 9);
    Depth3Mesh m;
    CHECK(depth3_mesh_init(&m, &d, shape, 3) && depth3_begin(&d, NULL));
    depth3_mesh_draw_look(&d, &m, &at, &half);
    depth3_mesh_draw_look(&d, &m, &at, NULL);
    const Depth3Reach near = { 0.0f, 0.0f };
    depth3_mesh_draw_reach_look(&d, &m, &at, &near, &half);   /* a collecting pass ignores the reach: as the look alone */
    CHECK(d.count == 9 && near_f(out[0].see_through, 0.5f, 1e-6f) && out[3].see_through == 0.0f);
    CHECK(near_f(out[6].see_through, 0.5f, 1e-6f));
    /* A collecting pass keeps no lights: added ones are counted as left out. */
    depth3_add_light(&d, &(Depth3Lamp){ .light = { vec3(0, 0, 0), 1.0f, { 1, 1, 1, 1 } } });
    CHECK(d.lights_dropped == 1 && d.lights_shaded == 0);
    depth3_end(&d, NULL, NULL);
    depth3_add_light(&d, &(Depth3Lamp){ .light = { vec3(0, 0, 0), 1.0f, { 1, 1, 1, 1 } } });   /* outside a frame */
    CHECK(d.lights_dropped == 2);
    CHECK(depth3_begin(&d, NULL) && d.lights_dropped == 0);   /* a new frame forgets them */
    depth3_end(&d, NULL, NULL);
    depth3_mesh_release(&m);
}

int main(void)
{
    printf("test_lights3d\n");
    test_light_cells();
    test_light_pick();
    test_instance_look();
    return test_finish();
}
