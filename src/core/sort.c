/* =============================================================================
 * core/sort.c: sorting an array in place, without allocating (see sort.h)
 * ============================================================================= */
#include "core/sort.h"

#include <string.h>   /* memcpy */

/* Swaps the 'size' bytes at 'a' and 'b' through a small buffer on the stack. */
static void swap_bytes(unsigned char *a, unsigned char *b, size_t size)
{
    unsigned char tmp[64];
    while (size > 0) {
        const size_t n = size < sizeof tmp ? size : sizeof tmp;
        memcpy(tmp, a, n);
        memcpy(a, b, n);
        memcpy(b, tmp, n);
        a += n;
        b += n;
        size -= n;
    }
}

/* Moves element 'root' down until it is larger than both its children, in
 * the heap of the first 'count' elements. The children of i are 2i+1, 2i+2. */
static void sift_down(unsigned char *base, size_t root, size_t count, size_t size, int (*compare)(const void *, const void *))
{
    for (;;) {
        size_t child = 2 * root + 1;
        if (child >= count) return;
        if (child + 1 < count && compare(base + child * size, base + (child + 1) * size) < 0) child++;   /* the larger child */
        if (compare(base + root * size, base + child * size) >= 0) return;
        swap_bytes(base + root * size, base + child * size, size);
        root = child;
    }
}

void sort_array(void *base, size_t count, size_t size, int (*compare)(const void *, const void *))
{
    if (base == NULL || count < 2 || size == 0) return;
    unsigned char *bytes = base;   /* bytes, so element i is at bytes + i * size */
    for (size_t i = count / 2; i-- > 0;) sift_down(bytes, i, count, size, compare);   /* make the heap */
    for (size_t end = count - 1; end > 0; end--) {
        swap_bytes(bytes, bytes + end * size, size);   /* the largest goes to the end ... */
        sift_down(bytes, 0, end, size, compare);       /* ... and the heap closes up over the rest */
    }
}
