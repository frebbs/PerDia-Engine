// =============================================================================
// assets/shaders/engine_depth3d_block_shade.glsl: the look of a block world's
// faces in the lit pass (render3d/depth3d_blocks.h)
//
// The body of engine_depth3d_block.frag (opaque faces), of
// engine_depth3d_block_cut.frag (BLOCK3_CUT: a pixel the kind's cut leaves out
// is discarded; its own pipeline, so only cut faces lose the early depth
// test) and of engine_depth3d_block_clear.frag (BLOCK3_CLEAR: water and glass,
// blended, premultiplied by the kind's opacity). Runs once per pixel of a
// quad. Not compiled alone (no #version).
//
// THE LOOK, from the kind's numbers (engine_depth3d_block.vert hands them on):
//   - its COLOUR, each block a shade apart (a hash of the cell);
//   - its SECOND colour, where it has one, in soft blotches across the face
//     (a plant: its head instead);
//   - its PATTERN, drawn at a block's scale: ROCK (mottled), SAND (grain),
//     PANELS (seams every half metre), GRATING (a fine grid), GLASS (a dark
//     frame, the glow rippling), LAVA (molten cracks that flow, glowing),
//     STRIPES (diagonal bands of its second colour), HULL (plates);
//   - its SHADED EDGE, where the look has one (Block3FaceLook.edge_width,
//     "A SHADED EDGE" in physics/block3d_kinds.h): a band along each cell's
//     edges, lighter along the upper ones (world +y) and darker along the
//     lower and side ones, like a chamfered block (block3_edge);
//   - a thin dark line where two cells meet, one pixel crisp at any distance
//     (the "vector" outline that makes blocks read as blocks; a merged quad
//     shows the same lines, as it is placed by the world point, wrapped:
//     v_pattern, engine_block3d_place.glsl, so it holds still when the
//     floating origin moves);
//   - its GLOW, added unlit.
// THE LIGHT, each source counted once (render3d/depth3d_blocks.h, LIGHT):
//   - the SKY TERM replaces the ambient: the scene's ambient and sky light
//     (which carry the hour when a game uses day3_apply) times the cell's
//     openness to the sky (the grid's sky light, 0.8 a step below 15) times
//     the pass's daylight factor; where a block of irradiance probes holds
//     the pixel, the probes' light instead (it knows already what hides the
//     sky); times the corner shading;
//   - the SUN, with its cascaded shadows, a planet's clouds and air, let in
//     only where the sky light is 3 or more (no sun deep under cover, even
//     beyond the shadow maps' reach);
//   - the LAMPS through their clusters, with their shadows: the game's
//     Depth3Lamps, a light of their own (a lamp block's BLOCK light is
//     another: a game that gives both counts the lamp twice, by choice);
//   - BLOCK light (the grid's, from glowing cells: warm, 0.8 a step) times
//     the corner shading: no shadows, the light's own diamond;
//   - decals laid on before the light; the glow added; the fog or a planet's
//     air last. The corner shading darkens the sun and the lamps a little too
//     (AO_DIRECT), so a block's edges read under a noon sun.
// =============================================================================

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec3 v_shadow;
layout(location = 3) in vec3 v_shadow_far;
layout(location = 4) in vec3 v_air_in;
layout(location = 5) in vec3 v_air_through;
layout(location = 6) in vec3 v_shade;           // x: corner shading (1: none), y: the ambient's share (the sky term), z: the sun's reach
layout(location = 7) in vec3 v_block_light;
layout(location = 8) flat in vec4 v_colour;     // rgb colour, a opacity
layout(location = 9) flat in vec4 v_second;     // rgb second colour, a glow
layout(location = 10) flat in vec4 v_look;      // x pattern, y cut, z face, w flags: 1 it has a second colour, 2 no outline
layout(location = 11) in float v_rise;          // a plant's height up its quad, 0..1
layout(location = 12) in vec3 v_pattern;        // the WORLD place, wrapped: what the patterns are drawn from (v_world is
                                                // measured from the floating origin and moves when it does)
layout(location = 13) flat in vec2 v_edge;      // the shaded edge: x the band's width (a share of the cell; 0 none), y how much lighter and darker

layout(location = 0) out vec4 out_color;

// The same samplers, storage buffers and blocks as engine_depth3d.frag (so the pass binds every lit pipeline
// alike: depth3_bind_lit): the shadow map is sampler 0, the lamps' atlas 5, the four storage buffers after the
// six samplers. Samplers 1 to 4 are bound and not read here.
#define LIT3D_LAMP_SHADOWS 5
#define LIT3D_LAMPS 6
#define LIT3D_CLUSTERS 7
#define LIT3D_LAMP_FACES 8
#define LIT3D_PROBES 9
#include "engine_lit3d.glsl"
#include "engine_probe3d_read.glsl"
#include "engine_decals3d.glsl"
#include "engine_block3d_cut.glsl"

// Depth3Pattern (render3d/depth3d.h).
const float PATTERN_PANELS = 1.0, PATTERN_GRATING = 2.0, PATTERN_LAVA = 3.0, PATTERN_ROCK = 4.0;
const float PATTERN_STRIPES = 6.0, PATTERN_SAND = 7.0, PATTERN_HULL = 8.0, PATTERN_GLASS = 9.0;

const float EDGE_DARK = 0.22;   // how dark the line between two cells is (tuned)
const float AO_DIRECT = 0.3;    // the share of the corner shading the sun and the lamps get (tuned)

// 1 on a line 'width' pixels wide where 'uv' crosses a whole number, 0 elsewhere (anti-aliased by fwidth).
float block3_line(vec2 uv, float width)
{
    vec2 w = max(fwidth(uv), vec2(1e-5));
    vec2 d = abs(fract(uv - 0.5) - 0.5) / w;
    return 1.0 - min(min(d.x, d.y) / width, 1.0);
}

// What a face's colour is multiplied by for its shaded edge (the CPU twin: block3_edge_shade,
// physics/block3d_kinds.c): 'uv' the face's coordinates (metres: whole numbers are the cells' edges), 'face' its
// code, 'edge' x the band's width (a share of the cell, above 0), y how much lighter and darker. The nearest of
// the cell's four edges decides (a mitred chamfer); an UPPER edge (world +y: a side face's top, every edge of a
// face looking up) is lighter, the rest darker. The band's border is anti-aliased like the line, and the band
// fades out where a pixel grows from one to three bands wide, so it does not shimmer far off (both tuned).
float block3_edge(vec2 uv, float face, vec2 edge)
{
    vec2 t = fract(uv);   // inside the cell: the position in the CELL, not in a merged quad
    float to_side = min(t.x, 1.0 - t.x), to_low = t.y, to_high = 1.0 - t.y;
    float nearest = min(to_side, min(to_low, to_high));
    float pixel = max(max(fwidth(uv.x), fwidth(uv.y)), 1e-5);   // a pixel's size, in cells (of the unwrapped uv)
    // Up (1) or down (-1): a face looking up is all upper edges, one looking down all lower ones; on a side face
    // the top edge is the upper one, blended over a pixel across the mitre so the corner's diagonal is smooth.
    float up = clamp((min(to_side, to_low) - to_high) / pixel + 0.5, 0.0, 1.0) * 2.0 - 1.0;
    if (abs(face - 3.0) < 0.5) up = 1.0;
    if (abs(face - 2.0) < 0.5) up = -1.0;
    float band = 1.0 - smoothstep(edge.x - 0.5 * pixel, edge.x + 0.5 * pixel, nearest);
    float fade = 1.0 - smoothstep(1.0, 3.0, pixel / edge.x);
    return 1.0 + up * edge.y * band * fade;
}

// The pattern drawn over 'albedo' at the face's coordinates 'uv' (metres); 'glow_mod' scales the glow.
vec3 block3_pattern(vec3 albedo, vec2 uv, float pattern, out float glow_mod)
{
    glow_mod = 1.0;
    if (pattern == PATTERN_ROCK) {
        float k = block3_noise(uv * 2.1, 20) * 0.6 + block3_noise(uv * 6.3, 21) * 0.4;
        albedo *= 0.74 + 0.5 * k;
    } else if (pattern == PATTERN_SAND) {
        albedo *= 0.9 + 0.2 * block3_hash(ivec3(ivec2(floor(uv * 16.0)), 22)) + 0.1 * (block3_noise(uv * 1.5, 23) - 0.5);
    } else if (pattern == PATTERN_PANELS) {
        albedo *= 1.0 - 0.45 * block3_line(uv * 2.0, 1.2);
    } else if (pattern == PATTERN_GRATING) {
        albedo *= 1.0 - 0.5 * block3_line(uv * 4.0, 1.0);
    } else if (pattern == PATTERN_GLASS) {
        float frame = block3_line(uv, 2.5);
        glow_mod = (0.75 + 0.25 * block3_noise(uv * 1.5 + vec2(eye_time.w * 0.2, 0.0), 24)) * (1.0 - 0.9 * frame);
        albedo *= 1.0 - 0.7 * frame;
    } else if (pattern == PATTERN_LAVA) {
        float t = eye_time.w;
        float flow = block3_noise(uv * 1.2 + vec2(t * 0.05, t * 0.03), 25) * 0.6 + block3_noise(uv * 3.4 - vec2(t * 0.11, 0.0), 26) * 0.4;
        float hot = smoothstep(0.35, 0.75, flow);
        glow_mod = 0.25 + 1.6 * hot;
        albedo *= 0.3 + 0.7 * hot;
    } else if (pattern == PATTERN_STRIPES) {
        vec3 band = (uint(v_look.w) & 1u) != 0u ? v_second.rgb : look_stripe.rgb;
        albedo = mix(albedo, band, step(0.5, fract((uv.x + uv.y) * look_plate.w)));
    } else if (pattern == PATTERN_HULL) {
        vec2 plate = floor(uv / vec2(1.0, 0.5));
        albedo *= (0.92 + 0.12 * block3_hash(ivec3(ivec2(plate), 27))) * (1.0 - 0.5 * block3_line(uv / vec2(1.0, 0.5), 1.0));
    }
    return albedo;
}

// The face's colour at pattern place 'p' (v_pattern; 'n' its normal; 'face' its code), before the light.
vec3 block3_albedo(vec3 p, vec3 n, float face, out float glow_mod)
{
    vec2 uv = block3_face_uv(p, face);
    bool plant = face > 5.5;
    vec3 inward = plant ? vec3(0.0) : -n * 0.5;   // into the face's own cell
    ivec3 cell = ivec3(floor(p + inward + (plant ? vec3(0.0, -0.001, 0.0) : vec3(0.0))));
    float shade = 0.94 + 0.12 * block3_hash(cell);   // each block a shade apart
    vec3 albedo = v_colour.rgb * shade;
    bool second = (uint(v_look.w) & 1u) != 0u;
    if (plant) {
        float head;
        block3_plant(block3_plant_q(p, v_rise), second, 0.0, head);
        if (second) albedo = mix(albedo, v_second.rgb * shade, block3_soft(head));
        glow_mod = 1.0;
        return albedo;
    }
    float pattern = v_look.x;
    if (second && pattern != PATTERN_STRIPES && pattern != PATTERN_LAVA) {   // blotches of the second colour
        float k = block3_noise(uv * 2.5 + float(cell.y) * 0.37, int(face) + 30);
        albedo = mix(albedo, v_second.rgb * shade, smoothstep(0.55, 0.8, k) * 0.85);
    }
    albedo = block3_pattern(albedo, uv, pattern, glow_mod);
    if ((uint(v_look.w) & 2u) != 0u) return albedo;   // a liquid: no line between its cells
    if (v_edge.x > 0.0) albedo *= block3_edge(uv, face, v_edge);   // flat: the same for the whole quad (0: off, untouched)
    return albedo * (1.0 - EDGE_DARK * block3_line(uv, 1.0));   // the line between two cells
}

void main()
{
    // Taken first, while every pixel of the quad runs (a pixel left out below would leave its neighbours' steps undefined).
    vec3 dwx = dFdx(v_world), dwy = dFdy(v_world);
    float face = v_look.z;
#ifdef BLOCK3_CUT
    if (block3_cover(v_look.y, v_pattern, v_rise, face, (uint(v_look.w) & 1u) != 0u) < 0.5) discard;
#endif
    vec3 n = normalize(v_normal);
    float glow_mod;
    vec3 albedo = block3_albedo(v_pattern, n, face, glow_mod);
    float shine = 0.0, gloss = 0.0;
    vec3 decal_glow = decals_apply(n, dwx, dwy, albedo, shine, gloss);
    vec3 to_eye = eye_time.xyz - v_world;
    float dist = length(to_eye);
    float ao = v_shade.x;

    // All round: the ambient and sky light (or the probes' light), shaded at the corners, dimmed by the sky light's share.
    // THE SKY TERM is the ambient: the scene's (or the probes', which know already what hides the sky) times the
    // cell's openness to the sky, so a cave is dark and a roof shades what is under it; no other ambient is added.
    vec3 around = (ambient.rgb + sky_up.rgb * clamp(n.y * 0.5 + 0.5, 0.0, 1.0)) * v_shade.y;
    around = probe_ambient(v_world, n, around);   // inside a probe grid: the probes' light (not dimmed again)
    vec3 light = around * ao;
    // The sun, shadowed by its maps, a planet sky's clouds and its cloud deck, through a planet's air.
    vec3 direct = vec3(0.0);
    float sun_facing = max(dot(n, sun_dir.xyz), 0.0);
    if (sun_facing > 0.0) {
        float sun_in = sun_visible();
        if (sky_kind.a > 0.5 && atmos.y > 0.0) {
            vec2 above = v_world.xz + sun_dir.xz / max(sun_dir.y, 0.1) * (look_cloud.x - v_world.y);
            sun_in *= 1.0 - look_cloud2.x * cloud_density(above);
        }
        sun_in *= clouds_shadow(v_world);
        direct = sun_color.rgb * air_sunlight(v_world) * (sun_facing * sun_in * v_shade.z);
    }
    direct += lamps_light(n);
    light += direct * mix(1.0, ao, AO_DIRECT) + v_block_light * ao;
    vec3 color = albedo * light + albedo * (v_second.a * glow_mod) + decal_glow;
    color = air_fog(color, to_eye, dist, v_air_in, v_air_through);
    color = clouds_over_face(color, dist);
#ifdef BLOCK3_CLEAR
    float opacity = v_colour.a;
    out_color = vec4(color * opacity, opacity);   // premultiplied: the blending keeps the target's alpha (its depth)
#else
    out_color = vec4(color, opaque_alpha());
#endif
}
