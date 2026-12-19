// =============================================================================
// assets/shaders/engine_particles3d.glsl: a particle's sums, on the GPU and
// in C (render3d/depth3d_particles.h)
//
// Included by engine_particles3d.comp, AND compiled as C by the engine
// (src/render3d/depth3d_particles_sums.c: the CPU reference the tests and the
// lab's GPU check hold the GPU to), so the very sums the GPU does are the
// ones checked headless. It is therefore written in the part of GLSL that is
// also C: floats with an 'f', no swizzles, no vector arithmetic, no 'inout',
// functions of plain arguments that return a value, conversions through the
// P3_ macros below (GLSL's float(u) is not C). The macros are GLSL's own
// types and conversions here; the C side defines its own first.
//
// THE NUMBERS ARE RANDOM BY A HASH, NOT BY A GENERATOR: particle 'index' of
// an emission of seed 'seed' draws its numbers from p3_hash(seed, index),
// stepped by p3_pcg for each new number. Nothing is carried from one
// particle, frame or run to the next, so the same emissions give the same
// particles whatever order the GPU's threads run in (a replay draws the same
// picture). The hash is PCG's output function (Jarzynski and Olano, "Hash
// Functions for GPU Rendering", JCGT 9(3), 2020): 32-bit integer sums,
// exact and the same on every GPU and in C.
//
// ONE STEP (p3_move, the game's fixed tick 'dt'): gravity first, then the
// drag pulls the velocity towards the wind's by exp(-drag dt) (exact for a
// drag alone, whatever dt), then the place moves by the new velocity
// (semi-implicit Euler: stable for any drag). With no drag a fall is the
// known sum x_n = x_0 + n v_0 dt + g dt^2 n (n + 1) / 2; with drag the
// velocity settles at wind + g dt e / (1 - e), e = exp(-drag dt), which is
// wind + g / drag as dt goes to 0 (the test checks both).
//
// A BOUNCE (p3_bounce): the particle is put back where it was before the
// step that took it into a solid, its velocity split along the solid's
// normal and across it: the part along it reversed and times 'bounce' (0
// stops dead .. 1 loses nothing), the part across times (1 - friction).
// =============================================================================

#ifndef P3_VEC3
#define P3_VEC3 vec3
#define P3_VEC4 vec4
#define P3_UINT uint
#define P3_MAKE3(x, y, z) vec3(x, y, z)
#define P3_MAKE4(x, y, z, w) vec4(x, y, z, w)
#define P3_FLOAT(u) float(u)
#endif

#define P3_TWO_PI 6.28318531f

#ifndef P3_C_TYPES   // C has its own view of the two structs (render3d/depth3d_particles_internal.h), the same fields
// A particle while it is stepped: what engine_particles3d.comp keeps of it
// between ticks (with its tint, kind and size, which never change).
struct P3State {
    P3_VEC3 pos;    // its place, metres (the world's)
    P3_VEC3 vel;    // its velocity, metres a second
    float   age;    // seconds since it was born
    float   life;   // seconds it lives (age >= life: dead; 0: a slot never used)
    float   seed;   // its own number 0..1 (which noise, which turn)
};

// The blended quad a particle is drawn as: Depth3BlendInstance's five rows
// (render3d/depth3d_blend.h), read by engine_depth3d_blend.vert as they are.
struct P3Instance {
    P3_VEC4 centre;   // xyz: its middle, w: metres of fade in front of a solid
    P3_VEC4 u;        // xyz: half extent along u, w: the taper (1)
    P3_VEC4 v;        // xyz: half extent along v, w: the seed
    P3_VEC4 color;    // rgba (alpha: colour and opacity; added: light x a)
    P3_VEC4 kind;     // x: profile, y: flags, z: the profile's number, w: glow
};
#endif

// PCG's output function: a well-mixed 32-bit number from 'v'.
P3_UINT p3_pcg(P3_UINT v)
{
    P3_UINT state = v * 747796405u + 2891336453u;
    P3_UINT word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// The first number of particle 'index' of the emission of seed 'seed'.
P3_UINT p3_hash(P3_UINT seed, P3_UINT index)
{
    return p3_pcg(seed ^ p3_pcg(index + 0x9E3779B9u));
}

// A number from 0 up to (not including) 1, from the top 24 bits of 'h' (a float holds 24 exactly).
float p3_unit(P3_UINT h)
{
    return P3_FLOAT(h >> 8u) * (1.0f / 16777216.0f);
}

// A new particle. at: xyz the emitter's place, w the radius of the ball it
// leaves from; dir: xyz the way it is thrown (length 1), w the half angle of
// the cone round it (radians: 3.14159 every way); speed: x least, y most
// metres a second; base: xyz a velocity added to every particle (the
// emitter's own); its life between life_min and life_max seconds.
P3State p3_spawn(P3_VEC4 at, P3_VEC4 dir, P3_VEC4 speed, P3_VEC4 base, float life_min, float life_max,
                 P3_UINT seed, P3_UINT index)
{
    P3_UINT h = p3_hash(seed, index);
    float r0 = p3_unit(h);
    h = p3_pcg(h);
    float r1 = p3_unit(h);
    h = p3_pcg(h);
    float r2 = p3_unit(h);
    h = p3_pcg(h);
    float r3 = p3_unit(h);
    h = p3_pcg(h);
    float r4 = p3_unit(h);
    h = p3_pcg(h);
    float r5 = p3_unit(h);
    h = p3_pcg(h);
    float r6 = p3_unit(h);
    h = p3_pcg(h);
    float r7 = p3_unit(h);
    // A way in the cone, even over its cap: the cosine of its angle to 'dir' even from cos(spread) to 1.
    float c = 1.0f - r0 * (1.0f - cos(dir.w));
    float s = sqrt(max(1.0f - c * c, 0.0f));
    float phi = P3_TWO_PI * r1;
    // Two axes square to 'dir' and to each other, with no branch that can divide by 0
    // (Duff et al., "Building an Orthonormal Basis, Revisited", JCGT 6(1), 2017).
    float sg = dir.z >= 0.0f ? 1.0f : -1.0f;
    float a = -1.0f / (sg + dir.z);
    float b = dir.x * dir.y * a;
    P3_VEC3 t1 = P3_MAKE3(1.0f + sg * dir.x * dir.x * a, sg * b, -sg * dir.x);
    P3_VEC3 t2 = P3_MAKE3(b, sg + dir.y * dir.y * a, -dir.y);
    float cx = s * cos(phi);
    float cy = s * sin(phi);
    float sp = speed.x + (speed.y - speed.x) * r2;
    // A place in the ball, even through its volume: a radius by the cube root, a way even over the sphere.
    float rr = at.w * pow(r3, 0.33333333f);
    float z = 1.0f - 2.0f * r4;
    float q = sqrt(max(1.0f - z * z, 0.0f));
    float ph = P3_TWO_PI * r5;
    P3State p;
    p.pos = P3_MAKE3(at.x + rr * q * cos(ph), at.y + rr * q * sin(ph), at.z + rr * z);
    p.vel = P3_MAKE3(base.x + sp * (t1.x * cx + t2.x * cy + dir.x * c),
                     base.y + sp * (t1.y * cx + t2.y * cy + dir.y * c),
                     base.z + sp * (t1.z * cx + t2.z * cy + dir.z * c));
    p.age = 0.0f;
    p.life = life_min + (life_max - life_min) * r6;
    p.seed = r7;
    return p;
}

// One tick of 'dt' seconds: gravity_drag xyz the gravity (metres a second
// squared), w the drag (a second); wind xyz the air's velocity. Ages it too.
P3State p3_move(P3State s, P3_VEC4 gravity_drag, P3_VEC4 wind, float dt)
{
    float e = exp(-gravity_drag.w * dt);
    float vx = wind.x + (s.vel.x + gravity_drag.x * dt - wind.x) * e;
    float vy = wind.y + (s.vel.y + gravity_drag.y * dt - wind.y) * e;
    float vz = wind.z + (s.vel.z + gravity_drag.z * dt - wind.z) * e;
    s.vel = P3_MAKE3(vx, vy, vz);
    s.pos = P3_MAKE3(s.pos.x + vx * dt, s.pos.y + vy * dt, s.pos.z + vz * dt);
    s.age = s.age + dt;
    return s;
}

// True when a step from 'old_ahead' to 'new_ahead' metres ahead of the eye
// went into the solid the picture shows 'scene_ahead' metres ahead at the new
// place's pixel: from in front of it to behind it, by less than 'thickness'
// (a particle further behind is passing behind a nearer solid, not hitting it).
bool p3_hits(float old_ahead, float new_ahead, float scene_ahead, float thickness)
{
    return old_ahead <= scene_ahead && new_ahead > scene_ahead && new_ahead < scene_ahead + thickness;
}

// A bounce off a solid of normal 'n' (length 1, towards where it came from):
// put back at 'back', its velocity reflected (above). A velocity already
// leaving the solid is kept.
P3State p3_bounce(P3State s, P3_VEC3 back, P3_VEC3 n, float bounce, float friction)
{
    float vn = s.vel.x * n.x + s.vel.y * n.y + s.vel.z * n.z;
    s.pos = back;
    if (vn >= 0.0f) return s;
    float keep = 1.0f - friction;
    float away = -vn * bounce;   // its speed away from the solid ('out' is a word of GLSL's own)
    float tx = s.vel.x - vn * n.x, ty = s.vel.y - vn * n.y, tz = s.vel.z - vn * n.z;
    s.vel = P3_MAKE3(tx * keep + n.x * away, ty * keep + n.y * away, tz * keep + n.z * away);
    return s;
}

// Where 'p' falls in a picture 'width' x 'height' pixels from an eye at
// eye_near.xyz looking along fwd.xyz, its right and up axes right_sx.xyz and
// up_sy.xyz with their scales w (depth3_view_projection's): x and y the
// pixel (0 at the left and top), z the distance ahead (at or below the near
// plane, eye_near.w: behind the eye, x and y not to be used).
P3_VEC3 p3_project(P3_VEC3 p, P3_VEC4 eye_near, P3_VEC4 right_sx, P3_VEC4 up_sy, P3_VEC4 fwd, float width, float height)
{
    float rx = p.x - eye_near.x, ry = p.y - eye_near.y, rz = p.z - eye_near.z;
    float ahead = rx * fwd.x + ry * fwd.y + rz * fwd.z;
    float w = max(ahead, 1e-6f);
    float x = (rx * right_sx.x + ry * right_sx.y + rz * right_sx.z) * right_sx.w / w;
    float y = (rx * up_sy.x + ry * up_sy.y + rz * up_sy.z) * up_sy.w / w;
    return P3_MAKE3((x * 0.5f + 0.5f) * width, (0.5f - y * 0.5f) * height, ahead);
}

// The world point at pixel (px, py) (a pixel's middle is its number + 0.5),
// 'ahead' metres ahead of the eye: p3_project undone.
P3_VEC3 p3_unproject(float px, float py, float ahead, P3_VEC4 eye_near, P3_VEC4 right_sx, P3_VEC4 up_sy, P3_VEC4 fwd,
                     float width, float height)
{
    float x = (px / width * 2.0f - 1.0f) * ahead / right_sx.w;
    float y = (1.0f - py / height * 2.0f) * ahead / up_sy.w;
    return P3_MAKE3(eye_near.x + fwd.x * ahead + right_sx.x * x + up_sy.x * y,
                    eye_near.y + fwd.y * ahead + right_sx.y * x + up_sy.y * y,
                    eye_near.z + fwd.z * ahead + right_sx.z * x + up_sy.z * y);
}

// A solid's normal at 'c' from the points of the pixels left, right, above
// and below it: on each axis the nearer neighbour (so an outline, where one
// neighbour is on another solid far behind, does not tilt it), turned
// towards the eye. (0, 1, 0) where the points give no plane.
P3_VEC3 p3_normal(P3_VEC3 c, P3_VEC3 l, P3_VEC3 r, P3_VEC3 u, P3_VEC3 d, P3_VEC3 eye)
{
    float ax = r.x - c.x, ay = r.y - c.y, az = r.z - c.z;
    float bx = c.x - l.x, by = c.y - l.y, bz = c.z - l.z;
    if (bx * bx + by * by + bz * bz < ax * ax + ay * ay + az * az) {
        ax = bx;
        ay = by;
        az = bz;
    }
    float ex = d.x - c.x, ey = d.y - c.y, ez = d.z - c.z;
    float fx = c.x - u.x, fy = c.y - u.y, fz = c.z - u.z;
    if (fx * fx + fy * fy + fz * fz < ex * ex + ey * ey + ez * ez) {
        ex = fx;
        ey = fy;
        ez = fz;
    }
    float nx = ay * ez - az * ey, ny = az * ex - ax * ez, nz = ax * ey - ay * ex;
    float len = sqrt(nx * nx + ny * ny + nz * nz);
    if (len < 1e-12f) return P3_MAKE3(0.0f, 1.0f, 0.0f);
    float side = (eye.x - c.x) * nx + (eye.y - c.y) * ny + (eye.z - c.z) * nz;
    float k = (side < 0.0f ? -1.0f : 1.0f) / len;
    return P3_MAKE3(nx * k, ny * k, nz * k);
}

// The quad particle 's' is drawn as, 'ahead_dt' seconds from its last step
// (the frame's place between two ticks, -dt..0: drawn between ticks without
// a jump; its age plus this is never below 0 once it has been stepped). Its
// kind: sizes x start, y end (radius, metres; times 'size'), z the stretch
// (seconds of its motion it is drawn along), w the spin (radians a second);
// c0 and c1 the colour at birth and at death (times 'tint'); look the
// profile, the flags, the profile's number and the glow; soft_fade x the
// soft metres, y the share of its life it takes to appear. 'right', 'up' and
// 'fwd' are the camera's axes. A dead particle: every number 0 (nothing drawn).
P3Instance p3_instance(P3State s, P3_VEC4 tint, float size, P3_VEC4 sizes, P3_VEC4 c0, P3_VEC4 c1, P3_VEC4 look,
                       P3_VEC4 soft_fade, P3_VEC3 right, P3_VEC3 up, P3_VEC3 fwd, float ahead_dt)
{
    P3Instance q;
    P3_VEC4 zero = P3_MAKE4(0.0f, 0.0f, 0.0f, 0.0f);
    q.centre = zero;
    q.u = zero;
    q.v = zero;
    q.color = zero;
    q.kind = zero;
    if (!(s.life > 0.0f) || s.age >= s.life) return q;
    float t = max(min(s.age + ahead_dt, s.life), 0.0f);
    float ahead = t - s.age;
    float f = t / s.life;
    float r = (sizes.x + (sizes.y - sizes.x) * f) * size;
    float appear = soft_fade.y > 0.0f ? min(f / soft_fade.y, 1.0f) : 1.0f;
    q.color = P3_MAKE4((c0.x + (c1.x - c0.x) * f) * tint.x, (c0.y + (c1.y - c0.y) * f) * tint.y,
                       (c0.z + (c1.z - c0.z) * f) * tint.z, (c0.w + (c1.w - c0.w) * f) * tint.w * appear);
    float px = s.pos.x + s.vel.x * ahead, py = s.pos.y + s.vel.y * ahead, pz = s.pos.z + s.vel.z * ahead;
    q.centre = P3_MAKE4(px, py, pz, soft_fade.x);
    // Turned in the picture's plane by its own angle and its spin.
    float turn = s.seed * P3_TWO_PI + sizes.w * t;
    float ct = cos(turn), st = sin(turn);
    float ux = (right.x * ct + up.x * st) * r, uy = (right.y * ct + up.y * st) * r, uz = (right.z * ct + up.z * st) * r;
    float wx = (up.x * ct - right.x * st) * r, wy = (up.y * ct - right.y * st) * r, wz = (up.z * ct - right.z * st) * r;
    // STRETCHED along its motion across the picture: u along it, as long as the radius plus the way it goes in 'stretch' seconds.
    float vf = s.vel.x * fwd.x + s.vel.y * fwd.y + s.vel.z * fwd.z;
    float mx = s.vel.x - fwd.x * vf, my = s.vel.y - fwd.y * vf, mz = s.vel.z - fwd.z * vf;
    float across = sqrt(mx * mx + my * my + mz * mz);
    if (sizes.z > 0.0f && across > 1e-4f) {
        float lu = (r + across * sizes.z) / across;
        ux = mx * lu;
        uy = my * lu;
        uz = mz * lu;
        float sx = fwd.y * mz - fwd.z * my, sy = fwd.z * mx - fwd.x * mz, sz = fwd.x * my - fwd.y * mx;
        float lv = r / max(sqrt(sx * sx + sy * sy + sz * sz), 1e-6f);
        wx = sx * lv;
        wy = sy * lv;
        wz = sz * lv;
    }
    q.u = P3_MAKE4(ux, uy, uz, 1.0f);
    q.v = P3_MAKE4(wx, wy, wz, s.seed * 100.0f);
    q.kind = look;
    return q;
}
