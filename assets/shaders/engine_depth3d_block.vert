// assets/shaders/engine_depth3d_block.vert: a block world's sections in the lit pass (render3d/depth3d_blocks.h)
// Runs once per corner of every quad of every section drawn. The corner comes
// PACKED in two words (render3d/block3d_mesh.h, Block3MeshVertex): its place
// in the section in sixteenths of a metre, the face it belongs to, its corner
// shading, its cell's kind and state, its sky and block light. The section's
// own place in the world comes once a draw (an instance-rate attribute: each
// draw command's first instance is its section's mesh number). The kind's
// LOOK is read from a table on the GPU (block_kind_rows: three looks of four
// vec4s a kind, one for its sides, its top and its bottom;
// render3d/depth3d_blocks_draw.c says what each holds): the corner's face
// picks one (as block3_face_group, physics/block3d_kinds.h), which is handed
// on FLAT (the same for the whole quad: a merged quad is one kind, state and
// face); engine_depth3d_block_shade.glsl works the pattern out per pixel.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in uvec2 in_packed;   // Block3MeshVertex: a (place, face, ao), b (kind, state, sky, light, picture)
layout(location = 1) in vec4 in_place;     // the section's low corner in the world (one a draw)

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;          // the normal light is worked out with (a plant's: up)
layout(location = 2) out vec3 v_shadow;          // the point on the sun's NEAR shadow map
layout(location = 3) out vec3 v_shadow_far;      // ... and on the FAR one
layout(location = 4) out vec3 v_air_in;          // a planet's air between the eye and here (engine_air3d_walk.glsl) ...
layout(location = 5) out vec3 v_air_through;     // ... and the share of the face seen through it
layout(location = 6) out vec3 v_shade;           // x: the corner's shading (1: none), y: the ambient's share (the sky term), z: how far the sun may reach (0 deep under cover)
layout(location = 7) out vec3 v_block_light;     // the block light's colour and strength here
layout(location = 8) flat out vec4 v_colour;     // rgb: the kind's colour (a FACING kind's ends: its second), a: opacity
layout(location = 9) flat out vec4 v_second;     // rgb: its second colour (its ends: its first), a: its glow
layout(location = 10) flat out vec4 v_look;      // x: its pattern, y: its cut, z: the face code, w: 1 it has a second colour, + 2 no outline
layout(location = 11) out float v_rise;          // a plant's height up its quad (its corners' ao: 3 the foot, 2 the top)
layout(location = 12) out vec3 v_pattern;        // where the patterns are drawn from: the WORLD place, wrapped (engine_block3d_place.glsl)
layout(location = 13) flat out vec2 v_edge;      // its shaded edge: x the band's width (a share of the cell; 0 none), y how much lighter and darker

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
// Depth3VertexUniforms in render3d/depth3d_internal.h, slot 0.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
    mat4 sun_matrix[2];   // the near and the far shadow map (DEPTH3_SHADOW_CASCADES)
    vec4 shadow_bias;     // x, y: metres out along the normal, for the near and the far map
    // A PLANET'S AIR (render3d/depth3d_air.h), for each vertex's walk (engine_air3d_walk.glsl):
    vec4 eye_time;        // xyz: the eye
    vec4 sun_dir;         // xyz: towards the sun (length 1)
    vec4 sun_color;       // rgb
    vec4 air_centre;      // as the fragment block's rows of the same names (engine_lit3d.glsl); all zero: no air
    vec4 air_shell;
    vec4 air_scatter;
    vec4 air_mix;
};

// The block world's own row (render3d/depth3d_blocks_draw.c, push_block): x the sky term's factor
// (depth3_blocks_set_daylight: 1 when the scene's ambient already follows the hour), yzw the origin wrapped into
// the patterns' period (block3_origin_look).
layout(set = 1, binding = 1) uniform Block {
    vec4 block_row;
};

// The kinds' looks (vertex storage buffers live in set 0, after the samplers: none here).
layout(std430, set = 0, binding = 0) readonly buffer Kinds { vec4 block_kind_rows[]; };

#include "engine_air3d_walk.glsl"
#include "engine_block3d_place.glsl"

const uint LOOK_ROWS = 4u;   // BLOCK3_GPU_LOOK_ROWS
const uint KIND_ROWS = 12u;  // BLOCK3_GPU_KIND_ROWS: the side's look, the top's, the bottom's
const float STATE_FACING = 1.0;   // BLOCK3_STATE_FACING
// The corner shading's four steps (ao 0 darkest .. 3 none), and the light's fall per step of 15 (both tuned).
const float AO_STEP[4] = float[4](0.45, 0.65, 0.83, 1.0);
const float LIGHT_FALL = 0.8;
// Block light's colour at full strength: a warm lamp's (tuned, HDR).
const vec3 BLOCK_LIGHT = vec3(1.6, 1.15, 0.7);

const vec3 FACE_NORMAL[6] = vec3[6](vec3(-1.0, 0.0, 0.0), vec3(1.0, 0.0, 0.0), vec3(0.0, -1.0, 0.0),
                                    vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, -1.0), vec3(0.0, 0.0, 1.0));

void main()
{
    uint a = in_packed.x, b = in_packed.y;
    vec3 local = vec3(float(a & 511u), float((a >> 9) & 511u), float((a >> 18) & 511u)) / 16.0;
    uint face = (a >> 27) & 7u;
    uint ao = a >> 30;
    uint kind = b & 0xFFFu, state = (b >> 12) & 15u, sky = (b >> 16) & 15u, light = (b >> 20) & 15u;
    uint kinds = uint(block_kind_rows.length()) / KIND_ROWS;
    kind = min(kind, max(kinds, 1u) - 1u);   // never read past the table (a cell from a newer table)
    // The face's look (block3_face_group): the top is +y, or the face a FACING kind faces; the bottom its
    // opposite (faces come in pairs, -a then +a: the opposite of f is f ^ 1); the rest, and a plant's planes, the
    // sides. A FACING kind's ends showing its second colour (a log's rings) is in the table's top and bottom.
    uint row = kind * KIND_ROWS;
    if (face < 6u) {
        uint up = block_kind_rows[row + 2u].z == STATE_FACING ? min(state, 5u) : 3u;
        row += face == up ? LOOK_ROWS : (face == (up ^ 1u) ? 2u * LOOK_ROWS : 0u);
    }
    vec4 colour = block_kind_rows[row], second = block_kind_rows[row + 1u];
    vec4 look = block_kind_rows[row + 2u];
    vec4 extra = block_kind_rows[row + 3u];   // xy: the shaded edge (0 for a liquid or a plant: the table says so)
    bool headed = (uint(look.w) & 4u) != 0u;   // flags 4: it has a second colour
    vec3 world = in_place.xyz + local;
    vec3 n = face < 6u ? FACE_NORMAL[face] : vec3(0.0, 1.0, 0.0);   // a plant is lit as the ground it stands on
    v_world = world;
    v_pattern = block3_pattern_place(in_place.xyz, block_row.yzw) + local;
    v_normal = n;
    bool plant = face >= 6u;
    // The sky term: the cell's openness to the sky (0.8 per step below 15) times the hour's factor; the sun is
    // let in only where the sky light is 3 or more (beyond the shadow maps' reach a cave would be sunlit).
    v_shade = vec3(plant ? 1.0 : AO_STEP[ao], pow(LIGHT_FALL, float(15u - sky)) * block_row.x, clamp(float(sky) / 3.0, 0.0, 1.0));
    v_rise = plant && ao == 2u ? 1.0 : 0.0;
    v_block_light = light > 0u ? BLOCK_LIGHT * pow(LIGHT_FALL, float(15u - light)) : vec3(0.0);
    v_colour = colour;
    v_second = vec4(second.rgb, second.a);
    v_edge = plant ? vec2(0.0) : extra.xy;
    v_look = vec4(look.x, look.y, float(face), float((headed ? 1u : 0u) | (uint(look.w) & 2u)));   // flags 2: a liquid's
    v_shadow = (sun_matrix[0] * vec4(world + n * shadow_bias.x, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(world + n * shadow_bias.y, 1.0)).xyz;
    v_air_in = air_to(world, v_air_through);
    gl_Position = view_projection * vec4(world, 1.0);
}
