/* =============================================================================
 * audio/narration_name.c: a clip's name from its text (narration_name.h)
 * ============================================================================= */
#include "audio/narration_name.h"
#include <stdio.h>

/* FNV-1a's two constants for 64 bits: where it starts, and the prime it multiplies by. */
#define FNV_OFFSET 0xcbf29ce484222325ULL
#define FNV_PRIME 0x00000100000001b3ULL

uint64_t narration_hash(const char *text)
{
    uint64_t h = FNV_OFFSET;
    if (text == NULL) return h;
    for (const unsigned char *c = (const unsigned char *)text; *c != '\0'; c++) {
        h ^= *c;          /* the byte goes into the low 8 bits ... */
        h *= FNV_PRIME;   /* ... and the multiply spreads it over all 64 (unsigned: it wraps, by the standard) */
    }
    return h;
}

void narration_file_name(const char *text, char out[NARRATION_NAME])
{
    /* %016llx: sixteen digits, zeros kept in front, lower case: the tool writes the same. */
    snprintf(out, NARRATION_NAME, "%016llx" NARRATION_EXT, (unsigned long long)narration_hash(text));
}
