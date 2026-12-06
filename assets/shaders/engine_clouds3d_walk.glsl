// assets/shaders/engine_clouds3d_walk.glsl: the walk along a pixel's ray through a planet's cloud deck, and its shadow
// Included at the end of engine_clouds3d.glsl (its coverage, its shape and
// its constants are used here; render3d/depth3d_clouds.h says how it is drawn).
//
// THE WALK, cheaply. The coverage is a function of the DIRECTION from the
// planet's centre alone (a cloud's height only shapes it), so along a ray
// it changes only as fast as the ray moves over the ground. Looking down
// from above, or up from below, a ray crosses the deck over a few hundred
// metres of ground: ONE look-up of the noise serves all its samples. A
// slanting ray takes up to 'looks' of them (one at each end, the rest
// evenly between), its samples reading the coverage in between from the
// two nearest. Each sample then costs a few multiplies, not the noise's
// eight hashed corners an octave, so the walk takes many (12 a sky pixel,
// 8 a face's): a still picture shows no grain and no bands. The samples
// keep to the heights where a cloud can be at the coverage found (a thin
// one's low top: the steps are not spent on empty air above it), and a
// ray whose look-ups are all clear stops at once.

// The look-ups along the stretch seg (x .. y) of the ray o + d t: the
// coverage at 'n' places (the return) in 'cs': from place.x, place.y metres
// apart along the ray (one: the middle). The places are about half a single cloud's cell apart over the
// ground, as many as 'looks' allows, the first and last at the ends; with
// 'haze', never further apart than that: a long, slanting ray (low in the
// sky) then reads the weather's share alone past the last, the haze that far clouds blend into. The weather's share is
// looked up at the two ends ('k'), the clouds' own noise at each place,
// with the octaves its distance shows.
int clouds_looks(vec3 o, vec3 d, vec2 seg, int looks, bool haze, float most_octaves,
                 out float cs[CLOUDS_LOOKS_MOST], out vec2 k, out vec3 place)
{
    float len = seg.y - seg.x;
    vec3 p0 = o + d * seg.x, p1 = o + d * seg.y;
    float arc = length(p1 / length(p1) - p0 / length(p0)) * clouds_shape.y;   // metres over the ground (a chord: near enough)
    float near_oct = min(clouds_octaves(max(seg.x, 1.0)), most_octaves);
    // Half a single cloud's cell (or of the finest weather's, far away).
    float spacing = 0.5 * clouds_cell(min(near_oct, float(WEATHER_OCTAVES) + 1.0));
    int n = arc < 0.5 * spacing ? 1 : min(looks, int(arc / spacing) + 2);
    // (With 'haze' the looks keep their spacing however many there are, so
    // neighbouring pixels' looks lie at neighbouring places: no seam where
    // one more look is taken.)
    float step = n == 1 ? len : (haze ? spacing * len / arc : len / float(n - 1));
    // From one look to two the looks part smoothly from the middle (no seam
    // round the point straight below, where one look becomes two).
    float part = clamp(2.0 * arc / spacing - 1.0, 0.0, 1.0);
    float first = n == 1 ? seg.x + 0.5 * len : mix(seg.x + 0.5 * len, seg.x, part);
    step *= n == 1 ? 1.0 : max(part, 1e-3);
    place = vec3(first, step, n == 1 ? 0.0 : part);   // z: how far the looks have parted (0: all at one place still)
    // Looks far apart (a long, slanting ray) take no cell finer than their
    // spacing (with 'haze', twice that; without, a single cloud's first
    // octave always): a cloud between two of them is then about as large as
    // the gap, and blurs from one to the next instead of showing once at each.
    float apart = min(arc, spacing);   // metres over the ground between two looks, about (growing smoothly from 0)
    most_octaves = min(most_octaves, haze ? clouds_octaves_for(2.0 * apart) : max(clouds_octaves_for(apart), float(WEATHER_OCTAVES) + 1.0));
    // (A face's ray crosses the deck over a few cells of a single cloud at
    // most: the weather is the same all along it, one look at its middle.)
    bool ends = haze && n > 1;
    k.x = clouds_share(clouds_planet_dir(ends ? p0 : o + d * (seg.x + 0.5 * len)), near_oct);
    k.y = ends ? clouds_share(clouds_planet_dir(p1), min(clouds_octaves(seg.y), most_octaves)) : k.x;
    // With 'haze', a ray whose looks cover little of it (low in the sky, far
    // through the deck) is the haze alone: single clouds would show there
    // only as the bands of a few looks, and are too far to see one by one.
    float single = haze && n > 1 ? clamp((float(looks - 1) * spacing / arc - 0.25) / 0.35, 0.0, 1.0) : 1.0;
    for (int i = 0; i < CLOUDS_LOOKS_MOST; i++) {
        cs[i] = 0.0;
        if (i >= n) continue;
        float t = first + float(i) * step;
        vec3 p = o + d * t;
        // (A look past the first takes one octave less: it shows the cloud's
        // far side, seen through the near one. The octave goes as the looks
        // PART ('part'): where a ray's second look begins, a fixed angle from
        // straight down, it stands at the first one's place and every sample
        // past it reads the second, so a whole octave less there drew a ring
        // round the picture's middle, seen looking down through the deck. And
        // never the LAST octave of single clouds: with none a look is the
        // weather's share itself, an even veil.)
        float oct = min(clouds_octaves(t), most_octaves);
        if (i > 0) oct = max(oct - part, min(oct, float(WEATHER_OCTAVES) + 1.0));
        float ki = mix(k.x, k.y, clamp((t - seg.x) / len, 0.0, 1.0));
        cs[i] = single > 0.0 ? clouds_detail(clouds_planet_dir(p), ki, oct - float(WEATHER_OCTAVES)) : 0.0;
        if (single < 1.0) cs[i] = mix(sqrt(ki), cs[i], single);
    }
    return n;
}

// The coverage a little way towards the sun from p (from the centre), along
// the ground (CLOUDS_PROBE of a cell), where the weather's share is k: the
// clouds' own noise alone, as many octaves as 'octaves' gives them. 0 with
// none (too far for single clouds), or with the sun straight overhead.
float clouds_side(vec3 p, float k, float octaves)
{
    float puffs = octaves - float(WEATHER_OCTAVES);
    if (puffs <= 0.0) return 0.0;
    vec3 up = normalize(p);
    vec3 flat_sun = sun_dir.xyz - up * dot(sun_dir.xyz, up);
    float lean = length(flat_sun);
    if (lean < 1e-3) return 0.0;
    vec3 q = p + flat_sun / lean * (CLOUDS_PROBE * clouds_axis_x.w);
    return clouds_detail(clouds_planet_dir(q), k, puffs) * min(puffs, 1.0);
}

// THE WALK through the deck from the eye along d (length 1), out to t_end,
// in 'steps' samples each 'jitter' (0..1) through its step, with up to
// 'looks' look-ups of 'most_octaves' of noise at most: rgb the clouds'
// light (each sample's already weighed by how much it hides), a how much
// of what lies beyond they hide (0..1).
vec4 clouds_march(vec3 d, float t_end, int steps, int looks, bool haze, float jitter, float most_octaves)
{
    if (!clouds_on() || clouds_shape.x <= 0.0) return vec4(0.0);
    vec3 o = eye_time.xyz - air_centre.xyz;
    vec2 seg = clouds_segment(o, d, t_end, clouds_shape.z);
    if (seg.x >= seg.y) return vec4(0.0);   // the ray never crosses the deck: nothing to walk
    float cs[CLOUDS_LOOKS_MOST];
    vec2 k;
    vec3 place;
    int n = clouds_looks(o, d, seg, looks, haze, most_octaves, cs, k, place);
    float len = seg.y - seg.x, step = place.y;
    float reach = haze && n > 1 ? place.x + float(n - 1) * step : seg.y;   // the last look's place, with haze
    // Past it, the haze of many clouds: as dense as they are on average (the
    // square root: a cloud's density goes as its coverage squared).
    float most = reach < seg.y ? sqrt(max(k.x, k.y)) : 0.0;
    for (int i = 0; i < CLOUDS_LOOKS_MOST; i++) most = max(most, cs[i]);
    if (most <= 0.0) return vec4(0.0);      // clear all along: no step taken
    float c_sun = clouds_side(o + d * (seg.x + 0.5 * len), 0.5 * (k.x + k.y),
                              min(min(clouds_octaves(seg.x), most_octaves), float(WEATHER_OCTAVES) + CLOUDS_SIDE_OCTAVES));
    float depth = clouds_shape.z - clouds_shape.y;
    // The samples keep below the highest top a cloud of this coverage has.
    vec2 walk = clouds_segment(o, d, t_end, clouds_shape.y + depth * (LOW_TOP + (1.0 - LOW_TOP) * most));
    walk = vec2(max(walk.x, seg.x), min(walk.y, seg.y));
    if (walk.x >= walk.y) return vec4(0.0);
    // The sunlight through the air to the walk's two ends (one for a short
    // walk), read between: it changes slowly, but its cost is the air's.
    vec3 w0 = o + d * walk.x, w1 = o + d * walk.y;
    vec3 sun0 = clouds_light.rgb * air_sun_through(length(w0), dot(w0, sun_dir.xyz) / length(w0));
    vec3 sun1 = haze ? clouds_light.rgb * air_sun_through(length(w1), dot(w1, sun_dir.xyz) / length(w1)) : sun0;
    float ds = (walk.y - walk.x) / float(steps);
    vec3 sun = sun_dir.xyz;
    float phase = 0.8 + 1.4 * pow(max(dot(d, sun), 0.0), 12.0);   // a silver edge looking towards the sun
    vec3 light = vec3(0.0);
    float through = 1.0;
    for (int i = 0; i < steps; i++) {
        float t = walk.x + (float(i) + jitter) * ds;
        // The coverage here: read between the two nearest looks.
        float f = n == 1 ? 0.0 : clamp((t - place.x) / step, 0.0, float(n - 1));
        int a0 = min(int(f), max(n - 2, 0));
        float u = f - float(a0);
        int a1 = min(a0 + 1, n - 1);
        float c = mix(cs[a0], cs[a1], u);
        // (The haze comes in as the looks part: where a ray's second look
        // begins they stand at one place, and haze past it at once was a pale
        // ring round the picture's middle, seen looking down from inside the deck.)
        if (t > reach) c = mix(cs[n - 1], sqrt(mix(k.x, k.y, (t - seg.x) / len)), min((t - reach) / step, 1.0) * place.z);
        if (c <= 0.0) continue;
        vec3 p = o + d * t;
        float r = length(p);
        float h = clamp((r - clouds_shape.y) / depth, 0.0, 1.0);
        float dens = clouds_density(c, h) * clouds_shape.w;
        if (dens <= 0.0) continue;
        float mu = dot(p, sun) / r;
        // The cloud between this point and the sun dims its light, worked out
        // from c (no second look-up): with the sun high, the cloud ABOVE it
        // (thick clouds have dark bases); with the sun low, near or under the
        // deck's level, the light comes in from the side and from below, and
        // the cloud BELOW it counts (the bases glow at sunset).
        float low_sun = smoothstep(0.15, -0.02, mu);
        float above = max(mix(LOW_TOP + (1.0 - LOW_TOP) * c - h, h, low_sun), 0.0) * depth * c * c;
        // (A share of it as if the cloud were ten times thinner: the light
        // scattered more than once inside, which keeps thick bases grey, not
        // black, and the tops white a long way down.)
        // The cloud's side towards the sun (the second look): a dome is lit on
        // the side that faces the sun and shaded on the far one.
        float side = max(c_sun - 0.5 * c, 0.0) * c_sun * CLOUDS_PROBE * clouds_axis_x.w * (1.0 - low_sun);
        float od = clouds_shape.w * (CLOUDS_SUN_DIM * above / max(mu, 0.2) + CLOUDS_SIDE * side);
        float shade = exp(-od) * (1.0 - CLOUDS_MULTI) + exp(-od * 0.1) * CLOUDS_MULTI;
        vec3 sunlit = mix(sun0, sun1, float(i) / float(steps)) * (shade * phase);
        vec3 skylit = clouds_light.rgb * (CLOUDS_SKY_TINT * smoothstep(-0.2, 0.3, mu) * (0.4 + 0.6 * h) + CLOUDS_NIGHT);
        float a = 1.0 - exp(-dens * ds);
        light += (through * a * CLOUDS_ALBEDO) * (sunlit + skylit);
        through *= 1.0 - a;
        if (through < 0.01) break;
    }
    // Far clouds seen from the ground fade into its haze (the shell's air,
    // higher up, is drawn over them by the sky's own walk).
    float fade = mix(exp(-max(seg.x - CLOUDS_CLEAR_REACH, 0.0) / CLOUDS_HAZE), 1.0, air_mix.x);
    return vec4(light, 1.0 - through) * fade;
}

// A face's colour with the clouds between the eye and it, 'dist' away.
vec3 clouds_over_face(vec3 color, float dist)
{
    if (!clouds_on() || clouds_shape.x <= 0.0) return color;
    vec3 d = (v_world - eye_time.xyz) / max(dist, 1e-4);
    // Inside the deck its fog is walked with coarse noise (a fog needs no fine detail).
    float r = length(eye_time.xyz - air_centre.xyz);
    bool inside = r > clouds_shape.y && r < clouds_shape.z;
    vec4 cl = clouds_march(d, dist, inside ? CLOUDS_INSIDE_STEPS : CLOUDS_FACE_STEPS, CLOUDS_FACE_LOOKS, inside,
                           clouds_jitter(gl_FragCoord.xy), inside ? CLOUDS_FOG_OCTAVES : CLOUDS_FACE_OCTAVES);
    return color * (1.0 - cl.a) + cl.rgb;
}

// How much of the sun the clouds let reach 'world' (1: all .. 1 - the
// shadow's strength): the coverage where the ray towards the sun leaves the
// sphere through the deck's middle, with SHADOW_OCTAVES at most (a soft
// shadow needs no finest noise). depth3_clouds_sun.
float clouds_shadow(vec3 world)
{
    if (!clouds_on() || clouds_shape.x <= 0.0) return 1.0;
    vec3 o = world - air_centre.xyz;
    float mid = 0.5 * (clouds_shape.y + clouds_shape.z);
    if (length(o) >= mid) return 1.0;
    vec2 hit = air_sphere(o, sun_dir.xyz, mid);
    vec3 p = o + sun_dir.xyz * hit.y;
    float c = clouds_cover(clouds_planet_dir(p), min(clouds_octaves(distance(world, eye_time.xyz)), SHADOW_OCTAVES));
    return 1.0 - clouds_light.w * smoothstep(0.0, SHADOW_FULL, c);
}
