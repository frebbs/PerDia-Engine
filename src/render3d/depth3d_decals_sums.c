/* =============================================================================
 * render3d/depth3d_decals_sums.c: the decals' shader sums compiled as C (see
 * depth3d_decals.h)
 *
 * assets/shaders/engine_decals3d_sums.glsl is written in the part of GLSL
 * that is also C. It is included at the END of this file, after GLSL's types
 * and built-ins are given C meanings, so the engine runs the very sums the
 * GPU runs: the pass ages and grows its decals with them (depth3d_decals_bin.c),
 * and tests/test_depth3d_decals.c holds the box, the fades and the profiles to
 * known answers headless. The functions keep their names (dc3_...); their C
 * prototypes are in depth3d_decals_internal.h.
 *
 * WHY MACROS AND NOT FUNCTIONS for min, max, clamp, ...: GLSL's are
 * overloaded for every type, C has no overloading; each use here is a float,
 * and a macro takes the arguments' own type. Each argument is read once or
 * twice: every one of them is a plain value, so that is harmless here.
 * ============================================================================= */
#include "render3d/depth3d_decals_internal.h"

/* GLSL's types and conversions, in C (engine_decals3d_sums.glsl's DC3_ macros). */
#define DC3_UINT Uint32
#define DC3_INT int
#define DC3_FLOAT(x) ((float)(x))
#define DC3_TO_INT(x) ((int)(x))
#define DC3_TO_UINT(x) ((Uint32)(x))

/* GLSL's built-ins, with their C meanings. atan with two arguments is
 * GLSL's atan2. */
#define floor(x) SDL_floorf(x)
#define sqrt(x) SDL_sqrtf(x)
#define abs(x) SDL_fabsf(x)
#define cos(x) SDL_cosf(x)
#define sin(x) SDL_sinf(x)
#define min(a, b) SDL_min(a, b)
#define max(a, b) SDL_max(a, b)
#define clamp(v, lo, hi) SDL_clamp(v, lo, hi)

#include "../../assets/shaders/engine_decals3d_sums.glsl"

#undef floor
#undef sqrt
#undef abs
#undef cos
#undef sin
#undef min
#undef max
#undef clamp
