// assets/shaders/engine_field3d.glsl: a height field's block and its sums (render3d/depth3d_field.h)
// Included by engine_depth3d_field.vert and engine_depth3d_field.frag.
// THE INCLUDING FILE, before the #include line, declares the buffer of
// values ('readonly buffer Values { float value[]; }': its set and binding
// differ by stage) and defines FIELD_SET, the set of the block below (1 in
// a vertex shader, 3 in a fragment shader: SDL_GPU's rule for SPIR-V).
// render3d/depth3d_field.c does the same sums on the CPU (depth3_field_lift,
// _height_at, _caustic_at): change the two together.
// Not compiled alone (no #version).

// Depth3FieldUniforms in render3d/depth3d_field_internal.h, member for member (std140: all vec4).
layout(set = FIELD_SET, binding = 1) uniform Field {
    vec4 f_grid;         // x, y: the buffer's columns and rows; z, w: the first vertex drawn (i0, k0)
    vec4 f_window;       // x, y: vertices drawn each way; z: the cell; w: the look (0 water, 1 map, 2 the screen)
    vec4 f_place;        // x, y: world x, z of grid vertex (0, 0); z: the level; w: the height a unit of value
    vec4 f_lens;         // x: the lift's limit (0: linear); y: the floor's depth; z: the refractive index; w: the gloss
    vec4 f_floor;        // rgb: the floor; a: its lines' spacing (0: none)
    vec4 f_lines;        // rgb: the lines; a: the caustics' real lift a unit of value (0: the drawn lift)
    vec4 f_wall;         // rgb: the tank's sides
    vec4 f_absorb;       // rgb: taken a unit of path
    vec4 f_body;         // rgb: the water's own colour
    vec4 f_lamp;         // xyz: the lamp; w: 1 with a lamp
    vec4 f_lamp_light;   // rgb: its light on the water
    vec4 f_stops[4];     // the map's colours at 0, 1/3, 2/3, 1 of full
    vec4 f_map;          // x: full; y: glow
    vec4 f_screen;       // x: the screen's gap below a glass floor (0: an opaque floor); y: its reach; z: the frame's width
};

const float FIELD_CAUSTIC_MAX = 5.0;   // DEPTH3_FIELD_CAUSTIC_MAX (render3d/depth3d_field.h)

// The value at grid vertex g, clamped into the grid (never read outside the buffer).
float field_raw(ivec2 g)
{
    ivec2 n = max(ivec2(f_grid.xy), ivec2(1));
    g = clamp(g, ivec2(0), n - 1);
    return value[g.x + n.x * g.y];
}

// The lift of a value: linear, or levelling off at the limit (depth3_field_lift).
float field_lift(float v)
{
    float limit = f_lens.x;
    if (limit <= 0.0) return f_place.w * v;
    float s = v / limit;
    return f_place.w * limit * s * inversesqrt(1.0 + s * s);
}

float field_lifted(ivec2 g)
{
    return field_lift(field_raw(g));
}

// The lifted surface over the world point xz (without the level): the four
// vertices round it blended (bilinear).
float field_height(vec2 xz)
{
    vec2 t = (xz - f_place.xy) / f_window.z;
    vec2 i = floor(t), f = t - i;
    ivec2 a = ivec2(i);
    float h00 = field_lifted(a), h10 = field_lifted(a + ivec2(1, 0));
    float h01 = field_lifted(a + ivec2(0, 1)), h11 = field_lifted(a + ivec2(1, 1));
    return mix(mix(h00, h10, f.x), mix(h01, h11, f.x), f.y);
}

// The surface the light is bent by (the caustics' LENS) over xz: the real
// one, value x f_lines.a, when the field has one, else the drawn field_height.
float field_lens(vec2 xz)
{
    if (f_lines.a <= 0.0) return field_height(xz);
    vec2 t = (xz - f_place.xy) / f_window.z;
    vec2 i = floor(t), f = t - i;
    ivec2 a = ivec2(i);
    float h00 = field_raw(a), h10 = field_raw(a + ivec2(1, 0)), h01 = field_raw(a + ivec2(0, 1)), h11 = field_raw(a + ivec2(1, 1));
    return mix(mix(h00, h10, f.x), mix(h01, h11, f.x), f.y) * f_lines.a;
}

// THE CAUSTIC (depth3_field_caustic_at): how bright the floor is at q (world
// xz) against flat water, the light falling through the surface point
// q - shift when the water is flat ('shift': how far a slanted light moves
// sideways on its way down). A ray through a slope leans towards the
// uphill side by about the slope times (1 - 1/n), so the light through
// surface point x lands at x + kd grad h, kd = depth (1 - 1/n); where that
// map squeezes an area the light, which is conserved, is brighter by
// 1 / det(1 + kd H), H the second derivatives. The surface point is found
// by one step back along the slope.
float field_caustic_at(vec2 p, float kd)
{
    float c = f_window.z;
    vec2 ex = vec2(c, 0.0), ez = vec2(0.0, c);
    vec2 grad = vec2(field_lens(p + ex) - field_lens(p - ex), field_lens(p + ez) - field_lens(p - ez)) / (2.0 * c);
    vec2 s = p - kd * grad;
    float h = field_lens(s), cc = c * c;
    float hxx = (field_lens(s + ex) + field_lens(s - ex) - 2.0 * h) / cc;
    float hzz = (field_lens(s + ez) + field_lens(s - ez) - 2.0 * h) / cc;
    float hxz = (field_lens(s + ex + ez) - field_lens(s + ex - ez) - field_lens(s - ex + ez) + field_lens(s - ex - ez)) / (4.0 * cc);
    float det = (1.0 + kd * hxx) * (1.0 + kd * hzz) - kd * kd * hxz * hxz;
    return 1.0 / max(abs(det), 1.0 / FIELD_CAUSTIC_MAX);
}

float field_caustic(vec2 q, vec2 shift)
{
    return field_caustic_at(q - shift, f_lens.y * (1.0 - 1.0 / f_lens.z));
}

// Whether xz lies in the window drawn, grown by 'grow' each way.
bool field_in_window(vec2 xz, float grow)
{
    vec2 lo = f_place.xy + f_grid.zw * f_window.z;
    vec2 hi = lo + (f_window.xy - 1.0) * f_window.z;
    return all(greaterThanEqual(xz, lo - grow)) && all(lessThanEqual(xz, hi + grow));
}

// THE SCREEN under a glass floor (f_screen.x > 0; depth3_field_screen_light):
// the light at screen point q (world xz) as a share of the lamp's light on
// the water. The water counts as depth / n of air on the way down (the
// paraxial apparent depth); a lamp at H over the water spreads the picture
// M = (H + depth / n + gap) / H times, so the share is 1 / M^2 and the lens
// kd / M strong, kd = (n - 1)(depth / n + gap): out of the water every tilt
// grows n times. 'lean': with no lamp, the sun's slant (its direction's
// xz over its y). 'through': the light came through the water (absorbed on
// the way); otherwise the frame's shadow (0) or the light falling past it.
float field_screen_share(vec2 q, vec2 lean, out bool through)
{
    float n = f_lens.z, gap = f_screen.x;
    float seen = f_lens.y / n + gap, straight = f_lens.y + gap;
    float m = 1.0, m_direct = 1.0;
    vec2 p, p_direct;
    if (f_lamp.w > 0.5) {
        float h = max(f_lamp.y - f_place.z, 1e-3);
        m = (h + seen) / h;
        m_direct = (h + straight) / h;
        p = f_lamp.xz + (q - f_lamp.xz) / m;
        p_direct = f_lamp.xz + (q - f_lamp.xz) / m_direct;
    } else {
        p = q - lean * seen;
        p_direct = q - lean * straight;
    }
    through = field_in_window(p, 0.0);
    if (through) return field_caustic_at(p, (n - 1.0) * seen / m) / (m * m);
    if (field_in_window(p_direct, f_screen.z)) return 0.0;
    return 1.0 / (m_direct * m_direct);
}
