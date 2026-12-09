// assets/shaders/engine_air3d.glsl: a planet's air in the lit pass's fragment shaders (render3d/depth3d_air.h)
// Included at the end of engine_lit3d.glsl, so every lit face (engine_depth3d.frag,
// engine_depth3d_model.frag; the blended quads take its fog heights) is seen
// through it and the sky box's pixels draw it. The walk itself is
// engine_air3d_walk.glsl, shared with the vertex shaders: a face's air comes
// from its vertices (v_air_in, v_air_through), the sky's from its own pixels.
// The rows air_centre .. air_mix of the block Scene (all zero: no air) are
// filled by depth3_air_uniforms (render3d/depth3d_air.c).

#include "engine_air3d_walk.glsl"

const float NIGHT_LIGHT = 0.05;    // DEPTH3_NIGHT_LIGHT: the sun's height (a sine) where a night glow begins
const float NIGHT_DARK  = -0.10;   // DEPTH3_NIGHT_DARK: and where it is whole

// Height for the GROUND'S FOG (fog_clear): above the planet's surface with
// the air on, so far ground over the curve is not drowned; else world y.
float fog_height(vec3 p)
{
    return air_on() ? length(p - air_centre.xyz) - air_centre.w : p.y;
}

// The sunlight at a lit point: none where the planet itself hides the sun
// (a slope facing a sun below the horizon stays dark), and its colour
// through the air mixed in as the eye climbs (air_mix.x), so on the ground
// the light is as the game tuned it.
vec3 air_sunlight(vec3 world)
{
    if (!air_on()) return vec3(1.0);
    vec3 p = world - air_centre.xyz;
    float r = length(p);
    float mu = dot(p, sun_dir.xyz) / max(r, 1e-7 * air_centre.w);   // (any unit of length: depth3d_air.c's SIZE_FLOOR)
    if (air_mix.x <= 0.0) return vec3(air_sun_seen(r, mu));
    return mix(vec3(air_sun_seen(r, mu)), air_sun_through(r, mu), air_mix.x);
}

// The ground fog's clear share over a planet: fog_clear's integral without
// its clamp of the eye's height (which lets an eye kilometres up see the
// ground as if from 500 m: drowned), each end's density kept finite.
float air_fog_clear(float dist, float y0, float y1)
{
    float k = atmos.z;
    if (fog.a <= 0.0) return 1.0;
    float a0 = clamp(k * max(y0, -50.0), -60.0, 60.0), a1 = clamp(k * max(y1, -50.0), -60.0, 60.0);
    float along = abs(a1 - a0) > 1e-3 ? (exp(-a0) - exp(-a1)) / (a1 - a0) : exp(-a0);
    return exp(-fog.a * dist * along);
}

// 0 by day .. 1 by night at 'world': how much of a night-flagged glow shows.
float air_night(vec3 world)
{
    vec3 up = air_on() ? normalize(world - air_centre.xyz) : vec3(0.0, 1.0, 0.0);
    return 1.0 - smoothstep(NIGHT_DARK, NIGHT_LIGHT, dot(up, sun_dir.xyz));
}

// A lit face's colour as the eye sees it 'dist' away ('to_eye': from the
// face to the eye): the ground's fog (heights from fog_height) and, as the
// eye climbs, the shell's air in its place: 'air_in' and 'air_through', its
// vertices' walks (air_to) blended across the face.
vec3 air_fog(vec3 color, vec3 to_eye, float dist, vec3 air_in, vec3 air_through)
{
    vec3 view = -to_eye / max(dist, 1e-4);   // from the eye towards the face
    float space = air_on() ? air_mix.x : 0.0;
    vec3 fogged = color;
    if (space < 1.0) {
        float clear = air_on() ? air_fog_clear(dist, fog_height(eye_time.xyz), fog_height(v_world))
                               : fog_clear(dist, eye_time.y, v_world.y);
        fogged = mix(fog_tint(view), color, clear);
    }
    if (space <= 0.0) return fogged;
    return mix(fogged, color * air_through + air_in, space);
}
