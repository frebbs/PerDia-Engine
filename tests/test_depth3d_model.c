/* =============================================================================
 * tests/test_depth3d_model.c: textured models (render3d/depth3d_model.h),
 * with no window
 *
 * What can be checked without a GPU: the lean's byte (128 is exactly "no
 * lean"); the tangents worked out from a quad's u and v (along the way u
 * grows, square to the normal, the side v grows in tw, flipped when the
 * picture is mirrored); a placed vertex (the point moved, the normal and
 * tangent turned and kept at length 1, tw flipped by a mirrored copy); a
 * model's arguments refused when they are wrong and its sphere when they
 * are right; a refill; a material's numbers as made and its sizes refused;
 * and a collecting pass given a model's triangles written out, moved and
 * tinted. How a model LOOKS is the MODEL lab's to show (labs/game/lab_model.c).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_model.h"

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

/* A unit square in the x, y plane facing +z: u grows along +x, v along 'v_way' times -y
 * (v_way +1: the picture's top is the square's top, as pictures are laid). */
static void make_quad(Depth3ModelVertex *v, Uint32 *ix, float v_way)
{
    const float xs[4] = { 0, 1, 1, 0 }, ys[4] = { 1, 1, 0, 0 };
    for (int i = 0; i < 4; i++) {
        SDL_memset(&v[i], 0, sizeof v[i]);
        v[i].x = xs[i]; v[i].y = ys[i];
        v[i].nz = 1.0f;
        v[i].u = xs[i];
        v[i].v = v_way > 0.0f ? 1.0f - ys[i] : ys[i];
    }
    const Uint32 order[6] = { 0, 3, 1, 1, 3, 2 };
    SDL_memcpy(ix, order, sizeof order);   /* sizeof an array: all six numbers */
}

static void test_lean_byte(void)
{
    CHECK(depth3_model_lean_byte(0.0f) == 128);
    CHECK(depth3_model_lean_byte(1.0f) == 255 && depth3_model_lean_byte(-1.0f) == 1);
    CHECK(depth3_model_lean_byte(7.0f) == 255 && depth3_model_lean_byte(-7.0f) == 1);   /* kept in range */
}

static void test_tangents(void)
{
    Depth3ModelVertex v[4];
    Uint32 ix[6];
    make_quad(v, ix, 1.0f);
    depth3_model_tangents(v, 4, ix, 6);
    for (int i = 0; i < 4; i++) {
        CHECK(near(v[i].tx, 1.0f) && near(v[i].ty, 0.0f) && near(v[i].tz, 0.0f));   /* the way u grows */
        /* v grows along -y; normal x tangent = z cross x = +y: the other side. */
        CHECK(near(v[i].tw, -1.0f));
    }
    make_quad(v, ix, -1.0f);   /* the picture upside down: v grows along +y */
    depth3_model_tangents(v, 4, ix, 6);
    for (int i = 0; i < 4; i++) CHECK(near(v[i].tx, 1.0f) && near(v[i].tw, 1.0f));
    /* A vertex no triangle reaches still gets a direction square to its normal. */
    Depth3ModelVertex lone[4];
    make_quad(lone, ix, 1.0f);
    const Uint32 none[3] = { 0, 0, 0 };   /* a triangle with no area */
    depth3_model_tangents(lone, 4, none, 3);
    for (int i = 0; i < 4; i++) {
        const float len = SDL_sqrtf(lone[i].tx * lone[i].tx + lone[i].ty * lone[i].ty + lone[i].tz * lone[i].tz);
        CHECK(near(len, 1.0f) && near(lone[i].tz, 0.0f) && near(lone[i].tw, 1.0f));
    }
}

static void test_placed(void)
{
    Depth3ModelVertex v[4];
    Uint32 ix[6];
    make_quad(v, ix, 1.0f);
    depth3_model_tangents(v, 4, ix, 6);
    /* A quarter turn about y, twice the size, moved: +z goes to +x, +x to -z. */
    const Depth3Instance in = depth3_instance(vec3(10.0f, 0.0f, 0.0f), SDL_PI_F * 0.5f, 2.0f);
    const Depth3ModelVertex p = depth3_model_vertex_placed(&in, &v[1]);   /* the corner (1, 1, 0) */
    CHECK(near(p.x, 10.0f) && near(p.y, 2.0f) && near(p.z, -2.0f));
    CHECK(near(p.nx, 1.0f) && near(p.ny, 0.0f) && near(p.nz, 0.0f));
    CHECK(near(p.tx, 0.0f) && near(p.tz, -1.0f) && near(p.tw, v[1].tw));
    CHECK(near(p.u, v[1].u) && near(p.v, v[1].v));
    /* Stretched along y only: the normal stays square to the surface, length 1. */
    Depth3Instance tall = depth3_instance(vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    tall.y = vec3(0.0f, 5.0f, 0.0f);
    const Depth3ModelVertex t = depth3_model_vertex_placed(&tall, &v[0]);
    CHECK(near(t.nz, 1.0f) && near(t.y, 5.0f));
    /* Mirrored in x: the side v grows flips. */
    Depth3Instance mirror = depth3_instance(vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    mirror.x = vec3(-1.0f, 0.0f, 0.0f);
    const Depth3ModelVertex m = depth3_model_vertex_placed(&mirror, &v[1]);
    CHECK(near(m.x, -1.0f) && near(m.tx, -1.0f) && near(m.tw, -v[1].tw) && near(m.nz, 1.0f));
}

static void test_model_and_material(void)
{
    static Depth3Vertex out[12];
    Depth3 d;
    depth3_begin_collect(&d, out, 12);
    Depth3ModelVertex v[4];
    Uint32 ix[6];
    make_quad(v, ix, 1.0f);
    depth3_model_tangents(v, 4, ix, 6);
    Depth3Model m;
    const Uint32 bad[3] = { 0, 1, 4 };   /* vertex 4 of 4 */
    CHECK(!depth3_model_init(&m, &d, v, 4, bad, 3) && m.vertex_count == 0);
    CHECK(!depth3_model_init(&m, &d, v, 4, ix, 5));    /* not whole triangles */
    CHECK(!depth3_model_init(&m, &d, v, 2, ix, 6));    /* too few vertices */
    CHECK(!depth3_model_init(&m, &d, NULL, 4, ix, 6));
    CHECK(depth3_model_init(&m, &d, v, 4, ix, 6));
    CHECK(m.vertex_count == 4 && m.index_count == 6 && m.buffer == NULL && m.vertices != v);   /* a CPU copy of its own */
    CHECK(near(m.centre.x, 0.5f) && near(m.centre.y, 0.5f) && m.radius > 0.70f && m.radius < 0.72f);
    Vec3 centre;
    const Depth3Instance in = depth3_instance(vec3(3.0f, 0.0f, 0.0f), 0.0f, 2.0f);
    CHECK(near(depth3_model_bounds(&m, &in, &centre), m.radius * 2.0f) && near(centre.x, 4.0f));

    const Uint8 texels[4 * 4 * 4] = { 0 };
    Depth3Material mat;
    Depth3MaterialPixels px = { .size = 4, .colour = texels, .surface = NULL };
    CHECK(depth3_material_init(&mat, &d, &px));
    CHECK(mat.size == 4 && mat.colour == NULL && near(mat.specular, 1.0f) && near(mat.gloss, 32.0f) && near(mat.relief, 1.0f));
    CHECK(depth3_material_refill(&mat, &d, &px));
    px.size = 8;
    CHECK(!depth3_material_refill(&mat, &d, &px));   /* not its own size */
    Depth3Material refused;
    px.size = 6;
    CHECK(!depth3_material_init(&refused, &d, &px) && refused.size == 0);   /* not a power of two */
    px.size = 4; px.colour = NULL;
    CHECK(!depth3_material_init(&refused, &d, &px));

    /* Drawn into a collecting pass: its two triangles written out, moved and tinted. */
    CHECK(depth3_begin(&d, NULL));
    Depth3Instance red = in;
    red.tint = (Color){ 1.0f, 0.25f, 0.0f, 1.0f };
    depth3_model_draw(&d, &m, &mat, &red);
    CHECK(d.count == 6 && d.dropped == 0 && d.instances_dropped == 0);
    CHECK(near(out[0].x, 3.0f) && near(out[0].y, 2.0f) && near(out[0].nz, 1.0f));
    CHECK(near(out[0].r, 1.0f) && near(out[0].g, 0.25f) && near(out[0].emissive, 0.0f));
    depth3_model_draw(&d, &m, &mat, &red);
    depth3_model_draw(&d, &m, &mat, &red);   /* no room for a third: all of it dropped */
    CHECK(d.count == 12 && d.dropped == 6);
    depth3_end(&d, NULL, NULL);

    /* A refill moves it; the triangles stay. */
    for (int i = 0; i < 4; i++) v[i].z = 3.0f;
    CHECK(depth3_model_refill(&m, &d, v) && near(m.centre.z, 3.0f) && m.index_count == 6);
    CHECK(!depth3_model_refill(&m, &d, NULL));
    depth3_material_release(&mat);
    depth3_model_release(&m);
    CHECK(m.vertices == NULL && m.vertex_count == 0 && mat.size == 0);
    depth3_model_release(&m);   /* twice: safe */
}

int main(void)
{
    printf("test_depth3d_model\n");
    test_lean_byte();
    test_tangents();
    test_placed();
    test_model_and_material();
    return test_finish();
}
