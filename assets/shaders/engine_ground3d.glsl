// assets/shaders/engine_ground3d.glsl: close-up detail on natural ground (render3d/depth3d_ground.h)
// Included by engine_depth3d.frag, which calls ground_detail for a face whose
// vertices name a KIND of ground: their see-through holds minus the kind
// (SAND 1, SOIL 2, GRASS 3, FOREST 4, ROCK 5, SNOW 6; a value between two
// whole kinds is a blend of them, interpolated across the triangle).
// Everything is made here, per pixel, with no picture:
//   - THE GROUND'S FRAME: the point is taken into the frame the ground was
//     placed in (a planet's, depth3_ground_place) and measured from a PATTERN
//     ORIGIN near the eye ('q', small floats: precise). Every pattern repeats
//     over GROUND_CELL metres (the noise's lattice is wrapped), and the origin
//     is a multiple of it, so the origin's jumps as the eye travels move
//     nothing; the strata and the ripples are given their phase at the origin.
//   - FIVE OCTAVES of 3D value noise, 32 m down to 57 cm (each 2.75 times finer), each with its
//     gradient (worked out with the value: no extra samples), and a SPECKLE
//     of single cells a centimetre or three across (grains, blades, crumbs:
//     crisp, not blended), each cell leaning its own way. Read at the
//     point itself, in 3D: nothing is projected, so a cliff's pattern is as
//     sharp as a meadow's (what triplanar mapping is for, with pictures).
//     Each octave is faded by how many pixels its wavelength covers
//     (ground_fade, depth3_ground_fade on the CPU), so nothing finer than the
//     pixels shows and far ground never shimmers; the finest are skipped
//     where they would add nothing.
//   - PER KIND: how much the coarse and the fine octaves shade it and tilt
//     its normal, and the hue its coarse noise drifts towards; SOIL is
//     FIELDS (cells of GROUND_FIELD metres, each its own crop, furrows across
//     it, a hedge at its edges), SAND has ripples, ROCK strata and cracks.
//   - ROCK on any face steeper than the look's rock_start, in its colour.
// The relief tilts the normal by the gradient of the same sums (bump
// mapping with no picture), in the ground's frame, then back into the world.

// Natural ground's look and frame (Depth3GroundUniforms in render3d/depth3d_ground.c):
// the fragment shader's fourth block (after Scene, Surfaces and Sea).
layout(set = 3, binding = 3) uniform Ground {
    vec4 ground_x;        // xyz: the ground frame's x axis in the world, w: the detail's strength (0: none)
    vec4 ground_y;        // xyz: its y axis, w: the relief's strength (bump)
    vec4 ground_z;        // xyz: its z axis, w: metres beyond which there is none (reach)
    vec4 ground_offset;   // xyz: the eye in the frame less the pattern origin, w: 1 on a planet (up from its centre), 0 flat (+y)
    vec4 ground_origin;   // xyz: the pattern origin in the frame (for the way up)
    vec4 ground_rock;     // rgb: bare rock's colour, w: the cosine of the slope where rock starts
    vec4 ground_phase;    // x: the cosine of the slope where it is all rock, y: the strata's phase, z: the ripples'
};

const float GROUND_CELL = 4096.0;        // DEPTH3_GROUND_CELL: every pattern repeats over it
const float GROUND_FADE_LOW = 2.0;       // pixels a wavelength: none below (depth3d_ground.c's FADE_LOW) ...
const float GROUND_FADE_HIGH = 6.0;      // ... all of it from here
const int   GROUND_OCTAVES = 5;          // 32 m, 11.7 m ... 57 cm (finer: the speckle)
const float GROUND_FIRST = 128.0;        // the first octave's lattice cells across GROUND_CELL (32 m cells) ...
const float GROUND_STEP = 2.75;          // ... and each next octave's (rounded to whole cells: so it still repeats)
const float GROUND_FIELD = 128.0;        // a field's cell, metres (divides GROUND_CELL)
const vec3  GROUND_STRATA = vec3(0.09, 0.42, 0.15);   // cycles a metre (depth3d_ground.c's STRATA)
const vec3  GROUND_RIPPLE = vec3(2.1, 0.4, 1.7);      // (depth3d_ground.c's RIPPLE)

// depth3_ground_fade: how much of a pattern 'wavelength' metres long shows
// where a pixel covers 'footprint' metres.
float ground_fade(float wavelength, float footprint)
{
    return smoothstep(GROUND_FADE_LOW, GROUND_FADE_HIGH, wavelength / max(footprint, 1e-6));
}

// A whole-numbered cell 'c' (already wrapped) to a number 0..1: Dave
// Hoskins's "hash without sine" (a few multiply-adds, no integer work and
// no sine, which differs between GPUs); 'seed' shifts it to another field.
float ground_hash(vec3 c, float seed)
{
    vec3 p = fract((c + seed) * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

// Two whole numbers to two numbers 0..1 each (Hoskins's one-number hash,
// two at a time): one axis of a lattice cell's two faces.
vec2 ground_hash2(vec2 c)
{
    vec2 p = fract(c * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return fract(p);
}

// A cell's corner from its three axes' hashes (each 0..1): mixed so that no
// row or column repeats another (products, not only sums, of the three).
// Four multiply-adds: the noise's eight corners are most of its cost.
float ground_mix(float x, float y, float z)
{
    return fract((x + y * 1.618 + 0.17) * (z * 7.13 + 3.31) + x * y * 5.37);
}

// VALUE NOISE at 'x' (in cells), -1..1, its lattice wrapped every 'wrap'
// cells (so it repeats); 'seed' picks the field. Its gradient (per cell)
// into 'grad': the smoothstep's slope times each corner's share (the usual
// expansion a + k1 u.x + ... + k7 u.x u.y u.z, and its derivatives). Each
// axis of the cell is hashed once for both its faces, and a corner mixes
// the three: about half the work of hashing each corner whole.
float ground_noise(vec3 x, float wrap, float seed, out vec3 grad)
{
    vec3 i = floor(x), f = x - i;
    vec3 u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f);
    vec3 c0 = mod(i, wrap);
    vec3 c1 = mix(c0 + 1.0, vec3(0.0), greaterThanEqual(c0 + 1.0, vec3(wrap)));   // the next cell, wrapped: no second division
    vec2 hx = ground_hash2(vec2(c0.x, c1.x) + seed), hy = ground_hash2(vec2(c0.y, c1.y) + seed * 1.7 + 0.31);
    vec2 hz = ground_hash2(vec2(c0.z, c1.z) + seed * 2.3 + 0.67);
    float a = ground_mix(hx.x, hy.x, hz.x), b = ground_mix(hx.y, hy.x, hz.x);
    float c = ground_mix(hx.x, hy.y, hz.x), d = ground_mix(hx.y, hy.y, hz.x);
    float e = ground_mix(hx.x, hy.x, hz.y), g = ground_mix(hx.y, hy.x, hz.y);
    float h = ground_mix(hx.x, hy.y, hz.y), k = ground_mix(hx.y, hy.y, hz.y);
    float k1 = b - a, k2 = c - a, k3 = e - a, k4 = a - b - c + d, k5 = a - c - e + h, k6 = a - b - e + g;
    float k7 = -a + b + c - d + e - g - h + k;
    grad = 2.0 * du * vec3(k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z,
                           k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
                           k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y);
    return 2.0 * (a + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z) - 1.0;
}

// One whole-numbered cell's hash, 0..1, wrapped every 'wrap' cells.
float ground_cell_hash(vec3 cell, float wrap, float seed)
{
    return ground_hash(mod(cell, wrap), seed);
}

// Each kind's numbers, SAND .. SNOW (index 0 .. 5): how much the coarse and
// the fine octaves shade it, how much they tilt it (a slope per octave); its
// SPECKLE (the grain, blades or crumbs a few centimetres across: their size
// and contrast); its own two colours (the coarse noise drifts between them)
// and how far the vertex's colour is taken towards them. Art direction, so
// they are here.
const vec4 GROUND_KIND[6] = vec4[6](   // x: coarse shade, y: fine shade, z: coarse tilt, w: fine tilt
    vec4(0.03, 0.06, 0.03, 0.03),   // sand
    vec4(0.10, 0.14, 0.06, 0.08),   // soil (fields)
    vec4(0.16, 0.16, 0.04, 0.10),   // grass
    vec4(0.20, 0.22, 0.08, 0.12),   // forest floor
    vec4(0.16, 0.18, 0.12, 0.10),   // rock
    vec4(0.03, 0.02, 0.025, 0.01)); // snow
const vec3 GROUND_SPECKLE[6] = vec3[6](   // x: its cells' size (metres), y: its contrast, z: its tilt
    vec3(0.008, 0.22, 0.0), vec3(0.02, 0.25, 0.2), vec3(0.015, 0.45, 0.6),
    vec3(0.03, 0.45, 0.5), vec3(0.01, 0.18, 0.08), vec3(0.01, 0.06, 0.1));
const vec3 GROUND_COLOUR_A[6] = vec3[6](
    vec3(0.74, 0.66, 0.48), vec3(0.36, 0.27, 0.18), vec3(0.17, 0.33, 0.09),
    vec3(0.10, 0.16, 0.06), vec3(0.42, 0.40, 0.37), vec3(0.94, 0.95, 0.98));
const vec3 GROUND_COLOUR_B[6] = vec3[6](   // sand: damper, soil: drier, grass: dry, forest: leaf litter, rock: lichen, snow: blue hollows
    vec3(0.60, 0.53, 0.38), vec3(0.45, 0.36, 0.25), vec3(0.42, 0.42, 0.17),
    vec3(0.30, 0.20, 0.10), vec3(0.37, 0.38, 0.31), vec3(0.84, 0.88, 0.95));
const float GROUND_OWN[6] = float[6](0.3, 0.0, 0.45, 0.7, 0.45, 0.15);   // how far towards its own colours
// A field's crop, by its cell's hash: ploughed soil, ripe grain, a green crop, a pasture (its own colour).
const vec4 GROUND_CROP[4] = vec4[4](vec4(0.34, 0.25, 0.17, 1.0), vec4(0.70, 0.60, 0.30, 1.0), vec4(0.28, 0.44, 0.15, 1.0),
                                    vec4(0.0));   // w: how much of the crop's colour

// FIELDS (SOIL): the ground's own colour 'base' at 'q' with the crop its cell
// grows over it, its furrows and the hedge round it (the caller shades the
// result as it shades every kind); their tilt into 'grad'.
// 'up' picks the two axes the fields are laid out along (the frame's two
// most level ones).
vec3 ground_fields(vec3 base, vec3 q, vec3 up, float footprint, inout vec3 grad)
{
    vec3 a = abs(up);
    vec3 keep = a.x >= a.y && a.x >= a.z ? vec3(0, 1, 1) : a.y >= a.z ? vec3(1, 0, 1) : vec3(1, 1, 0);
    vec3 cell = floor(q / GROUND_FIELD) * keep;
    float wrap = GROUND_CELL / GROUND_FIELD;
    float crop_hash = ground_cell_hash(cell, wrap, 1.01);   // one hash; the furrows' way from its digits
    vec4 crop = GROUND_CROP[min(int(crop_hash * 4.0), 3)];
    // The furrows: across the cell along a direction its hash chooses, kept on the ground.
    vec3 way = fract(crop_hash * vec3(13.71, 29.37, 47.93)) - 0.5;
    way = normalize(way - up * dot(way, up) + up * 1e-4);
    vec3 inside = q - floor(q / GROUND_FIELD) * GROUND_FIELD;   // the point within its cell: the same at every origin
    float furrow = 0.8;   // metres between furrows
    float s = dot(inside, way) * (6.2831853 / furrow);
    float rows = ground_fade(furrow, footprint) * (crop_hash < 0.75 ? 1.0 : 0.0);   // no furrows in a pasture
    grad += way * (cos(s) * 0.12 * rows);
    vec3 colour = mix(base, crop.rgb, crop.w) * (1.0 + 0.16 * sin(s) * rows);
    // The hedge: a dark green band along the cell's edges, where it shows.
    vec3 edge = min(inside, GROUND_FIELD - inside) + (1.0 - keep) * GROUND_FIELD;
    float hedge = (1.0 - smoothstep(0.8, 1.8, min(edge.x, min(edge.y, edge.z)))) * ground_fade(3.0, footprint);
    return mix(colour, vec3(0.10, 0.17, 0.06), hedge * 0.85);
}

// SPECKLE: a value -0.5..0.5 for each cube of 'size' metres round 'q' (no
// blending between them: crisp grains, blades and crumbs), faded where a
// cube spans under a few pixels; the hash's slope across the cube into
// 'tilt' (a random lean of each grain).
float ground_speckle(vec3 q, float size, float footprint, out vec3 tilt)
{
    float shown = ground_fade(size * 2.0, footprint);
    tilt = vec3(0.0);
    if (shown <= 0.0) return 0.0;
    vec3 cell = floor(q / size);
    float wrap = GROUND_CELL / size;
    float h = ground_cell_hash(cell, wrap, 5.05);
    tilt = (fract(h * vec3(17.31, 31.73, 53.19)) - 0.5) * shown;   // its lean from the hash's other digits
    return (h - 0.5) * shown;
}

// THE GROUND'S DETAIL over 'albedo' for a face of kind value 'g' (minus its
// see-through), at world point 'world' 'dist' from the eye; 'dwx', 'dwy' the
// world point's steps to the next pixel (taken by the caller, outside any
// branch). Tilts the world normal 'n' by the relief; returns the colour.
vec3 ground_detail(vec3 albedo, float g, inout vec3 n, vec3 world, vec3 dwx, vec3 dwy, float dist)
{
    float strength = ground_x.w, bump = ground_y.w, reach = ground_z.w;
    if (strength <= 0.0 || dist >= reach) return albedo;
    float near = 1.0 - smoothstep(reach * 0.6, reach, dist);
    // Metres one pixel covers: the square root of its area on the ground (the frame turns, never
    // stretches). On purpose not the longer side: at a grazing angle that would blur the ground at
    // your feet into streaks; the area lets a pattern show a little longer along the view.
    float footprint = sqrt(length(cross(dwx, dwy)));
    // Into the ground's frame, from the pattern origin.
    vec3 v = world - eye_time.xyz;
    vec3 q = vec3(dot(ground_x.xyz, v), dot(ground_y.xyz, v), dot(ground_z.xyz, v)) + ground_offset.xyz;
    vec3 nq = vec3(dot(ground_x.xyz, n), dot(ground_y.xyz, n), dot(ground_z.xyz, n));
    vec3 up = ground_offset.w > 0.5 ? normalize(ground_origin.xyz + q) : vec3(0.0, 1.0, 0.0);

    // Each kind's share: a value between two whole kinds blends them; below 1, the detail fades in.
    float k = clamp(g, 0.0, 6.0);
    float present = min(k, 1.0) * near;
    float w[6];
    for (int i = 0; i < 6; i++) w[i] = max(1.0 - abs(max(k, 1.0) - float(i + 1)), 0.0);
    // Bare rock on steep faces, whatever the kind.
    float steep = 1.0 - smoothstep(ground_phase.x, ground_rock.w, dot(nq, up));
    for (int i = 0; i < 6; i++) w[i] *= 1.0 - steep;
    w[4] += steep;
    vec4 mixk = vec4(0.0);
    vec3 speckle = vec3(0.0), colour_a = vec3(0.0), colour_b = vec3(0.0);
    float own = 0.0;
    for (int i = 0; i < 6; i++) {
        mixk += GROUND_KIND[i] * w[i];
        speckle += GROUND_SPECKLE[i] * w[i];
        colour_a += GROUND_COLOUR_A[i] * w[i];
        colour_b += GROUND_COLOUR_B[i] * w[i];
        own += GROUND_OWN[i] * w[i];
    }

    // The octaves: shade (coarse and fine sums) and the gradient of the relief.
    float coarse = 0.0, fine = 0.0, drift = 0.0, crack = 0.0;
    vec3 grad = vec3(0.0);
    float cells = GROUND_FIRST;   // the octave's lattice cells across GROUND_CELL: a whole number, so it repeats
    for (int o = 0; o < GROUND_OCTAVES; o++) {
        float wavelength = GROUND_CELL / cells;
        float fade = ground_fade(wavelength, footprint);
        if (fade <= 0.0) break;   // the rest are finer still
        vec3 gn;
        float value = ground_noise(q * (cells / GROUND_CELL), cells, float(o) * 0.37, gn);
        bool is_coarse = wavelength >= 2.0;
        if (is_coarse) coarse += value * fade * 0.35; else fine += value * fade * 0.4;
        if (o == 1) drift = value * fade;
        if (o >= 3 && w[4] > 0.0) crack = max(crack, pow(1.0 - abs(value), 10.0) * fade);
        // A slope of 'tilt' per octave: the gradient per metre is the cell's over the wavelength, times its height (tilt x wavelength).
        grad += gn * fade * (is_coarse ? mixk.z : mixk.w);
        cells = floor(cells * GROUND_STEP + 0.5);
    }
    vec3 lean;
    float grain = ground_speckle(q, max(speckle.x, 0.004), footprint, lean);
    grad += lean * speckle.z;

    // The colour: the vertex's, taken towards the kinds' own (drifting between their two), then shaded.
    vec3 base = mix(albedo, mix(colour_a, colour_b, clamp(drift * 0.6 + 0.5, 0.0, 1.0)), own);
    if (w[1] > 0.0) base = mix(base, ground_fields(base, q, up, footprint, grad), w[1]);   // SOIL: fields
    vec3 colour = base * (1.0 + coarse * mixk.x + fine * mixk.y + grain * speckle.y);
    if (w[0] > 0.0) {   // SAND: ripples
        float s = (dot(q, GROUND_RIPPLE) + ground_phase.z + coarse * 0.6) * 6.2831853;
        float shown = ground_fade(1.0 / length(GROUND_RIPPLE), footprint) * w[0];
        colour *= 1.0 + 0.06 * sin(s) * shown;
        grad += GROUND_RIPPLE * (cos(s) * 0.02 * shown);
    }
    if (w[4] > 0.0) {   // ROCK: strata and cracks, and the look's colour on steep faces
        float s = (dot(q, GROUND_STRATA) + ground_phase.y + coarse * 0.35) * 6.2831853;
        float shown = ground_fade(1.0 / length(GROUND_STRATA), footprint) * w[4];
        colour *= 1.0 + (0.10 * sin(s) + 0.05 * sin(s * 4.0)) * shown;
        colour *= 1.0 - 0.45 * crack * w[4];
        colour = mix(colour, ground_rock.rgb * (colour / max(base, vec3(0.02))), steep);
    }

    // The relief: only the gradient along the surface tilts it.
    grad *= bump * present;
    vec3 tilted = normalize(nq - (grad - nq * dot(grad, nq)));
    n = normalize(ground_x.xyz * tilted.x + ground_y.xyz * tilted.y + ground_z.xyz * tilted.z);
    return max(albedo + (colour - albedo) * (strength * present), vec3(0.0));
}
