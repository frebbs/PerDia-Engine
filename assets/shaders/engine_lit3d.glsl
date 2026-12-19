// assets/shaders/engine_lit3d.glsl: the lit pass's light and air, shared by its fragment shaders
// Included by engine_depth3d.frag (every face, mesh copy and the ground) and
// engine_depth3d_model.frag (textured models, render3d/depth3d_model.h), so
// both are lit, shadowed and fogged by the same lines: the shadow map, the
// lights' lists, the block 'Scene' (Depth3FragmentUniforms in
// render3d/depth3d_internal.h), noise, the clouds' shadow, the fog, the
// sun's shadow, the screen-door dither, the lamps' light and the highlights
// of the sun and the lamps (Blinn-Phong: highlight, lamps_shine), widened
// where the normal changes within a pixel (antialiased_gloss); and, at its
// end, a planet's air (engine_air3d.glsl) and its cloud deck (engine_clouds3d.glsl).
// THE INCLUDING FILE, before the #include line:
//   - declares the inputs v_world, v_shadow and v_shadow_far (read here);
//   - defines LIT3D_LAMPS and LIT3D_CLUSTERS, the bindings of the two
//     storage buffers: SDL_GPU numbers a fragment shader's storage buffers
//     after its samplers, and the two shaders have different samplers;
//   - to read the LAMPS' SHADOWS (render3d/depth3d_lamp_shadow.h), also
//     LIT3D_LAMP_SHADOWS, the atlas's sampler, and LIT3D_LAMP_FACES, the
//     records' storage buffer after the two; without them every lamp lights
//     unshadowed (the blended quads, water and height fields).
// The shadow map is always sampler 0. Not compiled alone (no #version).

// SDL_GPU's rule for SPIR-V: fragment-shader samplers live in set 2. A
// sampler2DShadow is read with a depth to compare: the answer is how lit
// (0..1), the GPU blending four texels' answers.
layout(set = 2, binding = 0) uniform sampler2DShadow shadow_map;

// THE LAMPS' SHADOWS (render3d/depth3d_lamp_shadow.h), where the including
// shader asks: the atlas, read through the sun's compare sampler, and the
// records: for each light shaded, one vec4 (the first face record, -1: none;
// its faces, 1 or 6; its strength 0..1; metres a point is pushed out along
// its normal for each metre from the lamp), then from LAMP_MAX on five vec4s
// a face: the four rows of its matrix and its tile (u, v, size, tap step).
#ifdef LIT3D_LAMP_SHADOWS
layout(set = 2, binding = LIT3D_LAMP_SHADOWS) uniform sampler2DShadow lamp_atlas;
layout(std430, set = 2, binding = LIT3D_LAMP_FACES) readonly buffer LampFaces { vec4 lamp_face[]; };
#include "engine_lamp_shadow3d.glsl"
#endif

// THE LIGHTS (render3d/depth3d_lights.c), storage buffers numbered after the
// samplers. 'lamp': three vec4s a light: xyz its place, w its radius; rgb
// its colour (its fade by distance already in), a the cosine of its cone's
// inner half-angle; xyz its axis, w the outer one's (a point light: -2, so
// every direction is inside). 'cluster': for each box of the view, where its
// list starts in this same array and how long it is; then the lists, each
// a run of light numbers. In a frame with DECALS
// (render3d/depth3d_decals.h) both buffers carry theirs after the lights':
// their rows in 'lamp' from sky_up.a, their own table and lists in
// 'cluster' from sun_dir.w (engine_decals3d.glsl reads them).
layout(std430, set = 2, binding = LIT3D_LAMPS) readonly buffer Lamps { vec4 lamp[]; };
layout(std430, set = 2, binding = LIT3D_CLUSTERS) readonly buffer Clusters { uint cluster[]; };

// The boxes of the view (DEPTH3_CLUSTER_ in render3d/depth3d_lights.h).
const int CLUSTER_X = 16;
const int CLUSTER_Y = 9;
const int CLUSTER_SLICES = 24;

// SDL_GPU's rule for SPIR-V: fragment-shader uniforms live in set 3.
// std140 layout: every member here is a vec4, so C can mirror it exactly.
layout(set = 3, binding = 0) uniform Scene {
    vec4 eye_time;         // xyz: the camera, w: seconds (animation)
    vec4 fog;              // rgb: fog colour, a: density per metre
    vec4 sun_dir;          // xyz: towards the sun (length 1), w: the decals' table's first word in 'cluster'
    vec4 sun_color;        // rgb
    vec4 ambient;          // rgb: light from everywhere, a: DECALS shown this frame (0: none; engine_decals3d.glsl)
    vec4 sky_up;           // rgb: extra ambient on faces that look up, a: the decals' first row in 'lamp'
    vec4 planet;           // xyz: direction of the planet in the sky, w: its angular radius (radians)
    vec4 planet_color;     // rgb
    vec4 sky_kind;         // rgb: the zenith's colour (SKY_ATMOSPHERE), a: which sky (SKY_ constants)
    vec4 shadow;           // x: one shadow-map texel's height (v; the texture is two maps wide), y: the shadow's strength (0: none),
                           // z: 1 in a frame with blended quads (render3d/depth3d_blend.h): alpha is then each pixel's depth
    vec4 atmos;            // x: cloud speed (m/s), y: cloud cover 0..1, z: fog falloff per metre up, w: sun scatter
    vec4 detail;           // x: all details' strength, y: their relief (bump), z: specular anti-aliasing (Depth3Scene.specular_aa; 0: off),
                           // w: the brightest a highlight may be, in units of its light (Depth3Scene.highlight_max; 0: no limit)
    vec4 detail_scale[2];  // repeats per metre of detail 1..8 (x, y, z, w of each); < 0: no picture
    // THE LOOK (Depth3Look in render3d/depth3d.h; FragmentUniforms' look_ rows in depth3d.c):
    vec4 look_panel;       // xy: a wall panel, zw: its ribs (metres)
    vec4 look_plate;       // x: a floor plate, y: the grating, z: the glass frame, w: stripes a metre
    vec4 look_hull;        // xy: a hull plate, z, w: its paint band's low and high (metres above y = 0)
    vec4 look_band;        // rgb: the hull's band
    vec4 look_stripe;      // rgb: the dark stripes
    vec4 look_space;       // rgb: space, a: the share of the finest star layer's cells holding a star
    vec4 look_stars;       // rgb: tints the stars, a: the brightest one's brightness
    vec4 look_nebula;      // rgb: the nebula's first colour, a: how much of the sky it covers
    vec4 look_ring;        // xyz: the planet's rings' axis, w: their gap (planet radii)
    vec4 look_ring2;       // x, y: the rings' inner and outer radius (planet radii)
    vec4 look_galaxy;      // rgb: the galaxy band's glow, a: its half thickness (sine of a latitude)
    vec4 look_galaxy_axis; // xyz: the pole of its plane, w: how dark its dust lanes are
    vec4 look_galaxy_core; // xyz: the way to its core (square to the axis), w: the stars' colour spread
    vec4 look_nebula2;     // rgb: the nebula's second colour
    vec4 look_sun;         // x: the sun disc's angular radius, y: its glare, z: its brightness
    vec4 look_cloud;       // x: the cloud layer's height (metres), y: noise cells a metre, zw: the wind's way
    vec4 look_cloud2;      // x: how much of the sun a thick cloud's shadow takes away
    vec4 light_grid;       // x, y: pixels a tile across and down, z: slices per natural log of distance, w: lights shaded
    vec4 light_depth;      // x: the near plane (a pixel's depth is near / distance), y: the first slice's far end (metres)
    vec4 terrain;          // THE GROUND (render3d/depth3d_terrain.h), its draws only: x the flat material code,
                           // y the steep one, z the normal's y below which it is steep, w the dithered band's width
    // THE BLACK HOLE (Depth3BlackHole in render3d/depth3d.h; engine_blackhole3d.glsl):
    vec4 hole;             // xyz: towards it, w: its shadow's angular radius (radians; 0: none)
    vec4 hole_disc;        // xyz: the disc's axis, w: its outer radius (M; 0: no disc)
    vec4 hole_frame;       // x: the observer's distance (M), y: the disc's clock (M / c), z: brightness, w: hottest temperature (K)
    vec4 reflect_info;     // REFLECTIONS (Depth3Scene.sky_cube): x 1 if the sky's cube map is there, y its last mip level, z the scene's strength,
                           // w: the STUDIO's strength (Depth3Scene.reflect_studio; 0: none)
    // THE WORMHOLE (Depth3Wormhole in render3d/depth3d.h; engine_wormhole3d.glsl):
    vec4 worm;             // xyz: towards it, w: the sphere's angular radius (radians; 0: none)
    vec4 worm_glow;        // rgb: the glow round its edge, a: its width (radians)
    vec4 worm_far;         // rgb: the far galaxy's band, a: its half thickness
    vec4 worm_far_axis;    // xyz: the pole of its plane, w: the far stars' brightness
    vec4 worm_far_core;    // xyz: the way to its core
    vec4 worm_nebula;      // rgb: the far nebulae's colour, a: how much of the far sky they cover
    // A PLANET'S AIR (Depth3Air in render3d/depth3d_air.h; engine_air3d.glsl), all zero with none:
    vec4 air_centre;       // xyz: the planet's centre, w: the ground's radius (0: no air)
    vec4 air_shell;        // x: the air's top (a radius), y: Rayleigh's scale height, z: the haze's, w: the haze's g
    vec4 air_scatter;      // rgb: Rayleigh scattering per metre at the ground, a: the haze's
    vec4 air_mix;          // x: how much of the shell's look (by the eye's height), y: brightness, z: the haze's dimming over its scattering
    vec4 worm_bend[64];    // the bending table, four to a row (WORMHOLE3_TABLE = 256: render3d/wormhole3d.h)
    // A PLANET'S CLOUD DECK (Depth3Clouds in render3d/depth3d_clouds.h; engine_clouds3d.glsl), all zero with none:
    vec4 clouds_shape;     // x: the cover 0..1, y: the deck's base (a radius), z: its top (a radius), w: density a metre
    vec4 clouds_noise;     // x: noise cells across the planet's radius, y: a first cell (metres), z: the finest, w: the seed
    vec4 clouds_drift;     // xyz: the wind's slide (noise cells), w: one pixel's angle (radians)
    vec4 clouds_light;     // rgb: the sunlight on the clouds above the air, w: the shadow's strength
    vec4 clouds_sky;       // x: the stars by night, y: the twilight's glow, z: 1 with a deck
    vec4 clouds_axis_x;    // xyz: the planet's own axes in the world
    vec4 clouds_axis_y;
    vec4 clouds_axis_z;
    // IRRADIANCE PROBES (render3d/depth3d_probes.h; engine_probe3d_read.glsl), all zero with none bound:
    vec4 probes;           // x: the block's grids (0: none bound), y: its bias_share, z: the light's first row, w: the strength
};

const float SKY_SPACE      = 0.0;   // Depth3Sky in render3d/depth3d.h
const float SKY_ATMOSPHERE = 1.0;

// A cheap repeatable "random" number for a 2D cell or a 3D point.
float hash2(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float hash3(vec3 p) { return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453); }

// Smooth value noise in 2D (for lava and rock).
float noise2(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash2(i), hash2(i + vec2(1, 0)), u.x), mix(hash2(i + vec2(0, 1)), hash2(i + vec2(1, 1)), u.x), u.y);
}

// Fractal noise: five octaves of noise2, each twice as fine and half as
// strong (clouds). About 0..1, mostly near 0.5.
float fbm(vec2 p)
{
    float sum = 0.0, amp = 0.5;
    for (int i = 0; i < 5; i++) {
        sum += amp * noise2(p);
        p = p * 2.03 + vec2(17.1, 9.3);
        amp *= 0.5;
    }
    return sum / 0.96875;
}

// How cloudy the cloud layer is (0 clear .. 1 thick) above the world
// point 'xz' (metres), drifting with the wind.
float cloud_density(vec2 xz)
{
    vec2 wind = look_cloud.zw * eye_time.w * atmos.x;
    float f = fbm((xz + wind) * look_cloud.y);
    float cover = atmos.y;
    return smoothstep(1.0 - cover - 0.08, 1.0 - cover + 0.22, f);
}

// The fog's colour looking along 'dir': on a planet, warmer and brighter
// towards the sun (light scattered by the air); the sky's horizon uses the
// same colour, so far things and the sky still meet without a seam.
vec3 fog_tint(vec3 dir)
{
    float toward = max(dot(dir, sun_dir.xyz), 0.0);
    float glow = pow(toward, 6.0) * 0.35 + pow(toward, 32.0) * 0.4;
    return fog.rgb + sun_color.rgb * atmos.w * glow * sky_kind.a;
}

// How much of the air between the eye (height y0) and a point 'dist' away
// at height y1 is clear (1: none of the fog). The fog's density is
// fog.a at height 0, thinning as exp(-falloff * height): the integral of
// that along the straight line, done exactly.
float fog_clear(float dist, float y0, float y1)
{
    float k = atmos.z;
    float base = fog.a * exp(-k * clamp(y0, -50.0, 500.0));
    if (base <= 0.0) return 1.0;   // no fog at all (and no 0 x infinity below)
    // A point far below the eye (a planet's ground, kilometres down): exp(-x)
    // would overflow to infinity. Past 60 the fog is wholly thick anyway.
    float x = max(k * (y1 - y0), -60.0);
    float along = abs(x) > 1e-3 ? (1.0 - exp(-x)) / x : 1.0;
    return exp(-base * dist * along);
}

// The shadow map's answer at 's' on one cascade (0 near, 1 far: the
// left and right halves of the texture): nine filtered samples round the
// point (PCF: soft edges), kept inside the cascade's half. 0 shadow .. 1 lit.
float shadow_lookup(vec3 s, float cascade)
{
    vec2 texel = vec2(0.5, 1.0) * shadow.x;   // the texture is two maps wide
    vec2 uv = vec2((s.x * 0.5 + 0.5 + cascade) * 0.5, 0.5 - s.y * 0.5);   // the map's v runs down
    float lo = cascade * 0.5 + texel.x * 2.0, hi = cascade * 0.5 + 0.5 - texel.x * 2.0;
    float lit = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            vec2 p = uv + vec2(x, y) * texel * 1.2;
            p.x = clamp(p.x, lo, hi);
            lit += textureLod(shadow_map, vec3(p, s.z), 0.0);
        }
    }
    return lit / 9.0;
}

// How much of the sun reaches this point (0..1): the near map where it
// reaches, blending into the far map towards its edge, and the far map
// fading out towards its own edge, beyond which nothing is shadowed.
float sun_visible()
{
    if (shadow.y <= 0.0) return 1.0;
    float near_edge = max(abs(v_shadow.x), abs(v_shadow.y));
    float far_edge = max(abs(v_shadow_far.x), abs(v_shadow_far.y));
    float lit;
    if (near_edge < 0.9 && v_shadow.z < 1.0) {
        lit = shadow_lookup(v_shadow, 0.0);
    } else if (far_edge < 1.0 && v_shadow_far.z < 1.0) {
        lit = shadow_lookup(v_shadow_far, 1.0);
        if (near_edge < 1.0 && v_shadow.z < 1.0) lit = mix(shadow_lookup(v_shadow, 0.0), lit, smoothstep(0.9, 1.0, near_edge));
        lit = mix(lit, 1.0, smoothstep(0.85, 1.0, far_edge));
    } else {
        return 1.0;
    }
    return mix(1.0, lit, shadow.y);
}

// THE ALPHA an opaque pixel writes. The pass's picture is opaque (alpha 1),
// except in a frame with blended quads (render3d/depth3d_blend.h): their
// shader must know how far the solid behind each of its pixels is, and it
// cannot read the depth texture (multisampled, and in use), so every opaque
// pixel then leaves its own depth (near / distance ahead) in the alpha,
// which the quads' pass reads from the resolved picture and sets back to 1.
float opaque_alpha()
{
    return shadow.z > 0.5 ? gl_FragCoord.z : 1.0;
}

// SCREEN-DOOR see-through: a 4 x 4 ordered ("Bayer") dither. Each pixel of
// a 4 x 4 block gets its own threshold, 16 steps from 0 to 1, spread so
// that any share of them is evenly scattered; a pixel whose threshold is
// below the see-through is left out (discard: no colour, no depth). With
// the bloom over it, the holes blur into a soft veil.
float bayer4(vec2 pixel)
{
    const float M[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
    ivec2 p = ivec2(mod(pixel, 4.0));
    return (M[p.y * 4 + p.x] + 0.5) / 16.0;
}

// HARD CAPS on the lights' lists (read from a buffer, so never trusted to
// bound a loop): a list is at most LAMP_MAX long and never runs past the
// end of the buffer, a light's number is below LAMP_MAX, and the box is
// worked out in floats clamped before they become integers (a NaN or an
// infinity turned into an int is undefined: it could pick a box anywhere).
// A wrong list then shades wrongly for a frame; it can never keep the GPU
// looping or reading outside its buffers (a lost device).
const uint LAMP_MAX = 1024u;   // DEPTH3_MAX_SHADED_LIGHTS (render3d/depth3d_lights.h)

// This pixel's box of the view: its tile on the screen and its slice of
// distance (the same arithmetic as depth3_light_slice), as one number
// (slice * CLUSTER_Y + row) * CLUSTER_X + column. Shared by the lamps'
// lists and the decals' (engine_decals3d.glsl).
uint cluster_box()
{
    float ahead = light_depth.x / max(gl_FragCoord.z, 1e-9);   // reversed depth: depth = near / distance
    float s = ahead < light_depth.y ? 0.0 : 1.0 + floor(log(ahead / light_depth.y) * light_grid.z);
    if (!(s >= 0.0)) s = 0.0;   // also a NaN
    int slice = int(min(s, float(CLUSTER_SLICES - 1)));
    vec2 t = gl_FragCoord.xy / max(light_grid.xy, vec2(1.0));
    t = clamp(t, vec2(0.0), vec2(float(CLUSTER_X - 1), float(CLUSTER_Y - 1)));
    if (!(t.x >= 0.0) || !(t.y >= 0.0)) t = vec2(0.0);
    ivec2 tile = ivec2(t);
    return uint((slice * CLUSTER_Y + tile.y) * CLUSTER_X + tile.x);
}

// Where this pixel's box's list of lights starts in 'cluster' ('first')
// and how many it holds, capped.
uint lamp_list(out uint first)
{
    first = 0u;
    uint box = cluster_box();
    uint total = uint(cluster.length());
    if (box * 2u + 1u >= total) return 0u;
    first = cluster[box * 2u];
    if (first >= total) return 0u;
    return min(min(cluster[box * 2u + 1u], LAMP_MAX), total - first);
}

// How much of light 'j's light (at 'lamp_pos', 'len' metres away) reaches this
// point past what stands in its way, 0..1: its face's depth compared with
// the point's, pushed out along 'n' first, nine filtered taps kept inside the
// tile (render3d/depth3d_lamp_shadow.h). 1 where the shader reads no shadows,
// no lamp casts this frame or this one does not. Every number read from the
// records is bounded before use, as the lists' are.
float lamp_lit(uint j, vec3 lamp_pos, float len, vec3 n)
{
#ifdef LIT3D_LAMP_SHADOWS
    uint total = uint(lamp_face.length());
    if (light_depth.z < 0.5 || j >= LAMP_MAX || j >= total) return 1.0;
    vec4 info = lamp_face[j];
    if (!(info.x >= 0.0) || !(info.z > 0.0)) return 1.0;   // no faces (also a NaN), or no strength
    vec3 p = v_world + n * (info.w * len);
    vec3 v = p - lamp_pos;
    uint face = uint(min(info.x, 63.0)) + (info.y > 1.5 ? uint(ls3_cube_face(v.x, v.y, v.z)) : 0u);
    uint at = LAMP_MAX + min(face, 63u) * 5u;
    if (at + 4u >= total) return 1.0;
    vec4 p1 = vec4(p, 1.0);
    vec4 c = vec4(dot(lamp_face[at], p1), dot(lamp_face[at + 1u], p1), dot(lamp_face[at + 2u], p1), dot(lamp_face[at + 3u], p1));
    if (c.w <= 1e-4) return 1.0;   // behind a spot's face: outside its cone, where it sheds nothing anyway
    vec3 s = c.xyz / c.w;
    vec4 tile = lamp_face[at + 4u];
    vec2 uv = tile.xy + vec2(s.x * 0.5 + 0.5, 0.5 - s.y * 0.5) * tile.z;   // the map's v runs down
    vec2 lo = tile.xy + vec2(light_depth.w), hi = tile.xy + vec2(tile.z - light_depth.w);
    float lit = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            lit += textureLod(lamp_atlas, vec3(clamp(uv + vec2(x, y) * tile.w, lo, hi), s.z), 0.0);
        }
    }
    return mix(1.0, lit / 9.0, info.z);
#else
    return 1.0;
#endif
}

// The point and spot lights reaching this pixel: those listed for its box
// of the view (its tile on the screen, its slice of distance: the same
// arithmetic as depth3_light_slice), each falling smoothly to 0 at its
// radius, and a spot's also across its cone's edge.
vec3 lamps_light(vec3 n)
{
    vec3 sum = vec3(0.0);
    if (light_grid.w < 0.5) return sum;   // no lights this frame: nothing to read
    uint first;
    uint count = lamp_list(first);   // capped: see LAMP_MAX
    for (uint k = 0u; k < count; k++) {
        uint j = min(cluster[first + k], LAMP_MAX - 1u);
        uint i = j * 3u;
        vec4 place = lamp[i], color = lamp[i + 1u], cone = lamp[i + 2u];
        vec3 d = place.xyz - v_world;
        float len = length(d);
        vec3 to_light = d / max(len, 1e-4);
        float fall = clamp(1.0 - len / place.w, 0.0, 1.0);
        float spot = smoothstep(cone.w, color.a, dot(-to_light, cone.xyz));
        float reach = fall * fall * spot * max(dot(n, to_light), 0.0);
        if (reach > 0.0) sum += color.rgb * (reach * lamp_lit(j, place.xyz, len, n));
    }
    return sum;
}

// Blinn-Phong's highlight for a light towards 'l', seen along 'v', on a
// surface facing 'n': brighter and smaller as the gloss rises ((g + 8) / 8
// keeps the light it throws back about the same).
//
// THE CEILING (detail.w, Depth3Scene.highlight_max). That rule gives a
// polished face (gloss 512) a highlight 65 times as bright as its light:
// right for a light that is a POINT, and a white flash on the screen with
// a wide glow round it. A real light has a SIZE (the sun's disc, a lamp's
// shade), and a mirror shows it as a disc no brighter than the light
// itself is: so the highlight is cut off at the ceiling, and a polished
// face shows a small even disc where a satin one (whose peak is under the
// ceiling) shows its soft spot unchanged.
float highlight(vec3 n, vec3 l, vec3 v, float gloss)
{
    vec3 h = normalize(l + v);
    float peak = pow(max(dot(n, h), 0.0), gloss) * (gloss + 8.0) * 0.125;
    return detail.w > 0.0 ? min(peak, detail.w) : peak;
}

// THE STUDIO (reflect_info.w, Depth3Scene.reflect_studio): what a shiny
// face mirrors where there is no sky worth mirroring (space is black: a
// mirror in it is black too, but for its highlights). A photographer's
// answer: a dark floor, grey walls lighter towards the top, one wide soft
// lamp overhead and a strip of light along one wall. It is a formula of
// the direction 'r' alone (length 1), so it costs no texture; 'gloss' 0..1
// softens its edges as a satin face blurs what it mirrors. The brightest
// it gets is about 1.4: enough to read as a reflection, not enough to glare.
vec3 studio_light(vec3 r, float gloss)
{
    float soft = mix(0.55, 0.06, gloss);
    vec3 c = mix(vec3(0.03, 0.033, 0.04), vec3(0.20, 0.22, 0.27), smoothstep(-soft, soft, r.y));   // floor to wall
    c += vec3(0.16, 0.18, 0.22) * smoothstep(-0.1 - soft, 0.9, r.y);                                 // lighter upwards
    float lamp = smoothstep(0.80 - soft, 0.80 + 0.5 * soft, r.y);                                    // the lamp overhead
    c += vec3(1.0, 0.98, 0.94) * lamp;
    float side = normalize(vec2(0.8, 0.6)).x * r.x + normalize(vec2(0.8, 0.6)).y * r.z;              // towards the strip's wall
    float strip = smoothstep(0.72 - soft, 0.72 + 0.5 * soft, side) * smoothstep(soft + 0.45, 0.25 - soft, abs(r.y - 0.25));
    c += vec3(0.50, 0.56, 0.66) * strip;
    return c;
}

// SPECULAR ANTI-ALIASING. A highlight is sharp where the normal is the same
// over a whole pixel. Where it is not (a relief's bevels and mortar lines
// seen from afar or at a grazing angle, a tightly curved model), one pixel
// holds many normals, and a sharp highlight taken at ONE of them glitters:
// on in this frame, off in the next. The cure (Kaplanyan and Hill's
// "geometric specular anti-aliasing", after Tokuyoshi) is to WIDEN the
// highlight by how much the normal changes inside the pixel: 'dnx' and
// 'dny' are the lit normal's steps to the next pixel across and down
// (dFdx, dFdy, taken by the caller outside any branch); half a step each
// way is the pixel's own spread, its variance a quarter of the steps'
// squares. A Blinn-Phong power p is a roughness a2 = 2 / (p + 2); the
// variance is added to it (twice: the half vector moves as the normal
// does; never more than 0.18, so an edge between two faces does not turn
// matt), and the wider highlight is also dimmer (highlight's own
// (gloss + 8) / 8), so its light is spread, not lost. Returns the power to
// use; detail.z scales the widening (Depth3Scene.specular_aa; 0: 'power' as given).
float antialiased_gloss(vec3 dnx, vec3 dny, float power)
{
    if (detail.z <= 0.0) return power;
    float variance = 0.25 * (dot(dnx, dnx) + dot(dny, dny));
    float widen = min(2.0 * variance * detail.z, 0.18);
    return max(2.0 / (2.0 / (power + 2.0) + widen) - 2.0, 1.0);
}

// lamps_light, with each lamp's highlight as well (textured models, and
// engine_depth3d.frag's shiny faces):
// the light shed on the surface into 'diffuse', the highlights into 'spec'.
void lamps_shine(vec3 n, vec3 view, float gloss, out vec3 diffuse, out vec3 spec)
{
    diffuse = vec3(0.0);
    spec = vec3(0.0);
    if (light_grid.w < 0.5) return;
    uint first;
    uint count = lamp_list(first);   // capped: see LAMP_MAX
    for (uint k = 0u; k < count; k++) {
        uint j = min(cluster[first + k], LAMP_MAX - 1u);
        uint i = j * 3u;
        vec4 place = lamp[i], color = lamp[i + 1u], cone = lamp[i + 2u];
        vec3 d = place.xyz - v_world;
        float len = length(d);
        vec3 to_light = d / max(len, 1e-4);
        float fall = clamp(1.0 - len / place.w, 0.0, 1.0);
        float spot = smoothstep(cone.w, color.a, dot(-to_light, cone.xyz));
        float facing = max(dot(n, to_light), 0.0);
        float strength = fall * fall * spot;
        if (strength > 0.0 && facing > 0.0) strength *= lamp_lit(j, place.xyz, len, n);
        vec3 reach = color.rgb * strength;
        diffuse += reach * facing;
        if (facing > 0.0) spec += reach * highlight(n, to_light, view, gloss);
    }
}

// A PLANET'S AIR (render3d/depth3d_air.h): the shell's scattering, the fog's
// height over a planet, the sunlight through the air, the night glow's share.
#include "engine_air3d.glsl"

// A PLANET'S CLOUD DECK (render3d/depth3d_clouds.h): its coverage, the walk
// through it, its shadow on the ground.
#include "engine_clouds3d.glsl"
