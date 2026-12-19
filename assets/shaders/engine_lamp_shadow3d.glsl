// =============================================================================
// assets/shaders/engine_lamp_shadow3d.glsl: the sums of the lamps' shadows,
// on the GPU and in C (render3d/depth3d_lamp_shadow.h)
//
// Included by engine_lit3d.glsl (where a shader asks for lamps' shadows), AND
// compiled as C by the engine (render3d/depth3d_lamp_shadow.c) and its test,
// so the face a point falls on, the widening of a face and the push along a
// normal are the very same sums on both sides. It is therefore written in the
// part of GLSL that is also C: floats with an 'f', no swizzles, no vector
// arithmetic, functions of plain arguments that return a value. C gives
// GLSL's abs and clamp their C meanings before it includes this.
//
// THE FACES. A lamp's shadow is a depth picture seen FROM the lamp: for a spot,
// one perspective picture along its axis; for a point lamp, six of them, one
// along each axis (+x, -x, +y, -y, +z, -z: a cube round the lamp). A point
// lies on the face of the axis its direction from the lamp leans along most
// (ls3_cube_face), and that face's picture always holds it.
//
// THE GUARD BAND. Each face is drawn a little WIDER than it must be: its
// field of view is opened until LS3_GUARD texels lie beyond its edge on every
// side (ls3_drawn_tan). The filter reads a few texels round each point, so a
// point at a cube face's very edge still finds real depth under all its taps,
// and the six faces meet with no seam.
//
// DEPTH. A face's depth runs from 0 at its near plane to 1 at its far plane
// (the lamp's reach), as 1 / distance does: depth = f / (f - n) (1 - n / d),
// with d the distance AHEAD along the face's axis (ls3_depth). In 32-bit
// floats that keeps a step under a tenth of a millimetre over a room.
//
// THE PUSH. A receiving point is moved out along its normal before the test,
// by a number of the face's texels at its distance (ls3_normal_offset): a
// texel covers 2 tan / texels metres a metre away, so a far point is pushed
// further, as its texel is larger. That and the shadow pipeline's slope bias
// keep a lit face from shadowing itself in stripes ("acne").
// =============================================================================

#define LS3_GUARD 4.0f   // texels drawn beyond each edge of a face: the filter's reach (taps 1.5 texels apart at most) and one over

// The face (0 +x, 1 -x, 2 +y, 3 -y, 4 +z, 5 -z) the direction (x, y, z) from
// a point lamp falls on: its largest part's axis and sign (ties: x before y
// before z, the same answer on both sides).
int ls3_cube_face(float x, float y, float z)
{
    float ax = abs(x);
    float ay = abs(y);
    float az = abs(z);
    if (ax >= ay && ax >= az) return x >= 0.0f ? 0 : 1;
    if (ay >= az) return y >= 0.0f ? 2 : 3;
    return z >= 0.0f ? 4 : 5;
}

// The tangent of the half-angle a face of 'texels' a side is DRAWN with, for
// a face whose points need 'tan_inner' (1 for a cube's face: 45 degrees):
// widened so that LS3_GUARD texels lie beyond the inner edge on each side.
float ls3_drawn_tan(float tan_inner, float texels)
{
    return tan_inner * texels / (texels - 2.0f * LS3_GUARD);
}

// The depth (0 at the near plane 'near', 1 at the far plane 'far') of a point
// 'ahead' metres along a face's axis.
float ls3_depth(float near, float far, float ahead)
{
    return far / (far - near) * (1.0f - near / ahead);
}

// Metres a point 'dist' from the lamp is pushed out along its normal: 'bias'
// texels of a face of 'texels' a side drawn with the half-angle's tangent 'drawn_tan'.
float ls3_normal_offset(float bias, float drawn_tan, float texels, float dist)
{
    return bias * 2.0f * drawn_tan / texels * dist;
}

// How strongly a lamp that has its faces casts (0..1), by its importance
// against the importance 'cut' of the first lamp the budget refused (0: none
// was refused): full from half again as important, falling smoothly to 0 at
// the cut. Two lamps trading places across the budget's edge both cast almost
// nothing there, so neither pops.
float ls3_strength(float importance, float cut)
{
    if (cut <= 0.0f) return 1.0f;
    float t = clamp((importance / cut - 1.0f) * 2.0f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
