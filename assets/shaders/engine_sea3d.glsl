// assets/shaders/engine_sea3d.glsl: a planet's sea in the lit pass's pixel shader (render3d/depth3d_sea.h)
// Included by engine_depth3d.frag after engine_lit3d.glsl (it reads the
// block Scene, the shadow map, the noise and a planet's air from there). The
// block Sea (all zero: no sea) is filled by depth3_sea_draw
// (render3d/depth3d_sea.c), whose pure functions do this arithmetic on the
// CPU: change the two together.
//
// Every lit pixel BELOW THE SEA LEVEL (a seabed's faces) is shaded as seen
// through the water over it: the seabed dimmed along the light's way down
// and back up, the water's own colour (turquoise in the shallows, deep blue
// by its depth) in its place, foam in the last few decimetres of depth
// along the coast. Just ABOVE the sea, the sand is wet (darker): the two
// meet without a seam. Where the near water mesh (render3d/depth3d_water.h,
// drawn surface only) does not reach, the SURFACE is added here too: the
// sky's reflection (the Fresnel share), the sun's glint, both on the
// waves' normals per pixel (each wave fading out below eight pixels; the
// slope the lost waves had widens the glint, as a real sea's seen from far).
//
// RAISED WATER (a lake): a face's vertices may carry a water level above the
// sea's (Depth3Vertex.water, interpolated: v_material.w), and every point
// below THAT level is under water the same way. The near mesh lies at the
// sea's level only, so over raised water the surface is always drawn here,
// and its waves and foam are placed where the eye's line of sight meets the
// water's surface, not on the bed seen through it. Raised water is calm: its
// waves keep sea_hand.w of their slope, and it has no surf and no crest foam;
// its colours and clarity are its own (sea_lake_*: fresh water).

layout(set = 3, binding = 2) uniform Sea {
    vec4 sea_foot;       // xyz: the sea level under the eye, w: the radius (0: no sea)
    vec4 sea_up;         // xyz: up there (length 1), w: the waves
    vec4 sea_origin;     // xy: the waves' origin (world x, z), z: seconds (wrapped), w: storm 0..1
    vec4 sea_wave_a[8];  // the water's waves (engine_water3d.glsl): xy their way, z k, w the phase now
    vec4 sea_wave_b[8];  // x amplitude, y sideways, z length
    vec4 sea_shallow;    // rgb: the water's colour where shallow, a: metres over which it turns deep
    vec4 sea_deep;       // rgb: where deep, a: clarity (metres the seabed is seen)
    vec4 sea_foam;       // rgb: foam, a: the shore foam's depth (metres)
    vec4 sea_sky_h;      // rgb: the sky's horizon by day (seen from high), a: the wet sand's height (metres)
    vec4 sea_sky_z;      // rgb: its zenith, a: the slope variance of ripples too small for any wave
    vec4 sea_hand;       // x, y: metres from the eye where the near mesh fades out (0, 0: no mesh), z: gloss,
                         // w: raised water's share of the waves' slope (depth3_sea_raised)
    vec4 sea_lake_shallow; // raised water's: rgb where shallow, a: metres over which it turns deep
    vec4 sea_lake_deep;    // rgb where deep, a: clarity (metres the bed is seen)
};

const float SEA_COVER       = 0.05;   // depth3d_sea.c's COVER: metres of water over which the sea's look comes in
const float SEA_PIXEL_WHOLE = 8.0;    // PIXEL_WHOLE: a wave is whole while this many pixels long ...
const float SEA_PIXEL_GONE  = 4.0;    // PIXEL_GONE: ... and gone at this many
const float SEA_WET_DARK    = 0.55;   // wet sand's colour, a share of the dry
const float SEA_GLINT_MAX   = 60.0;   // the glint's brightest, times the sun (HDR, for the bloom)
const float SEA_RAISED      = 0.5;    // RAISED: metres above the sea over which raised water takes the whole surface

bool sea_on() { return sea_foot.w > 0.0; }

// Metres from the sea level up to 'p' (depth3_sea_altitude): measured from
// the point under the eye, so nothing large is taken from anything large.
float sea_altitude(vec3 p)
{
    vec3 q = p - sea_foot.xyz;
    float r = sea_foot.w;
    return (dot(q, q) + 2.0 * r * dot(q, sea_up.xyz)) / (length(q + sea_up.xyz * r) + r);
}

// The waves' normal over world 'xz' (depth3_sea_normal), seen with pixels
// 'pixel' metres across, each wave's slope times 'calm'; 'lost': the slope
// squared the faded waves had; 'pinch': how squeezed a crest is (foam).
vec3 sea_wave_normal(vec2 xz, float pixel, float calm, out float lost, out float pinch)
{
    vec3 n = vec3(0.0, 1.0, 0.0);
    lost = 0.0;
    pinch = 0.0;
    int waves = int(sea_up.w);
    for (int i = 0; i < 8; i++) {
        if (i >= waves) break;
        float f = clamp((sea_wave_b[i].z / pixel - SEA_PIXEL_GONE) / (SEA_PIXEL_WHOLE - SEA_PIXEL_GONE), 0.0, 1.0);
        float k = sea_wave_a[i].z;
        float t = k * dot(sea_wave_a[i].xy, xz - sea_origin.xy) + sea_wave_a[i].w;
        float c = cos(t), s = sin(t);
        n.xz -= sea_wave_a[i].xy * (k * sea_wave_b[i].x * c * f * calm);
        float squeeze = k * sea_wave_b[i].y * s * f * calm;
        n.y -= squeeze;
        pinch += squeeze;
        float slope = k * sea_wave_b[i].x * calm;
        lost += (1.0 - f) * slope * slope;
    }
    return normalize(n);
}

// The sky the sea mirrors along 'r' (length 1) at a point whose up is 'up':
// near the ground the scene's own (its fog colour rising to its zenith); as a
// planet's shell of air takes over (from high up), the sea's colours, by day
// only where the point is.
vec3 sea_sky(vec3 r, vec3 up, float sun_up)
{
    float r_up = clamp(dot(r, up), 0.0, 1.0);
    vec3 ground = mix(fog_tint(r), sky_kind.rgb, pow(r_up, 0.55));
    float space = air_on() ? air_mix.x : 0.0;
    if (space <= 0.0) return ground;
    vec3 high = mix(sea_sky_h.rgb, sea_sky_z.rgb, sqrt(r_up)) * smoothstep(-0.12, 0.15, sun_up);
    return mix(ground, high, space);
}

// The sun's glint off a surface of normal 'n' seen along 'v' (towards the
// eye), the ripples' slopes varying by 'variance' (Beckmann's spread of the
// facets): the share of the sun's light the eye gets.
float sea_glint(vec3 n, vec3 v, float variance)
{
    vec3 h = normalize(sun_dir.xyz + v);
    float nh = max(dot(n, h), 1e-3);
    float nh2 = nh * nh;
    float spread = exp(-(1.0 - nh2) / (nh2 * variance)) / (3.14159265 * variance * nh2 * nh2);
    float fresnel = 0.02 + 0.98 * pow(1.0 - clamp(dot(h, v), 0.0, 1.0), 5.0);
    float lit = smoothstep(0.0, 0.02, dot(n, sun_dir.xyz));
    return min(spread * fresnel / (4.0 * max(dot(n, v), 0.05)), SEA_GLINT_MAX) * lit;
}

// The shore foam's pattern at the world point 'p' 'depth' metres deep:
// drifting noise broken up, surging in towards the beach.
float sea_foam_pattern(vec3 p, float depth, float t_now)
{
    vec2 drift = p.xz * 0.9 + vec2(t_now * 0.21, t_now * 0.17);
    float breakup = noise2(drift) * 0.6 + noise2(drift * 3.1) * 0.4;
    float surge = 0.5 + 0.5 * sin(depth / sea_foam.a * 6.0 - t_now * 1.6);
    return smoothstep(0.35, 0.75, breakup * 0.7 + surge * 0.5);
}

// Where the line of sight from the eye ('to_eye' from the point) meets the
// water's surface over a point 'depth' metres under it, the eye 'eye_alt'
// metres above it (depth3_sea_surface_point): the point itself when the eye
// is not above the water.
vec3 sea_surface_point(vec3 to_eye, float depth, float eye_alt)
{
    return eye_alt > 0.0 ? v_world + to_eye * (depth / (eye_alt + depth)) : v_world;
}

// A lit pixel's colour 'color' as seen with the sea: unchanged on dry land,
// wet sand just above the water, seen through the water below it ('to_eye'
// and 'dist' as engine_depth3d.frag's; 'sun_in': its shadow map's share of
// the sun, 0..1; 'pixel': metres a pixel there; 'water': the water's level
// here above the sea's, 0 the sea itself).
vec3 sea_shade(vec3 color, vec3 to_eye, float dist, float sun_in, float pixel, float water)
{
    float alt = sea_altitude(v_world) - water;
    if (alt >= sea_sky_h.a) return color;   // dry land
    float wet = 1.0 - smoothstep(0.0, sea_sky_h.a, alt);
    vec3 ground = color * mix(1.0, SEA_WET_DARK, wet);
    if (alt >= 0.0) return ground;           // the wet sand above the sea
    vec3 v = to_eye / max(dist, 1e-4);
    vec3 up = normalize(v_world - (sea_foot.xyz - sea_up.xyz * sea_foot.w));
    float depth = -alt;
    float t_now = sea_origin.z;
    vec3 top = sea_surface_point(to_eye, depth, sea_altitude(v_world + to_eye) - water);   // the surface seen here
    float raised = smoothstep(0.0, SEA_RAISED, abs(water));   // depth3_sea_raised: 0 the sea, 1 a lake
    float calm = mix(1.0, sea_hand.w, raised), surf = 1.0 - raised;
    vec4 shallow = mix(sea_shallow, sea_lake_shallow, raised);   // depth3_sea_raised: the colours by the level
    vec4 deep = mix(sea_deep, sea_lake_deep, raised);

    // The light in the water: the sky's and the sun's (through a planet's air: red when low, none by night).
    float sun_up = dot(up, sun_dir.xyz);
    float sun_seen = sun_up > 0.0 ? sun_in : 0.0;   // the shadow map's answer for the seabed, taken once
    vec3 sunlight = sun_color.rgb * air_sunlight(v_world) * smoothstep(0.0, 0.05, sun_up);
    vec3 water_light = ambient.rgb + sky_up.rgb + sunlight * max(sun_up, 0.0) * (0.35 + 0.65 * sun_seen);

    // Through the water: the seabed fades along the light's way down and back
    // up to the eye; the water's own colour (by its depth) takes its place.
    float mu = max(dot(v, up), 0.05);
    float through = exp(-depth * (1.0 + 1.0 / mu) / deep.a);
    vec3 body = mix(shallow.rgb, deep.rgb, 1.0 - exp(-depth / shallow.a));
    vec3 under = ground * through + body * water_light * (1.0 - through);

    // The shore's foam: in the last decimetres, surging in and broken up
    // (worked out only there); a pixel too big for its pattern sees half of it, evenly.
    float cover = smoothstep(0.0, SEA_COVER + pixel * 0.01, depth);
    float far = smoothstep(0.3, 3.0, pixel);
    float foam = 0.0;
    if (depth < sea_foam.a) {
        float pattern = far < 1.0 ? mix(sea_foam_pattern(top, depth, t_now), 0.5, far) : 0.5;
        foam = cover * (1.0 - smoothstep(0.0, sea_foam.a, depth)) * pattern * surf;
    }

    // The surface, where the near mesh does not draw it (sea_hand: the hand-over;
    // raised water has no mesh: depth3_sea_handover).
    float share = sea_hand.y > 0.0 ? smoothstep(sea_hand.x, sea_hand.y, dist) : 1.0;
    share = max(share, raised);
    vec3 result = under;
    if (share > 0.0) {
        float lost, pinch;
        vec3 w = sea_wave_normal(top.xz, pixel, calm, lost, pinch);
        vec3 n = normalize(up * w.y + vec3(w.x, 0.0, w.z));
        float facing = dot(n, v);
        if (facing < 0.02) n = normalize(n + v * (0.02 - facing));   // a far wave's back: tipped to the eye
        float fresnel = 0.02 + 0.98 * pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 5.0);
        vec3 r = reflect(-v, n);
        float r_up = dot(r, up);
        if (r_up < 0.0) r -= 2.0 * r_up * up;   // mirrored back above the horizon
        float variance = sea_sky_z.a + 1.0 / sea_hand.z + lost * 0.5;
        vec3 glint = sunlight * sun_seen * sea_glint(n, v, variance);
        vec3 surface = sea_sky(r, up, sun_up) * fresnel + under * (1.0 - fresnel) + glint;
        if (pinch > 0.35) {   // foam on squeezed crests (more in a storm), broken up as the shore's
            vec2 drift = top.xz * 0.9 + vec2(t_now * 0.21, t_now * 0.17);
            float breakup = noise2(drift) * 0.6 + noise2(drift * 3.1) * 0.4;
            float crest = smoothstep(0.35, 0.95, pinch) * (0.4 + 0.6 * sea_origin.w) * smoothstep(0.3, 0.7, breakup);
            foam = max(foam, crest * share * surf);
        }
        result = mix(under, surface, share * cover);
    }
    vec3 foam_lit = sea_foam.rgb * (ambient.rgb + sky_up.rgb + sunlight * max(sun_up, 0.0) * (0.4 + 0.6 * sun_seen));
    return mix(result, foam_lit, clamp(foam, 0.0, 1.0));
}
