// =============================================================================
// assets/shaders/engine_fft_lines.glsl: one axis of a fast Fourier transform,
// every line of it, each line whole in shared memory (render/gpu_fft.h). The
// body of engine_fft_lines.comp (tiles of 1024 complex numbers, for lines of
// up to 1024) and engine_fft_lines_long.comp (4096, for lines of 2048 and
// 4096), which define FFT_TILE and include it.
//
// One GROUP of 256 threads takes a TILE of 'lines' lines of n complex numbers
// (n * lines = FFT_TILE, or fewer when the grid has fewer lines), from the grid
// in the storage buffer 'data' (vec2: real, imaginary; x fastest), and
// transforms each line in place:
//   1. LOAD (for real input, factor.y 1, with the imaginary part read as
//      0): each element goes into shared memory at its line's BIT-REVERSED
//      index (the order the in-place "decimation in time" wants; free here,
//      since the line is being copied anyway).
//   2. log2 n STAGES of butterflies (u + w v, u - w v), done two at a time
//      (RADIX 4: a thread takes four elements, does both stages' butterflies
//      in its registers and writes them back), with a barrier between, so
//      every thread sees the stages before; a single radix-2 stage first when
//      log2 n is odd.
//   3. STORE back to the same cells, times 'factor.x' (1 forward, 1 / n
//      inverse: the inverse of the whole grid is then divided by the cells).
// The grid is read once and written once per axis, wherever the line runs:
// the stages happen in the group's fast shared memory, not in the buffer.
// (Measured on a Radeon RX 7900 XT: radix 4 took a 512^3 transform there and
// back from 29.5 to 25.4 ms, and a tile of 1024 instead of 4096 for lines of
// up to 1024 to 22.5 ms: a smaller tile lets more groups run at once.)
//
// WHICH CELLS: line l's first cell is (l % stride) + (l / stride) * stride * n,
// and its cells are 'stride' apart (stride 1 along x, nx along y, nx * ny along
// z). A tile is lines l0 .. l0 + lines - 1. Along x the threads read along
// each line (its cells are side by side); along y and z, across the tile's
// lines first, which are side by side in memory: either way neighbouring
// threads read neighbouring cells.
//
// TWIDDLES: tw[k] = exp(-2 pi i k / 4096), k < 2048, made in doubles on the CPU
// and rounded to floats once (render/gpu_fft.c); a stage joining blocks of h
// into 2h uses tw[k * 4096 / (2h)], conjugated for the inverse.
// =============================================================================
layout(local_size_x = 256) in;

const uint MAX_SIDE = 4096u;   // FFT_MAX_SIDE (core/fft.h): the twiddle table's circle
const uint THREADS = 256u;

layout(std430, set = 0, binding = 0) readonly buffer Twiddles {
    vec2 tw[];
};
layout(std430, set = 1, binding = 0) buffer Data {
    vec2 data[];
};
layout(set = 2, binding = 0) uniform Pass {
    uvec4 shape;    // x: n, y: log2 n, z: stride, w: lines in a tile
    uvec4 more;     // x: 1 for the inverse, y: the dispatch's groups along x, z: log2 stride, w: log2 lines
    vec4  factor;   // x: the factor on the way out; y: 1 to read each cell as real (imaginary part 0)
};

shared vec2 line[FFT_TILE];

// a * b, complex.
vec2 cmul(vec2 a, vec2 b)
{
    return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

// Twiddle-table entry i, conjugated for the inverse.
vec2 twiddle(uint i)
{
    vec2 w = tw[i];
    return more.x != 0u ? vec2(w.x, -w.y) : w;
}

// The cell of element e of the tile, and where it goes in shared memory
// (line b of the tile, index j along it).
uint cell_of(uint e, uint l0, out uint b, out uint j)
{
    uint n = shape.x, bits = shape.y, stride = shape.z;
    if (stride == 1u) {   // along x: a line's cells side by side, read along it
        b = e >> bits;
        j = e & (n - 1u);
    } else {              // along y or z: the tile's lines side by side, read across them
        b = e & (shape.w - 1u);
        j = e >> more.w;
    }
    uint l = l0 + b;
    uint first = (l & (stride - 1u)) + (l >> more.z) * stride * n;
    return first + j * stride;
}

void main()
{
    uint n = shape.x, bits = shape.y;
    uint tile = n * shape.w;
    uint l0 = (gl_WorkGroupID.x + gl_WorkGroupID.y * more.y) * shape.w;
    uint me = gl_LocalInvocationID.x;

    for (uint e = me; e < tile; e += THREADS) {
        uint b, j;
        uint cell = cell_of(e, l0, b, j);
        vec2 v = data[cell];
        if (factor.y != 0.0) v.y = 0.0;   // real input: the imaginary part read as 0
        line[b * n + (bitfieldReverse(j) >> (32u - bits))] = v;
    }
    memoryBarrierShared();
    barrier();

    // An odd number of stages: the first (blocks of 2) alone, radix 2.
    uint done = 0u;   // the stages done: blocks of 2^done are transformed
    if ((bits & 1u) == 1u) {
        for (uint t = me; t < tile >> 1u; t += THREADS) {
            uint i0 = t << 1u;
            vec2 u = line[i0], v = line[i0 + 1u];   // the twiddle of a block of 2 is 1
            line[i0] = u + v;
            line[i0 + 1u] = u - v;
        }
        done = 1u;
        memoryBarrierShared();
        barrier();
    }
    // Then two stages at a time (radix 4): blocks of h = 2^done become blocks
    // of 4h. A thread takes four elements h apart, does the two butterflies of
    // the first stage (twiddle w1 of blocks of 2h) and the two of the second
    // (w2, w3 of blocks of 4h) in its registers, and writes them back: half the
    // trips through shared memory and half the barriers of radix 2.
    for (; done < bits; done += 2u) {
        uint h = 1u << done;
        uint quads = n >> 2u;   // quads a line has
        for (uint t = me; t < tile >> 2u; t += THREADS) {
            uint b = t >> (bits - 2u);         // which line of the tile
            uint r = t & (quads - 1u);         // which quad of the line
            uint k = r & (h - 1u);             // its place in its block
            uint i0 = b * n + ((r >> done) << (done + 2u)) + k;
            vec2 w1 = twiddle(k * (MAX_SIDE >> (done + 1u)));
            vec2 w2 = twiddle(k * (MAX_SIDE >> (done + 2u)));
            vec2 w3 = twiddle((k + h) * (MAX_SIDE >> (done + 2u)));
            vec2 a0 = line[i0], a1 = line[i0 + h], a2 = line[i0 + 2u * h], a3 = line[i0 + 3u * h];
            vec2 t1 = cmul(w1, a1), t3 = cmul(w1, a3);
            vec2 b0 = a0 + t1, b1 = a0 - t1, b2 = a2 + t3, b3 = a2 - t3;   // the first stage
            vec2 u2 = cmul(w2, b2), u3 = cmul(w3, b3);
            line[i0] = b0 + u2;                                           // the second
            line[i0 + 2u * h] = b0 - u2;
            line[i0 + h] = b1 + u3;
            line[i0 + 3u * h] = b1 - u3;
        }
        memoryBarrierShared();
        barrier();
    }

    for (uint e = me; e < tile; e += THREADS) {
        uint b, j;
        uint cell = cell_of(e, l0, b, j);
        data[cell] = line[b * n + j] * factor.x;
    }
}
