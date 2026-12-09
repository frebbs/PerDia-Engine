// assets/shaders/engine_depth3d.frag: lighting for the depth-buffered 3D pass (render3d/depth3d.h)
// Runs once per pixel of every face. The colour is the surface's albedo
// lit by a soft sky light from above, a sun, and any number of point and
// spot lights (render3d/depth3d_lights.h: the view is cut into boxes, and a
// pixel loops only over the lights listed for its own box), plus the
// surface's own glow (emissive, may go above 1 for the bloom; a mesh's
// instance may give it a colour of its own, v_glow),
// faded into the fog with distance. A PATTERN number picks fine surface
// detail drawn here per pixel: panel seams, floor grating, flowing lava,
// rock, dust, hull plating, glowing glass, or the sky (the starry one of
// space, or a planet's: a gradient from the horizon to the zenith, the sun
// and a ringed planet, drifting clouds; in either, a black hole if the
// scene has one: engine_blackhole3d.glsl). Over that, a face may have a
// DETAIL picture (grime, scratches, grain: render3d/depth3d_detail.c) projected from
// its world position along the three axes, shading its colour a little
// round 1.0 and tilting its normal a little (surface_detail). A face may
// instead name a textured SURFACE (render3d/depth3d_surface.h): its colour,
// relief, shine and glow are then read from pictures laid over it by its
// world position (surface_material), and the pattern is not drawn. Patterns,
// details and surfaces are PLACED by v_pattern: the world point, or for an ANCHORED mesh
// (render3d/depth3d_mesh.h) the mesh's own vertex, so they ride with it;
// everything about light and air (the sun, shadows, lamps, fog, clouds, the
// sky) stays on the world point v_world. The SUN's light
// is taken away where the shadow map (render3d/depth3d_shadow.c) says something
// stands between the point and the sun, and where a cloud's shadow passes;
// the lamps and the ambient light stay. The fog is thicker low down (height
// fog) and glows with the sun's colour looking towards it. Output: HDR, not
// premultiplied (alpha is 1: the pass is opaque; in a frame with blended
// quads it is the pixel's depth instead, engine_lit3d.glsl's opaque_alpha). The sizes and
// colours inside the patterns and the sky are the game's LOOK (Depth3Look,
// the look_ uniforms), not numbers here.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec3 v_albedo;
layout(location = 3) in vec3 v_material;   // x: emissive strength, y: pattern, z: see-through 0..1 (2..3: a veil's, VEIL)
layout(location = 4) in vec3 v_shadow;     // the point on the sun's NEAR shadow map (engine_depth3d.vert)
layout(location = 5) in vec3 v_shadow_far; // ... and on the FAR one
layout(location = 6) in vec3 v_glow;       // a glow of its own colour, added unlit (an instance's glow colour; else 0)
layout(location = 7) in vec4 v_pattern;    // xyz: where patterns are placed (v_world, or an anchored mesh's own point), w: 1 anchored
layout(location = 8) in vec3 v_pattern_normal;   // the normal in that space: picks the pattern's axes
layout(location = 9) in vec3 v_air_in;        // a planet's air between the eye and here: its light (the vertices' walks) ...
layout(location = 10) in vec3 v_air_through;  // ... and the share of the face seen through it (engine_air3d_walk.glsl)

// The detail pictures, one per layer (render3d/depth3d_detail.c): r the grey (0.5:
// no change), g and b its slope across and down (0.5: flat). Sampler 1, after the
// shadow map (engine_lit3d.glsl's sampler 0).
layout(set = 2, binding = 1) uniform sampler2DArray detail_map;
// THE SKY'S CUBE MAP (render3d/depth3d_reflect.c): the sky round the eye, six
// faces with their mipmaps (each a blurrier copy), read along a reflected ray
// by shiny faces. Sampler 2. A 1-texel stand-in while none is made (reflect_info.x 0).
layout(set = 2, binding = 2) uniform samplerCube sky_cube;

// THE TEXTURED SURFACES (render3d/depth3d_surface.c), one per layer of two
// array textures: surface_colour's r, g, b the albedo; surface_map's r, g the
// normal's lean along u and v (128 of 255: none), b how much the texel
// shines, a how much it glows. Samplers 3 and 4; each a 1-texel stand-in
// until a game loads surfaces.
layout(set = 2, binding = 3) uniform sampler2DArray surface_colour;
layout(set = 2, binding = 4) uniform sampler2DArray surface_map;

layout(location = 0) out vec4 out_color;

// The shadow map, the lights, the block Scene, the fog, the sun's shadow,
// the dither, the lamps' light and the highlights: shared with
// engine_depth3d_model.frag. The two storage buffers come after this
// shader's five samplers.
#define LIT3D_LAMPS 5
#define LIT3D_CLUSTERS 6
#include "engine_lit3d.glsl"

// Each surface's look (Depth3SurfaceUniforms in render3d/depth3d_surface.c):
// the fragment shader's second block.
layout(set = 3, binding = 1) uniform Surfaces {
    vec4 surface_place[32];   // surface 1, 2...: x repeats a metre (<= 0: not loaded), y relief, z shine, w gloss
    vec4 surface_glow[8];     // their glow's strength, four to a row
};

// A PLANET'S SEA (render3d/depth3d_sea.h): the block Sea, the fragment
// shader's third, and what is below the sea seen through the water.
#include "engine_sea3d.glsl"

// Natural ground's close-up detail (render3d/depth3d_ground.h): the block
// 'Ground' (the fourth) and ground_detail, called from main below.
#include "engine_ground3d.glsl"


const float PATTERN_PLAIN   = 0.0;
const float PATTERN_PANELS  = 1.0;
const float PATTERN_GRATING = 2.0;
const float PATTERN_LAVA    = 3.0;
const float PATTERN_ROCK    = 4.0;
const float PATTERN_SKY     = 5.0;
const float PATTERN_STRIPES = 6.0;
const float PATTERN_SAND    = 7.0;
const float PATTERN_HULL    = 8.0;
const float PATTERN_GLASS   = 9.0;

// A vertex's material code (depth3_material_code): pattern + 16 x detail
// + 256 x the detail's strength step (63 steps to 2.0) + 16384 x the SHINE
// (depth3_material_shine: its strength 0..7, plus 8 x its gloss 0..7); or,
// in the shine's place, 64 + a SURFACE's number 1..32 (depth3_material_surface); and + 2^21
// for the NIGHT flag (depth3_material_night, render3d/depth3d_air.h).
const float CODE_DETAIL   = 16.0;
const float CODE_STRENGTH = 256.0;
const float STRENGTH_STEP = 2.0 / 63.0;
const float CODE_SHINE    = 16384.0;
const float SURFACE_FLAG  = 64.0;   // DEPTH3_CODE_SURFACE / DEPTH3_CODE_SHINE
const float MAX_SURFACES  = 32.0;   // DEPTH3_MAX_SURFACES
const float CODE_NIGHT    = 2097152.0;   // DEPTH3_CODE_NIGHT: + 2^21, the glow by night only

const float VEIL = 2.0;   // DEPTH3_VEIL: a veil's see-through is stored as VEIL + 0..1

// The face's two surface coordinates: the pattern position seen along the
// normal's strongest axis (a wall facing east uses z and y, a floor x and z).
// Both in the pattern's space (v_pattern, v_pattern_normal).
vec2 surface_uv(vec3 p, vec3 n)
{
    vec3 a = abs(n);
    if (a.y >= a.x && a.y >= a.z) return p.xz;
    if (a.x >= a.z) return p.zy;
    return p.xy;
}

// 1 on a thin line where 'uv / size' crosses a whole number, 0 elsewhere,
// anti-aliased by the pixel's footprint (fwidth): lines stay one pixel
// crisp near and far, the "vector" detail of the look.
float grid_line(vec2 uv, float size, float width)
{
    vec2 g = uv / size;
    vec2 w = fwidth(g);
    vec2 d = abs(fract(g - 0.5) - 0.5) / max(w, vec2(1e-5));
    float line = 1.0 - min(min(d.x, d.y) / width, 1.0);
    return line;
}

// A direction 't' along the surface in the PATTERN's space, carried into the
// world: the pixel's steps across and down are known in both spaces ('dpx',
// 'dpy' of the pattern point; 'dwx', 'dwy' of the world point), and within
// one triangle the two are related by one linear map (the instance's), so
// 't' written as a x dpx + b x dpy (solved by least squares: a 2 x 2 system)
// is a x dwx + b x dwy in the world. Kept at t's length, so a scaled copy
// tilts as much as one at scale 1. Seen edge-on (no area): none.
vec3 pattern_to_world(vec3 t, vec3 dpx, vec3 dpy, vec3 dwx, vec3 dwy)
{
    float xx = dot(dpx, dpx), xy = dot(dpx, dpy), yy = dot(dpy, dpy);
    float det = xx * yy - xy * xy;
    if (det <= 1e-6 * xx * yy || det <= 0.0) return vec3(0.0);
    float tx = dot(t, dpx), ty = dot(t, dpy);
    vec3 world = dwx * ((tx * yy - ty * xy) / det) + dwy * ((ty * xx - tx * xy) / det);
    float len = length(world);
    return len > 1e-12 ? world * (length(t) / len) : vec3(0.0);
}

// SURFACE DETAIL. The picture 'layer' read three times, projected along
// x, y and z from the pattern point 'p' ('scale' repeats a metre), each
// weighted by how much the face looks along that axis in the pattern's space
// ('pn', to the 4th power: a wall or a floor uses one, a slant blends two).
// Pictures stand upright on walls (their top up). The derivatives of p
// ('dpx', 'dpy') are taken once, before any branch, so the GPU picks the
// right mipmap in all of them. Returns the shade (1 + strength x (grey -
// 0.5) / 2: about 6 % lighter or darker at one standard deviation of the
// picture, at strength 1) and tilts the world normal 'n' by the picture's
// slope times 'bump'; for an anchored mesh ('anchored') the slope, found in
// the mesh's space, is carried into the world first (pattern_to_world, with
// the world point's steps 'dwx', 'dwy'); otherwise pn is n and it is used as is.
float surface_detail(vec3 p, vec3 dpx, vec3 dpy, inout vec3 n, vec3 pn, bool anchored, vec3 dwx, vec3 dwy,
                     float layer, float scale, float strength, float bump)
{
    vec3 w = pow(abs(pn), vec3(4.0));
    w /= max(w.x + w.y + w.z, 1e-5);
    vec3 q = p * scale, qx = dpx * scale, qy = dpy * scale;
    float grey = 0.0;
    vec3 slope = vec3(0.0);
    if (w.x > 0.02) {   // a wall facing east or west: across = z, down = -y
        vec4 t = textureGrad(detail_map, vec3(q.z, -q.y, layer), vec2(qx.z, -qx.y), vec2(qy.z, -qy.y));
        grey += w.x * t.r;
        slope += w.x * vec3(0.0, -(t.b - 0.5), t.g - 0.5);
    }
    if (w.y > 0.02) {   // a floor or a ceiling: across = x, down = z
        vec4 t = textureGrad(detail_map, vec3(q.x, q.z, layer), qx.xz, qy.xz);
        grey += w.y * t.r;
        slope += w.y * vec3(t.g - 0.5, 0.0, t.b - 0.5);
    }
    if (w.z > 0.02) {   // a wall facing north or south: across = x, down = -y
        vec4 t = textureGrad(detail_map, vec3(q.x, -q.y, layer), vec2(qx.x, -qx.y), vec2(qy.x, -qy.y));
        grey += w.z * t.r;
        slope += w.z * vec3(t.g - 0.5, -(t.b - 0.5), 0.0);
    }
    // Only the slope along the surface tilts it (the part along n would not).
    if (anchored) {
        n = normalize(n - pattern_to_world(slope - pn * dot(slope, pn), dpx, dpy, dwx, dwy) * bump);
    } else {
        n = normalize(n - (slope - n * dot(slope, n)) * bump);
    }
    return 1.0 + strength * (grey - 0.5) * 0.5;
}

// One reading of a surface's two pictures at 'uv' ('dx', 'dy': uv's steps to
// the next pixel across and down, for the mipmaps), weighted by 'w' and
// added to 'colour' and 'mat'; the texel's lean is carried into the space
// the surface is placed in along 't' (the way u grows) and 'b' (the way v
// grows) and added to 'lean'. A byte of 128 is "no lean": exactly 0.
void surface_read(vec2 uv, vec2 dx, vec2 dy, float layer, float w, vec3 t, vec3 b,
                  inout vec3 colour, inout vec4 mat, inout vec3 lean)
{
    vec4 m = textureGrad(surface_map, vec3(uv, layer), dx, dy);
    colour += w * textureGrad(surface_colour, vec3(uv, layer), dx, dy).rgb;
    mat += w * m;
    vec2 l = (m.rg * 255.0 - 128.0) / 127.0;
    lean += w * (t * l.x + b * l.y);
}

// A TEXTURED SURFACE (render3d/depth3d_surface.h). There are no texture
// coordinates in a vertex: the place in the pictures is the pattern point
// 'p' itself, seen along an axis, in repeats ('place.x' a metre). A wall
// facing east or west is read by (z, y), a floor or a ceiling by (x, z), a
// wall facing north or south by (x, y): u always to the right as the face
// is seen from outside, the picture's top up on a wall, north on a floor
// and south on a ceiling (the same arithmetic as depth3_surface_uv, so two
// faces side by side continue each other). A face square to an axis takes
// that one reading; a slanted one blends two or three, weighted by how much
// it looks along each axis ('pn' to the 8th power: a narrow blend, so few
// pixels pay for more than one). 'layer' is the surface's layer in both
// arrays. The RELIEF: each reading's lean is turned into the frame of that
// reading (depth3_surface_frame), the readings are blended, what points
// along the normal is taken off (it would not tilt the face), and the rest
// leans the world normal 'n' as engine_depth3d_model.frag leans a model's;
// for an anchored mesh it is carried from the mesh's space into the world
// first (pattern_to_world). Returns the colour; 'mat': b the shine, a the glow.
vec3 surface_material(vec3 p, vec3 dpx, vec3 dpy, inout vec3 n, vec3 pn, bool anchored, vec3 dwx, vec3 dwy,
                      float layer, vec4 place, out vec4 mat)
{
    vec3 w = pow(abs(pn), vec3(8.0));
    w *= step(vec3(0.02 * (w.x + w.y + w.z)), w);   // a reading that would add under 2 % is left out ...
    w /= max(w.x + w.y + w.z, 1e-9);                // ... and the rest shared out again
    vec3 s = vec3(pn.x < 0.0 ? -1.0 : 1.0, pn.y < 0.0 ? -1.0 : 1.0, pn.z < 0.0 ? -1.0 : 1.0);
    vec3 q = p * place.x, qx = dpx * place.x, qy = dpy * place.x;
    vec3 colour = vec3(0.0), lean = vec3(0.0);
    mat = vec4(0.0);
    if (w.x > 0.0) {   // a wall facing east or west: u = z (mirrored facing west), v = -y
        surface_read(vec2(s.x * q.z, -q.y), vec2(s.x * qx.z, -qx.y), vec2(s.x * qy.z, -qy.y), layer, w.x,
                     vec3(0.0, 0.0, s.x), vec3(0.0, -1.0, 0.0), colour, mat, lean);
    }
    if (w.y > 0.0) {   // a floor: u = x, v = -z; a ceiling: v = z
        surface_read(vec2(q.x, -s.y * q.z), vec2(qx.x, -s.y * qx.z), vec2(qy.x, -s.y * qy.z), layer, w.y,
                     vec3(1.0, 0.0, 0.0), vec3(0.0, 0.0, -s.y), colour, mat, lean);
    }
    if (w.z > 0.0) {   // a wall facing north or south: u = -x (mirrored facing south), v = -y
        surface_read(vec2(-s.z * q.x, -q.y), vec2(-s.z * qx.x, -qx.y), vec2(-s.z * qy.x, -qy.y), layer, w.z,
                     vec3(-s.z, 0.0, 0.0), vec3(0.0, -1.0, 0.0), colour, mat, lean);
    }
    lean *= place.y;
    vec3 along = lean - pn * dot(lean, pn);
    float up = max(sqrt(max(1.0 - dot(along, along), 0.0)), 0.05);
    if (anchored) along = pattern_to_world(along, dpx, dpy, dwx, dwy);
    n = normalize(n * up + along);
    return colour;
}

// ---- THE SPACE SKY (SKY_SPACE) ---------------------------------------------
// Everything in it is a function of the direction alone (length 1), so it
// is the same however far away the sky box is drawn, and never moves as
// the eye moves.

// Smooth value noise in 3D: by direction, so there is no seam round the sky.
float noise3(vec3 p)
{
    vec3 i = floor(p), f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    float x00 = mix(hash3(i), hash3(i + vec3(1, 0, 0)), u.x);
    float x10 = mix(hash3(i + vec3(0, 1, 0)), hash3(i + vec3(1, 1, 0)), u.x);
    float x01 = mix(hash3(i + vec3(0, 0, 1)), hash3(i + vec3(1, 0, 1)), u.x);
    float x11 = mix(hash3(i + vec3(0, 1, 1)), hash3(i + vec3(1, 1, 1)), u.x);
    return mix(mix(x00, x10, u.y), mix(x01, x11, u.y), u.z);
}

// Five octaves of noise3, each twice as fine and half as strong. About
// 0..1, mostly near 0.5.
float fbm3(vec3 p)
{
    float sum = 0.0, amp = 0.5;
    for (int i = 0; i < 5; i++) {
        sum += amp * noise3(p);
        p = p * 2.07 + vec3(13.7, 5.1, 9.9);
        amp *= 0.5;
    }
    return sum;
}

// A star's colour for a random 0..1: hot blue-white, white, yellow, orange,
// red in the shares real stars of the naked eye roughly have, pulled
// towards white by 1 - spread.
vec3 star_tint(float t, float spread)
{
    vec3 c = t < 0.12 ? vec3(0.62, 0.74, 1.0)
           : t < 0.45 ? vec3(0.86, 0.9, 1.0)
           : t < 0.7  ? vec3(1.0, 0.96, 0.88)
           : t < 0.9  ? vec3(1.0, 0.82, 0.6)
           :            vec3(1.0, 0.64, 0.45);
    return mix(vec3(1.0), c, spread);
}

// ONE LAYER OF STARS. The sky is seen as a cube round the eye; each face is
// cut into n x n cells, and a cell holds a star with chance 'share', at a
// random place inside it, with a random brightness (few bright, many faint)
// and colour. A star is drawn as a round spot whose width is set by 'pix',
// the angle one pixel covers: it stays a point a pixel or two across at
// 1080p or 4K, and is smooth (no stair-steps, no shimmer as the view turns).
// The 2 x 2 cells nearest the point are looked at (this one and its
// neighbours on the near side): a star in any other cell is at least half a
// cell away, so each star's light is faded smoothly to nothing by half a
// cell (its halo's far tail; the spot is a pixel or two): no star is ever
// cut off by the search (one near a FACE's edge can be: rare and faint).
vec3 star_layer(vec3 dir, float n, float share, float seed, float bright, float pix)
{
    vec3 a = abs(dir);
    vec3 face, ua, va;
    float m;
    if (a.x >= a.y && a.x >= a.z) { m = a.x; face = vec3(sign(dir.x), 0, 0); ua = vec3(0, 1, 0); va = vec3(0, 0, 1); }
    else if (a.y >= a.z)          { m = a.y; face = vec3(0, sign(dir.y), 0); ua = vec3(1, 0, 0); va = vec3(0, 0, 1); }
    else                          { m = a.z; face = vec3(0, 0, sign(dir.z)); ua = vec3(1, 0, 0); va = vec3(0, 1, 0); }
    vec2 uv = vec2(dot(dir, ua), dot(dir, va)) / m;   // -1..1 across the face
    vec2 cell_at = (uv * 0.5 + 0.5) * n;
    vec2 home = floor(cell_at);
    vec2 first = home - step(fract(cell_at), vec2(0.5));   // the nearer neighbours: left or right, below or above
    float face_id = dot(face, vec3(1.0, 2.0, 3.0));    // -3..3: a different sky on each face
    float sigma = pix * 0.65;                          // the spot's width: about a pixel
    float reach = 1.0 / n;                             // half a cell, as an angle (a face's half-width is 1 at its middle)
    vec3 sum = vec3(0.0);
    for (int j = 0; j <= 1; j++) {
        for (int i = 0; i <= 1; i++) {
            vec2 c = first + vec2(i, j);
            if (c.x < 0.0 || c.y < 0.0 || c.x >= n || c.y >= n) continue;
            vec3 key = vec3(c, face_id * 977.0 + seed);
            float h = hash3(key);
            if (h >= share) continue;
            vec2 at = (c + vec2(hash3(key + 11.3), hash3(key + 27.1))) / n * 2.0 - 1.0;
            vec3 s = normalize(face + ua * at.x + va * at.y);
            vec3 off = dir - s;
            float d2 = dot(off, off);                  // the angle to the star, squared (small angles)
            float b = pow(h / share, 6.0);             // 0..1: most stars faint, a few bright
            float spot = exp(-d2 / (2.0 * sigma * sigma));
            float halo = b * b * exp(-sqrt(d2) / (pix * 2.5)) * 0.12;   // the brightest bleed a little
            float fade = 1.0 - smoothstep(0.6 * reach, reach, sqrt(d2));  // gone by half a cell (see above)
            sum += star_tint(hash3(key + 41.9), look_galaxy_core.w) * bright * (0.012 + b) * (spot + halo) * fade;
        }
    }
    return sum;
}

#include "engine_blackhole3d.glsl"
#include "engine_wormhole3d.glsl"

// One galaxy's sky, seen along 'd' (length 1; 'pix' the angle a pixel
// covers there): the band of the galaxy round the sky (its plane square to
// 'axis', 'width' its half thickness), brightest towards 'core', clumpy,
// crossed by dark dust lanes; NEBULAE ('neb1', 'neb2' their two colours,
// 'cover' how much of the sky they take); and three layers of STARS
// ('stars' their brightness), the finest denser along the band. 'seed'
// moves every pattern, so another seed is another sky. This side's sky and
// the far side of a wormhole are both drawn by it.
vec3 deep_sky(vec3 d, float pix, vec3 axis, float width, vec3 core_dir, vec3 tint, vec3 neb1, vec3 neb2, float cover,
              float stars, float seed)
{
    vec3 color = vec3(0.0);
    float lat = dot(d, axis) / width;                   // 0 in the plane, 1 at the band's edge
    float band = exp(-lat * lat);
    // Its clumps and dust (ten octaves of noise) only where the band adds
    // anything that shows: most of the sky is far from it.
    if (band > 1e-4) {
        float core = pow(dot(d, core_dir) * 0.5 + 0.5, 3.0);
        float clumps = fbm3(d * 5.0 + seed);
        float dust = smoothstep(0.42, 0.72, fbm3(d * 11.0 + 3.1 + seed)) * exp(-lat * lat * 4.0);
        float milky = band * (0.25 + clumps * clumps * 1.6) * (0.35 + 1.6 * core) * (1.0 - look_galaxy_axis.w * dust);
        color += tint * milky;
    }
    // NEBULAE: a few soft clouds, wisps inside them, blending between the two colours.
    if (cover > 0.0) {
        float where = smoothstep(0.66 - 0.2 * cover, 0.8, fbm3(d * 1.6 + 7.0 + seed));
        if (where > 0.0) {   // the wisps and the colour (ten octaves) only inside a cloud
            float wisps = fbm3(d * 6.5 + 1.3 + seed);
            vec3 neb = mix(neb1, neb2, smoothstep(0.35, 0.65, fbm3(d * 2.7 + 5.5 + seed)));
            color += neb * where * wisps * wisps * 4.0;
        }
    }
    float share = look_space.a;
    color += look_stars.rgb * stars * (star_layer(d, 40.0, share * 0.6, 1.0 + seed, look_stars.a, pix)
                                     + star_layer(d, 110.0, share * 0.5, 2.0 + seed, look_stars.a * 0.3, pix)
                                     + star_layer(d, 260.0, min(share * (0.4 + 3.0 * band), 0.95), 3.0 + seed, look_stars.a * 0.15, pix));
    return color;
}

// The sky: space's black, this galaxy's sky (deep_sky), the sun's disc and
// glare, and a planet. The far sky is read along the ray the black hole bent
// ('im.bent', 'dir' itself with no hole) and then the wormhole ('wi', from
// im.bent: with both, the hole's bending is taken first), hidden by the
// hole's shadow and seen through its disc; through the wormhole's sphere,
// the other galaxy's sky is read instead. The sun and the planet are near
// the eye and are not bent.
vec3 sky(vec3 dir, HoleImage im, WormImage wi)
{
    vec3 color = look_space.rgb;
    // The angle one pixel covers here: how the screen's pixels step across
    // the sky (fwidth: the change of the far sky's direction to the next
    // pixel across and down; large where the hole or the wormhole bends it sharply).
    vec3 far_dir = wi.bent;
    float pix = max(length(fwidth(far_dir)), 1e-6);
    float pix_eye = max(length(fwidth(dir)), 1e-6);   // the same along the unbent ray (the sun's edge)

    if (wi.far < 1.0) {
        color += (1.0 - wi.far) * deep_sky(far_dir, pix, look_galaxy_axis.xyz, look_galaxy.a, look_galaxy_core.xyz,
                                           look_galaxy.rgb, look_nebula.rgb, look_nebula2.rgb, look_nebula.a, 1.0, 0.0);
    }
    // THROUGH THE WORMHOLE: the other galaxy's sky (seed 17: other stars).
    if (wi.far > 0.0) {
        color += wi.far * deep_sky(far_dir, pix, worm_far_axis.xyz, worm_far.a, worm_far_core.xyz, worm_far.rgb,
                                   worm_nebula.rgb, worm_nebula.gbr, worm_nebula.a, worm_far_axis.w, 17.0);
    }
    color += wi.glow;

    // THE BLACK HOLE: its shadow and its disc over the far sky.
    color = color * (1.0 - im.shadow) * im.through + im.light;

    // THE SUN: a disc (its edge smoothed over a pixel) and the glare round
    // it, in the scene's sun colour; bloom spreads the rest.
    float sun_r = look_sun.x;
    if (sun_r > 0.0) {
        float sun_angle = acos(clamp(dot(dir, sun_dir.xyz), -1.0, 1.0));
        float disc = 1.0 - smoothstep(sun_r - pix_eye, sun_r + pix_eye, sun_angle);
        float glare = exp(-sun_angle / (sun_r * 3.0)) * 0.6 + exp(-sun_angle * 5.0) * 0.06;
        color += sun_color.rgb * (look_sun.z * disc + look_sun.y * glare);
    }

    // The planet: a lit disc with a soft atmosphere round its edge (radius
    // 0: no planet, and nothing to work out).
    if (planet.w <= 0.0) return color;
    float cos_angle = dot(dir, normalize(planet.xyz));
    float angle = acos(clamp(cos_angle, -1.0, 1.0));
    float r = planet.w;
    if (angle < r) {
        // A point on the disc, lit from the sun's side.
        vec3 toward = normalize(planet.xyz);
        vec3 offset = (dir - toward * cos_angle) / max(sin(r), 1e-4);   // -1..1 across the disc
        float z = sqrt(max(0.0, 1.0 - dot(offset, offset)));
        vec3 normal = normalize(offset - toward * z);
        float lit = clamp(dot(normal, sun_dir.xyz) * 0.9 + 0.1, 0.0, 1.0);
        float bands = 0.75 + 0.25 * noise2(vec2(offset.y * 9.0, offset.x * 2.0 + offset.y * 3.0));
        color = planet_color.rgb * lit * bands;
    }
    float glow = exp(-max(angle - r, 0.0) * 40.0) * 0.6;
    color += planet_color.rgb * vec3(0.6, 0.8, 1.2) * glow * 0.35;
    return color;
}

// A planet's sky, looking along 'dir' (length 1): the fog colour at the
// horizon rising to the zenith's colour overhead, a black hole beyond the
// air ('im'), a ringed planet seen through the air, the sun's glow and
// disc, and haze along the horizon so far things, fogged to the same
// colour, meet the sky without a seam.
vec3 sky_atmosphere(vec3 dir, HoleImage im)
{
    vec3 horizon = fog_tint(dir);
    float up = clamp(dir.y, 0.0, 1.0);
    vec3 color = mix(horizon, sky_kind.rgb, pow(up, 0.55));
    vec3 sun = sun_dir.xyz;
    float to_sun = max(dot(dir, sun), 0.0);
    // The air round the sun is warmer and brighter, low in the sky most.
    color += sun_color.rgb * (pow(to_sun, 6.0) * 0.18 + pow(to_sun, 40.0) * 0.25) * (1.0 - 0.5 * up);
    // The black hole beyond the air: the air's colour is light scattered IN
    // FRONT of it, so it is not bent. On purpose: the shadow still takes
    // away half of that colour (a real one would vanish by day, as the dark
    // side of the moon does) so it reads as a dusky hole in a day sky and a
    // black one at night. The disc's light comes through the air as the
    // planet's does (less near the horizon): bright, HDR, it is not washed
    // out by day and is the brightest thing in the night sky.
    float air_hole = mix(0.45, 0.85, smoothstep(0.0, 0.5, dir.y));
    color = color * (1.0 - 0.5 * im.shadow * im.through) + im.light * air_hole;

    // The planet: a sphere one unit away (only directions matter), radius
    // sin(angular radius). Where along 'dir' its surface and its ring plane are.
    vec3 c = normalize(planet.xyz);
    float r = sin(planet.w);
    float along = dot(dir, c);
    float disc = along * along - (1.0 - r * r);   // > 0: the ray meets the sphere
    float t_sphere = along - sqrt(max(disc, 0.0));
    float air = mix(0.45, 0.85, smoothstep(0.0, 0.5, dir.y));   // how much of it shows through the air
    if (planet.w > 0.0 && along > 0.0) {
        float edge = smoothstep(0.0, max(fwidth(disc) * 1.5, 1e-6), disc);
        if (edge > 0.0) {
            vec3 n = (dir * t_sphere - c) / r;   // the surface's normal
            float lit = clamp(dot(n, sun) * 1.1 + 0.05, 0.0, 1.0);
            vec3 ring_axis = normalize(look_ring.xyz);
            float lat = dot(n, ring_axis);
            float bands = 0.72 + 0.18 * sin(lat * 23.0 + noise2(vec2(lat * 6.0, n.x * 2.0)) * 3.0)
                        + 0.10 * noise2(vec2(lat * 40.0, n.z * 3.0));
            vec3 body = planet_color.rgb * bands * lit * 1.4;
            color = mix(color, color * 0.75 + body * air, edge);
        }
        // The rings: a flat band (look_ring2: 1.35..2.35 radii) round it, across the ring axis.
        vec3 axis = normalize(look_ring.xyz);
        float inner = look_ring2.x, outer = look_ring2.y;
        float dn = dot(dir, axis);
        float t_ring = dot(c, axis) / (abs(dn) > 1e-5 ? dn : 1e-5);
        float rr = length(dir * t_ring - c) / r;
        bool behind = disc > 0.0 && t_ring > t_sphere;
        if (t_ring > 0.0 && rr > inner && rr < outer && !behind) {
            float density = 0.55 + 0.45 * noise2(vec2(rr * 22.0, 0.5));
            density *= smoothstep(inner, inner + 0.1, rr) * (1.0 - smoothstep(outer - 0.15, outer, rr));
            density *= 1.0 - 0.8 * smoothstep(0.03, 0.0, abs(rr - look_ring.w));   // a gap
            vec3 ring = mix(planet_color.rgb, vec3(1.0, 0.9, 0.8), 0.4) * 0.8;
            color = mix(color, color * 0.8 + ring * air, density * 0.7);
        }
    }
    // The sun's disc, bright enough to bloom, in a tight glowing halo; none
    // when the look's sun_disc is 0 (the scene's light is then no sun: a
    // black hole's disc, a lamp-lit night; engine 0.60).
    float sun_shown = look_sun.z > 0.0 ? 1.0 : 0.0;
    float sun_angle = acos(clamp(dot(dir, sun), -1.0, 1.0));
    float sun_disc = (1.0 - smoothstep(0.018, 0.024, sun_angle)) * sun_shown;
    color += sun_color.rgb * (exp(-sun_angle * 22.0) * 0.45 + exp(-sun_angle * 70.0) * 0.8) * sun_shown;
    color = mix(color, sun_color.rgb * vec3(1.0, 0.9, 0.7) * 5.0, sun_disc);
    // The clouds: where the ray meets the cloud layer's plane. Lit by the
    // sun on top, darker where the layer is thick towards the sun, with a
    // bright rim looking towards it; thinning into the haze at the horizon.
    // An eye above the layer sees none of it overhead (they fade over its last 100 m).
    float below_layer = 1.0 - smoothstep(look_cloud.x - 100.0, look_cloud.x, eye_time.y);
    if (dir.y > 0.0 && atmos.y > 0.0 && below_layer > 0.0) {
        vec2 xz = eye_time.xz + dir.xz / max(dir.y, 0.03) * (look_cloud.x - eye_time.y);
        float c = cloud_density(xz) * smoothstep(0.02, 0.25, dir.y) * below_layer;
        float thick = cloud_density(xz + sun.xz * 60.0);
        vec3 shade = fog.rgb * 0.75 + sky_kind.rgb * 0.25;
        vec3 cloud = shade + sun_color.rgb * (0.30 * (1.0 - 0.6 * thick) + pow(to_sun, 8.0) * 0.9 * (1.0 - c));
        color = mix(color, cloud, c * 0.9 * (1.0 - sun_disc));
    }
    // Haze along the horizon; below it, the horizon colour.
    color = mix(horizon, color, smoothstep(-0.01, 0.12, dir.y));
    return color;
}

// A planet's cloud deck in the sky, the twilight's glow, the stars by night (render3d/depth3d_clouds.h).
#include "engine_clouds3d_sky.glsl"

// THE SHINE of a face (depth3_material_shine): how much of it is a mirror
// ('shine' 0..1) and how sharp the mirror is ('gloss' 0..1: 0 satin, 1
// polished). Its colour is the diffuse light on the albedo, less what the
// mirror takes, plus what the mirror shows: the sky's cube map along the
// reflected ray (blurrier, from a smaller mipmap, the lower the gloss), and
// the sun's and every lamp's highlight (Blinn-Phong, its power from 16 to
// 512 with the gloss: polished edges catch thin, bright lines; less where
// the normal changes within the pixel: 'dnx', 'dny', its steps to the next
// pixel, engine_lit3d.glsl's antialiased_gloss). The mirror
// grows towards the grazing angle (Schlick's Fresnel term), and takes the
// albedo's hue head on (a coloured metal) and white at grazing. 'light' is
// the diffuse light without the lamps (they are added here, with their
// highlights); 'sun_in' how much of the sun reaches the point.
vec3 shiny(vec3 albedo, vec3 light, vec3 n, vec3 view, float sun_in, float shine, float gloss, vec3 dnx, vec3 dny)
{
    // The highlight widened where the normal changes within the pixel
    // (antialiased_gloss); the gloss is then read back from the power, so
    // the mirrored sky blurs with it.
    float power = antialiased_gloss(dnx, dny, mix(16.0, 512.0, gloss * gloss));
    gloss = sqrt(clamp((power - 16.0) / 496.0, 0.0, 1.0));
    vec3 lamp_diffuse, lamp_spec;
    lamps_shine(n, view, power, lamp_diffuse, lamp_spec);
    vec3 spec = lamp_spec;
    if (dot(n, sun_dir.xyz) > 0.0) spec += sun_color.rgb * (sun_in * highlight(n, sun_dir.xyz, view, power));
    vec3 env = vec3(0.0);
    if (reflect_info.x > 0.5) env = textureLod(sky_cube, reflect(-view, n), (1.0 - gloss) * reflect_info.y).rgb * reflect_info.z;
    if (reflect_info.w > 0.0) env += studio_light(reflect(-view, n), gloss) * reflect_info.w;   // the studio (engine_lit3d.glsl)
    float fres = pow(1.0 - max(dot(n, view), 0.0), 5.0);
    float mirror = shine + (1.0 - shine) * fres * shine * (0.25 + 0.75 * gloss);
    vec3 hue = albedo / max(max(albedo.r, max(albedo.g, albedo.b)), 0.05);
    vec3 tint = mix(hue, vec3(1.0), fres);
    return albedo * (light + lamp_diffuse) * (1.0 - 0.8 * mirror) + (env + spec) * tint * mirror;
}

void main()
{
    // How far the pattern point moves to the next pixel across and down (for
    // the detail pictures' mipmaps), and the world point (to carry an
    // anchored mesh's relief into the world): taken first, while every pixel runs.
    vec3 dpx = dFdx(v_pattern.xyz), dpy = dFdy(v_pattern.xyz);
    vec3 dwx = dFdx(v_world), dwy = dFdy(v_world);
    // The pattern is shifted by the see-through itself, so two veils at different
    // stages (smoke puffs of different ages) leave out different pixels and
    // thicken where they overlap, as real smoke does.
    // A veil's see-through changes across it (thick in the middle, gone at the
    // rim and near the eye), so its pattern moves from place to place too.
    float see = v_material.z >= VEIL ? v_material.z - VEIL : v_material.z;
    if (see > 0.0 && bayer4(gl_FragCoord.xy + floor(see * 61.0) * vec2(1.0, 3.0)) < see) discard;
    vec3 n = normalize(v_normal);
    vec3 pn = normalize(v_pattern_normal);   // the same as n unless the mesh is anchored
    bool anchored = v_pattern.w > 0.5;
    vec3 albedo = v_albedo;
    float emissive = v_material.x;
    // The ground's vertices carry material -1 (engine_depth3d_terrain.vert): its
    // material is chosen here, per pixel, by the slope: steep where the
    // normal's y is below the threshold, dithered across a band round it.
    float code = floor(v_material.y + 0.5);
    if (v_material.y < -0.5) {
        float threshold = terrain.z + (bayer4(gl_FragCoord.xy) - 0.5) * terrain.w;
        code = floor((n.y < threshold ? terrain.y : terrain.x) + 0.5);
    }
    // The NIGHT flag (depth3_material_night): the glow only where the sun is down.
    bool by_night = code >= CODE_NIGHT;
    if (by_night) code -= CODE_NIGHT;
    float shine_code = floor(code / CODE_SHINE);   // depth3_material_shine's part, then the rest
    code -= shine_code * CODE_SHINE;
    float surface_index = 0.0;                     // a textured surface's number in the shine's place: 1..32
    if (shine_code >= SURFACE_FLAG) {
        surface_index = shine_code - SURFACE_FLAG <= MAX_SURFACES ? shine_code - SURFACE_FLAG : 0.0;
        shine_code = 0.0;
    }
    float shine = mod(shine_code, 8.0) / 7.0, gloss = floor(shine_code / 8.0) / 7.0;
    float pattern = mod(code, CODE_DETAIL);
    float detail_index = mod(floor(code / CODE_DETAIL), CODE_DETAIL);   // 0: none, else 1..8
    float detail_amount = floor(code / CODE_STRENGTH) * STRENGTH_STEP;
    vec3 to_eye = eye_time.xyz - v_world;
    float dist = length(to_eye);

    if (pattern == PATTERN_SKY) {
        vec3 dir = normalize(-to_eye);
        // The pixel's angle, taken here where every pixel of the sky runs
        // (hole_image branches, and takes no derivative of its own).
        float pix = max(length(fwidth(dir)), 1e-6);
        HoleImage im = hole_image(dir, pix);
        WormImage wi = worm_image(im.bent, pix);   // (it takes no derivative either)
        // A planet's air (engine_air3d.glsl): as the eye climbs, the ground's
        // sky gives way to space's seen through the shell (the air's light
        // added, what is beyond dimmed by it; a ray into the ground, where a
        // patch is still missing, shows the air before it alone).
        float space = air_on() ? air_mix.x : 0.0;
        vec3 color = space < 1.0 ? (sky_kind.a > 0.5 ? sky_atmosphere(dir, im) : sky(dir, im, wi)) : vec3(0.0);
        if (space > 0.0) {
            vec3 o = eye_time.xyz - air_centre.xyz;
            vec2 ground = air_sphere(o, dir, air_centre.w);
            vec3 far = ground.x <= ground.y && ground.x > 0.0 ? vec3(0.0) : sky(dir, im, wi);
            vec3 through;
            vec3 seen = air_walk(o, dir, 1e30, bayer4(gl_FragCoord.xy), through);
            color = mix(color, far * through + seen, space);
        }
        color = clouds_sky_pixel(color, dir, im, wi);   // a planet's cloud deck (engine_clouds3d_sky.glsl)
        out_color = vec4(color, opaque_alpha());
        return;
    }

    vec2 uv = surface_uv(v_pattern.xyz, pn);
    // On purpose: what MOVES with time (lava's flow, the glass's ripple)
    // stays placed by the world even on an anchored mesh (the same uv
    // otherwise): an animated pattern has no fixed place to keep.
    vec2 world_uv = anchored ? surface_uv(v_world, n) : uv;
    float glow_mod = 1.0;
    // A textured surface: colour, relief, shine and glow from its pictures
    // (the vertex's colour tints it). Not loaded (its scale is below 0): the
    // face is drawn as before surfaces, by its pattern.
    bool surfaced = false;
    float surface_glows = 0.0;   // the glow its picture adds
    if (surface_index > 0.5) {
        int si = int(surface_index) - 1;
        vec4 place = surface_place[si];
        if (place.x > 0.0) {
            vec4 mat;
            albedo *= surface_material(v_pattern.xyz, dpx, dpy, n, pn, anchored, dwx, dwy, float(si), place, mat);
            shine = mat.b * place.z;
            gloss = place.w;
            surface_glows = mat.a * surface_glow[si / 4][si % 4];
            surfaced = true;
        }
    }
    if (surfaced) {
        // (no pattern under a surface)
    } else if (pattern == PATTERN_PANELS) {
        // Wall panels (look_panel: 2 m wide and 1 m high), each a slightly
        // different shade, with thin dark seams and a small bright rivet line.
        vec2 cell = floor(uv / look_panel.xy);
        albedo *= 0.88 + 0.24 * hash2(cell);
        albedo *= 1.0 - 0.6 * grid_line(uv / look_panel.xy, 1.0, 1.2);
        albedo *= 1.0 - 0.25 * grid_line(uv / look_panel.zw, 1.0, 0.8);   // faint ribs: every half metre across, every 4 m up
    } else if (pattern == PATTERN_GRATING) {
        // Floor plates (look_plate.x: 1 m square) with seams, and a fine
        // grating (look_plate.y) on every other one.
        vec2 cell = floor(uv / look_plate.x);
        float plate = hash2(cell);
        albedo *= 0.85 + 0.25 * plate;
        albedo *= 1.0 - 0.7 * grid_line(uv, look_plate.x, 1.5);
        if (mod(cell.x + cell.y, 2.0) < 0.5) albedo *= 1.0 - 0.3 * grid_line(uv, look_plate.y, 0.8);
    } else if (pattern == PATTERN_LAVA) {
        // Slow flowing noise: crust (dark) over bright molten cracks.
        float t = eye_time.w;
        float flow = noise2(world_uv * 0.6 + vec2(t * 0.05, t * 0.03)) * 0.6 + noise2(world_uv * 1.7 - vec2(t * 0.11, 0.0)) * 0.4;
        float hot = smoothstep(0.35, 0.75, flow);
        glow_mod = 0.25 + 1.6 * hot;
        albedo *= 0.3 + 0.7 * hot;
    } else if (pattern == PATTERN_ROCK) {
        float k = noise2(uv * 1.3) * 0.6 + noise2(uv * 5.1) * 0.3 + noise2(uv * 17.0) * 0.1;
        albedo *= 0.6 + 0.7 * k;
    } else if (pattern == PATTERN_STRIPES) {
        // Hazard stripes: diagonal bands.
        float s = step(0.5, fract((uv.x + uv.y) * look_plate.w));
        albedo = mix(albedo, look_stripe.rgb, s);
    } else if (pattern == PATTERN_SAND) {
        // Dust: broad mottling and grain; on ground that looks up, ripples
        // the wind left, fading out where they would shimmer (far away).
        float k = noise2(uv * 0.23) * 0.5 + noise2(uv * 1.9) * 0.3 + noise2(uv * 9.0) * 0.2;
        albedo *= 0.78 + 0.42 * k;
        float phase = uv.x * 3.2 + uv.y * 1.1 + noise2(uv * 0.4) * 5.0;
        float fade = clamp(1.0 - fwidth(phase) * 0.8, 0.0, 1.0) * smoothstep(0.6, 0.9, pn.y);
        albedo *= 1.0 + 0.09 * sin(phase) * fade;
    } else if (pattern == PATTERN_HULL) {
        // Painted plates (look_hull: 3 x 1.5 m), each a shade apart, thin dark
        // seams, and a band of paint along the walls (an orange one a metre up).
        vec2 cell = floor(uv / look_hull.xy);
        albedo *= 0.92 + 0.12 * hash2(cell);
        albedo *= 1.0 - 0.55 * grid_line(uv / look_hull.xy, 1.0, 1.2);
        float band = step(look_hull.z, v_pattern.y) * step(v_pattern.y, look_hull.w) * step(abs(pn.y), 0.5);
        albedo = mix(albedo, look_band.rgb, band);
    } else if (pattern == PATTERN_GLASS) {
        // Glass in a dark frame (look_plate.z: every metre); the glow ripples a little.
        float frame = grid_line(uv, look_plate.z, 2.0);
        glow_mod = (0.75 + 0.25 * noise2(world_uv * 1.5 + vec2(eye_time.w * 0.2, 0.0))) * (1.0 - 0.9 * frame);
        albedo *= 1.0 - 0.7 * frame;
    }

    // The detail picture over the pattern: shade and relief (none if the
    // picture is missing: its scale is then below 0).
    if (detail_index > 0.5 && detail.x > 0.0) {
        int i = int(detail_index) - 1;
        float scale = detail_scale[i / 4][i % 4];
        if (scale > 0.0) {
            albedo *= surface_detail(v_pattern.xyz, dpx, dpy, n, pn, anchored, dwx, dwy, float(i), scale,
                                     detail.x * detail_amount, detail.y * detail_amount);
        }
    }

    // Natural ground (render3d/depth3d_ground.h): a see-through below 0 names its kind.
    if (v_material.z < 0.0) albedo = ground_detail(albedo, -v_material.z, n, v_world, dwx, dwy, dist);

    // The lit normal's steps to the next pixel (specular anti-aliasing: shiny),
    // taken here, outside the branches below, where every pixel runs.
    vec3 dnx = dFdx(n), dny = dFdy(n);

    // Light: ambient (more on faces that look up), the sun, the point lights.
    vec3 light = ambient.rgb + sky_up.rgb * clamp(n.y * 0.5 + 0.5, 0.0, 1.0);
    float sun_facing = max(dot(n, sun_dir.xyz), 0.0);
    float sun_in = 0.0;
    if (sun_facing > 0.0) {
        sun_in = sun_visible();
        if (sky_kind.a > 0.5 && atmos.y > 0.0) {
            // A cloud between this point and the sun: its shadow drifts over the ground.
            vec2 above = v_world.xz + sun_dir.xz / max(sun_dir.y, 0.1) * (look_cloud.x - v_world.y);
            sun_in *= 1.0 - look_cloud2.x * cloud_density(above);
        }
        sun_in *= clouds_shadow(v_world);   // a planet's cloud deck's shadow (engine_clouds3d.glsl)
        light += sun_color.rgb * air_sunlight(v_world) * (sun_facing * sun_in);   // through a planet's air: red when low
    }
    vec3 color;
    if (shine > 0.0) {   // a mirror in part: its reflections and highlights (shiny, above)
        color = shiny(albedo, light, n, to_eye / max(dist, 1e-4), sun_in, shine, gloss, dnx, dny);
    } else {
        color = albedo * (light + lamps_light(n));
    }
    float night = by_night ? air_night(v_world) : 1.0;   // a night glow: none by day
    color += (albedo * (emissive * glow_mod + surface_glows) + v_glow * glow_mod) * night;

    // A planet's sea (engine_sea3d.glsl): what lies below it seen through the water.
    if (sea_on()) color = sea_shade(color, to_eye, dist, sun_in, max(length(dwx), length(dwy)));
    // Fog: what is far away fades into the fog's colour, thicker low down,
    // glowing with the sun's colour looking towards it; from high up, a
    // planet's air in its place (engine_air3d.glsl).
    color = air_fog(color, to_eye, dist, v_air_in, v_air_through);
    color = clouds_over_face(color, dist);   // a planet's cloud deck between the eye and here
    out_color = vec4(color, opaque_alpha());
}
