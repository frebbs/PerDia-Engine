/* =============================================================================
 * tests/bake_text/check_bake_text.c: the baked texts hold exactly their files' bytes
 *
 * Built and run by tests/bake_text/check_bake_text.cmake (engine.bake_text),
 * after tools/bake_text.cmake has baked two files: a short one with every
 * awkward character (tests/bake_text/tricky.txt) and a long one the
 * script writes (every byte from 1 to 255, past 64 KB). Each is read
 * here from disk and compared with its baked array, byte for byte.
 *     check_bake_text <tricky file> <long file>
 * Plain C and stdio only: it is compiled alone, outside any game.
 * ============================================================================= */

#include <stdio.h>
#include <string.h>
#include "baked/bake_tricky.h"
#include "baked/bake_long.h"

enum { MAX_FILE = 200000 };   /* bytes: more than the long file has */

/* Compares the file at 'path' with a baked text of 'size' bytes; prints and
 * returns 1 on a difference, 0 when the two are the same. */
static int same_as_file(const char *path, const char *baked, size_t size)
{
    static char bytes[MAX_FILE];   /* static: too big for the stack */
    FILE *f = fopen(path, "rb");   /* "rb": the bytes as they are, CR LF untouched */
    if (f == NULL) {
        printf("cannot open %s\n", path);
        return 1;
    }
    const size_t got = fread(bytes, 1, sizeof bytes, f);
    fclose(f);
    if (got != size) {
        printf("%s: %zu bytes, the baked text %zu\n", path, got, size);
        return 1;
    }
    if (memcmp(bytes, baked, size) != 0) {
        printf("%s: the baked bytes differ\n", path);
        return 1;
    }
    if (baked[size] != '\0' || strlen(baked) != size) {   /* a C string: one '\0', at the end */
        printf("%s: the baked text is not a C string of its size\n", path);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        printf("usage: check_bake_text <tricky file> <long file>\n");
        return 2;
    }
    const int failed = same_as_file(argv[1], bake_tricky, bake_tricky_size) + same_as_file(argv[2], bake_long, bake_long_size);
    if (bake_long_size < 65536) {   /* past the longest string literal some compilers take */
        printf("the long file is too short to test the length limits\n");
        return 1;
    }
    return failed == 0 ? 0 : 1;
}
