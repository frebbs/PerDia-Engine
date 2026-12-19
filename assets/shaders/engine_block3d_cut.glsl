// =============================================================================
// assets/shaders/engine_block3d_cut.glsl: a block world's cut-out shapes and
// its own noise (render3d/depth3d_blocks.h)
//
// Shared by the lit pass's block shaders (engine_depth3d_block_shade.glsl)
// and the cut-out shadow (engine_shadow3d_block_cut.frag), so a leaf's
// shadow has the very holes the leaf has. Needs nothing bound. Not compiled
// alone (no #version).
//
// THE CUT of a CUTOUT kind (its 'cut', render3d/depth3d_blocks_draw.c):
//   1 LEAVES   clumps of leaf with holes between, a quarter metre across;
//   2 FRAME    a frame round the cell's face and a cross bar (a window);
//   3 GRATING  bars round squares of a quarter metre;
//   4 PLANT    on each of a plant's two crossed quads: five blades from the
//              ground, leaning out, and a round head where the kind has a
//              second colour (a flower).
// block3_cover gives the share of the pixel the shape covers (0..1), worked
// out from a smooth value that is above 0 inside the shape, softened over
// the pixel's footprint (fwidth): its edge is one pixel wide at any distance.
// Where the holes of leaves or a grating are smaller than about two pixels
// they close (the cover fades to 1): far leaves are a solid canopy, not
// noise that shimmers as the eye moves. A pixel is kept when its cover is a
// half or more (the caller's discard).
//
// THE NOISE here is integer hashing of whole cells (block3_hash): the same
// on every GPU, with no sin() whose precision differs between drivers.
// =============================================================================

const float BLOCK3_CUT_NONE = 0.0;
const float BLOCK3_CUT_LEAVES = 1.0;
const float BLOCK3_CUT_FRAME = 2.0;
const float BLOCK3_CUT_GRATING = 3.0;
const float BLOCK3_CUT_PLANT = 4.0;

// A number 0..1 for whole cell 'c' (any integer point: a block, a texel of a pattern).
float block3_hash(ivec3 c)
{
    uint h = uint(c.x) * 0x8da6b343u ^ uint(c.y) * 0xd8163841u ^ uint(c.z) * 0xcb1ab31fu;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return float(h & 0xFFFFFFu) / 16777216.0;
}

// Smooth value noise 0..1 on the plane (a lattice of block3_hash, blended by a smoothstep); 'layer' picks
// another lattice (a face's axis, a pattern).
float block3_noise(vec2 p, int layer)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    ivec2 c = ivec2(i);
    float a = block3_hash(ivec3(c, layer)), b = block3_hash(ivec3(c + ivec2(1, 0), layer));
    float d = block3_hash(ivec3(c + ivec2(0, 1), layer)), e = block3_hash(ivec3(c + ivec2(1, 1), layer));
    return mix(mix(a, b, f.x), mix(d, e, f.x), f.y);
}

// The face's two coordinates in metres from its pattern place 'p' (the world point, wrapped:
// engine_block3d_place.glsl) and its face code (0-5 the cube's faces -x +x
// -y +y -z +z, 6 and 7 a plant's planes, along each of which x runs 0..1 across the cell).
vec2 block3_face_uv(vec3 p, float face)
{
    if (face < 1.5) return p.zy;
    if (face < 3.5) return p.xz;
    return p.xy;
}

// Where pattern place 'p' is on its plant's quad: x 0..1 across (fract: x runs 0..1 along either plane), and
// 'rise', the height up the quad (0 at its foot, 1 at its top: interpolated from its corners, render3d/block3d_mesh.h).
// Not fract(p.y): a pixel on the quad's top edge is shaded at its centre, which may lie past the edge (with
// multisampling), and would wrap to the foot: a dotted line of blade bases along the top of every plant.
vec2 block3_plant_q(vec3 p, float rise)
{
    return vec2(fract(p.x), rise);
}

// Coverage of a value 'v' that is above 0 inside a shape: 0 to 1 over the pixel's footprint.
float block3_soft(float v)
{
    float w = max(fwidth(v), 1e-5);
    return clamp(v / w + 0.5, 0.0, 1.0);
}

// A plant's shape at 'q' (0..1 across its quad, 0..1 up): above 0 inside. 'head' (above 0 inside) the round
// head, kept only when the kind has a head ('headed'). 'least': the narrowest a blade is drawn (half a width,
// in q's units: about a pixel, so a blade's thin tip far off is a thin line, not a broken row of dots).
float block3_plant(vec2 q, bool headed, float least, out float head)
{
    float best = -1.0;
    for (int i = 0; i < 5; i++) {
        float fi = float(i);
        float base = 0.18 + 0.16 * fi;
        float top = 0.5 + 0.38 * fract(fi * 0.618 + 0.31);
        float x = base + (base - 0.5) * q.y * 0.7;
        float half_width = max(0.055 * (1.0 - q.y / top), least);
        best = max(best, min(half_width - abs(q.x - x), top - q.y));
    }
    head = headed ? 0.15 - length(q - vec2(0.5, 0.78)) : -1.0;
    return max(best, head);
}

// The share of the pixel at pattern place 'p' that cut 'cut' keeps on face 'face' ('headed': a plant with a head;
// 'rise': a plant's height up its quad, block3_plant_q).
float block3_cover(float cut, vec3 p, float rise, float face, bool headed)
{
    if (cut < 0.5) return 1.0;
    vec2 uv = block3_face_uv(p, face);
    if (cut < 1.5) {   // leaves
        vec2 q = uv * 4.0;
        float n = block3_noise(q, int(face)) * 0.7 + block3_noise(q * 2.3 + 7.0, int(face) + 8) * 0.3;
        float close = clamp(length(fwidth(q)) * 2.0 - 0.8, 0.0, 1.0);   // holes under ~2 pixels: closed
        return mix(block3_soft(n - 0.4), 1.0, close);
    }
    if (cut < 2.5) {   // a frame and a cross bar
        vec2 f = fract(uv);
        float edge = min(min(f.x, 1.0 - f.x), min(f.y, 1.0 - f.y));
        float bar = min(abs(f.x - 0.5), abs(f.y - 0.5));
        return block3_soft(max(0.07 - edge, 0.025 - bar));
    }
    if (cut < 3.5) {   // a grating
        vec2 g = fract(uv * 4.0) - 0.5;
        float close = clamp(length(fwidth(uv * 4.0)) * 2.0 - 0.8, 0.0, 1.0);
        return mix(block3_soft(max(abs(g.x), abs(g.y)) - 0.36), 1.0, close);
    }
    float head;   // a plant: its blades at least about a pixel wide
    return block3_soft(block3_plant(block3_plant_q(p, rise), headed, 0.6 * fwidth(p.x), head));
}
