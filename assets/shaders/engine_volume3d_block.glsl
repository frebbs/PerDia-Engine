// assets/shaders/engine_volume3d_block.glsl: the blocks a volume's shaders read
// (render3d/depth3d_volume.h). Not compiled alone (no #version): included by
// engine_volume3d.frag, engine_volume3d_up.frag and the two compute shaders,
// each defining VOLUME_UNIFORM_SET first (3 in a pixel shader, 2 in a compute
// shader: SDL_GPU's sets). Binding 0 is the first rows of the block Scene
// (Depth3FragmentUniforms in render3d/depth3d_internal.h; the rest is pushed
// and not read), binding 1 the block Volume (Depth3VolumeUniforms in
// render3d/depth3d_volume_internal.h), member for member.

layout(set = VOLUME_UNIFORM_SET, binding = 0) uniform Scene {
    vec4 eye_time;      // xyz: the camera
    vec4 fog;           // rgb: fog colour, a: density per metre
    vec4 sun_dir;       // xyz: towards the sun
    vec4 sun_color;     // rgb: what a white face square to the sun shows (its irradiance / PI)
    vec4 ambient;       // rgb: the light from everywhere
    vec4 sky_up;
    vec4 planet;
    vec4 planet_color;
    vec4 sky_kind;      // a: which sky
    vec4 shadow;        // x: one shadow-map texel, y: the shadow's strength (0: none)
    vec4 atmos;         // z: fog falloff per metre up, w: sun scatter
};

layout(set = VOLUME_UNIFORM_SET, binding = 1) uniform Volume {
    vec4 centre;        // xyz: the box's middle
    vec4 axis_x;        // xyz: its first axis (length 1), w: half its size along it
    vec4 axis_y;
    vec4 axis_z;
    vec4 march;         // x: brightness, y: density, z: one step (world units), w: the most steps
    vec4 surface;       // x: a SURFACE's level (0: a haze), y: its shine 0..1, z: its gloss 0..1
    vec4 surface_light; // x: the scene's studio strength, y: its highlight ceiling (0: none)
    vec4 kind;          // x: 0 glow, 1 medium; y: the ramp's stops (0: none); z: phase g; w: the scale (1, 2, 4)
    vec4 lighting;      // x: times the sun, y: times the ambient, z: 1 if the solids' shadow is read, w: lamps
    vec4 sun_way;       // xyz: towards the sun (length 1), w: 1 if the light texture was filled this frame
    vec4 lamp_at[3];    // xyz: where, w: its radius
    vec4 lamp_color[3]; // rgb
    vec4 ramp_at[2];    // the stops' numbers, four to a row
    vec4 ramp_color[8]; // rgba of each stop
    vec4 cam_right;     // xyz: right over the x scale, w: the near plane
    vec4 cam_up;        // xyz: up over the y scale
    vec4 cam_forward;   // xyz: forward
    vec4 grid;          // xy: the picture's pixels, zw: the marched grid's
    mat4 shadow_matrix[2];   // the sun's near and far shadow maps
};
