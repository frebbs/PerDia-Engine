/* =============================================================================
 * core/paths.c: see paths.h
 * ============================================================================= */

#include "core/paths.h"

#include <SDL3/SDL.h>

bool asset_path(char *out, size_t size, const char *relative)
{
    /* SDL owns the returned string (ending in '/'): we must NOT free it. */
    const char *base = SDL_GetBasePath();
    if (base == NULL) {
        base = "./";
    }
    /* SDL_snprintf never writes more than 'size' bytes (including the final
     * '\0'). It returns the length it WANTED to write: if that doesn't fit,
     * the path was cut short. */
    int len = SDL_snprintf(out, size, "%s%s", base, relative);
    if (len < 0 || (size_t)len >= size) {
        SDL_Log("Path too long: %s", relative);
        return false;
    }
    return true;
}
