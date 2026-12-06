// assets/shaders/engine_air3d_walk.glsl: the walk through a planet's air (render3d/depth3d_air.h)
// Included by the lit pass's vertex shaders (engine_depth3d.vert, _mesh.vert,
// _terrain.vert, _model.vert: the air between the eye and each VERTEX) and by
// engine_air3d.glsl (the fragment side: the sky's pixels). It reads the
// uniform rows eye_time, sun_dir, sun_color and air_centre .. air_mix, which
// both stages' blocks declare by these names (Depth3VertexUniforms and
// Depth3FragmentUniforms in render3d/depth3d_internal.h; all zero: no air).
// render3d/depth3d_air.c is this arithmetic on the CPU, step for step: a
// change to one is made to the other.
//
// SINGLE SCATTERING. A ray from the eye is walked through the shell of air in
// AIR_STEPS steps, to its end or out through the air. At each step: how
// dense the air and the haze are there (each thins as exp(-height / its
// scale height)); how much sunlight reaches that point through the air (the
// Chapman function, approximated: one formula, no inner loop; none in the
// planet's shadow); how much of what is scattered there towards the eye
// survives the way back (the air already walked). Rayleigh's phase
// (molecules: as much forwards as back) and Henyey-Greenstein's (haze:
// mostly forwards) weigh the light by the angle to the sun.
//
// WHY THE FACES' AIR IS WORKED OUT PER VERTEX. The walk is a few hundred
// operations; a pixel of a face runs once for every face drawn over it, at
// 4K over eight million pixels: measured, the air cost several milliseconds
// a frame worked out per pixel. The air changes slowly across a face seen
// from high up (where it shows), so each vertex walks its own ray and the
// GPU blends the answers across the triangle. The sky's pixels (drawn last,
// only where nothing covers them) walk their own rays.

const int   AIR_STEPS   = 24;      // DEPTH3_AIR_STEPS
const float SHADOW_EDGE = 0.008;   // the terminator's soft edge, a cosine (depth3d_air.c)

bool air_on() { return air_centre.w > 0.0; }

// The Chapman function, approximated (Schueler, GPU Pro 3, 2012): the air a
// ray crosses from height h out to space at mu (the cosine of its angle from
// straight up), in scale heights of ground-dense air. X: the radius in scale heights.
float air_chapman(float X, float h, float mu)
{
    float c = sqrt(1.5707963 * (X + h));
    if (mu >= 0.0) return c / (c * mu + 1.0) * exp(-h);
    float x0 = sqrt(1.0 - mu * mu) * (X + h);
    float c0 = sqrt(1.5707963 * x0);
    return 2.0 * c0 * exp(min(X - x0, 40.0)) - c / (1.0 - c * mu) * exp(-h);
}

// 0 in the planet's shadow .. 1 in the sun, for a point r from the centre,
// the sun at mu (cosine) from its up.
float air_sun_seen(float r, float mu)
{
    float k = air_centre.w / max(r, air_centre.w);
    float horizon = -sqrt(max(1.0 - k * k, 0.0));
    return smoothstep(horizon - SHADOW_EDGE, horizon + SHADOW_EDGE, mu);
}

// The sunlight's dimming on its way to a point r from the centre, the sun at
// mu from its up (0 where the planet hides it: 'seen', air_sun_seen's).
vec3 air_sun_dimmed(float r, float mu, float seen)
{
    float R = air_centre.w, h = max(r - R, 0.0);
    float odR = air_shell.y * air_chapman(R / air_shell.y, h / air_shell.y, mu);
    float odM = air_shell.z * air_chapman(R / air_shell.z, h / air_shell.z, mu);
    return seen * exp(-(air_scatter.rgb * odR + air_scatter.a * air_mix.z * odM));
}

// The share of sunlight (r, g, b) reaching a point r from the centre, the sun at mu from its up.
vec3 air_sun_through(float r, float mu)
{
    float seen = air_sun_seen(r, mu);
    return seen > 0.0 ? air_sun_dimmed(r, mu, seen) : vec3(0.0);
}

// Where a ray from o (from the centre) along d (length 1) meets a sphere of
// radius rad: x near, y far; x > y when it misses. (|o| - rad)(|o| + rad), not
// o.o - rad^2: the two big squares would cancel each other's digits.
vec2 air_sphere(vec3 o, vec3 d, float rad)
{
    float b = dot(o, d), lo = length(o);
    float disc = b * b - (lo - rad) * (lo + rad);
    if (disc < 0.0) return vec2(1.0, -1.0);
    float root = sqrt(disc);
    return vec2(-b - root, -b + root);
}

// THE WALK along o + d t (o from the centre), t up to t_end, each sample
// 'jitter' (0..1) through its step: the light scattered towards the eye
// (HDR, the sun's colour and the air's brightness in), and in 'through' the
// share of what lies beyond.
vec3 air_walk(vec3 o, vec3 d, float t_end, float jitter, out vec3 through)
{
    through = vec3(1.0);
    float R = air_centre.w;
    vec2 shell = air_sphere(o, d, air_shell.x);
    if (shell.x > shell.y) return vec3(0.0);
    vec2 ground = air_sphere(o, d, R);
    if (ground.x <= ground.y && ground.x > 0.0) t_end = min(t_end, ground.x);   // the ground ends it
    float t0 = max(shell.x, 0.0), t1 = min(shell.y, t_end);
    if (t1 <= t0) return vec3(0.0);
    float ds = (t1 - t0) / float(AIR_STEPS);
    vec3 sun = sun_dir.xyz;
    float mu = dot(d, sun);
    float phase_r = 0.0596831 * (1.0 + mu * mu);                                  // 3 / (16 pi) (1 + mu^2)
    float g = air_shell.w, gg = g * g;
    float phase_m = 0.0795775 * (1.0 - gg) / pow(1.0 + gg - 2.0 * g * mu, 1.5);   // Henyey-Greenstein
    vec3 beta = air_scatter.rgb;
    float mie = air_scatter.a, mie_dim = air_scatter.a * air_mix.z;
    float odR = 0.0, odM = 0.0;
    vec3 sum_r = vec3(0.0), sum_m = vec3(0.0);
    for (int i = 0; i < AIR_STEPS; i++) {
        vec3 p = o + d * (t0 + (float(i) + jitter) * ds);
        float r = length(p), h = max(r - R, 0.0);
        float dR = exp(-h / air_shell.y) * ds, dM = exp(-h / air_shell.z) * ds;
        float atR = odR + dR * 0.5, atM = odM + dM * 0.5;   // the air between the eye and the sample
        odR += dR;
        odM += dM;
        float smu = dot(p, sun) / r;
        float seen = air_sun_seen(r, smu);
        if (seen <= 0.0) continue;   // in the planet's shadow
        vec3 lit = air_sun_dimmed(r, smu, seen) * exp(-(beta * atR + mie_dim * atM));
        sum_r += lit * dR;
        sum_m += lit * dM;
    }
    through = exp(-(beta * odR + mie_dim * odM));
    return sun_color.rgb * air_mix.y * (sum_r * beta * phase_r + sum_m * mie * phase_m);
}

// The air between the eye and a VERTEX at 'world': the light it adds, and
// in 'through' the share of the face's own colour still seen. Nothing (and
// all of it through) with no air, or while the eye is low enough for the
// ground's own fog alone (air_mix.x 0).
vec3 air_to(vec3 world, out vec3 through)
{
    through = vec3(1.0);
    if (!air_on() || air_mix.x <= 0.0) return vec3(0.0);
    vec3 to = world - eye_time.xyz;
    float dist = length(to);
    return air_walk(eye_time.xyz - air_centre.xyz, to / max(dist, 1e-4), dist, 0.5, through);
}
