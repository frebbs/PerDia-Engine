// assets/shaders/engine_wormhole3d.glsl: a wormhole in the sky (render3d/wormhole3d.h)
// Included by engine_depth3d.frag after its Scene block: not compiled alone.
// worm_image(dir, pix) answers, for one pixel of the sky, what a wormhole
// does to it: where the light really comes from (the bent ray), whether
// from this side's sky or the FAR side's (through the throat), and the
// soft glow round the sphere's edge. The optics, units (the throat's radius
// is 1) and what is approximated are in src/render3d/wormhole3d.h. No ray is
// traced here: the CPU traces WORMHOLE3_TABLE of them for the frame's
// sphere (wormhole3_table) and this reads the table, exactly as
// wormhole3_table_bend does (the tests check that one).
//
// THE COST: a few logarithms, two reads of the table and a turn of the
// direction, for every pixel of the sky while a wormhole is on (none
// otherwise). No derivative is taken in here: the caller takes 'pix'.
//
// The Scene rows it reads:
//   worm          xyz: towards it (length 1), w: the sphere's angular radius (0: none)
//   worm_glow     rgb: the glow, a: the width over which it falls to a third (radians)
//   worm_bend[]   the bending table, four to a row: WORM_HALF entries inside, WORM_HALF outside

const int   WORM_HALF = 128;      // WORMHOLE3_TABLE_HALF
const float WORM_EDGE = 1e-5;     // WORMHOLE3_EDGE
const float WORM_PI = 3.14159265;

struct WormImage {
    vec3  bent;    // where the light comes from (length 1): the sky is read there
    float far;     // 0..1: how much of the pixel shows the far side's sky (soft over a pixel at the edge)
    vec3  glow;    // the glow round the edge (HDR), added over both skies
};

float worm_entry(int i) { return worm_bend[i >> 2][i & 3]; }

// The bending of a ray 't' radians from the wormhole's direction
// (wormhole3_table_bend, step for step): its place in the table from the
// table's spacing, then a straight line between the two entries round it.
float worm_bend_at(float t)
{
    float e = worm.w;
    float q;
    int first;
    if (t < e) {    // inside: t = e (1 - EDGE^q)
        q = log(max(1.0 - t / e, WORM_EDGE)) / log(WORM_EDGE);
        first = 0;
    } else {        // outside: t = e + d ((1 + span / d)^q - 1)
        float d = WORM_EDGE * e, span = WORM_PI - e;
        q = log(1.0 + max(t - e, 0.0) / d) / log(1.0 + span / d);
        first = WORM_HALF;
    }
    float at = clamp(q, 0.0, 1.0) * float(WORM_HALF - 1);
    int i = min(int(at), WORM_HALF - 2);
    float k = at - float(i);
    return mix(worm_entry(first + i), worm_entry(first + i + 1), k);
}

// What the wormhole does to the sky seen along 'dir' (length 1); 'pix':
// the angle one pixel covers there (taken by the caller with fwidth).
WormImage worm_image(vec3 dir, float pix)
{
    WormImage im;
    im.bent = dir;
    im.far = 0.0;
    im.glow = vec3(0.0);
    if (worm.w <= 0.0) return im;

    vec3 toward = worm.xyz;
    float e = worm.w;
    float cos_t = dot(dir, toward);
    vec3 side = dir - toward * cos_t;
    float sin_t = length(side);
    float t = atan(sin_t, cos_t);
    // The ray's plane: e1 from the wormhole to the eye, e2 across, towards
    // 'dir' (any square way at dead centre, where the bending is 0).
    vec3 across = sin_t > 1e-6 ? side / sin_t : normalize(cross(toward, abs(toward.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
    // It leaves at 'heading' round the plane from e1: pi - t unbent (on
    // along 'dir'), more by the bending (towards the throat).
    float heading = WORM_PI - t + worm_bend_at(t);
    im.bent = normalize(cos(heading) * -toward + sin(heading) * across);
    im.far = 1.0 - smoothstep(e - pix, e + pix, t);
    // The glow: brightest at the edge, falling to a third 'width' away on
    // either side (ln 3 = 1.0986), less inside, where the far sky shows.
    float off = abs(t - e) / max(worm_glow.a, 1e-5);
    im.glow = worm_glow.rgb * exp(-1.0986 * off) * mix(0.5, 1.0, smoothstep(e - worm_glow.a, e, t));
    return im;
}
