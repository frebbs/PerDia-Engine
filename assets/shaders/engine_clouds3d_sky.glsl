// assets/shaders/engine_clouds3d_sky.glsl: a planet's cloud deck in the sky's pixels, the twilight's glow, the stars by night
// Included by engine_depth3d.frag after its skies (sky, sky_atmosphere: the
// stars come from sky); the deck's coverage and walk are engine_clouds3d.glsl's
// (render3d/depth3d_clouds.h). Nothing here with no deck (clouds_on false).

const vec3 TWILIGHT_GLOW = vec3(1.0, 0.42, 0.14);   // the warm band along the horizon under a sun just set
const vec3 TWILIGHT_BELT = vec3(0.30, 0.17, 0.24);  // the pink belt across from it (Venus's belt)

// THE TWILIGHT on the ground's sky, looking along 'dir': while the sun is
// a little below the horizon (or just on it), a warm glow low towards it,
// fading up the sky and round towards the sides, and a faint pink band
// low on the other side. 'up' is straight up at the eye.
vec3 clouds_twilight(vec3 dir, vec3 up)
{
    float sun_h = dot(sun_dir.xyz, up);   // the sine of the sun's height
    float when = smoothstep(-0.28, -0.04, sun_h) * (1.0 - smoothstep(0.02, 0.16, sun_h));
    if (when <= 0.0) return vec3(0.0);
    float elev = max(dot(dir, up), 0.0);
    vec3 flat_dir = normalize(dir - up * dot(dir, up) + up * 1e-4);
    vec3 flat_sun = normalize(sun_dir.xyz - up * sun_h + up * 1e-4);
    float toward = dot(flat_dir, flat_sun);
    float glow = exp(-elev / 0.09) * (0.15 + 0.85 * pow(max(toward, 0.0), 3.0));
    float belt = exp(-abs(elev - 0.07) / 0.05) * pow(max(-toward, 0.0), 2.0);
    return clouds_light.rgb * clouds_sky.y * when * (TWILIGHT_GLOW * glow * 0.45 + TWILIGHT_BELT * belt * 0.25);
}

// The sky's colour along 'dir' with the deck: the twilight's glow and, by
// night where the eye stands, the stars (the starry sky, 'im' and 'wi' as
// for sky) on the ground's sky; then the clouds over all of it, walked to
// the ray's end. 'color' is the sky without them.
vec3 clouds_sky_pixel(vec3 color, vec3 dir, HoleImage im, WormImage wi)
{
    if (!clouds_on()) return color;
    float ground = 1.0 - air_mix.x;   // the ground's own sky's share (the shell's has its own stars)
    vec3 up = normalize(eye_time.xyz - air_centre.xyz);
    float elev = dot(dir, up);
    if (ground > 0.0 && elev > -0.05) {
        color += clouds_twilight(dir, up) * ground;
        float dark = air_night(eye_time.xyz);   // the stars come out late in the dusk: its cube
        float night = dark * dark * dark * clouds_sky.x * ground * smoothstep(0.0, 0.25, elev);
        if (night > 0.0) color += sky(dir, im, wi) * night;
    }
    vec4 cl = clouds_march(dir, 1e30, CLOUDS_SKY_STEPS, CLOUDS_SKY_LOOKS, true, clouds_jitter(gl_FragCoord.xy), CLOUDS_SKY_OCTAVES);
    return color * (1.0 - cl.a) + cl.rgb;
}
