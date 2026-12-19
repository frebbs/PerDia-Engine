/* =============================================================================
 * core/paths.h: building paths to files that ship next to the executable
 *
 * Shaders, sprites, music and data files are loaded from the folder the
 * executable is in (SDL_GetBasePath; see TECH_DEBT TD-005). Every loader
 * used to glue that folder onto its own relative path; this one helper does
 * it safely for all of them:
 *  - SDL_GetBasePath can fail and return NULL. Passing NULL to "%s" is
 *    undefined behaviour, so we fall back to "./" (the current folder).
 *  - The result must fit in the caller's buffer; a path that would be cut
 *    short is an error, not a silently wrong file name.
 * A pure helper with no state: the caller owns the buffer, SDL owns the base
 * folder's string. Used by the shader, texture, art, sound and music
 * loaders, the App and the tests.
 *
 * Example (from src/render/texture.c):
 *     char full_path[1024];
 *     if (!asset_path(full_path, sizeof full_path, path)) {
 *         return false;
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */

/* Writes "<folder of the executable>/<relative>" into 'out' (a buffer of
 * 'size' bytes that the CALLER owns, usually a char array on its stack).
 * Pass 'sizeof buf' of a real array as 'size': on a pointer, sizeof would
 * give the pointer's 8 bytes, not the buffer's. 'relative' is borrowed. Returns false (and logs) if
 * it doesn't fit; 'out' is then not usable. */
bool asset_path(char *out, size_t size, const char *relative);

/* The same for a path that may be ABSOLUTE ("/...", "\\...", "C:..."): copied
 * as it is; any other is beside the executable (asset_path). False when it
 * does not fit in 'size' bytes. (A narration clip's or a music track's path.) */
bool asset_path_any(char *out, size_t size, const char *path);
