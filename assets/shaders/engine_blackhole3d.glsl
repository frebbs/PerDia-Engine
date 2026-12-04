// assets/shaders/engine_blackhole3d.glsl: a black hole in the sky (render3d/blackhole3d.h)
// Included by engine_depth3d.frag after its Scene block and its noise (hash2):
// not compiled alone. hole_image(dir, pix) answers, for one pixel of the sky,
// what a Schwarzschild black hole does to it: where the light behind it
// really comes from (the bent ray), how much of the pixel is the hole's
// shadow, how much light from behind its accretion disc lets through, and
// the disc's own light. The physics, its formulas, units (M = 1) and what is
// approximated are written down in src/render3d/blackhole3d.h, whose C copy
// of the ray's steps (blackhole3_trace) the tests check: the two are kept
// step for step the same (HOLE_STEPS, HOLE_STEP = BLACKHOLE3_STEPS, BLACKHOLE3_STEP).
//
// THE COST: a pixel farther from the hole than the traced reach (its
// impact parameter beyond hole_reach: about 34 M, a third of a radian for a
// 0.05 rad shadow) pays a few multiplications (the weak-field bending); a
// pixel inside it at most HOLE_STEPS fourth-order steps, and its disc at
// most three times (a few octaves of noise each). The sky of a frame with
// the hole off screen pays nothing more. No derivative is taken in here
// (it may run for some pixels and not their neighbours): the caller takes
// 'pix' first, where every pixel runs.
//
// The Scene rows it reads:
//   hole        xyz: towards the hole (length 1), w: the shadow's angular radius (0: none)
//   hole_disc   xyz: the disc's axis (length 1; it turns anticlockwise seen from that side), w: its outer radius (M; 0: no disc)
//   hole_frame  x: the observer's distance D (M), y: the disc's clock (M / c), z: its brightness, w: its hottest temperature (K)

const int   HOLE_STEPS = 80;          // BLACKHOLE3_STEPS
const float HOLE_STEP = 0.1;          // BLACKHOLE3_STEP, radians of the ray's turn a step
const float HOLE_B_SHADOW = 5.1961524;  // 3 sqrt(3): rays with a smaller impact parameter fall in
const float HOLE_ISCO = 6.0;
const float HOLE_TAU = 6.2831853;
const float HOLE_PEAK = 0.12726;      // (r^-3 (1 - sqrt(6/r)))^(1/4) at r = 49/6, the hottest ring
const float HOLE_LIFE = 2.0;          // orbits a feature of the disc lives before it is renewed
const int   HOLE_HITS = 3;            // disc crossings shaded: direct, the bent far side, the photon ring

struct HoleImage {
    vec3  bent;      // where the light from behind comes from (length 1): the sky is read there
    float shadow;    // 0..1: how much of the pixel is the shadow (soft over a pixel at its edge)
    float through;   // 0..1: how much of the light from behind the disc lets through
    vec3  light;     // the disc's light (HDR), its redshift already in
};

// The orbit equation u'' + u = 3u^2 as a pair: (u, u') goes at (u', 3u^2 - u).
vec2 hole_rate(vec2 s) { return vec2(s.y, 3.0 * s.x * s.x - s.x); }

// One fourth-order Runge-Kutta step of h radians (blackhole3d.c: rk4).
vec2 hole_rk4(vec2 s, float h)
{
    vec2 k1 = hole_rate(s);
    vec2 k2 = hole_rate(s + 0.5 * h * k1);
    vec2 k3 = hole_rate(s + 0.5 * h * k2);
    vec2 k4 = hole_rate(s + h * k3);
    return s + h / 6.0 * (k1 + 2.0 * k2 + 2.0 * k3 + k4);
}

// u part way (t: 0..1) through a step of h from s0 to s1, from both ends'
// values and slopes (a cubic Hermite curve): where a disc crossing falls.
float hole_between(vec2 s0, vec2 s1, float h, float t)
{
    float t2 = t * t, t3 = t2 * t;
    return (2.0 * t3 - 3.0 * t2 + 1.0) * s0.x + (t3 - 2.0 * t2 + t) * h * s0.y
         + (-2.0 * t3 + 3.0 * t2) * s1.x + (t3 - t2) * h * s1.y;
}

// Planck's curve at the red, green and blue wavelengths (0.610, 0.550,
// 0.465 microns) for 'kelvin', without its constant (blackhole3d.c: planck).
vec3 hole_planck(float kelvin)
{
    const vec3 lambda = vec3(0.610, 0.550, 0.465);
    vec3 x = min(14388.0 / (lambda * max(kelvin, 1.0)), vec3(80.0));
    return 1.0 / (pow(lambda, vec3(5.0)) * (exp(x) - 1.0));
}

// Value noise in 2D whose x wraps every 'period' cells: round the disc
// (its azimuth) there is no seam.
float hole_noise(vec2 p, float period)
{
    vec2 i = floor(p), f = fract(p);
    vec2 s = f * f * (3.0 - 2.0 * f);
    float x0 = mod(i.x, period), x1 = mod(i.x + 1.0, period);
    return mix(mix(hash2(vec2(x0, i.y)), hash2(vec2(x1, i.y)), s.x),
               mix(hash2(vec2(x0, i.y + 1.0)), hash2(vec2(x1, i.y + 1.0)), s.x), s.y);
}

// The disc's texture at radius r (M), azimuth 'angle' (radians, the way
// it turns): x how much gas (0..1, streaks drawn out round the hole), y its
// hot spots. Each feature is carried round at Omega(r) = r^-1.5 by the
// clock (inner rings faster: the shear), lives HOLE_LIFE orbits, and is
// renewed: two layers half a life apart fade in and out in turn (their
// weights add to 1), so the streaks never wind up tighter than that.
vec2 hole_disc_texture(float r, float angle)
{
    float omega = pow(r, -1.5);
    vec2 sum = vec2(0.0);
    for (int k = 0; k < 2; k++) {
        float cycle = hole_frame.y * omega / (HOLE_TAU * HOLE_LIFE) + 0.5 * float(k);
        float age = fract(cycle);
        float id = mod(floor(cycle), 61.0) * 7.31 + float(k) * 3.7;   // a fresh pattern each life (kept small: hash2's sin)
        float weight = 1.0 - abs(2.0 * age - 1.0);
        float turned = (angle - age * HOLE_TAU * HOLE_LIFE) / HOLE_TAU;   // turns, carried round since its birth
        float lr = log(r);
        vec2 p = vec2(turned * 14.0, lr * 9.0 + id);
        float gas = 0.55 * hole_noise(p, 14.0) + 0.3 * hole_noise(p * vec2(2.0, 2.6) + 5.2, 28.0)
                  + 0.15 * hole_noise(p * vec2(4.0, 6.1) + 1.7, 56.0);
        float spot = smoothstep(0.72, 0.95, hole_noise(vec2(turned * 6.0, lr * 4.0 + id + 11.0), 6.0));
        sum += weight * vec2(gas, spot);
    }
    return sum;
}

// The disc where a ray crosses it at radius r, the point 'at' (M, from the
// hole): its light (x, y, z) and how opaque it is (w). 'lz': the photon's
// angular momentum about the disc's axis over its energy (b times the
// cosine between the ray plane's normal and the axis, the light's way).
vec4 hole_disc_light(float r, vec3 at, float lz, vec3 axis_x, vec3 axis_y)
{
    float outer = hole_disc.w;
    float angle = atan(dot(at, axis_y), dot(at, axis_x));
    vec2 tex = hole_disc_texture(r, angle);
    // Thin-disc temperature (0 at the ISCO, 1 at its hottest), and the
    // redshift g: Doppler, time dilation, the climb out of the well and the
    // fall to the observer at D (blackhole3_redshift).
    float temp = pow(max(1.0 - sqrt(HOLE_ISCO / r), 0.0) / (r * r * r), 0.25) / HOLE_PEAK;
    float omega = pow(r, -1.5);
    float g = sqrt(1.0 - 3.0 / r) / ((1.0 - omega * lz) * sqrt(1.0 - 2.0 / hole_frame.x));
    // A blackbody at T seen as one at g T: Planck's curve there IS the
    // shifted light (g^3 each colour, g^4 in all), white at 6,500 K, scaled
    // so the hottest ring seen unshifted has the scene's brightness.
    float peak_t = hole_frame.w;
    vec3 white = hole_planck(6500.0);
    vec3 shade = hole_planck(g * peak_t * temp) / white / (hole_planck(peak_t).g / white.g);
    float gas = tex.x;
    vec3 light = hole_frame.z * shade * (0.35 + 1.3 * gas * gas + 2.5 * tex.y);
    float edge = smoothstep(HOLE_ISCO, HOLE_ISCO + 0.4, r) * (1.0 - smoothstep(0.65 * outer, outer, r));
    float opaque = clamp(0.25 + 1.1 * gas, 0.0, 1.0) * edge;
    return vec4(light * edge, opaque);
}

// The bending far from the hole (blackhole3_far_deflection), for a ray at
// angle t from the hole's direction (cos t, sin t) and impact parameter b.
vec3 hole_far_bend(vec3 dir, vec3 toward, vec3 across, float cos_t, float sin_t, float b)
{
    if (b <= 1e-3) return dir;
    float k = 1.0 + cos_t;
    float bend = min(2.0 / b * k + 15.0 * 3.14159265 / 8.0 / (b * b) * k, 3.0);
    float c = cos(bend), s = sin(bend);
    // Turned towards the hole by 'bend': the angle t becomes t - bend.
    return toward * (cos_t * c + sin_t * s) + across * (sin_t * c - cos_t * s);
}

// What the hole does to the sky seen along 'dir' (length 1); 'pix': the
// angle one pixel covers there (taken by the caller with fwidth).
HoleImage hole_image(vec3 dir, float pix)
{
    HoleImage im;
    im.bent = dir;
    im.shadow = 0.0;
    im.through = 1.0;
    im.light = vec3(0.0);
    if (hole.w <= 0.0) return im;

    vec3 toward = hole.xyz;
    float dist = hole_frame.x;                 // D, in M
    float lapse = sqrt(1.0 - 2.0 / dist);
    float cos_t = dot(dir, toward);
    vec3 side = dir - toward * cos_t;
    float sin_t = length(side);
    if (sin_t < 1e-6) {                        // dead centre: the middle of the shadow
        im.shadow = cos_t > 0.0 ? 1.0 : 0.0;
        return im;
    }
    vec3 across = side / sin_t;                // square to the hole's direction, towards 'dir'
    float b = dist * sin_t / lapse;            // the ray's impact parameter
    vec3 far_dir = hole_far_bend(dir, toward, across, cos_t, sin_t, b);
    im.bent = far_dir;

    // Beyond the traced reach (or looking away): the weak field is enough.
    float outer = hole_disc.w;
    float reach = max(outer + 2.0, 5.0 * HOLE_B_SHADOW) / 0.8;
    if (cos_t <= 0.0 || b >= reach) return im;

    // The ray's plane: e1 from the hole to the eye, e2 across; a point at
    // angle phi round the hole is r (cos phi e1 + sin phi e2), the eye at phi = 0.
    vec3 e1 = -toward, e2 = across;
    vec3 normal = cross(e1, e2);               // the way phi turns (the traced ray's angular momentum)
    vec3 axis = hole_disc.xyz;
    vec3 axis_x = normalize(cross(abs(axis.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), axis));
    vec3 axis_y = cross(axis, axis_x);         // the disc turns from axis_x towards axis_y
    // The light travels the other way round from the traced ray: its
    // angular momentum about the disc's axis is -b (normal . axis).
    float lz = -b * dot(normal, axis);
    // Where the ray's plane meets the disc's: a cos phi + c sin phi = 0,
    // every pi radians from the first such phi.
    float a = dot(e1, axis), c = dot(e2, axis);
    float cross_at = mod(atan(-a, c), 3.14159265);
    bool has_disc = outer > HOLE_ISCO && abs(a) + abs(c) > 1e-6;

    float u0 = 1.0 / dist;
    vec2 s = vec2(u0, sqrt(max(1.0 / (b * b) - u0 * u0 * (1.0 - 2.0 * u0), 0.0)));
    float phi = 0.0;
    int hits = 0;
    bool escaped = false;
    for (int i = 0; i < HOLE_STEPS; i++) {
        vec2 next = hole_rk4(s, HOLE_STEP);
        if (has_disc && cross_at <= phi + HOLE_STEP) {   // at most one crossing a step: a step is less than pi
            float u = hole_between(s, next, HOLE_STEP, (cross_at - phi) / HOLE_STEP);
            float r = 1.0 / max(u, 1e-6);
            if (hits < HOLE_HITS && r > HOLE_ISCO && r < outer) {
                vec3 at = r * (cos(cross_at) * e1 + sin(cross_at) * e2);
                vec4 disc = hole_disc_light(r, at, lz, axis_x, axis_y);
                im.light += im.through * disc.w * disc.rgb;
                im.through *= 1.0 - disc.w;
                hits++;
            }
            cross_at += 3.14159265;
        }
        if (next.x >= 0.5) break;                                     // through the horizon
        if (next.x <= 0.0) {                                          // out to infinity: where u reached 0
            phi += HOLE_STEP * s.x / max(s.x - next.x, 1e-12);
            escaped = true;
            break;
        }
        s = next;
        phi += HOLE_STEP;
    }

    // An escaped ray leaves along its asymptote: the radial way at the
    // angle phi where u reached 0.
    vec3 traced = escaped ? cos(phi) * e1 + sin(phi) * e2 : dir;
    // The shadow: b below b_c, its edge smoothed over a pixel (db per
    // radian of the view is about D / lapse). A ray still winding round
    // after every step is within that pixel of the edge.
    float pix_b = max(pix * dist / lapse, 1e-4);
    im.shadow = escaped ? 1.0 - smoothstep(HOLE_B_SHADOW - pix_b, HOLE_B_SHADOW + pix_b, b) : 1.0 - smoothstep(HOLE_B_SHADOW, HOLE_B_SHADOW + 2.0 * pix_b, b);
    // Near the reach's edge, hand over to the weak field without a seam.
    im.bent = normalize(mix(traced, far_dir, smoothstep(0.8 * reach, reach, b)));
    return im;
}
