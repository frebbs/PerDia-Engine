// =============================================================================
// assets/shaders/engine_lens3d_glow.glsl: the lens's own glow, its sums, on the
// GPU and in C (render3d/depth3d_lens.h, render3d/depth3d_glow.c)
//
// Included by engine_lens3d_glow_down.frag and engine_lens3d_glow_up.frag,
// AND compiled as C by the test (tests/test_depth3d_glow.c), so the weights
// the GPU uses are held to known answers headless. Written in the part of
// GLSL that is also C: scalar floats with an 'f', ints, functions of plain
// arguments that return a value, conversions through the G3_ macros (GLSL's
// float(i) is not C). The test gives abs and pow their C meanings first.
//
// WHAT THE GLOW IS. A real lens (and an eye) does not bring all of a point's
// light to one point: a small share of it is scattered round it, most of
// that close by, ever less further out. So every pixel gives away the same
// SHARE of its light, and gets back the share its neighbours gave, weighted
// by how far away they are. Nothing is thresholded: a lamp glows because it
// is bright, and a grey wall's own glow is lost in the wall. Light is MOVED,
// never made: the picture's total stays as it was (glow3_mix).
//
// THE CHAIN. The picture is halved again and again (DOWN), then the halves
// are blurred back up, each mixed into the next bigger one (UP):
//   - DOWN: 13 taps over a 4 x 4 pixel neighbourhood of the bigger picture
//     (each tap a bilinear sample, the average of 2 x 2 pixels), taken as
//     FIVE overlapping 2 x 2 groups: the middle one counts for half, the four
//     corner ones for an eighth each (glow3_group_weight). A box of 2 x 2
//     alone shimmers on thin moving lines; this filter does not.
//   - FIREFLIES: on the FIRST step only (from the full picture), each group
//     is weighted again by 1 / (1 + its brightness) (glow3_karis, after
//     Brian Karis), so a lone spark much brighter than all round it counts
//     for little in the glow and does not flash or crawl as it moves from
//     pixel to pixel. Over an even area the weights are all alike and the
//     filter is the plain one: the energy is then kept exactly; a lone
//     firefly gives less to the glow than it is (on purpose).
//   - UP: a 3 x 3 tent over the smaller level (glow3_tent_weight: 1-2-1 by
//     1-2-1, sixteenths), mixed into the bigger one with the SPREAD: bigger =
//     bigger x (1 - spread) + tent(smaller) x spread. So level i (0 the
//     biggest, half the picture) holds spread^i x (1 - spread) of the glow
//     and the last the rest (glow3_level_weight): weights that add up to 1,
//     whatever the number of levels.
//   - MIX: the picture becomes picture x (1 - share) + tent(level 0) x share
//     (glow3_mix): the same rule, one level further up.
// Every filter's weights add up to 1, so each level has the same mean light
// as the picture it came from: the glow is a blur of the picture, of the same
// total, and mixing it in by a share keeps the total.
// =============================================================================

#ifndef G3_FLOAT
#define G3_FLOAT(i) float(i)
#endif

#define GLOW3_LEVELS 6   // half-size levels at most (DEPTH3_GLOW_LEVELS: the test checks they agree)

// The share of the down filter's result group 'group' has: 0 the middle
// 2 x 2 (a half), 1 .. 4 the corner ones (an eighth each).
float glow3_group_weight(int group)
{
    return group == 0 ? 0.5f : 0.125f;
}

// The whole weight of the down filter's tap at (x, y) source pixels from
// the middle (x, y each -2 .. 2): the four inner taps (+-1, +-1) are the
// middle group's quarters; the nine outer ones (even x and y) are shared by
// the corner groups that hold them. 0 off the 13 taps.
float glow3_tap_weight(int x, int y)
{
    int ax = abs(x);
    int ay = abs(y);
    if (ax == 1 && ay == 1) return 0.5f * 0.25f;                 // the middle group's
    if (ax == 1 || ay == 1 || ax > 2 || ay > 2) return 0.0f;     // not a tap
    int share_x = ax == 0 ? 2 : 1;                               // how many corner groups hold the tap, across
    int share_y = ay == 0 ? 2 : 1;                               // ... and down
    return 0.125f * 0.25f * G3_FLOAT(share_x * share_y);
}

// The firefly weight of a group of brightness 'luma' (as it is seen: after
// the exposure): 1 for black, a half at 1, a hundredth at 99.
float glow3_karis(float luma)
{
    return 1.0f / (1.0f + (luma > 0.0f ? luma : 0.0f));
}

// The up filter's weight of the tap at (x, y) source pixels (-1 .. 1): the
// 3 x 3 tent, 1-2-1 by 1-2-1 over 16. 0 off it.
float glow3_tent_weight(int x, int y)
{
    int ax = abs(x);
    int ay = abs(y);
    if (ax > 1 || ay > 1) return 0.0f;
    return G3_FLOAT((2 - ax) * (2 - ay)) / 16.0f;
}

// The share of the glow level 'level' (0 the biggest) holds in a chain of
// 'levels' with spread 'spread' (0 .. 0.95): spread^level x (1 - spread),
// the last level spread^(levels - 1). They add up to 1.
float glow3_level_weight(int level, int levels, float spread)
{
    float w = pow(spread, G3_FLOAT(level));
    return level < levels - 1 ? w * (1.0f - spread) : w;
}

// One channel of the picture with its glow mixed in: 'picture' keeps
// 1 - share of its light, the glow ('glow', the blurred picture) gives
// back 'share'. Over a picture whose glow has its total, the total is kept.
float glow3_mix(float picture, float glow, float share)
{
    return picture * (1.0f - share) + glow * share;
}
