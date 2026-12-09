// engine_ao3d.frag: AMBIENT OCCLUSION, worked out from the picture's depth
// (render3d/depth3d_ao.c). One triangle over a half-size target; each pixel
// answers "how much of the sky's soft light is shut out here by what is
// near?": 1 in the open, less in a corner, under a ball, between two
// things that nearly touch.
//
// WHY. The lit pass has the sun (with shadows) and an AMBIENT light that
// comes from everywhere and reaches every face alike. Real ambient light
// does not: a crease sees less of the sky than a tabletop. Without that,
// things seem to float and corners look flat. This pass estimates it from
// what the camera already has: every pixel's DEPTH.
//
// HOW (after McGuire's "Alchemy" estimator, simplified). The pixel's place
// P in the camera's own axes is rebuilt from its depth, and its normal N
// from its neighbours' places. Twelve other pixels are read on a spiral
// inside a disc that covers 'radius' metres at P's distance; each one's
// place Q gives a direction V = Q - P. If V points OUT of the surface
// (dot(N, V) > 0) and Q is within the radius, something stands there and
// hides part of the sky: it counts by how steeply it rises (the cosine
// between N and V) and fades out towards the radius. The spiral is turned
// by a different angle at each pixel, so twelve samples do not show as
// bands; the noise that trades them for is blurred away when the result is
// laid on the picture (engine_ao3d_apply.frag).
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

// The opaque picture, resolved: its ALPHA is each pixel's depth (near /
// distance ahead; 0 where nothing was drawn). Read texel by texel.
layout(set = 2, binding = 0) uniform sampler2D scene_map;

layout(set = 3, binding = 0) uniform Ao {
    vec4 view;    // x: tan(half the view across), y: tan(half the view up), z: the near plane, w: the radius (metres)
    vec4 shape;   // x: the strength, y, z: one picture pixel in uv, w: unused
};

const int   TAPS = 12;
const float GOLDEN = 2.39996323;   // the golden angle: a spiral whose points never line up
const float MAX_UV = 0.08;         // the disc never wider than this share of the picture (a thing against the lens)

float depth_at(vec2 uv) { return textureLod(scene_map, uv, 0.0).a; }

// A pixel's place in the camera's axes (x right, y up, z ahead), in metres.
vec3 place(vec2 uv, float depth)
{
    float z = view.z / depth;
    return vec3((uv.x * 2.0 - 1.0) * view.x * z, (1.0 - uv.y * 2.0) * view.y * z, z);
}

void main()
{
    float depth = depth_at(v_uv);
    if (depth <= 0.0) { out_color = vec4(1.0); return; }   // the sky: nothing to shade
    vec3 p = place(v_uv, depth);

    // The normal from the neighbours: across and down, each from the side
    // whose depth is nearer this pixel's (the other side may be another
    // thing altogether, across an edge).
    // Three pixels apart, not one: the depth is kept in a 16-bit float (the
    // picture's alpha), which holds about 1 part in 2000, so two pixels
    // next to each other on a slanted floor often read the SAME depth and
    // then jump: a normal from them would tilt back and forth in bands.
    vec2 dx = vec2(3.0 * shape.y, 0.0), dy = vec2(0.0, 3.0 * shape.z);
    float dl = depth_at(v_uv - dx), dr = depth_at(v_uv + dx), du = depth_at(v_uv - dy), dd = depth_at(v_uv + dy);
    vec3 ax = abs(dr - depth) < abs(dl - depth) ? place(v_uv + dx, max(dr, 1e-7)) - p : p - place(v_uv - dx, max(dl, 1e-7));
    vec3 ay = abs(dd - depth) < abs(du - depth) ? place(v_uv + dy, max(dd, 1e-7)) - p : p - place(v_uv - dy, max(du, 1e-7));
    vec3 n = normalize(cross(ax, ay));
    if (dot(n, p) > 0.0) n = -n;   // towards the eye

    // The disc's radius on the screen, in uv: 'radius' metres at this distance.
    float radius = view.w;
    vec2 reach = vec2(radius / (2.0 * view.x * p.z), radius / (2.0 * view.y * p.z));
    float shrink = min(1.0, MAX_UV / max(reach.x, 1e-6));
    reach *= shrink;
    radius *= shrink;
    if (reach.x < 1.5 * shape.y) { out_color = vec4(1.0); return; }   // too far away to resolve: open

    // A turn of its own for each pixel ("interleaved gradient noise", Jimenez).
    float turn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    float shut = 0.0;
    for (int i = 0; i < TAPS; i++) {
        float r = sqrt((float(i) + 0.5) / float(TAPS));
        float a = float(i) * GOLDEN + turn;
        vec2 uv = v_uv + vec2(cos(a), sin(a)) * r * reach;
        float d = depth_at(uv);
        if (d <= 0.0) continue;   // sky there: open
        vec3 v = place(uv, d) - p;
        float len = length(v);
        // How far Q stands out of the surface, less what the depth's own
        // coarseness can fake (a step of about 1 part in 700 of the
        // distance), as a cosine: 0 along the surface, 1 straight out of it.
        float rise = (dot(n, v) - 0.0015 * p.z) / max(len, 1e-5);
        // 0.15: a flat floor seen at a slant is not its own occluder (the
        // rebuilt normal is a little off); nothing counts beyond the radius.
        shut += max(rise - 0.15, 0.0) * smoothstep(radius, radius * 0.35, len);
    }
    float open = clamp(1.0 - shape.x * 3.4 * shut / float(TAPS), 0.0, 1.0);
    out_color = vec4(open, open, open, 1.0);
}
