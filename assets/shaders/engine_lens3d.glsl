// =============================================================================
// assets/shaders/engine_lens3d.glsl: the lens's metering and adaptation sums,
// on the GPU and in C (render3d/depth3d_lens.h)
//
// Included by engine_lens3d_meter.comp and engine_lens3d_adapt.comp, AND
// compiled as C by the test (tests/test_depth3d_lens.c), so the very sums the
// GPU does are held to known answers headless. It is therefore written in the
// part of GLSL that is also C: floats with an 'f', no swizzles, no vector
// arithmetic, functions of plain arguments that return a value, conversions
// through the L3_ macros below (GLSL's float(u) is not C). The test gives
// GLSL's built-ins (log2, clamp) their C meanings before it includes this.
//
// THE HISTOGRAM. Each pixel's LUMINANCE (Rec. 709's weights: green looks
// brightest) is counted in one of LENS3_BINS bins by its logarithm, so every
// bin is the same width in STOPS (a stop: twice or half the light), which is
// how an eye and a camera see brightness. Bin 0 holds what is too dark to
// count (below 2^LENS3_LOG_MIN, black space included); bins 1 .. 127 run from
// 2^-12 up in fifths of a stop, to 2^13.4 (the last bin also takes all that
// is brighter). Integer counts, added with atomics: the same total whatever
// order the GPU's threads run in, so a picture metered twice gives the same
// number twice.
//
// THE MEAN, of what is neither of the darkest LENS3_LOW nor of the brightest
// 1 - LENS3_HIGH of the counted pixels: the average of their logarithms (a
// geometric mean). Leaving out the brightest few per cent is what keeps a
// spark, a lamp's bulb or the sun's disc from swinging the exposure; leaving
// out the darkest part keeps deep shadow from pulling it up. The percentiles
// are TUNED by eye on the exposure lab (labs/game/lab_exposure.c), not derived.
//
// THE TARGET, in stops (EV, the picture times 2^EV): what brings that mean to
// the KEY, the middle grey a picture is metered to (0.18, the photographer's
// grey card), held within the scene's limits, then the scene's compensation
// added. A picture with nothing counted (all black) is taken as already at
// the key: no change.
//
// ADAPTING. The exposure in force moves towards the target each frame by
// now = target + (now - target) * keep, where keep = exp(-ticks * dt / tau),
// computed by the CPU from how many of the game's fixed ticks passed
// (render3d/depth3d_lens.c), with its own tau for each way (the eye takes
// longer to see in the dark than to stop being dazzled). An exponential: k
// steps of one tick land where one step of k ticks does, so the frame rate
// does not change where it ends (the test checks).
// =============================================================================

#ifndef L3_UINT
#define L3_UINT uint
#define L3_FLOAT(u) float(u)
#define L3_INT(f) int(f)
#endif

#define LENS3_BINS 128            // bins in the histogram (bin 0: too dark to count)
#define LENS3_LOG_MIN -12.0f      // log2 of the darkest luminance counted (bin 1's lower edge)
#define LENS3_BINS_PER_STOP 5.0f  // bins a stop: bins 1 .. 127 cover 25.4 stops, to 2^13.4
#define LENS3_LOW 0.4f            // the darkest share of the counted pixels left out of the mean (tuned)
#define LENS3_HIGH 0.95f          // ... and the brightest from this share up (tuned)
#define LENS3_LOG_KEY -2.4739312f // log2(0.18): the middle grey the mean is brought to
#define LENS3_EV_LIMIT 15.0f      // the exposure in force stays within +-15 stops: 2^15 still fits the half
                                  // float the apply reads it from (at most 65504)

// The bin of a pixel of luminance 'lum' (0 for black, below the darkest counted, or not a number).
int lens3_bin(float lum)
{
    if (!(lum >= 0.000244140625f)) return 0;   // 2^-12 (LENS3_LOG_MIN); a NaN fails the test too
    float t = (log2(lum) - LENS3_LOG_MIN) * LENS3_BINS_PER_STOP;
    t = t < L3_FLOAT(LENS3_BINS) ? t : L3_FLOAT(LENS3_BINS);   // kept small before it becomes an int (infinity too)
    int b = 1 + L3_INT(t);
    return b < LENS3_BINS ? b : LENS3_BINS - 1;
}

// The log2 of the luminance in the middle of bin 'bin' (1 .. LENS3_BINS - 1).
float lens3_bin_log(int bin)
{
    return LENS3_LOG_MIN + (L3_FLOAT(bin) - 0.5f) / LENS3_BINS_PER_STOP;
}

// The mean log2 luminance of the counted pixels between the LOW and HIGH
// percentiles of histogram 'h' (bin 0 left out); LENS3_LOG_KEY with none.
// A bin the window's edge cuts counts for the part of it inside.
float lens3_mean_log(const L3_UINT h[LENS3_BINS])
{
    float total = 0.0f;
    for (int i = 1; i < LENS3_BINS; i++) total += L3_FLOAT(h[i]);
    if (!(total > 0.0f)) return LENS3_LOG_KEY;
    float lo = total * LENS3_LOW;
    float hi = total * LENS3_HIGH;
    float below = 0.0f;    // pixels in the bins before this one
    float sum = 0.0f;      // their logs, weighted by the part inside the window
    float weight = 0.0f;
    for (int i = 1; i < LENS3_BINS; i++) {
        float n = L3_FLOAT(h[i]);
        float a = below > lo ? below : lo;
        float b = below + n < hi ? below + n : hi;
        if (b > a) {
            sum += (b - a) * lens3_bin_log(i);
            weight += b - a;
        }
        below += n;
    }
    return weight > 0.0f ? sum / weight : LENS3_LOG_KEY;
}

// The exposure, in stops, that the scene asks for: the mean brought to the
// key, held within ev_min .. ev_max, plus the compensation 'ev'; the whole
// within +-LENS3_EV_LIMIT.
float lens3_target_ev(float mean_log, float ev, float ev_min, float ev_max)
{
    return clamp(clamp(LENS3_LOG_KEY - mean_log, ev_min, ev_max) + ev, -LENS3_EV_LIMIT, LENS3_EV_LIMIT);
}

// One adaptation: 'now' (stops) moved towards 'target', keeping 'keep_up' of
// the gap when the exposure must rise (the picture got darker) and
// 'keep_down' when it must fall. A keep of 1: no change; 0: at the target.
float lens3_adapt(float now, float target, float keep_up, float keep_down)
{
    float keep = target > now ? keep_up : keep_down;
    return target + (now - target) * keep;
}
