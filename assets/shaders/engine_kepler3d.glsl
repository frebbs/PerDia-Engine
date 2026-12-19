// =============================================================================
// assets/shaders/engine_kepler3d.glsl: a small body's place on its orbit at a
// date, and its light, on the GPU (render3d/kepler_cloud3d.h)
//
// Included by engine_kepler3d.comp, AND compiled as C by the test
// (tests/test_kepler_cloud3d.c), so the very sums the GPU does are held to
// the engine's double-precision reference (kepler_cloud3_point_cpu). It is
// therefore written in the part of GLSL that is also C: floats with an 'f',
// no swizzles, no vector arithmetic, functions of plain arguments. The
// three names below are GLSL's types here; the test defines its own.
//
// A body (KeplerBody3: three vec4): p.xyz = a P, p.w = e; q.xyz = a sqrt(1 -
// e^2) Q, q.w = the mean motion n (radians a day); m.x = the mean anomaly at
// its epoch, m.y = the epoch (days after the layout's zero), m.z = H, m.w =
// its kind. Its place at a date is p.xyz (cos E - e) + q.xyz sin E, with E
// from Kepler's equation M = E - e sin E, M = m.x + n (date - m.y).
//
// THE DATE comes as two floats, hi + lo (kepler_cloud3_date): a float holds
// a date of 10^4 days only to about a thousandth of a day (90 s), but the
// difference hi - epoch of two dates within a factor of two of each other
// is exact in float (Sterbenz's lemma), and lo (what hi left out) brings
// back the rest. So the time since the epoch is good to a few microseconds
// of a day whatever the layout's zero, as long as the epochs are near the
// date (an epoch of 0 while the date is 10^4: the subtraction rounds, and
// the time is good to about 10^-3 day again; still under a second of a
// fast asteroid's motion on the screen).
//
// THE SOLVER: M is brought into [-pi, pi), then Newton's method from
// Danby's start E = M + 0.85 e sign(M) (Danby 1987, Celest. Mech. 40, 303),
// which converges for every e < 1; a fixed count of steps (KEPLER3_STEPS,
// no loop that waits on a test: every thread of a group ends together).
// PRECISION, float (measured by the test against the double solver, all
// round the orbit and closely round its nearest point, with C's float sin
// and cos): places within 6e-7 of the orbit's size at e = 0, 1e-6 at 0.5,
// 2.3e-6 at 0.9 and 3.6e-6 up to 0.9899. Towards e = 1 Kepler's equation
// near the nearest point grows ill-conditioned (dE/dM = 1 / (1 - e cos E):
// 100 at e = 0.99, 1000 at 0.999) and the 8 steps from Danby's start are
// shown good only below KEPLER3_MAX_E: a body at or above it is REFUSED
// here (not drawn) rather than drawn in a wrong place; such a body (a
// long-period comet) is placed on the CPU in double (render3d/kepler.h).
// A GPU's own sin and cos may be coarser than C's (Vulkan asks 2^-11
// absolute on [-pi, pi]), which bounds a GPU's places to about 10^-3 of
// the orbit's size; kepler_cloud3_check reads a GPU's places back and says.
// =============================================================================

#ifndef K3_VEC3
#define K3_VEC3 vec3
#define K3_VEC4 vec4
#define K3_MAKE3(x, y, z) vec3(x, y, z)
#endif

#define KEPLER3_STEPS 8           // Newton's steps: float's limit for e below KEPLER3_MAX_E
#define KEPLER3_MAX_E 0.99f       // the most eccentric orbit placed here (KEPLER_CLOUD3_MAX_E)
#define KEPLER3_TWO_PI 6.28318531f

// True if a body of eccentricity 'e' is placed (and drawn): 0 <= e < KEPLER3_MAX_E.
// A NaN fails both comparisons.
bool kepler3_ok(float e)
{
    return e >= 0.0f && e < KEPLER3_MAX_E;
}

// E from Kepler's equation for M in [-pi, pi) and 0 <= e < KEPLER3_MAX_E.
float kepler3_solve(float M, float e)
{
    float E = M + 0.85f * e * (M < 0.0f ? -1.0f : 1.0f);
    for (int k = 0; k < KEPLER3_STEPS; k++) {
        float f = E - e * sin(E) - M;
        float fp = 1.0f - e * cos(E);
        E = E - f / fp;
    }
    return E;
}

// The body's place (its orbit's units and axes, from its focus) at the date hi + lo.
K3_VEC3 kepler3_place(K3_VEC4 p, K3_VEC4 q, K3_VEC4 m, float hi, float lo)
{
    float M = m.x + q.w * ((hi - m.y) + lo);
    M = M - KEPLER3_TWO_PI * floor(M / KEPLER3_TWO_PI + 0.5f);
    float E = kepler3_solve(M, p.w);
    float c = cos(E) - p.w;
    float s = sin(E);
    return K3_MAKE3(p.x * c + q.x * s, p.y * c + q.y * s, p.z * c + q.z * s);
}

// Its light from its absolute magnitude H: gain x 10^(-slope (H - h_zero)),
// kept between 'least' and 'most' when 'most' is above 0.
float kepler3_light(float h, float gain, float slope, float h_zero, float least, float most)
{
    float l = pow(10.0f, -slope * (h - h_zero));
    if (most > 0.0f) l = clamp(l, least, most);
    return gain * l;
}
