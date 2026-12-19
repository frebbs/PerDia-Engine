/* =============================================================================
 * tests/test_pbr3d.c: the textured models' material sums (engine_pbr3d.glsl),
 * compiled as C and held to known answers, headless
 *
 * The shader's own file is included below, after GLSL's built-ins are given
 * their C meanings, so the very lines the GPU runs are the ones checked:
 *   - ENERGY: over the whole hemisphere of light directions, a surface never
 *     sends back more light than falls on it (white, dielectric and metal,
 *     every roughness, from head on to near grazing);
 *   - a ROUGH DIELECTRIC is close to a plain matt (Lambert) surface;
 *   - a MIRROR-SMOOTH METAL seen head on gives back its base colour, both
 *     lit by a light (the hemisphere integrated) and by its environment
 *     (the fitted curve);
 *   - and, a hand answer, a white metal of roughness 1 seen head on: GGX's D
 *     is 1 / pi there and Smith's V is 1 / (2 (n.l + n.v)), so the light
 *     sent back is the integral of n.l / (1 + n.l) over the hemisphere, over
 *     2 pi... = 1 - ln 2 (one bounce: what the model leaves out);
 *   - the pieces: Schlick's Fresnel at its ends, the cut-out rule, and the
 *     dither table the same as the lit pass's bayer4.
 *
 * THE INTEGRAL. The light sent back towards an eye along v, for a light of
 * 1 falling square to the surface from every direction of the hemisphere,
 * is (1 / pi) times the integral of pbr3_reflect over the directions l (the
 * BRDF is written times pi and times n.l: engine_pbr3d.glsl's UNITS). It is
 * worked out as two integrals, each sampled where it matters (IMPORTANCE
 * SAMPLING, on a fixed grid so the answer is the same every run): the matt
 * part with directions spread as n.l (its pdf n.l / pi), the mirror part
 * with half vectors spread as GGX's D times n.h (the pdf of l is then
 * D n.h / (4 v.h)). Each sample's weight is the integrand over its pdf.
 * ============================================================================= */
#include <math.h>
#include <stdio.h>
#include <SDL3/SDL.h>

static int g_failed;
#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                        \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            g_failed++;                                                        \
        }                                                                      \
    } while (0)

/* GLSL's types and built-ins as C, then the shader's sums themselves. */
typedef unsigned int Pbr3Uint;
#define PBR3_UINT Pbr3Uint
#define PBR3_FLOAT(u) ((float)(u))
#define max(a, b) SDL_max(a, b)
#define min(a, b) SDL_min(a, b)
#define sqrt(v) sqrtf(v)
#define exp2(v) exp2f(v)
/* The shader's functions' prototypes, as C asks for before a definition with external linkage. */
float pbr3_alpha2(float roughness);
float pbr3_fresnel(float f0, float vh);
float pbr3_specular(float nh, float nl, float nv, float a2);
float pbr3_f0(float base, float metallic);
float pbr3_matt(float base, float metallic, float nv);
float pbr3_shine(float f0, float a2, float nl, float nv, float nh, float vh, float ceiling);
float pbr3_reflect(float base, float metallic, float roughness, float nl, float nv, float nh, float vh, float ceiling);
float pbr3_env_lift(float roughness, float nv);
float pbr3_env_scale(float roughness, float nv);
float pbr3_env_bias(float roughness, float nv);
float pbr3_occlusion(float texel, float strength);
float pbr3_keeps(float mode, float alpha, float cutoff, float threshold);
float pbr3_dither(Pbr3Uint x, Pbr3Uint y);
#include "../assets/shaders/engine_pbr3d.glsl"
#undef max
#undef min
#undef sqrt
#undef exp2

enum { GRID = 256 };   /* samples a side of the grid: GRID^2 for each integral */

/* The directional albedo: the share of a light of 1 from the whole
 * hemisphere sent back towards the eye whose cosine with the normal is
 * 'nv' (the normal is z; the eye in the x-z plane). */
static double albedo(float base, float metallic, float roughness, float nv)
{
    const double vx = sqrt(1.0 - (double)nv * nv), vz = nv;
    const double a2 = (double)pbr3_alpha2(roughness);
    double matt = 0.0, mirror = 0.0;
    for (int i = 0; i < GRID; i++) {
        for (int j = 0; j < GRID; j++) {
            const double u1 = (i + 0.5) / GRID, u2 = (j + 0.5) / GRID, phi = 2.0 * SDL_PI_D * u2;
            /* The matt part, l spread as n.l: its integrand (1/pi) matt n.l over the pdf n.l / pi is the matt share. */
            matt += pbr3_matt(base, metallic, nv);
            /* The mirror part: h spread as D n.h (GGX's own sampling); l the mirror of v about h. */
            {
                const double ct = sqrt((1.0 - u1) / (1.0 + (a2 - 1.0) * u1)), st = sqrt(1.0 - ct * ct);
                const double hx = st * cos(phi), hz = ct;   /* (its y does not enter v.h or n.l: v lies in x-z) */
                const double vh = vx * hx + vz * hz;
                if (vh <= 0.0) continue;
                const double nl = 2.0 * vh * hz - vz;       /* l = 2 (v.h) h - v: its z is n.l */
                if (nl <= 0.0) continue;
                const double f = pbr3_fresnel(pbr3_f0(base, metallic), (float)vh);
                /* integrand (1/pi) * F * pi D V nl, pdf D nh / (4 vh): weight F * V * 4 vh nl / nh */
                const double v = pbr3_specular((float)ct, (float)nl, nv, (float)a2) / (a2 / pow(ct * ct * (a2 - 1.0) + 1.0, 2.0));
                mirror += f * v * 4.0 * vh * nl / ct;
            }
        }
    }
    return (matt + mirror) / ((double)GRID * GRID);
}

static void test_energy(void)
{
    static const float ROUGH[] = { 0.05f, 0.2f, 0.4f, 0.6f, 0.8f, 1.0f };
    static const float VIEW[] = { 1.0f, 0.7f, 0.4f, 0.15f };
    for (size_t r = 0; r < SDL_arraysize(ROUGH); r++) {
        for (size_t v = 0; v < SDL_arraysize(VIEW); v++) {
            for (int metal = 0; metal <= 1; metal++) {
                const double e = albedo(1.0f, (float)metal, ROUGH[r], VIEW[v]);
                CHECK(e <= 1.0 + 1e-3, "white %s, roughness %.2f, n.v %.2f: sends back %.4f of the light",
                      metal ? "metal" : "dielectric", ROUGH[r], VIEW[v], e);
                /* Not too much lost either, seen from head on to 66 degrees (engine_pbr3d.glsl says what nearer grazing costs). */
                if (!metal && VIEW[v] >= 0.4f) {
                    CHECK(e >= 0.85, "white dielectric, roughness %.2f, n.v %.2f: only %.4f (too much lost)", ROUGH[r], VIEW[v], e);
                }
            }
        }
    }
}

static void test_rough_dielectric(void)
{
    /* Roughness 1, metalness 0, a mid grey: within 8 % of Lambert's (base) from head on to 60 degrees. */
    static const float VIEW[] = { 1.0f, 0.8f, 0.5f };
    for (size_t v = 0; v < SDL_arraysize(VIEW); v++) {
        const double e = albedo(0.5f, 0.0f, 1.0f, VIEW[v]);
        CHECK(fabs(e - 0.5) <= 0.04, "a rough grey dielectric at n.v %.2f sends back %.4f, Lambert 0.5", VIEW[v], e);
    }
    /* One light head on, the eye head on: the matt part is (1 - F0) of Lambert's, the highlight small. */
    const float one = pbr3_reflect(0.5f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f);
    CHECK(fabsf(one - 0.5f) <= 0.06f, "a rough grey dielectric lit and seen head on: %.4f, Lambert 0.5", one);
}

static void test_smooth_metal(void)
{
    static const float BASE[3] = { 0.95f, 0.64f, 0.54f };   /* copper */
    for (int c = 0; c < 3; c++) {
        const double e = albedo(BASE[c], 1.0f, PBR3_MIN_ROUGHNESS, 1.0f);
        CHECK(fabs(e - BASE[c]) <= 0.02, "a smooth metal's channel %d head on: %.4f, its base %.4f", c, e, BASE[c]);
        const float env = BASE[c] * pbr3_env_scale(0.0f, 1.0f) + pbr3_env_bias(0.0f, 1.0f);
        CHECK(fabsf(env - BASE[c]) <= 0.01f, "the environment's mirror of channel %d head on: %.4f, base %.4f", c, env, BASE[c]);
    }
    /* The hand answer: one bounce of a white metal of roughness 1, head on. */
    const double rough = albedo(1.0f, 1.0f, 1.0f, 1.0f);
    CHECK(fabs(rough - (1.0 - log(2.0))) <= 0.002, "a white metal of roughness 1 head on: %.4f, 1 - ln 2 = %.4f", rough, 1.0 - log(2.0));
    /* The environment's mirror never more than all of it, at any roughness and angle. */
    for (int r = 0; r <= 10; r++) {
        for (int v = 0; v <= 10; v++) {
            const float s = pbr3_env_scale((float)r / 10.0f, (float)v / 10.0f), b = pbr3_env_bias((float)r / 10.0f, (float)v / 10.0f);
            CHECK(s >= 0.0f && b >= 0.0f && s + b <= 1.0f + 1e-4f, "env scale %.3f + bias %.3f at r %d, v %d", s, b, r, v);
        }
    }
}

static void test_pieces(void)
{
    CHECK(fabsf(pbr3_fresnel(0.04f, 1.0f) - 0.04f) < 1e-6f, "Fresnel head on is F0");
    CHECK(fabsf(pbr3_fresnel(0.04f, 0.0f) - 1.0f) < 1e-6f, "Fresnel at grazing is 1");
    CHECK(fabsf(pbr3_f0(0.8f, 1.0f) - 0.8f) < 1e-6f && fabsf(pbr3_f0(0.8f, 0.0f) - 0.04f) < 1e-6f, "F0 of a metal and a dielectric");
    CHECK(pbr3_reflect(1.0f, 0.0f, 0.5f, -0.2f, 1.0f, 0.5f, 0.5f, 0.0f) == 0.0f, "no light from behind");
    /* The ceiling holds a mirror-smooth highlight at that many times its light. */
    CHECK(pbr3_reflect(1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 3.0f) <= 3.0f + 1e-4f, "the highlight's ceiling");
    CHECK(pbr3_reflect(1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f) > 100.0f, "an uncapped smooth highlight is bright");
    CHECK(fabsf(pbr3_occlusion(0.25f, 1.0f) - 0.25f) < 1e-6f && fabsf(pbr3_occlusion(0.25f, 0.0f) - 1.0f) < 1e-6f, "occlusion");
    /* The cut-out rule. */
    CHECK(pbr3_keeps(PBR3_ALPHA_OPAQUE, 0.0f, 0.5f, 0.9f) == 1.0f, "opaque keeps all");
    CHECK(pbr3_keeps(PBR3_ALPHA_MASK, 0.5f, 0.5f, 0.9f) == 1.0f && pbr3_keeps(PBR3_ALPHA_MASK, 0.49f, 0.5f, 0.0f) == 0.0f,
          "a mask keeps from its cutoff up");
    for (int a = 0; a <= 16; a++) {
        int kept = 0;
        for (Pbr3Uint y = 0; y < 4; y++) {
            for (Pbr3Uint x = 0; x < 4; x++) kept += (int)pbr3_keeps(PBR3_ALPHA_BLEND, (float)a / 16.0f, 0.5f, pbr3_dither(x, y));
        }
        CHECK(kept == a, "a blend of %d/16 keeps %d of 16 pixels", a, kept);
    }
    /* The dither table is engine_lit3d.glsl's bayer4. */
    static const float M[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    for (Pbr3Uint y = 0; y < 8; y++) {
        for (Pbr3Uint x = 0; x < 8; x++) {
            const float want = (M[(y % 4) * 4 + x % 4] + 0.5f) / 16.0f;
            CHECK(pbr3_dither(x, y) == want, "dither (%u, %u): %.4f, bayer4 %.4f", x, y, pbr3_dither(x, y), want);
        }
    }
}

int main(void)
{
    test_pieces();
    test_energy();
    test_rough_dielectric();
    test_smooth_metal();
    if (g_failed == 0) printf("pbr3d: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
