/* =============================================================================
 * core/png_read.h: reading back the PNG files the engine writes
 *
 * The other half of core/png_write.h. A PNG file is an 8-byte signature and
 * CHUNKS (a length, a 4-letter kind, the bytes, a CRC-32); the pixels are in
 * the IDAT chunks as one ZLIB stream of rows, each row a FILTER byte and the
 * pixels' bytes. This reader checks every chunk's CRC and the stream's
 * Adler-32, and gives the pixels back as 3 bytes a pixel (R, G, B), the top
 * row first.
 *
 * THE PATTERN: ONLY WHAT png_write MAKES. png_write stores its rows in
 * "stored" deflate blocks (no compression) with filter 0, 8-bit RGB, no
 * interlace. Reading exactly that needs no decompressor: about 150 lines
 * anyone can read, nothing to link. A PNG made by any other program
 * (compressed, with filters, a palette, 16 bits, alpha) is REFUSED with a
 * clear reason (SDL_GetError), never misread. The use is the picture checks
 * (core/picture_check.h): the approved pictures and the fresh frames are both
 * written by png_write, so a file another tool saved over an approved one is
 * caught here and is simply approved again.
 *
 * Ownership: the pixels returned are NEW memory OWNED by the caller, freed
 * with SDL_free. The stream of png_read_io is BORROWED (read, not closed).
 * No state of its own: any thread may call it. Depends on SDL alone (and
 * png_write.h's CRC-32 and Adler-32).
 *
 * Example (from tests/picture_run.c):
 *     int w = 0, h = 0;
 *     Uint8 *rgb = png_read_file(path, &w, &h);   // OWNED: SDL_free
 *     if (rgb == NULL) printf("cannot read %s: %s\n", path, SDL_GetError());
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>

/* Reads a whole PNG from 'in' (borrowed; read to its end, not closed). On
 * success returns width * height * 3 bytes (R, G, B a pixel, rows packed,
 * the top row first), OWNED by the caller (SDL_free), and writes the size
 * to '*width' and '*height' (out). On failure returns NULL, leaves the two
 * at 0 and says why in SDL_GetError: not a PNG, a CRC or Adler-32 that does
 * not match, a size above PNG_SIZE_MAX (png_write.h), or a kind of PNG
 * png_write does not make (compressed, filtered, not 8-bit RGB). */
Uint8 *png_read_io(SDL_IOStream *in, int *width, int *height);

/* png_read_io from the file at 'path'. NULL also when the file cannot be
 * opened (SDL_GetError says so). */
Uint8 *png_read_file(const char *path, int *width, int *height);
