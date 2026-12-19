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
 * are right; a refill; a material's numbers as made (by which pictures it
 * was given) and its sizes refused; the numbers each draw is given, held
 * to their ranges, and which copies are cut out; the vertices' colours
 * seen or not; a skewed triangle's tangent against a hand answer; and a
 * collecting pass given a model's triangles written out, moved and tinted.
 * How a model LOOKS is the MODEL and MATERIALS (pbr) labs' to show.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_model.h"
#include "render3d/depth3d_model_internal.h"   /* depth3_material_uniforms, depth3_material_cuts */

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

/* A HAND ANSWER: one triangle of the x, y plane (normal +z) whose picture is
 * laid skewed: u = x, v = x + y. Holding v still while u grows, x grows and
 * y falls as fast: the tangent is (1, -1, 0) / sqrt 2. v grows along +y with u
 * still, and normal x tangent = (1, 1, 0) / sqrt 2 leans that way: tw +1. */
static void test_tangent_by_hand(void)
{
    Depth3ModelVertex v[3];
    SDL_memset(v, 0, sizeof v);
    const float pts[3][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 } };
    for (int i = 0; i < 3; i++) {
        v[i].x = pts[i][0]; v[i].y = pts[i][1];
        v[i].nz = 1.0f;
        v[i].u = pts[i][0];
        v[i].v = pts[i][0] + pts[i][1];
    }
    const Uint32 ix[3] = { 0, 1, 2 };
    depth3_model_tangents(v, 3, ix, 3);
    const float h = SDL_sqrtf(0.5f);
    for (int i = 0; i < 3; i++) CHECK(near(v[i].tx, h) && near(v[i].ty, -h) && near(v[i].tz, 0.0f) && near(v[i].tw, 1.0f));
    /* A corner whose normal leans: its tangent made square to it, length 1. */
    const float lean = SDL_sqrtf(0.5f);
    v[0].nx = lean; v[0].ny = 0.0f; v[0].nz = lean;
    depth3_model_tangents(v, 3, ix, 3);
    const float dot = v[0].tx * v[0].nx + v[0].ty * v[0].ny + v[0].tz * v[0].nz;
    const float len = SDL_sqrtf(v[0].tx * v[0].tx + v[0].ty * v[0].ty + v[0].tz * v[0].tz);
    CHECK(near(dot, 0.0f) && near(len, 1.0f) && v[0].ty < 0.0f);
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

    CHECK(!m.coloured);   /* every colour 0: none */
    const Uint8 texels[4 * 4 * 4] = { 0 };
    Depth3Material mat;
    Depth3ModelPictures px = { .size = 4, .colour = texels };
    CHECK(depth3_material_init(&mat, &d, &px));
    CHECK(mat.size == 4 && mat.colour == NULL && near(mat.metallic, 0.0f) && near(mat.roughness, 1.0f) && near(mat.relief, 1.0f));
    CHECK(near(mat.glow[0], 0.0f) && near(mat.base[3], 1.0f) && mat.alpha == DEPTH3_ALPHA_OPAQUE && near(mat.cutoff, 0.5f));
    CHECK(!mat.double_sided && mat.wrap_u == DEPTH3_WRAP_CLAMP && !depth3_material_cuts(&mat));
    /* Given a finish and a light picture: their numbers as they are (factors of 1). */
    Depth3Material full;
    const Depth3ModelPictures all = { .size = 4, .colour = texels, .finish = texels, .light = texels };
    CHECK(depth3_material_init(&full, &d, &all) && near(full.metallic, 1.0f) && near(full.roughness, 1.0f) && near(full.glow[2], 1.0f));
    /* The numbers a draw is given: held to their ranges, a NaN to the number as made. */
    full.roughness = SDL_sqrtf(-1.0f);
    full.metallic = 3.0f;
    full.alpha = (Depth3Alpha)7;   /* no such mode: opaque */
    Depth3ModelMaterialUniforms mu;
    depth3_material_uniforms(&full, 2.0f, &mu);
    CHECK(near(mu.finish[1], 1.0f) && near(mu.finish[0], 1.0f) && near(mu.glow[0], 2.0f) && near(mu.mode[0], 0.0f));
    full.alpha = DEPTH3_ALPHA_MASK;
    full.cutoff = 0.25f;
    full.double_sided = true;
    depth3_material_uniforms(&full, 1.0f, &mu);
    CHECK(near(mu.mode[0], 1.0f) && near(mu.mode[1], 1.0f) && near(mu.glow[3], 0.25f) && depth3_material_cuts(&full));
    full.alpha = DEPTH3_ALPHA_BLEND;
    CHECK(depth3_material_cuts(&full));
    depth3_material_release(&full);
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

    /* A refill moves it; the triangles stay; a colour given is seen. */
    for (int i = 0; i < 4; i++) v[i].z = 3.0f;
    v[2].colour[0] = 9;
    CHECK(depth3_model_refill(&m, &d, v) && near(m.centre.z, 3.0f) && m.index_count == 6 && m.coloured);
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
    test_tangent_by_hand();
    test_placed();
    test_model_and_material();
    return test_finish();
}
