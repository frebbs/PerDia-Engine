/* =============================================================================
 * core/prefix_sum.c: the exclusive prefix sum on the CPU (see prefix_sum.h)
 * ============================================================================= */

#include "core/prefix_sum.h"

Uint32 prefix_sum_exclusive(const Uint32 *in, Uint32 *out, Uint32 n)
{
    Uint32 sum = 0;
    for (Uint32 i = 0; i < n; i++) {
        out[i] = sum;
        sum += in[i];   /* unsigned: wraps modulo 2^32, as the GPU's does */
    }
    out[n] = sum;
    return sum;
}
