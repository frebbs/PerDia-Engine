// =============================================================================
// assets/shaders/engine_sky3d.glsl: the lit pass's two skies, painted per pixel by direction
//
// Included by engine_depth3d.frag (its PATTERN_SKY faces: the sky box round
// the eye, and the sky's cube map baked from it, render3d/depth3d_reflect.c),
// and by engine_depth3d_model_shade.glsl for sky_air (a model's mirror of
// the sky where the scene has no cube map).
// SPACE (SKY_SPACE): stars in three layers, a galaxy's band with its dust and
// nebulae, the sun's disc and glare, a planet, a black hole and a wormhole
// (engine_blackhole3d.glsl, engine_wormhole3d.glsl, included here); a
// PLANET'S sky (SKY_ATMOSPHERE): a gradient from the horizon to the zenith,
// the sun's glow, a ringed planet seen through the air, drifting clouds.
// Every number of the look is a uniform of the block Scene (engine_lit3d.glsl,
// included before this file). Moved here from engine_depth3d.frag whole,
// so the pass's own shader keeps room for its surfaces.
// Not compiled alone (no #version).
// =============================================================================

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

// A planet's AIR along 'dir' (length 1), the sky's own colours with nothing
// in them: the fog colour at the horizon rising to the zenith's colour
// overhead, warmer and brighter round the sun. The first layer of
// sky_atmosphere, and what a textured model's mirror shows of the sky where
// the scene has no cube map of it (engine_depth3d_model_shade.glsl).
vec3 sky_air(vec3 dir)
{
    vec3 horizon = fog_tint(dir);
    float up = clamp(dir.y, 0.0, 1.0);
    vec3 color = mix(horizon, sky_kind.rgb, pow(up, 0.55));
    float to_sun = max(dot(dir, sun_dir.xyz), 0.0);
    // The air round the sun is warmer and brighter, low in the sky most.
    color += sun_color.rgb * (pow(to_sun, 6.0) * 0.18 + pow(to_sun, 40.0) * 0.25) * (1.0 - 0.5 * up);
    return color;
}

// A planet's sky, looking along 'dir' (length 1): its air (sky_air), a
// black hole beyond the air ('im'), a ringed planet seen through the air,
// the sun's disc, and haze along the horizon so far things, fogged to the
// same colour, meet the sky without a seam.
vec3 sky_atmosphere(vec3 dir, HoleImage im)
{
    vec3 horizon = fog_tint(dir);
    vec3 color = sky_air(dir);
    vec3 sun = sun_dir.xyz;
    float to_sun = max(dot(dir, sun), 0.0);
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
